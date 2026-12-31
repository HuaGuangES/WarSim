// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Weather/WSFSmokeVisibility.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFEnvironmentSimulator)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFEnvironmentSimulator::ReserveBuffers(int32 NumCells)
{
	const int32 SafeCells = FMath::Max(0, NumCells);
	WaterDepthCells.Reset();
	WaterDepthCells.SetNumZeroed(SafeCells);
	++LightSourceRevision;
	ElementCells.Reset();
	ElementCells.SetNum(SafeCells);
	GroundCover.Empty();
	++GroundCoverRevision;
	bHasSmoke = false;
	++HazardCostRevision;
	RecordHazardSettings();
	CellHazardCosts.Reset();
	CellHazardCosts.SetNumZeroed(SafeCells);

	HydrologySolver.ReserveBuffers(SafeCells);
	ElementalSolver.ReserveBuffers(SafeCells);
}

void FWSFEnvironmentSimulator::EnsureSized(int32 NumCells)
{
	const int32 SafeCells = FMath::Max(0, NumCells);
	if (WaterDepthCells.Num() != SafeCells)
	{
		WaterDepthCells.SetNumZeroed(SafeCells);
	}
	if (ElementCells.Num() != SafeCells)
	{
		ElementCells.SetNum(SafeCells);
		++LightSourceRevision;
		GroundCover.Empty();
		++GroundCoverRevision;
	}
	if (CellHazardCosts.Num() != SafeCells)
	{
		++HazardCostRevision;
		bHazardCostsDirty = true;
		CellHazardCosts.SetNumZeroed(SafeCells);
	}
}

bool FWSFEnvironmentSimulator::SetGroundCover(TConstArrayView<FWSFCellGroundCover> InCover)
{
	if (!InCover.IsEmpty() && InCover.Num() != ElementCells.Num()) { return false; }
	if (InCover.IsEmpty() && GroundCover.IsEmpty()) { return true; }
	if (InCover.GetData() == GroundCover.GetData() && InCover.Num() == GroundCover.Num()) { return true; }
	GroundCover.Empty(InCover.Num());
	if (!InCover.IsEmpty()) { GroundCover.Append(InCover.GetData(), InCover.Num()); }
	++GroundCoverRevision;
	return true;
}

void FWSFEnvironmentSimulator::AppendGroundCoverChecksum(FWSFChecksum& Sum) const
{
	if (GroundCover.IsEmpty()) { return; }
	Sum.AddInt32(GroundCover.Num());
	for (const auto& Cell : GroundCover)
	{
		Sum.AddUInt8(Cell.Coverage);
		Sum.AddUInt8(Cell.Evasion);
		Sum.AddUInt16(Cell.FuelTicks);
	}
}

void FWSFEnvironmentSimulator::RefreshHazardCosts(
	const FWSFBattleField25D& Field,
	float DeepWaterThreshold,
	float LiquidWadingCostScale,
	bool bAllowDeepWater)
{
	if (!Field.IsValidGrid())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	EnsureSized(NumCells);

	const float EffDeepThreshold = (DeepWaterThreshold >= 0.0f) ? DeepWaterThreshold : DefaultDeepWaterThreshold;
	const float EffWadingScale = (LiquidWadingCostScale >= 0.0f) ? LiquidWadingCostScale : DefaultLiquidWadingCostScale;
	const float HazardPenalty = FMath::Max(0.0f, ActiveElementPathHazardPenalty);

	const float* RESTRICT WaterData = WaterDepthCells.GetData();
	const FWSFCellElementState* RESTRICT ElemData = ElementCells.GetData();
	float* RESTRICT HazardData = CellHazardCosts.GetData();
	bool bChanged = false;
	bool bSmoke = false;

	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		const FWSFCellElementState& Elem = ElemData[CellIdx];
		// 水工障碍和深水也能积烟。先计入保守标志，再处理通行代价的提前跳过。
		bSmoke |= WSFSmokeVisibility::BlocksSight(Elem);
		const float Depth = WaterData[CellIdx];
		const bool bLiquidWater = (Depth > KINDA_SMALL_NUMBER) && (Elem.bFrozenSurface == 0);

		if (Elem.HasHydraulicStructure() || (!bAllowDeepWater && bLiquidWater && Depth >= EffDeepThreshold))
		{
			bChanged |= HazardData[CellIdx] != -1.0f;
			HazardData[CellIdx] = -1.0f;
			continue;
		}

		float Penalty = 0.0f;
		if (bLiquidWater && EffDeepThreshold > KINDA_SMALL_NUMBER && EffWadingScale > 0.0f)
		{
			const float WadingRatio = FMath::Clamp(Depth / EffDeepThreshold, 0.0f, 2.0f);
			Penalty += WadingRatio * EffWadingScale;
		}
		if (Elem.HasActiveElement())
		{
			Penalty += HazardPenalty;
		}
		bChanged |= HazardData[CellIdx] != Penalty;
		HazardData[CellIdx] = Penalty;
	}

	// 只消耗一次全场扫描。相同代价的深水、冰面或元素无需重新铺设集结点流场。
	bHasSmoke = bSmoke;
	RecordHazardSettings();
	if (bChanged)
	{
		++HazardCostRevision;
	}
}

float FWSFEnvironmentSimulator::SampleSurfaceHeight(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const
{
	if (!Field.IsValidGrid())
	{
		return 0.0f;
	}

	const int32 NumCells = Field.GetNumCells();
	if (WaterDepthCells.Num() < NumCells)
	{
		return Field.SampleGroundHeight(WorldPos2D);
	}

	const float InvCellSize = 1.0f / Field.CellSize;
	const float ContinuousX = ((WorldPos2D.X - Field.Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Field.Origin2D.Y) * InvCellSize) - 0.5f;

	const int32 RawX0 = FMath::FloorToInt(ContinuousX);
	const int32 RawY0 = FMath::FloorToInt(ContinuousY);

	const float FracX = FMath::Clamp(ContinuousX - static_cast<float>(RawX0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ContinuousY - static_cast<float>(RawY0), 0.0f, 1.0f);

	const int32 X0 = FMath::Clamp(RawX0, 0, Field.GridWidth - 1);
	const int32 X1 = FMath::Clamp(RawX0 + 1, 0, Field.GridWidth - 1);
	const int32 Y0 = FMath::Clamp(RawY0, 0, Field.GridHeight - 1);
	const int32 Y1 = FMath::Clamp(RawY0 + 1, 0, Field.GridHeight - 1);

	const int32 I00 = Y0 * Field.GridWidth + X0;
	const int32 I10 = Y0 * Field.GridWidth + X1;
	const int32 I01 = Y1 * Field.GridWidth + X0;
	const int32 I11 = Y1 * Field.GridWidth + X1;

	const float H00 = Field.Cells[I00].BaseHeight + WaterDepthCells[I00];
	const float H10 = Field.Cells[I10].BaseHeight + WaterDepthCells[I10];
	const float H01 = Field.Cells[I01].BaseHeight + WaterDepthCells[I01];
	const float H11 = Field.Cells[I11].BaseHeight + WaterDepthCells[I11];

	const float H0 = FMath::Lerp(H00, H10, FracX);
	const float H1 = FMath::Lerp(H01, H11, FracX);
	return FMath::Lerp(H0, H1, FracY);
}

bool FWSFEnvironmentSimulator::SetWaterDamRect(
	const FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	bool bIntact)
{
	return SetHydraulicRect(Field, WorldMin, WorldMax, bIntact, true);
}

bool FWSFEnvironmentSimulator::SetHydraulicWallRect(
	const FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	bool bWall)
{
	return SetHydraulicRect(Field, WorldMin, WorldMax, bWall, false);
}

bool FWSFEnvironmentSimulator::SetHydraulicRect(
	const FWSFBattleField25D& Field,
	FVector2f A,
	FVector2f B,
	bool bEnabled,
	bool bDam)
{
	if (!Field.IsValidGrid())
	{
		return false;
	}

	// 先求世界坐标交集，再换算格号。直接夹紧两端会把场外相切的矩形压成边缘一格。
	auto ClipAxis = [&Field](float Start, float End, float Origin, int32 Count, int32& First, int32& Last)
	{
		const float Limit = Origin + Count * Field.CellSize;
		const float Lower = FMath::Max(Origin, FMath::Min(Start, End));
		const float Upper = FMath::Min(Limit, FMath::Max(Start, End));
		if (Start == End ? (Start < Origin || Start >= Limit) : (Lower >= Upper))
		{
			return false;
		}

		First = FMath::Clamp(FMath::FloorToInt((Lower - Origin) / Field.CellSize), 0, Count - 1);
		Last = FMath::Clamp(FMath::CeilToInt((Upper - Origin) / Field.CellSize) - 1, First, Count - 1);
		return true;
	};

	FIntPoint First;
	FIntPoint Last;
	if (!ClipAxis(A.X, B.X, Field.Origin2D.X, Field.GridWidth, First.X, Last.X)
		|| !ClipAxis(A.Y, B.Y, Field.Origin2D.Y, Field.GridHeight, First.Y, Last.Y))
	{
		return false;
	}

	EnsureSized(Field.GetNumCells());
	bool bChanged = false;
	for (int32 Y = First.Y; Y <= Last.Y; ++Y)
	{
		for (int32 X = First.X; X <= Last.X; ++X)
		{
			FWSFCellElementState& Elem = ElementCells[Field.GetCellIndex(X, Y)];
			if (bDam)
			{
				bChanged |= Elem.bWaterDamBarrier != bEnabled;
				Elem.bWaterDamBarrier = bEnabled;
			}
			else
			{
				bChanged |= Elem.bHydraulicWall != bEnabled;
				Elem.bHydraulicWall = bEnabled;
			}
		}
	}

	if (bChanged)
	{
		RefreshHazardCosts(Field);
	}
	return bChanged;
}

void FWSFEnvironmentSimulator::SetStaticLightSource(
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY,
	bool bEnabled)
{
	if (!Field.IsValidCell(CellX, CellY))
	{
		return;
	}
	EnsureSized(Field.GetNumCells());
	FWSFCellElementState& Elem = ElementCells[Field.GetCellIndex(CellX, CellY)];
	if (Elem.bStaticLightSource != bEnabled)
	{
		Elem.bStaticLightSource = bEnabled;
		++LightSourceRevision;
	}
}

FWSFEnvironmentStepResult FWSFEnvironmentSimulator::Step5Hz(
	const FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
	FWSFDeterministicRng& RandomStream,
	float DownwindFireSpreadBoost)
{
	FWSFEnvironmentStepResult Result;

	if (!Field.IsValidGrid())
	{
		return Result;
	}

	const int32 NumCells = Field.GetNumCells();
	EnsureSized(NumCells);

	if (Toggles.bEnableHydrology)
	{
		bool bHydroVisualChanged = false;
		bool bHydroTopologyChanged = false;
		HydrologySolver.StepHydrology(
			Field,
			WaterDepthCells,
			ElementCells,
			EnvState,
			HydrologyConfig,
			bHydroVisualChanged,
			bHydroTopologyChanged,
			DefaultDeepWaterThreshold);

		Result.bVisualChanged |= bHydroVisualChanged;
		Result.bTopologyChanged |= bHydroTopologyChanged;
	}

	if (Toggles.bEnableElements)
	{
		FWSFElementalStepParams StepParams = GetElementalStepParams();
		StepParams.DownwindFireSpreadBoost = DownwindFireSpreadBoost;

		bool bElemVisualChanged = false;
		bool bElemTopologyChanged = false;
		ElementalSolver.StepElementalAutomata(
			Field,
			WaterDepthCells,
			ElementCells,
			EnvState,
			TerrainPalette,
			RandomStream,
			StepParams,
			bElemVisualChanged,
			bElemTopologyChanged,
			GroundCover);

		Result.bVisualChanged |= bElemVisualChanged;
		Result.bTopologyChanged |= bElemTopologyChanged;
	}

	RefreshHazardCosts(Field);
	return Result;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

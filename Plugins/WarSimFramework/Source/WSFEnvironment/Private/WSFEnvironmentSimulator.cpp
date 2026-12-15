// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFEnvironmentSimulator)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFEnvironmentSimulator::ReserveBuffers(int32 NumCells)
{
	const int32 SafeCells = FMath::Max(0, NumCells);
	WaterDepthCells.Reset();
	WaterDepthCells.SetNumZeroed(SafeCells);
	ElementCells.Reset();
	ElementCells.SetNum(SafeCells);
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
	}
	if (CellHazardCosts.Num() != SafeCells)
	{
		CellHazardCosts.SetNumZeroed(SafeCells);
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

	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		const FWSFCellElementState& Elem = ElemData[CellIdx];
		const float Depth = WaterData[CellIdx];
		const bool bLiquidWater = (Depth > KINDA_SMALL_NUMBER) && (Elem.bFrozenSurface == 0);

		if (Elem.HasHydraulicStructure() || (!bAllowDeepWater && bLiquidWater && Depth >= EffDeepThreshold))
		{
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
		HazardData[CellIdx] = Penalty;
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
	if (!Field.IsValidGrid())
	{
		return false;
	}
	EnsureSized(Field.GetNumCells());

	const FVector2f ActualMin(FMath::Min(WorldMin.X, WorldMax.X), FMath::Min(WorldMin.Y, WorldMax.Y));
	const FVector2f ActualMax(FMath::Max(WorldMin.X, WorldMax.X), FMath::Max(WorldMin.Y, WorldMax.Y));
	const FVector2f GridMaxWorld(
		Field.Origin2D.X + static_cast<float>(Field.GridWidth) * Field.CellSize,
		Field.Origin2D.Y + static_cast<float>(Field.GridHeight) * Field.CellSize);
	if (ActualMax.X < Field.Origin2D.X || ActualMax.Y < Field.Origin2D.Y || ActualMin.X > GridMaxWorld.X || ActualMin.Y > GridMaxWorld.Y)
	{
		return false;
	}

	const float InvCell = 1.0f / Field.CellSize;
	const FIntPoint MinCell = Field.WorldToCell(ActualMin);
	const FIntPoint MaxCell(
		(ActualMax.X > ActualMin.X) ? (FMath::CeilToInt((ActualMax.X - Field.Origin2D.X) * InvCell) - 1) : MinCell.X,
		(ActualMax.Y > ActualMin.Y) ? (FMath::CeilToInt((ActualMax.Y - Field.Origin2D.Y) * InvCell) - 1) : MinCell.Y);

	const int32 X0 = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 X1 = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 Y0 = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 Y1 = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const uint8 TargetBit = bIntact ? 1u : 0u;
	bool bChanged = false;
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * Field.GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			FWSFCellElementState& Elem = ElementCells[RowOff + X];
			if (Elem.bWaterDamBarrier != TargetBit)
			{
				Elem.bWaterDamBarrier = TargetBit;
				bChanged = true;
			}
		}
	}

	if (bChanged)
	{
		RefreshHazardCosts(Field);
	}
	return bChanged;
}

bool FWSFEnvironmentSimulator::SetHydraulicWallRect(
	const FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	bool bWall)
{
	if (!Field.IsValidGrid())
	{
		return false;
	}
	EnsureSized(Field.GetNumCells());

	const FVector2f ActualMin(FMath::Min(WorldMin.X, WorldMax.X), FMath::Min(WorldMin.Y, WorldMax.Y));
	const FVector2f ActualMax(FMath::Max(WorldMin.X, WorldMax.X), FMath::Max(WorldMin.Y, WorldMax.Y));
	const FVector2f GridMaxWorld(
		Field.Origin2D.X + static_cast<float>(Field.GridWidth) * Field.CellSize,
		Field.Origin2D.Y + static_cast<float>(Field.GridHeight) * Field.CellSize);
	if (ActualMax.X < Field.Origin2D.X || ActualMax.Y < Field.Origin2D.Y || ActualMin.X > GridMaxWorld.X || ActualMin.Y > GridMaxWorld.Y)
	{
		return false;
	}

	const float InvCell = 1.0f / Field.CellSize;
	const FIntPoint MinCell = Field.WorldToCell(ActualMin);
	const FIntPoint MaxCell(
		(ActualMax.X > ActualMin.X) ? (FMath::CeilToInt((ActualMax.X - Field.Origin2D.X) * InvCell) - 1) : MinCell.X,
		(ActualMax.Y > ActualMin.Y) ? (FMath::CeilToInt((ActualMax.Y - Field.Origin2D.Y) * InvCell) - 1) : MinCell.Y);

	const int32 X0 = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 X1 = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 Y0 = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 Y1 = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const uint8 TargetBit = bWall ? 1u : 0u;
	bool bChanged = false;
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * Field.GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			FWSFCellElementState& Elem = ElementCells[RowOff + X];
			if (Elem.bHydraulicWall != TargetBit)
			{
				Elem.bHydraulicWall = TargetBit;
				bChanged = true;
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
	ElementCells[Field.GetCellIndex(CellX, CellY)].bStaticLightSource = bEnabled ? 1u : 0u;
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
			bHydroTopologyChanged);

		Result.bVisualChanged |= bHydroVisualChanged;
		Result.bTopologyChanged |= bHydroTopologyChanged;
	}

	if (Toggles.bEnableElements)
	{
		FWSFElementalStepParams StepParams = ElementalParams;
		StepParams.DownwindFireSpreadBoost = DownwindFireSpreadBoost;
		StepParams.FireQuenchWaterDepth = HydrologyConfig.FireQuenchWaterDepth;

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
			bElemTopologyChanged);

		Result.bVisualChanged |= bElemVisualChanged;
		Result.bTopologyChanged |= bElemTopologyChanged;
	}

	RefreshHazardCosts(Field);
	return Result;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

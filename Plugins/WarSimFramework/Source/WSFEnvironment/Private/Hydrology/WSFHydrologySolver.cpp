// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFHydrologySolver.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFHydrologySolver)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFHydrologyInternal
{
	FORCEINLINE bool IsCellLiquidFlowPassable(
		int32 CellIndex,
		TConstArrayView<FWSFCellElementState> ElementCells)
	{
		if (CellIndex >= 0 && CellIndex < ElementCells.Num() && ElementCells[CellIndex].BlocksLiquidFlow())
		{
			return false;
		}
		return true;
	}
}

void FWSFHydrologySolver::ReserveBuffers(int32 NumCells)
{
	if (NumCells > 0)
	{
		ScratchWaterDeltaBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
}

static void StepWaterFloodInternal(
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TConstArrayView<FWSFCellElementState> ElementCells,
	TArray<float>& ScratchWaterDeltaBuffer,
	float FlowRate, float DeepWaterThreshold, bool& bVisualChanged, bool& bTopologyChanged)
{
	if (!Field.IsValidGrid() || WaterDepthCells.Num() < Field.GetNumCells())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	// 改变数组长度不会清除原有前缀。每个子步从零累计，换图时也不沿用旧水量。
	ScratchWaterDeltaBuffer.Reset(NumCells);
	ScratchWaterDeltaBuffer.AddZeroed(NumCells);

	const float ClampedFlowRate = FMath::Clamp(FlowRate, 0.0f, 0.4f);
	if (ClampedFlowRate <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	static constexpr int32 OffsetX[4] = { 1, -1, 0, 0 };
	static constexpr int32 OffsetY[4] = { 0, 0, 1, -1 };

	float* RESTRICT DeltaData = ScratchWaterDeltaBuffer.GetData();
	const FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();
	float* RESTRICT WaterData = WaterDepthCells.GetData();

	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		const int32 RowOffset = Y * Field.GridWidth;
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			const int32 SourceIndex = RowOffset + X;
			const float SourceDepth = WaterData[SourceIndex];
			if (SourceDepth <= KINDA_SMALL_NUMBER
				|| !WSFHydrologyInternal::IsCellLiquidFlowPassable(SourceIndex, ElementCells))
			{
				continue;
			}

			const float SourceSurface = CellData[SourceIndex].BaseHeight + SourceDepth;

			int32 LowerNeighborIndices[4];
			float LowerSurfaceDiffs[4];
			int32 LowerCount = 0;
			float TotalSurfaceDiff = 0.0f;

			for (int32 Dir = 0; Dir < 4; ++Dir)
			{
				const int32 NX = X + OffsetX[Dir];
				const int32 NY = Y + OffsetY[Dir];
				if (NX < 0 || NX >= Field.GridWidth || NY < 0 || NY >= Field.GridHeight)
				{
					continue;
				}

				const int32 NeighborIndex = NY * Field.GridWidth + NX;
				if (!WSFHydrologyInternal::IsCellLiquidFlowPassable(NeighborIndex, ElementCells))
				{
					continue;
				}

				const float NeighborSurface = CellData[NeighborIndex].BaseHeight + WaterData[NeighborIndex];
				const float SurfaceDiff = SourceSurface - NeighborSurface;
				if (SurfaceDiff > KINDA_SMALL_NUMBER)
				{
					LowerNeighborIndices[LowerCount] = NeighborIndex;
					LowerSurfaceDiffs[LowerCount] = SurfaceDiff;
					TotalSurfaceDiff += SurfaceDiff;
					++LowerCount;
				}
			}

			if (LowerCount == 0 || TotalSurfaceDiff <= KINDA_SMALL_NUMBER)
			{
				continue;
			}

			const float EquilibriumCap = TotalSurfaceDiff / static_cast<float>(LowerCount + 1);
			const float TotalOutflow = FMath::Min(SourceDepth, EquilibriumCap) * ClampedFlowRate;
			const float InvTotalDiff = 1.0f / TotalSurfaceDiff;

			DeltaData[SourceIndex] -= TotalOutflow;
			for (int32 NeighborSlot = 0; NeighborSlot < LowerCount; ++NeighborSlot)
			{
				const float NeighborShare = TotalOutflow * (LowerSurfaceDiffs[NeighborSlot] * InvTotalDiff);
				DeltaData[LowerNeighborIndices[NeighborSlot]] += NeighborShare;
			}
		}
	}

	for (int32 Index = 0; Index < NumCells; ++Index)
	{
		const float Delta = DeltaData[Index];
		if (Delta != 0.0f)
		{
			const float Before = WaterData[Index];
			const float After = FMath::Max(0.0f, Before + Delta);
			WaterData[Index] = After;

			// 只有可流动的格子会产生差分。提交时直接比较禁行状态，避免由差值反推旧水深的舍入误差。
			const bool bWasDeep = Before > KINDA_SMALL_NUMBER && Before >= DeepWaterThreshold;
			const bool bIsDeep = After > KINDA_SMALL_NUMBER && After >= DeepWaterThreshold;
			const float AbsDelta = FMath::Abs(Delta);
			bVisualChanged |= AbsDelta > 0.02f;
			bTopologyChanged |= bWasDeep != bIsDeep || AbsDelta > 1.0f;
		}
	}
}

void FWSFHydrologySolver::StepWaterFloodAutomata(
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TConstArrayView<FWSFCellElementState> ElementCells,
	TArray<float>& ScratchWaterDeltaBuffer,
	float FlowRate)
{
	bool bVisualChanged = false;
	bool bTopologyChanged = false;
	StepWaterFloodInternal(Field, WaterDepthCells, ElementCells, ScratchWaterDeltaBuffer,
		FlowRate, 120.0f, bVisualChanged, bTopologyChanged);
}

void FWSFHydrologySolver::StepHydrology(
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	const FWSFHydrologyStepConfig& Config,
	bool& bOutVisualChanged,
	bool& bOutTopologyChanged,
	float DeepWaterThreshold)
{
	bOutVisualChanged = false;
	bOutTopologyChanged = false;

	if (!Field.IsValidGrid() || WaterDepthCells.Num() < Field.GetNumCells())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	// 编辑器的 ClampMax 不约束运行时赋值。异常配置也不能在一刻内无限重复全图扩散。
	const int32 SubSteps = FMath::Clamp(Config.FloodSubSteps, 0, 16);
	const TConstArrayView<FWSFCellElementState> ConstElemView(ElementCells.GetData(), ElementCells.Num());

	for (int32 SubStep = 0; SubStep < SubSteps; ++SubStep)
	{
		StepWaterFloodInternal(Field, WaterDepthCells, ConstElemView, ScratchWaterDeltaBuffer,
			Config.JacobiFlowRate, DeepWaterThreshold, bOutVisualChanged, bOutTopologyChanged);
	}

	if (ElementCells.Num() < NumCells)
	{
		return;
	}

	const bool bFreezingCold = (EnvState.AmbientColdness >= Config.FreezingColdThreshold);
	// 回暖时无火源的水库也必须解冻，否则决堤只能拆掉坝体，冰封水体依然无法外流。
	// 保留冻结与解冻之间的温差，避免临界温度附近反复切换通行状态。
	const bool bWarmAmbient = !bFreezingCold && EnvState.AmbientColdness < 0.15f;

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	for (int32 CellY = 0; CellY < Field.GridHeight; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		for (int32 CellX = 0; CellX < Field.GridWidth; ++CellX)
		{
			const int32 CellIdx = RowOffset + CellX;
			const float Depth = WaterDepthCells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];

			const bool bCellHasActiveHeat = Elem.HasActiveElement() && (Elem.bEmitsLight != 0);

			if (bFreezingCold
				&& !Elem.bFrozenSurface
				&& FWSFHydrologyStepConfig::CanFreezeDepth(Depth, Config.MaxFreezableDepth)
				&& !bCellHasActiveHeat)
			{
				Elem.bFrozenSurface = 1;
				bOutVisualChanged = true;
				bOutTopologyChanged = true;
			}
			else if (Elem.bFrozenSurface)
			{
				bool bShouldMelt = bWarmAmbient || bCellHasActiveHeat || Depth <= KINDA_SMALL_NUMBER;

				// 温度介于两个阈值之间时，仍可借邻格火光局部化冰。
				if (!bShouldMelt && !bFreezingCold)
				{
					for (int32 DirIdx = 0; DirIdx < 8; ++DirIdx)
					{
						const int32 NX = CellX + NeighborDX[DirIdx];
						const int32 NY = CellY + NeighborDY[DirIdx];
						if (!Field.IsValidCell(NX, NY))
						{
							continue;
						}

						const int32 NeighborIdx = NY * Field.GridWidth + NX;
						if (ElementCells[NeighborIdx].IsLuminous())
						{
							bShouldMelt = true;
							break;
						}
					}
				}

				if (bShouldMelt)
				{
					Elem.bFrozenSurface = 0;
					bOutVisualChanged = true;
					bOutTopologyChanged = true;
				}
			}
		}
	}
}

bool FWSFHydrologySolver::ShatterFrozenIceCircle(
	const FWSFBattleField25D& Field,
	TConstArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	FVector2f Center2D,
	float Radius,
	float MinWaterDepth,
	TArray<FIntPoint>& OutShatteredCells)
{
	OutShatteredCells.Reset();

	if (!Field.IsValidGrid() || WaterDepthCells.Num() < Field.GetNumCells() || ElementCells.Num() < Field.GetNumCells() || Radius <= 0.0f)
	{
		return false;
	}

	const FIntPoint MinCell = Field.WorldToCell(Center2D - FVector2f(Radius, Radius));
	const FIntPoint MaxCell = Field.WorldToCell(Center2D + FVector2f(Radius, Radius));

	if (MaxCell.X < 0 || MaxCell.Y < 0 || MinCell.X >= Field.GridWidth || MinCell.Y >= Field.GridHeight)
	{
		return false;
	}

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const float RadiusSq = Radius * Radius;
	bool bShattered = false;
	const float EffectiveMinDepth = FMath::Max(KINDA_SMALL_NUMBER, MinWaterDepth);

	for (int32 CellY = ClampedMinY; CellY <= ClampedMaxY; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		for (int32 CellX = ClampedMinX; CellX <= ClampedMaxX; ++CellX)
		{
			if (FVector2f::DistSquared(Field.CellToWorldCenter(CellX, CellY), Center2D) > RadiusSq)
			{
				continue;
			}

			const int32 CellIdx = RowOffset + CellX;
			FWSFCellElementState& Elem = ElementCells[CellIdx];
			if (Elem.bFrozenSurface)
			{
				Elem.bFrozenSurface = 0;
				bShattered = true;
				if (WaterDepthCells[CellIdx] >= EffectiveMinDepth)
				{
					OutShatteredCells.Emplace(CellX, CellY);
				}
			}
		}
	}

	return bShattered;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

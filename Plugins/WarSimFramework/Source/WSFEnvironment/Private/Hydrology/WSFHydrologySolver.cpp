// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFHydrologySolver.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFHydrologySolver)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFHydrologyInternal
{
	FORCEINLINE bool IsCellLiquidFlowPassable(
		const FWSFBattleCell& Cell,
		int32 CellIndex,
		TConstArrayView<FWSFCellElementState> ElementCells)
	{
		constexpr uint8 WaterBlockingMask = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock)
			| static_cast<uint8>(EWSFCellObstacleFlags::WaterDam)
			| static_cast<uint8>(EWSFCellObstacleFlags::SolidSurfaceBridge);

		if ((Cell.ObstacleFlags & WaterBlockingMask) != 0)
		{
			return false;
		}
		if (CellIndex >= 0 && CellIndex < ElementCells.Num() && ElementCells[CellIndex].bFrozenSurface != 0)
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

void FWSFHydrologySolver::StepWaterFloodAutomata(
	FWSFBattleField25D& Field,
	TConstArrayView<FWSFCellElementState> ElementCells,
	TArray<float>& ScratchWaterDeltaBuffer,
	float FlowRate)
{
	if (!Field.IsValidGrid())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	if (ScratchWaterDeltaBuffer.Num() != NumCells)
	{
		ScratchWaterDeltaBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
	else
	{
		FMemory::Memzero(ScratchWaterDeltaBuffer.GetData(), sizeof(float) * static_cast<SIZE_T>(NumCells));
	}

	const float ClampedFlowRate = FMath::Clamp(FlowRate, 0.0f, 0.4f);
	if (ClampedFlowRate <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	static constexpr int32 OffsetX[4] = { 1, -1, 0, 0 };
	static constexpr int32 OffsetY[4] = { 0, 0, 1, -1 };

	float* RESTRICT DeltaData = ScratchWaterDeltaBuffer.GetData();
	const FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();

	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		const int32 RowOffset = Y * Field.GridWidth;
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			const int32 SourceIndex = RowOffset + X;
			const FWSFBattleCell& SourceCell = CellData[SourceIndex];
			if (SourceCell.WaterDepth <= KINDA_SMALL_NUMBER
				|| !WSFHydrologyInternal::IsCellLiquidFlowPassable(SourceCell, SourceIndex, ElementCells))
			{
				continue;
			}

			const float SourceSurface = SourceCell.GetSurfaceHeight();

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
				const FWSFBattleCell& NeighborCell = CellData[NeighborIndex];
				if (!WSFHydrologyInternal::IsCellLiquidFlowPassable(NeighborCell, NeighborIndex, ElementCells))
				{
					continue;
				}

				const float SurfaceDiff = SourceSurface - NeighborCell.GetSurfaceHeight();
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
			const float TotalOutflow = FMath::Min(SourceCell.WaterDepth, EquilibriumCap) * ClampedFlowRate;
			const float InvTotalDiff = 1.0f / TotalSurfaceDiff;

			DeltaData[SourceIndex] -= TotalOutflow;
			for (int32 NeighborSlot = 0; NeighborSlot < LowerCount; ++NeighborSlot)
			{
				const float NeighborShare = TotalOutflow * (LowerSurfaceDiffs[NeighborSlot] * InvTotalDiff);
				DeltaData[LowerNeighborIndices[NeighborSlot]] += NeighborShare;
			}
		}
	}

	FWSFBattleCell* RESTRICT MutableCellData = Field.Cells.GetData();
	for (int32 Index = 0; Index < NumCells; ++Index)
	{
		const float Delta = DeltaData[Index];
		if (Delta != 0.0f)
		{
			MutableCellData[Index].WaterDepth = FMath::Max(0.0f, MutableCellData[Index].WaterDepth + Delta);
		}
	}
}

void FWSFHydrologySolver::StepHydrology(
	FWSFBattleField25D& Field,
	TArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	const FWSFHydrologyStepConfig& Config,
	bool& bOutVisualChanged,
	bool& bOutTopologyChanged)
{
	bOutVisualChanged = false;
	bOutTopologyChanged = false;

	if (!Field.IsValidGrid())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	const int32 SubSteps = FMath::Max(0, Config.FloodSubSteps);
	const TConstArrayView<FWSFCellElementState> ConstElemView(ElementCells.GetData(), ElementCells.Num());

	// 1. Mass-conserving Jacobi hydrostatic flood sub-steps
	for (int32 SubStep = 0; SubStep < SubSteps; ++SubStep)
	{
		StepWaterFloodAutomata(Field, ConstElemView, ScratchWaterDeltaBuffer, Config.JacobiFlowRate);
		if (ScratchWaterDeltaBuffer.Num() == NumCells)
		{
			const float* RESTRICT WaterDeltas = ScratchWaterDeltaBuffer.GetData();
			for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
			{
				const float AbsDelta = FMath::Abs(WaterDeltas[CellIdx]);
				if (AbsDelta > 0.02f)
				{
					bOutVisualChanged = true;
					if (AbsDelta > 1.0f)
					{
						bOutTopologyChanged = true;
					}
				}
			}
		}
	}

	if (ElementCells.Num() < NumCells)
	{
		return;
	}

	// 2. Ice formation under sub-zero coldness & ice thawing when warm + heat/fire nearby
	const bool bFreezingCold = (EnvState.AmbientColdness >= Config.FreezingColdThreshold);
	const bool bWarmAmbient = (EnvState.AmbientColdness < 0.15f);

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	for (int32 CellY = 0; CellY < Field.GridHeight; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		for (int32 CellX = 0; CellX < Field.GridWidth; ++CellX)
		{
			const int32 CellIdx = RowOffset + CellX;
			FWSFBattleCell& Cell = Field.Cells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];

			const bool bCellHasActiveHeat = Elem.HasActiveElement() && (Elem.bEmitsLight != 0);

			if (bFreezingCold
				&& !Elem.bFrozenSurface
				&& Cell.WaterDepth > 5.0f
				&& Cell.WaterDepth < Config.MaxFreezableDepth
				&& !bCellHasActiveHeat)
			{
				Elem.bFrozenSurface = 1;
				WSFEnvironmentSpatialSync::SyncElementToBattleCellFlags(Cell, Elem);
				bOutVisualChanged = true;
				bOutTopologyChanged = true;
			}
			else if (Elem.bFrozenSurface)
			{
				bool bShouldMelt = bCellHasActiveHeat || !Cell.HasWater();

				if (!bShouldMelt && bWarmAmbient)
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
						const FWSFBattleCell& Neighbor = Field.Cells[NeighborIdx];
						const FWSFCellElementState& NeighborElem = ElementCells[NeighborIdx];
						const bool bNeighborHeat = (NeighborElem.HasActiveElement() && NeighborElem.bEmitsLight != 0)
							|| Neighbor.HasObstacleFlag(EWSFCellObstacleFlags::LightSource);
						if (bNeighborHeat)
						{
							bShouldMelt = true;
							break;
						}
					}
				}

				if (bShouldMelt)
				{
					Elem.bFrozenSurface = 0;
					WSFEnvironmentSpatialSync::SyncElementToBattleCellFlags(Cell, Elem);
					bOutVisualChanged = true;
					bOutTopologyChanged = true;
				}
			}
		}
	}
}

bool FWSFHydrologySolver::ShatterFrozenIceCircle(
	FWSFBattleField25D& Field,
	TArrayView<FWSFCellElementState> ElementCells,
	FVector2f Center2D,
	float Radius,
	float MinWaterDepth,
	TArray<FIntPoint>& OutShatteredCells)
{
	OutShatteredCells.Reset();

	if (!Field.IsValidGrid() || ElementCells.Num() < Field.GetNumCells() || Radius <= 0.0f)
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
			FWSFBattleCell& Cell = Field.Cells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];
			if (Elem.bFrozenSurface && Cell.WaterDepth >= EffectiveMinDepth)
			{
				Elem.bFrozenSurface = 0;
				WSFEnvironmentSpatialSync::SyncElementToBattleCellFlags(Cell, Elem);
				OutShatteredCells.Emplace(CellX, CellY);
			}
		}
	}

	return OutShatteredCells.Num() > 0;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

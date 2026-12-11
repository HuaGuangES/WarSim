// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFHydrologySolver.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFHydrologySolver)

void FWSFHydrologySolver::ReserveBuffers(int32 NumCells)
{
	if (NumCells > 0)
	{
		ScratchWaterDeltaBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
}

void FWSFHydrologySolver::StepHydrology(
	FWSFBattleField25D& Field,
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

	// 1. Mass-conserving Jacobi hydrostatic flood sub-steps
	for (int32 SubStep = 0; SubStep < SubSteps; ++SubStep)
	{
		Field.StepWaterFloodAutomata(ScratchWaterDeltaBuffer, Config.JacobiFlowRate);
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
			FWSFBattleCell& Cell = Field.Cells[RowOffset + CellX];
			FWSFCellElementState& Elem = Cell.ElementState;

			const bool bCellHasActiveHeat = Elem.HasActiveElement() && (Elem.bEmitsLight != 0);

			if (bFreezingCold
				&& !Elem.bFrozenSurface
				&& Cell.WaterDepth > 5.0f
				&& Cell.WaterDepth < Config.MaxFreezableDepth
				&& !bCellHasActiveHeat)
			{
				Elem.bFrozenSurface = 1;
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

						const FWSFBattleCell& Neighbor = Field.Cells[NY * Field.GridWidth + NX];
						const bool bNeighborHeat = (Neighbor.ElementState.HasActiveElement() && Neighbor.ElementState.bEmitsLight != 0)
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
					bOutVisualChanged = true;
					bOutTopologyChanged = true;
				}
			}
		}
	}
}

bool FWSFHydrologySolver::ShatterFrozenIceCircle(
	FWSFBattleField25D& Field,
	FVector2f Center2D,
	float Radius,
	float MinWaterDepth,
	TArray<FIntPoint>& OutShatteredCells)
{
	OutShatteredCells.Reset();

	if (!Field.IsValidGrid() || Radius <= 0.0f)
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

			FWSFBattleCell& Cell = Field.Cells[RowOffset + CellX];
			if (Cell.ElementState.bFrozenSurface && Cell.WaterDepth >= EffectiveMinDepth)
			{
				Cell.ElementState.bFrozenSurface = 0;
				OutShatteredCells.Emplace(CellX, CellY);
			}
		}
	}

	return OutShatteredCells.Num() > 0;
}

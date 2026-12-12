// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFEnvironmentSimulator)

void FWSFEnvironmentSimulator::ReserveBuffers(int32 NumCells)
{
	const int32 SafeCells = FMath::Max(0, NumCells);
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
	if (ElementCells.Num() != SafeCells)
	{
		ElementCells.SetNum(SafeCells);
	}
	if (CellHazardCosts.Num() != SafeCells)
	{
		CellHazardCosts.SetNumZeroed(SafeCells);
	}
}

void FWSFEnvironmentSimulator::SyncSpatialFlagsAndHazardCosts(FWSFBattleField25D& Field)
{
	if (!Field.IsValidGrid())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	EnsureSized(NumCells);

	const float HazardPenalty = FMath::Max(0.0f, ActiveElementPathHazardPenalty);
	FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();
	const FWSFCellElementState* RESTRICT ElemData = ElementCells.GetData();
	float* RESTRICT HazardData = CellHazardCosts.GetData();

	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		const FWSFCellElementState& Elem = ElemData[CellIdx];
		WSFEnvironmentSpatialSync::SyncElementToBattleCellFlags(CellData[CellIdx], Elem);
		HazardData[CellIdx] = Elem.HasActiveElement() ? HazardPenalty : 0.0f;
	}
}

FWSFEnvironmentStepResult FWSFEnvironmentSimulator::Step5Hz(
	FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
	FRandomStream& RandomStream,
	float DownwindFireSpreadBoost)
{
	FWSFEnvironmentStepResult Result;

	if (!Field.IsValidGrid())
	{
		return Result;
	}

	const int32 NumCells = Field.GetNumCells();
	EnsureSized(NumCells);
	SyncSpatialFlagsAndHazardCosts(Field);

	if (Toggles.bEnableHydrology)
	{
		bool bHydroVisualChanged = false;
		bool bHydroTopologyChanged = false;
		HydrologySolver.StepHydrology(
			Field,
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

	SyncSpatialFlagsAndHazardCosts(Field);
	return Result;
}

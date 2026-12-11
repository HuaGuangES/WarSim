// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFEnvironmentSimulator)

void FWSFEnvironmentSimulator::ReserveBuffers(int32 NumCells)
{
	HydrologySolver.ReserveBuffers(NumCells);
	ElementalSolver.ReserveBuffers(NumCells);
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

	if (Toggles.bEnableHydrology)
	{
		bool bHydroVisualChanged = false;
		bool bHydroTopologyChanged = false;
		HydrologySolver.StepHydrology(
			Field,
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
			EnvState,
			TerrainPalette,
			RandomStream,
			StepParams,
			bElemVisualChanged,
			bElemTopologyChanged);

		Result.bVisualChanged |= bElemVisualChanged;
		Result.bTopologyChanged |= bElemTopologyChanged;
	}

	return Result;
}

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Environment/WSFEnvironmentTypes.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Math/RandomStream.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Weather/WSFWeatherSystem.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentSimulator.generated.h"

/**
 * Per-domain solver toggles allowing downstream games to disable hydrology, elements,
 * terrain deformation, or weather transitions cleanly at zero runtime cost.
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFEnvironmentSolverToggles
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableWeather = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableTerrainDeform = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableHydrology = true;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	bool bEnableElements = true;
};

/**
 * Change flags returned by a 5Hz environment simulation step to drive terrain mesh/overlay refreshes
 * and lazy 2.5D flow-field invalidation.
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFEnvironmentStepResult
{
	GENERATED_BODY()

	/** True when water levels, ice, scorched state, or surface element visuals changed. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Environment")
	bool bVisualChanged = false;

	/** True when traversal costs, blocked flags, water passability, or hazard zones changed. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Environment")
	bool bTopologyChanged = false;
};

/**
 * Unified "外合内分" (single module DLL, 4 decoupled internal sub-solvers) natural physics & environment coordinator.
 * Orchestrates Terrain Deformation, Hydrology & Ice, Weather & Night Illumination, and Elemental Surface Automata
 * without any dependency on units, heroes, or combat rules.
 */
class WSFENVIRONMENT_API FWSFEnvironmentSimulator
{
public:
	/** Runtime toggles controlling which environmental sub-domains execute. */
	FWSFEnvironmentSolverToggles Toggles;

	/** Default configuration for the 5Hz hydrology & ice phase sub-solver. */
	FWSFHydrologyStepConfig HydrologyConfig;

	/** Default configuration for the 5Hz elemental surface automata sub-solver. */
	FWSFElementalStepParams ElementalParams;

	/** Decoupled internal sub-solvers. */
	FWSFTerrainDeformSolver TerrainDeformSolver;
	FWSFHydrologySolver HydrologySolver;
	FWSFWeatherSystem WeatherSystem;
	FWSFElementalSurfaceSolver ElementalSolver;

public:
	/** Pre-sizes all sub-solver scratch buffers for a battlefield grid with NumCells cells. */
	void ReserveBuffers(int32 NumCells);

	/**
	 * Executes one deterministic 5Hz natural physics & elemental automata tick across enabled sub-solvers.
	 */
	FWSFEnvironmentStepResult Step5Hz(
		FWSFBattleField25D& Field,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
		FRandomStream& RandomStream,
		float DownwindFireSpreadBoost = 2.5f);
};

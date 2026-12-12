// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Math/RandomStream.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Weather/WSFWeatherSystem.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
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
 * Owns the SoA per-cell elemental state layer (ElementCells) and derived pathing hazard cost buffer (CellHazardCosts),
 * keeping WSFSpatial::FWSFBattleField25D 100% pure spatial geometry.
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

	/** Default flow-field traversal cost penalty written into CellHazardCosts for cells with an active surface element. */
	float ActiveElementPathHazardPenalty = 10.0f;

	/** Decoupled internal sub-solvers. */
	FWSFTerrainDeformSolver TerrainDeformSolver;
	FWSFHydrologySolver HydrologySolver;
	FWSFWeatherSystem WeatherSystem;
	FWSFElementalSurfaceSolver ElementalSolver;

private:
	/** SoA per-cell surface element array indexed identically to FWSFBattleField25D::Cells (Y * GridWidth + X). */
	TArray<FWSFCellElementState> ElementCells;

	/** Derived per-cell pathing hazard penalty array fed into FWSFFlowFieldCostParams::ExternalCellCostPenalties. */
	TArray<float> CellHazardCosts;

public:
	/** Pre-sizes ElementCells, CellHazardCosts, and all sub-solver scratch buffers for NumCells cells (resetting states). */
	void ReserveBuffers(int32 NumCells);

	/** Ensures ElementCells and CellHazardCosts match NumCells without wiping existing states when already sized. */
	void EnsureSized(int32 NumCells);

	/** Synchronizes SolidSurfaceBridge / VisionObscured spatial flags onto Field.Cells and refreshes CellHazardCosts. */
	void SyncSpatialFlagsAndHazardCosts(FWSFBattleField25D& Field);

	TConstArrayView<FWSFCellElementState> GetElementCells() const { return ElementCells; }
	TArrayView<FWSFCellElementState> GetElementCellsMutable() { return ElementCells; }
	TConstArrayView<float> GetCellHazardCosts() const { return CellHazardCosts; }

	FORCEINLINE const FWSFCellElementState& GetCellElement(int32 CellIndex) const
	{
		static const FWSFCellElementState DefaultEmptyState;
		return ElementCells.IsValidIndex(CellIndex) ? ElementCells[CellIndex] : DefaultEmptyState;
	}

	FORCEINLINE FWSFCellElementState& GetCellElementMutable(int32 CellIndex)
	{
		if (CellIndex >= ElementCells.Num() && CellIndex >= 0)
		{
			EnsureSized(CellIndex + 1);
		}
		return ElementCells[CellIndex];
	}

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

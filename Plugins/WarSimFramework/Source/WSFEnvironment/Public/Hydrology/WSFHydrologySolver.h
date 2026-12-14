// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFHydrologySolver.generated.h"

/**
 * Tuning parameters for the 5Hz hydrostatic floodwater & ice-phase cellular automata sub-solver.
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFHydrologyStepConfig
{
	GENERATED_BODY()

	/** Number of mass-conserving Jacobi flood sub-iterations executed per 5Hz environment tick. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0", ClampMax = "16"))
	int32 FloodSubSteps = 4;

	/** Hydrostatic equalization relaxation factor per sub-step (clamped to <= 0.40 for stability). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0", ClampMax = "0.4"))
	float JacobiFlowRate = 0.36f;

	/** Minimum AmbientColdness [0..1] required to freeze shallow/medium standing water into passable ice. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FreezingColdThreshold = 0.60f;

	/** Maximum water column depth (cm) eligible to freeze solid under sub-zero ambient coldness. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0"))
	float MaxFreezableDepth = 140.0f;

	/** Minimum water column depth (cm) that quenches active surface fire into dense steam. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0"))
	float FireQuenchWaterDepth = 25.0f;

	/** Minimum water depth (cm) beneath shattered ice required to report plunging/drowning hazard cells. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hydrology", meta = (ClampMin = "0.0"))
	float IceShatterMinWaterDepth = 40.0f;
};

/**
 * Decoupled 5Hz hydrology & ice-surface sub-solver operating over FWSFBattleField25D and SoA ElementCells.
 * Maintains a reusable scratch buffer for zero per-step heap allocations.
 */
class WSFENVIRONMENT_API FWSFHydrologySolver
{
public:
	/** Pre-allocates the internal Jacobi water delta buffer for a grid with NumCells cells. */
	void ReserveBuffers(int32 NumCells);

	/**
	 * Executes one mass-conserving Jacobi hydrostatic floodwater redistribution step across liquid water-passable 4-neighbors.
	 * Operates purely over const FWSFBattleField25D ground heights + SoA WaterDepthCells & ElementCells.
	 */
	static void StepWaterFloodAutomata(
		const FWSFBattleField25D& Field,
		TArrayView<float> WaterDepthCells,
		TConstArrayView<FWSFCellElementState> ElementCells,
		TArray<float>& ScratchWaterDeltaBuffer,
		float FlowRate = 0.25f);

	/**
	 * Advances floodwater redistribution, sub-zero shallow-water freezing, and warm/fire-adjacent ice melting.
	 */
	void StepHydrology(
		const FWSFBattleField25D& Field,
		TArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		const FWSFHydrologyStepConfig& Config,
		bool& bOutVisualChanged,
		bool& bOutTopologyChanged);

	/**
	 * Shatters bFrozenSurface = 0 on frozen water cells within Radius of Center2D whose WaterDepth >= MinWaterDepth,
	 * outputting shattered cell coordinates so the combat layer can apply plunging/drowning damage.
	 */
	static bool ShatterFrozenIceCircle(
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		FVector2f Center2D,
		float Radius,
		float MinWaterDepth,
		TArray<FIntPoint>& OutShatteredCells);

	const TArray<float>& GetScratchWaterDeltaBuffer() const { return ScratchWaterDeltaBuffer; }

private:
	/** Reusable delta buffer preventing heap allocations during 5Hz Jacobi flood sub-steps. */
	TArray<float> ScratchWaterDeltaBuffer;
};

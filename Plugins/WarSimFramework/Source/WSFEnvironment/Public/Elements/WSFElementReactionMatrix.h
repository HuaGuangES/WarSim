// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFElementReactionMatrix.generated.h"

/**
 * Default physical surface element indices stored in FWSFCellElementState::ElementIndex.
 * Indices >= 5 remain open for project-specific custom element definitions.
 */
UENUM(BlueprintType)
enum class EWSFBuiltinElementType : uint8
{
	None         = 0 UMETA(DisplayName = "None"),
	Fire         = 1 UMETA(DisplayName = "Fire"),
	FlammableOil = 2 UMETA(DisplayName = "Flammable Oil"),
	DenseSmoke   = 3 UMETA(DisplayName = "Dense Smoke / Steam"),
	MudBog       = 4 UMETA(DisplayName = "Mud Bog")
};

/**
 * Single data-driven rule defining an elemental surface/terrain reaction.
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFElementReactionRule
{
	GENERATED_BODY()

	/** Element tag applied to the cell (e.g. WSF.Element.Fire, WSF.Element.FreezeIce, WSF.Element.WaterFlood). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	FGameplayTag IncomingElementTag;

	/** Existing surface element or terrain tag on the target cell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	FGameplayTag TargetSurfaceOrTerrainTag;

	/** Resulting element tag placed onto the cell after the reaction triggers. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	FGameplayTag ResultingElementTag;

	/** Duration of the resulting elemental state in 5Hz environment ticks. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction", meta = (ClampMin = "0"))
	int32 ResultDurationTicks = 50;

	/** Immediate AoE damage dealt to units on the reacting cell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	float InstantDamage = 0.0f;

	/** Immediate morale shock inflicted on units caught in the reaction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	float MoraleShock = 0.0f;

	/** True if the reaction produces dense smoke/steam blocking line of sight. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bCreatesSmokeOcclusion = false;

	/** True if the reaction freezes shallow water into passable ice. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bFreezesWater = false;

	/** True if the reaction shatters frozen ice surfaces back into water. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bBreaksFrozenIce = false;

	/** True if burning out transitions the cell to inert scorched earth. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|ElementReaction")
	bool bScorchesTerrainOnBurnout = false;
};

/**
 * Data-driven lookup matrix of elemental reaction rules for battlefield cellular automata.
 */
UCLASS(BlueprintType)
class WSFENVIRONMENT_API UWSFElementReactionMatrix : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|ElementReaction")
	TArray<FWSFElementReactionRule> ReactionRules;

public:
	/**
	 * Finds the matching reaction rule for IncomingTag against TargetTag.
	 * Prefers an exact tag pair match before falling back to hierarchical GameplayTag matching.
	 */
	const FWSFElementReactionRule* FindMatchingRule(const FGameplayTag& IncomingTag, const FGameplayTag& TargetTag) const;
};

/**
 * Step parameters for the 5Hz physical/elemental surface cellular automata sub-solver.
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFElementalStepParams
{
	GENERATED_BODY()

	/** Multiplicative fire spread boost along the downwind vector at full gale strength. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Elements", meta = (ClampMin = "0.0"))
	float DownwindFireSpreadBoost = 2.5f;

	/** Minimum water column depth (cm) that extinguishes active Fire into DenseSmoke steam. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Elements", meta = (ClampMin = "0.0"))
	float FireQuenchWaterDepth = 25.0f;

	/** Duration in 5Hz ticks of DenseSmoke steam produced when floodwater quenches active Fire. */
	UPROPERTY(EditAnywhere, Category = "WSF|Elements")
	uint16 QuenchSteamTicks = 20;
};

/**
 * Decoupled 5Hz elemental surface cellular automata sub-solver (Fire, Oil, Smoke/Steam, MudBog, ScorchedInert).
 * Owns a reusable scratch buffer to prevent single-tick cascade artifacts with zero per-step heap allocations.
 */
class WSFENVIRONMENT_API FWSFElementalSurfaceSolver
{
public:
	/** Pre-allocates the double-buffered next-element ignition scratch array for NumCells cells. */
	void ReserveBuffers(int32 NumCells);

	/**
	 * Resolves a surface element GameplayTag to its compact uint8 ElementIndex.
	 * Checks canonical WSFTags::Element::* first, with clean keyword fallback for custom sub-tags.
	 */
	static uint8 ResolveElementTagToIndex(const FGameplayTag& ElementTag);

	/** Maps a built-in element enum value back to its canonical WSFTags::Element::* tag. */
	static FGameplayTag ResolveBuiltinElementToTag(EWSFBuiltinElementType Element);

	/**
	 * Applies an elemental surface state across a circular disc, evaluating optional UWSFElementReactionMatrix
	 * rules and strictly enforcing bScorchedInert fire-restraint rules.
	 * Returns true if at least one cell's elemental state was modified.
	 */
	static bool ApplySurfaceElementCircle(
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		FVector2f Center2D,
		float Radius,
		EWSFBuiltinElementType Element,
		int32 DurationTicks,
		const UWSFElementReactionMatrix* ReactionMatrix = nullptr,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette = {});

	/**
	 * Advances one 5Hz elemental cellular automata step:
	 * - Water quenches Fire into DenseSmoke steam
	 * - Heavy rain accelerates Fire decay & softens dry low-ground into MudBog
	 * - Wind-biased 8-neighbor Fire spread across FlammableOil & bFlammable terrain profiles
	 * - Fuel burnout permanently marks cells bScorchedInert = 1 for historical-tactical restraint
	 */
	void StepElementalAutomata(
		const FWSFBattleField25D& Field,
		TConstArrayView<float> WaterDepthCells,
		TArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
		FWSFDeterministicRng& RandomStream,
		const FWSFElementalStepParams& Params,
		bool& bOutVisualChanged,
		bool& bOutTopologyChanged);

private:
	/** Double-buffered queued ignition states preventing unbounded single-tick map-wide cascades. */
	TArray<uint8> ScratchNextElementBuffer;
};

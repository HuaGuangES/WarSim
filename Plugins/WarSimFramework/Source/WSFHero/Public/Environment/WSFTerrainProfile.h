// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "WSFTerrainProfile.generated.h"

/**
 * Data-driven terrain profile describing movement traversal costs, combat modifiers,
 * and elemental flammability on the 2.5D battlefield grid.
 */
UCLASS(BlueprintType)
class WSFHERO_API UWSFTerrainProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Terrain identifier tag (e.g. Terrain.Plain, Terrain.Forest, Terrain.ShallowWater, Terrain.ScorchedEarth). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	FGameplayTag TerrainTag;

	/** Localized terrain display name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	FText DisplayName;

	/**
	 * Traversal cost multiplier keyed by movement type tag (e.g. MoveType.Infantry, MoveType.Cavalry, MoveType.Aquatic).
	 * <= 0.0f = impassable, 1.0f = normal speed, 2.0f = half speed.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TMap<FGameplayTag, float> TraversalCostByMoveType;

	/** Multiplier applied to melee defense while standing on this terrain. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	float MeleeDefenseMultiplier = 1.0f;

	/** Additive ranged evasion bonus granted by cover on this terrain. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	float RangedEvasionBonus = 0.0f;

	/** Multiplier applied to cavalry charge momentum (e.g. 0.4 in mud or shallow water). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	float CavalryChargeMomentumMultiplier = 1.0f;

	/** True if terrain features block direct flat-trajectory projectiles. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	bool bBlocksDirectProjectiles = false;

	/** True if this terrain can ignite and sustain fire surface reactions. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	bool bFlammable = false;

	/** Default fuel duration in 5Hz environment ticks before burning out (75 ticks = 15s). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain", meta = (ClampMin = "0"))
	int32 DefaultFuelTicks = 75;

public:
	/** Returns traversal cost for the given movement type tag, or DefaultCost if unmapped. */
	UFUNCTION(BlueprintPure, Category = "WSF|Terrain")
	float GetTraversalCostForMoveType(const FGameplayTag& MoveTypeTag, float DefaultCost = 1.0f) const;
};

/**
 * Single data-driven rule defining an elemental surface/terrain reaction.
 */
USTRUCT(BlueprintType)
struct WSFHERO_API FWSFElementReactionRule
{
	GENERATED_BODY()

	/** Element tag applied to the cell (e.g. Element.Fire, Element.Ice, Element.Water). */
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
class WSFHERO_API UWSFElementReactionMatrix : public UPrimaryDataAsset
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

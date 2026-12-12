// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "Types/WSFHandleTypes.h"
#include "WSFTerrainProfile.generated.h"

/**
 * 战术战场上动态可交互/可摧毁地形障碍物（如城门、水坝、拒马、鹿角、落石堆）强类型世代句柄。
 * 配合 TWSFGenerationalArena 管理战时动态刷出与击毁的物理阻挡实体。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFObstacleId
{
	GENERATED_BODY()
	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFObstacleId)
};

/**
 * Data-driven terrain profile describing movement traversal costs, combat modifiers,
 * and elemental flammability on the 2.5D battlefield grid.
 */
UCLASS(BlueprintType)
class WSFENVIRONMENT_API UWSFTerrainProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Terrain identifier tag (e.g. WSF.Terrain.Plain, WSF.Terrain.Forest, WSF.Terrain.ShallowWater). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	FGameplayTag TerrainTag;

	/** Localized terrain display name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	FText DisplayName;

	/**
	 * Traversal cost multiplier keyed by movement type tag (e.g. WSF.MoveType.Infantry, WSF.MoveType.Cavalry).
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
 * Stateless terrain geometry & dynamic obstacle mutation sub-solver for the 2.5D battlefield grid.
 * Returns true whenever at least one grid cell's height, cliff tier, or obstacle bitmask changed.
 */
class WSFENVIRONMENT_API FWSFTerrainDeformSolver
{
public:
	/**
	 * Smoothly deforms BaseHeight (and updates discrete CliffLevel on non-ramp cells when CliffStepHeight > 0)
	 * within a circular disc, returning true if any cell was modified.
	 */
	static bool ApplyCraterOrMound(
		FWSFBattleField25D& Field,
		FVector2f WorldCenter,
		float WorldRadius,
		float HeightDelta,
		float CliffStepHeight = 200.0f);

	/**
	 * Sets and clears obstacle bitflags across all cells overlapping [WorldMin, WorldMax],
	 * returning true if any cell's ObstacleFlags bitmask changed.
	 */
	static bool ApplyDynamicObstacleRect(
		FWSFBattleField25D& Field,
		FVector2f WorldMin,
		FVector2f WorldMax,
		uint8 FlagsToSet,
		uint8 FlagsToClear = 0);

	static FORCEINLINE bool ApplyDynamicObstacleRect(
		FWSFBattleField25D& Field,
		FVector2f WorldMin,
		FVector2f WorldMax,
		EWSFCellObstacleFlags FlagsToSet,
		EWSFCellObstacleFlags FlagsToClear = EWSFCellObstacleFlags::None)
	{
		return ApplyDynamicObstacleRect(
			Field,
			WorldMin,
			WorldMax,
			static_cast<uint8>(FlagsToSet),
			static_cast<uint8>(FlagsToClear));
	}

	/**
	 * Breaches static walls, dynamic barricades, and water dams overlapping [WorldMin, WorldMax],
	 * returning true if any blocking/dam obstacle flag was cleared.
	 */
	static bool BreachObstacleOrDamRect(
		FWSFBattleField25D& Field,
		FVector2f WorldMin,
		FVector2f WorldMax);
};

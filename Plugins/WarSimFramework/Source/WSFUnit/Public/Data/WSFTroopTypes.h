// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "UObject/SoftObjectPtr.h"
#include "WSFTroopTypes.generated.h"

class UMaterialInterface;
class UStaticMesh;

/**
 * Ballistic trajectory classification for troop attacks.
 */
UENUM(BlueprintType)
enum class EWSFProjectileTrajectory : uint8
{
	None         UMETA(DisplayName = "None (Melee)"),
	DirectFlat   UMETA(DisplayName = "Direct Flat (Crossbow / Firearm)"),
	ParabolicArc UMETA(DisplayName = "Parabolic Arc (Bow / Siege)")
};

/**
 * Lightweight visual asset descriptor for Vertex Animation Texture (VAT) troop rendering.
 * Keeps data schema decoupled from heavy mesh/material hard references.
 */
UCLASS(BlueprintType)
class WSFUNIT_API UWSFTroopVisualAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Troop|Visual")
	TSoftObjectPtr<UStaticMesh> VATStaticMesh;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Troop|Visual")
	TSoftObjectPtr<UMaterialInterface> VATMaterial;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Troop|Visual", meta = (ClampMin = "0.01"))
	float MeshScale = 1.0f;
};

/**
 * DataTable row defining a genre-agnostic troop archetype's combat, physics, and formation stats.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFTroopTableRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Identity")
	FText DisplayName;

	/** Archetype tag (e.g. Troop.Infantry, Troop.Spear, Troop.Cavalry, Troop.Archer, Troop.Siege). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Identity")
	FGameplayTag TroopCategoryTag;

	/** Movement classification tag used for terrain traversal cost lookups. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement")
	FGameplayTag MovementTypeTag;

	/** 最大可通行坡角。负数沿用旧战场的 150cm 高差上限，保证已有配表行为兼容。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement", meta = (ClampMin = "-1", ClampMax = "85"))
	float MaxWalkableSlopeDegrees = -1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "1.0"))
	float MaxHealth = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.0"))
	float AttackDamage = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.0"))
	float Armor = 5.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.1"))
	float AttackInterval = 1.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement", meta = (ClampMin = "0.0"))
	float MoveSpeed = 350.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics", meta = (ClampMin = "1.0"))
	float CollisionRadius = 40.0f;

	/** Physical collision mass used in crowd pushing and impact resolution. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics", meta = (ClampMin = "1.0"))
	float UnitMass = 80.0f;

	/** Mass multiplier applied when holding formation / bracing against cavalry charges. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics", meta = (ClampMin = "1.0"))
	float BracingMassMultiplier = 3.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics")
	bool bIsMountedCavalry = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics")
	bool bIsHeavySiege = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.0"))
	float ChargeBonusMultiplier = 1.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.0"))
	float AttackRange = 120.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat")
	EWSFProjectileTrajectory TrajectoryType = EWSFProjectileTrajectory::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "1.0"))
	float ProjectileSpeed = 1800.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Formation", meta = (ClampMin = "1"))
	int32 DefaultSquadSize = 60;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Formation", meta = (ClampMin = "10.0"))
	float FormationSlotSpacing = 110.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Morale", meta = (ClampMin = "1.0"))
	float BaseMorale = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Vision", meta = (ClampMin = "0.0"))
	float NightVisionRadius = 800.0f;

	/** True if soldiers carry dynamic torches acting as night illumination sources. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Vision")
	bool bCarriesTorchAtNight = false;

	/** Troop category tags against which this unit receives counter-bonus damage. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat")
	FGameplayTagContainer CounterBonusTargets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Visual")
	TSoftObjectPtr<UWSFTroopVisualAsset> VisualAsset;
};

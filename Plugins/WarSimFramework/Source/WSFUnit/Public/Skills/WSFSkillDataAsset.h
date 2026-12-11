// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "WSFSkillDataAsset.generated.h"

/**
 * 2.5D spatial projection shape used by skill hitboxes and environment mutations.
 */
UENUM(BlueprintType)
enum class EWSFSkillShape25D : uint8
{
	Circle      UMETA(DisplayName = "Circle"),
	SectorCone  UMETA(DisplayName = "Sector Cone"),
	OrientedBox UMETA(DisplayName = "Oriented Box"),
	GlobalField UMETA(DisplayName = "Global Field")
};

/**
 * Battlefield environment mutation operations triggered along a skill's environment track.
 */
UENUM(BlueprintType)
enum class EWSFEnvironmentMutationOp : uint8
{
	ApplyElementSurface  UMETA(DisplayName = "Apply Element Surface"),
	DeformTerrainHeight  UMETA(DisplayName = "Deform Terrain Height"),
	SpawnDynamicObstacle UMETA(DisplayName = "Spawn Dynamic Obstacle"),
	BreachObstacleOrDam  UMETA(DisplayName = "Breach Obstacle or Dam"),
	ChangeWindVector     UMETA(DisplayName = "Change Wind Vector"),
	ChangeWeather        UMETA(DisplayName = "Change Weather")
};

/**
 * Animation montage/section trigger key along a skill timeline.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFSkillAnimTrackKey
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Anim", meta = (ClampMin = "0.0"))
	float TimeSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Anim")
	FName SectionOrSlotName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Anim", meta = (ClampMin = "0.01"))
	float PlayRate = 1.0f;
};

/**
 * 2.5D combat hitbox impulse key along a skill timeline.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFSkillHitboxTrackKey
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox", meta = (ClampMin = "0.0"))
	float TimeSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	EWSFSkillShape25D Shape = EWSFSkillShape25D::Circle;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill|Hitbox")
	FVector2f LocalOffset2D = FVector2f::ZeroVector;

	/**
	 * Shape dimensions:
	 * - Circle: X = Radius
	 * - SectorCone: X = Radius, Y = HalfAngleDegrees
	 * - OrientedBox: X = HalfExtentForward, Y = HalfExtentRight
	 */
	UPROPERTY(EditAnywhere, Category = "WSF|Skill|Hitbox")
	FVector2f BoxExtentsOrRadiusAngle = FVector2f(300.0f, 90.0f);

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	float BaseDamage = 50.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	FGameplayTag ScalingAttributeTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	float ScalingCoefficient = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	float KnockbackImpulse = 400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	float MoraleDamage = 10.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Hitbox")
	FGameplayTag ElementTagToApply;
};

/**
 * Battlefield environment mutation key along a skill timeline.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFSkillEnvironmentTrackKey
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment", meta = (ClampMin = "0.0"))
	float TimeSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment")
	EWSFEnvironmentMutationOp Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment")
	EWSFSkillShape25D AreaShape = EWSFSkillShape25D::Circle;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill|Environment")
	FVector2f LocalOffset2D = FVector2f::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment", meta = (ClampMin = "0.0"))
	float Radius = 400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment")
	float HeightDelta = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment")
	FGameplayTag TargetElementOrWeatherTag;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill|Environment")
	FVector2f NewWindVector = FVector2f::ZeroVector;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Environment", meta = (ClampMin = "0"))
	int32 DurationTicks = 50;
};

/**
 * In-place seamless battle presentation & game-feel key (hit-stop, dimming, camera zoom, shake)
 * without interrupting combat with black-screen cutscene cuts.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFSkillFeelTrackKey
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Feel", meta = (ClampMin = "0.0"))
	float TimeSeconds = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Feel", meta = (ClampMin = "0.0"))
	float HitStopDuration = 0.15f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Feel", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float EnvironmentDimmingWeight = 0.4f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Feel")
	float CameraZoomDelta = -150.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Skill|Feel", meta = (ClampMin = "0.0"))
	float ShakeIntensity = 0.5f;
};

/**
 * Unified timeline-driven skill data asset supporting both Advisor Stratagems and Hero Active Skills.
 */
UCLASS(BlueprintType)
class WSFUNIT_API UWSFSkillDataAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Identity")
	FGameplayTag SkillIdTag;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Identity")
	FText DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Identity", meta = (MultiLine = true))
	FText Description;

	/** Category tag distinguishing e.g. Skill.Category.AdvisorStratagem vs Skill.Category.HeroActive. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Identity")
	FGameplayTag SkillCategoryTag;

	/** Battle phase tags during which this skill is permitted (e.g. PreBattle, CombatActive). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Rules")
	FGameplayTagContainer AllowedPhaseTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timing", meta = (ClampMin = "0.05"))
	float TotalDuration = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Targeting", meta = (ClampMin = "0.0"))
	float CastRange = 1200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Targeting")
	bool bInfiniteCastRange = false;

	/** Mana / Tactical Spirit cost. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Cost", meta = (ClampMin = "0.0"))
	float ManaCost = 30.0f;

	/** Rage / Battle Momentum cost. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Cost", meta = (ClampMin = "0.0"))
	float RageCost = 0.0f;

	/** Maximum uses per battle (0 = unlimited as long as resources suffice, >0 = hard tactical cap). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Cost", meta = (ClampMin = "0"))
	int32 MaxUsesPerBattle = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timing", meta = (ClampMin = "0.0"))
	float CooldownSeconds = 10.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timeline")
	TArray<FWSFSkillAnimTrackKey> AnimTrack;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timeline")
	TArray<FWSFSkillHitboxTrackKey> HitboxTrack;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timeline")
	TArray<FWSFSkillEnvironmentTrackKey> EnvironmentTrack;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timeline")
	TArray<FWSFSkillFeelTrackKey> FeelTrack;

	/** Extensible polymorphic payloads for game-specific or custom skill behaviors. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Extensible")
	TArray<FInstancedStruct> CustomPayloads;

public:
	/** Returns true if AllowedPhaseTags is empty or matches the supplied PhaseTag. */
	UFUNCTION(BlueprintPure, Category = "WSF|Skill|Rules")
	bool IsAllowedInPhase(const FGameplayTag& PhaseTag) const;

	/** Sorts all timeline tracks chronologically by TimeSeconds. */
	void SortTracksByTime();
};

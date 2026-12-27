// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "StructUtils/InstancedStruct.h"
#include "Types/WSFTagValueMap.h"
#include "WSFSkillDataAsset.generated.h"

/** 技能判定及环境变化共用的 2.5D 投影形状。 */
UENUM(BlueprintType)
enum class EWSFSkillShape25D : uint8
{
	Circle      UMETA(DisplayName = "Circle"),
	SectorCone  UMETA(DisplayName = "Sector Cone"),
	OrientedBox UMETA(DisplayName = "Oriented Box"),
	GlobalField UMETA(DisplayName = "Global Field")
};

/** 环境轨可触发的战场变化。 */
UENUM(BlueprintType)
enum class EWSFEnvironmentMutationOp : uint8
{
	ApplyElementSurface  UMETA(DisplayName = "Apply Element Surface"),
	DeformTerrainHeight  UMETA(DisplayName = "Deform Terrain Height"),
	SpawnDynamicObstacle UMETA(DisplayName = "Spawn Dynamic Obstacle"),
	BreachObstacleOrDam  UMETA(DisplayName = "Breach Obstacle or Dam"),
	ChangeWindVector     UMETA(DisplayName = "Change Wind Vector"),
	ChangeWeather        UMETA(DisplayName = "Change Weather"),
	ShatterIce           UMETA(DisplayName = "范围破冰")
};

/**
 * 内置的施法者限时增益载荷。只参与命中轨的属性换算，不覆写武将基础表或普攻面板。
 * 每次成功施放增加独立一层，同源按标签记账。期限按战局逻辑步计，自施放帧起算。
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFSkillScalingEffect
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF|Skill")
	FGameplayTag Status;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill")
	FGameplayTag Attribute;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill")
	EWSFModifierOp Operation = EWSFModifierOp::FlatAdd;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill")
	float Magnitude = 0;

	UPROPERTY(EditAnywhere, Category = "WSF|Skill", meta = (ClampMin = "1"))
	int32 DurationSteps = 90;
};

/** 动画轨关键帧，指定蒙太奇段落或插槽。 */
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

/** 判定轨关键帧，描述作用区域、属性加成与冲量。 */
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

	/** 圆形取 X 为半径，扇形另取 Y 为半角（度），有向矩形取前向和右向半长。 */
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

/** 环境轨关键帧，按操作类型读取对应参数。 */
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

/** 反馈轨关键帧，控制顿帧、压暗、镜头缩放与震动。 */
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

/** 军师技与武将技共用的多轨时间轴资产。 */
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

	/** 技能类别，由战斗规则决定各阶段允许的类别。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Identity")
	FGameplayTag SkillCategoryTag;

	/** 允许施放的阶段。留空时由战斗规则决定。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Rules")
	FGameplayTagContainer AllowedPhaseTags;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Timing", meta = (ClampMin = "0.0"))
	float TotalDuration = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Targeting", meta = (ClampMin = "0.0"))
	float CastRange = 1200.0f;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Targeting")
	bool bInfiniteCastRange = false;

	/** 法力消耗。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Cost", meta = (ClampMin = "0.0"))
	float ManaCost = 30.0f;

	/** 怒气消耗。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Cost", meta = (ClampMin = "0.0"))
	float RageCost = 0.0f;

	/** 每场战斗的使用次数上限，0 表示不限次数。 */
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

	/** 宿主扩展载荷，用于自定义技能行为。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Skill|Extensible")
	TArray<FInstancedStruct> CustomPayloads;

public:
	/** 编辑器资产校验与运行时施放共用，避免负消耗或非有限数污染战斗状态。 */
	bool HasValidCastParameters() const;

#if WITH_EDITOR
	virtual EDataValidationResult IsDataValid(FDataValidationContext& Context) const override;
#endif

	/** 仅判断阶段标签。类别、资源和冷却由战斗层分别校验。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Skill|Rules")
	bool IsAllowedInPhase(const FGameplayTag& PhaseTag) const;

	/** 各轨独立按时间稳定排序，同刻关键帧保留策划编排顺序。 */
	void SortTracksByTime();
};

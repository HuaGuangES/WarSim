// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Types/WSFTagValueMap.h"
#include "UObject/SoftObjectPtr.h"
#include "WSFHeroTypes.generated.h"

class UAnimInstance;
class USkeletalMesh;
class UWSFSkillDataAsset;

/**
 * 武将表现资源，骨骼网格与动画蓝图通过软引用按需加载。
 */
UCLASS(BlueprintType)
class WSFUNIT_API UWSFHeroVisualAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Hero|Visual")
	TSoftObjectPtr<USkeletalMesh> HeroSkeletalMesh;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Hero|Visual")
	TSoftClassPtr<UAnimInstance> AnimBlueprintClass;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Hero|Visual", meta = (ClampMin = "0.01"))
	float ActorScale = 1.15f;
};

/**
 * 武将模板，定义初始属性、逐级成长和技能槽位。
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFHeroTableRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Identity")
	FText DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Attributes")
	FWSFAttributeSetData BaseAttributes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Attributes")
	TMap<FGameplayTag, float> AttributeGrowthPerLevel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Resources", meta = (ClampMin = "0.0"))
	float MaxMana = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Resources", meta = (ClampMin = "0.0"))
	float MaxRage = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Physics", meta = (ClampMin = "1.0"))
	float CollisionRadius = 65.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Physics", meta = (ClampMin = "1.0"))
	float HeroMass = 250.0f;

	/** 独立武将绕竖直轴转身的最大角速度，单位为度/秒。担任领袖时仍使用自身参数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Physics", meta = (ClampMin = "1.0", ClampMax = "3600.0", DataTableImportOptional))
	float MaxAngularSpeed = 360.0f;

	/** 转身时的角加速度上限，单位为度/秒²。起转、制动和反向均受此限制。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Physics", meta = (ClampMin = "1.0", ClampMax = "36000.0", DataTableImportOptional))
	float AngularAcceleration = 1440.0f;

	/** 以武将自身朝向为中线的普通攻击扇区开角，单位为度。360 表示全向，技能判定沿用各自的范围配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Combat", meta = (ClampMin = "1.0", ClampMax = "360.0", DataTableImportOptional))
	float AttackArcDegrees = 120.0f;

	/** 周围敌军人数达到此阈值时，武将受到包围惩罚。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Combat", meta = (ClampMin = "1"))
	int32 SurroundPenaltyUnitThreshold = 8;

	/** 数组下标即施放槽号。空槽保留，重复引用同一资产的槽位共享冷却与次数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Skills")
	TArray<TSoftObjectPtr<UWSFSkillDataAsset>> InitialSkills;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Traits")
	FGameplayTagContainer PassiveTraitTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Visual")
	TSoftObjectPtr<UWSFHeroVisualAsset> VisualAsset;

	/** 导表和宿主动态建表共用。属性按 Core 的字典序重建，重复标签以后写值为准。 */
	void NormalizeParameters(TArray<FString>* OutProblems = nullptr);
	virtual void OnPostDataImport(const UDataTable* InDataTable, FName InRowName, TArray<FString>& OutCollectedImportProblems) override;
};

/**
 * 战略层与单局战斗共享的武将实例。存档保留句柄世代、成长进度及有序修饰器。
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFHeroInstance
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime")
	FWSFHeroId HeroId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime")
	FName HeroRowName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime")
	FWSFFactionId FactionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime", meta = (ClampMin = "1"))
	int32 Level = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime", meta = (ClampMin = "0"))
	int32 Experience = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime", meta = (ClampMin = "0.0"))
	float CurrentStamina = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime")
	TArray<FWSFAttributeModifier> ActiveModifiers;

	/** 空列表沿用模板；非空列表按原槽整体覆盖，解析失败留空，不能回退到模板技能。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Hero|Runtime")
	TArray<FPrimaryAssetId> EquippedSkillIds;

public:
	/**
	 * 先叠加等级成长，再由 Core 按修饰器所属时钟过滤到期项。独立战斗默认取第 0 刻。
	 */
	float EvaluateHeroAttribute(const FGameplayTag& AttrTag, const FWSFHeroTableRow& BaseRow, int64 CurrentTick = 0) const;
};

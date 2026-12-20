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

/** 兵种的弹道类型。 */
UENUM(BlueprintType)
enum class EWSFProjectileTrajectory : uint8
{
	None         UMETA(DisplayName = "None (Melee)"),
	DirectFlat   UMETA(DisplayName = "Direct Flat (Crossbow / Firearm)"),
	ParabolicArc UMETA(DisplayName = "Parabolic Arc (Bow / Siege)")
};

/** 可切换的普通攻击。近战按身体边缘、投射按中心计距。同等可用时先续用当前方式，再按配置顺序选取。 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFAttackMode
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	EWSFProjectileTrajectory Trajectory = EWSFProjectileTrajectory::None;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float Range = 120.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float MinimumRange = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float Damage = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float Interval = 1.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float ArcDegrees = 120.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float ProjectileSpeed = 1800.0f;

	/** 连续满足射界和出手条件才推进准备。变更目标、失去授权或受干扰打断。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	int32 PrepareFrames = 0;

	/** 切入时长按逻辑步计，原有普通攻击冷却始终保留。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	int32 SwitchFrames = 6;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	bool bNeedsFiringSpace = true;

	/** 即使持有移动射击授权，该方式仍可要求驻定。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	bool bStationary = false;

	/** 抛射的附加效果独立配置，普通伤害不再推导破冰。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float SplashRadius = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	float KnockbackImpulse = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Weapon")
	bool bBreaksFrozenIce = false;
};

/** 兵种表现资源。顶点动画纹理、模型与材质均按需加载。 */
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
 * 兵种表只声明行为资产的引用边界。具体规则、战术意图及相容性校验由战斗模块实现，
 * 避免单位数据层为保存资产引用而反向依赖战斗仿真。
 */
UCLASS(Abstract, BlueprintType)
class WSFUNIT_API UWSFTroopBehaviorAsset : public UDataAsset
{
	GENERATED_BODY()
};

/** 兵种数据表行，统一定义战斗、物理及阵型参数。 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFTroopTableRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Identity")
	FText DisplayName;

	/** 兵种类别，供克制关系与战术规则查询。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Identity")
	FGameplayTag TroopCategoryTag;

	/** 移动类型，供导航查询地形代价。 */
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

	/** 正面防区完整开角（度），以身体正前方为中心。举盾沿用此范围。零表示没有正面防区。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Defense", meta = (ClampMin = "0", ClampMax = "360", DataTableImportOptional))
	float FrontDefenseArcDegrees = 120.0f;

	/** 背面防区完整开角（度），以正后方为中心。两项之和不能超过 360 度，余角由左右侧面平分。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Defense", meta = (ClampMin = "0", ClampMax = "360", DataTableImportOptional))
	float RearDefenseArcDegrees = 120.0f;

	/** 侧面承受的普通攻击伤害倍率。1 表示不额外增伤，-1 沿用战斗规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Defense", meta = (ClampMin = "-1.0", DataTableImportOptional))
	float FlankDamageMultiplier = -1.0f;

	/** 背面承受的普通攻击伤害倍率。1 表示不额外增伤，-1 沿用战斗规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Defense", meta = (ClampMin = "-1.0", DataTableImportOptional))
	float RearDamageMultiplier = -1.0f;

	/** 侧击士气倍率。近战命中时额外冲击，阵亡倍率最低为 1。0 免除额外冲击，-1 继承战斗规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Defense", meta = (ClampMin = "-1.0", DataTableImportOptional))
	float FlankMoraleShockMultiplier = -1.0f;

	/** 背击士气倍率。近战命中时额外冲击，阵亡倍率最低为 1。0 免除额外冲击，-1 继承战斗规则。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Defense", meta = (ClampMin = "-1.0", DataTableImportOptional))
	float RearMoraleShockMultiplier = -1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.1"))
	float AttackInterval = 1.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement", meta = (ClampMin = "0.0"))
	float MoveSpeed = 350.0f;

	/** 单兵绕竖直轴转身的最大角速度，单位为度/秒。旧表缺列时沿用默认值，阵型整体转向独立配置。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement", meta = (ClampMin = "1.0", ClampMax = "3600.0", DataTableImportOptional))
	float MaxAngularSpeed = 360.0f;

	/** 单兵转身时的角加速度上限，单位为度/秒²。起转、制动和反向均受此限制。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement", meta = (ClampMin = "1.0", ClampMax = "36000.0", DataTableImportOptional))
	float AngularAcceleration = 1440.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics", meta = (ClampMin = "1.0"))
	float CollisionRadius = 40.0f;

	/** 单位质量，用于群体推挤及冲量结算。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Physics", meta = (ClampMin = "1.0"))
	float UnitMass = 80.0f;

	/** 结阵抵御冲击时的质量倍率。 */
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

	/** 关闭时沿用原普通攻击列。开启时首项决定默认队形射距，显式空数组表示没有普通攻击。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (DataTableImportOptional))
	bool bUseAttackModes = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (DataTableImportOptional))
	TArray<FWSFAttackMode> AttackModes;

	/** 以单兵自身朝向为中线的普通攻击扇区开角，单位为度。120 表示左右各 60 度，360 表示全向。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "1.0", ClampMax = "360.0", DataTableImportOptional))
	float AttackArcDegrees = 120.0f;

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

	/** 自身夜视半径。为零时只能借助外部照明发现远程目标。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Vision", meta = (ClampMin = "0.0"))
	float NightVisionRadius = 800.0f;

	/** 夜战是否携带照亮周边的火把。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Vision")
	bool bCarriesTorchAtNight = false;

	/** 本兵种攻击这些类别的目标时获得克制加成。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat")
	FGameplayTagContainer CounterBonusTargets;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Visual")
	TSoftObjectPtr<UWSFTroopVisualAsset> VisualAsset;

	/** 开启后仅授予显式列出的特有能力。未开启的旧表按弹道和物理属性推导，并保留额外授权。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Capability")
	bool bOverrideCapabilities = false;

	/** 兵种的额外授权。共有能力由仿真统一授予，临时授予和封禁不改写此表。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Capability")
	FGameplayTagContainer Capabilities;

	/** 本兵种固定使用的行为模式。多个兵种可复用同一资产，战斗模块在装配时按弹道和能力检查相容性。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Troop|Behavior")
	TObjectPtr<UWSFTroopBehaviorAsset> BehaviorProfile;

	/** 导表和动态增援使用同一组数值边界。只有越界或非有限字段才会被修正。 */
	void NormalizeParameters(TArray<FString>* OutInvalidFields = nullptr);
	virtual void OnPostDataImport(const UDataTable* InDataTable, FName InRowName, TArray<FString>& OutCollectedImportProblems) override;
};

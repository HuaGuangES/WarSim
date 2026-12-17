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

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Combat", meta = (ClampMin = "0.1"))
	float AttackInterval = 1.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Troop|Movement", meta = (ClampMin = "0.0"))
	float MoveSpeed = 350.0f;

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

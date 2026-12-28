// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "WSFTerrainProfile.generated.h"

/**
 * 每种地表配置通行代价、交战修正与燃烧条件。战场格子只保存调色板下标。
 */
UCLASS(BlueprintType)
class WSFENVIRONMENT_API UWSFTerrainProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 地表标识，供反应矩阵按标签层级匹配。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	FGameplayTag TerrainTag;

	/** 供宿主界面显示的本地化地表名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	FText DisplayName;

	/**
	 * 以移动类型标签查询通行代价。非正值表示禁行，1 表示标准代价，2 表示双倍代价。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	TMap<FGameplayTag, float> TraversalCostByMoveType;

	/** 地表抓地力对可攀爬高差的倍率。跨格时取两侧较小值，1 表示无修正。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Terrain", meta = (ClampMin = "0"))
	float MaxClimbScale = 1.0f;

	/** 单位站在此地表时的近战防御倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	float MeleeDefenseMultiplier = 1.0f;

	/** 地表掩护提供的远程闪避加值。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	float RangedEvasionBonus = 0.0f;

	/** 骑乘单位冲锋动量倍率。小于 1 表示地表削弱冲势。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	float CavalryChargeMomentumMultiplier = 1.0f;

	/** 此地表是否阻挡平射弹道。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	bool bBlocksDirectProjectiles = false;

	/** 地表是否可以点燃并维持燃烧。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain")
	bool bFlammable = false;

	/** 燃料持续时间按 5 Hz 环境刻计，默认 75 刻即 15 秒。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Terrain", meta = (ClampMin = "0"))
	int32 DefaultFuelTicks = 75;

public:
	/** 按移动类型标签查询通行代价。未配置对应条目时返回 DefaultCost。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Terrain")
	float GetTraversalCostForMoveType(const FGameplayTag& MoveTypeTag, float DefaultCost = 1.0f) const;
};

/**
 * 对连续高度场执行无状态形变。调用方根据返回值决定是否刷新障碍与通行缓存。
 */
class WSFENVIRONMENT_API FWSFTerrainDeformSolver
{
public:
	/**
	 * 以世界厘米指定圆心、半径和高度差。至少一格的基础高度实际变化时返回 true。
	 */
	static bool ApplyCraterOrMound(
		FWSFBattleField25D& Field,
		FVector2f WorldCenter,
		float WorldRadius,
		float HeightDelta);
};

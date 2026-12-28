// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFWeatherSystem.generated.h"

/** 天气预设。湿度、严寒度、昼夜视距和基础风力由资产直接指定。 */
UCLASS(BlueprintType)
class WSFENVIRONMENT_API UWSFWeatherProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** 天气标识，例如 WSF.Weather.Clear、WSF.Weather.HeavyRain、WSF.Weather.FreezingSnow。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather")
	FGameplayTag WeatherTag;

	/** 供界面显示的本地化名称。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather")
	FText DisplayName;

	/** 环境湿度 [0, 1]，影响点火和低地泥泞。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TargetWetness = 0.0f;

	/** 环境严寒度 [0, 1]，影响浅水结冰。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TargetColdness = 0.0f;

	/** 日战全局视距倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.05", ClampMax = "2.0"))
	float DayVisionMultiplier = 1.0f;

	/** 夜战全局视距倍率。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.05", ClampMax = "2.0"))
	float NightVisionMultiplier = 0.45f;

	/** 应用预设时的风力 [0, 1]。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float DefaultWindStrength = 0.2f;
};

/** 天气切换、夜战照明与烟幕遮挡。状态由调用方持有。 */
class WSFENVIRONMENT_API FWSFWeatherSystem
{
public:
	/** 按锁定时刻选择昼夜视距，应用预设数值。预设未填标签时保留原标签。 */
	static void ApplyWeatherProfile(
		FWSFBattleEnvironmentState& EnvState,
		const UWSFWeatherProfile& Profile);

	/**
	 * 始终写入调用方传入的天气标签。计算效果时优先匹配原生天气层级，再按完整叶名兼容旧别名。
	 * 空标签或未知标签保留当前温湿度、风场和视距。需要自定义数值时可使用 ApplyWeatherProfile。
	 */
	static void ApplyWeatherTagTransition(
		FWSFBattleEnvironmentState& EnvState,
		const FGameplayTag& NewWeatherTag);

	/**
	 * 生成每格 [0, 1] 的光照强度，供索敌与可视化共用。日战全亮，夜战取覆盖该格的最强光源。
	 * 静态光源半径以格为单位，移动火把半径以厘米为单位。
	 */
	static void BuildIlluminationGrid(
		const FWSFBattleField25D& Field,
		TConstArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<FVector2f> DynamicTorchPositions,
		float BrazierRadiusCells,
		float DynamicTorchRadiusCm,
		TArray<float>& OutCellLightValues);

	/**
	 * 日战直接返回可见。夜战检查指定格数半径内的固定光源与发光地表。
	 * 移动火把只参与 BuildIlluminationGrid，不在此处单独查询。
	 */
	static bool IsWorldPosIlluminated(
		const FWSFBattleField25D& Field,
		TConstArrayView<FWSFCellElementState> ElementCells,
		FVector2f WorldPos2D,
		bool bIsNightBattle,
		float LightSourceRadiusCells = 6.0f);

	/** 逐格检查视线段，浓烟阻断远程索敌。火焰本身仍发光，只对命中率产生干扰。 */
	static bool IsSightBlockedBySmoke(
		const FWSFBattleField25D& Field,
		TConstArrayView<FWSFCellElementState> ElementCells,
		FVector2f Start,
		FVector2f End);
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Hydrology/WSFWaterSeason.h"
#include "Hydrology/WSFWaterSupply.h"
#include "Hydrology/WSFWaterWorks.h"
#include "WSFWaterCycle.generated.h"

/** 降水和潜在蒸散以毫米/小时输入。战略时段直接积分，战术预览可独立加快气象过程。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterWeather
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float RainMmPerHour = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float EvaporationMmPerHour = 0.0f;

	/** 只放大战术天气与土壤过程的时间。河口流量始终按实际仿真秒积分。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float TimeScale = 1.0f;

	/** 勾选后战术雨强乘环境湿润度，潜在蒸散按昼夜、风力、湿润度和严寒调整。已校准的逐时输入请关闭。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	bool bUseBattleWeather = false;

	/** 雪以等效液态水深计，按气象小时输入，启用季节系统后生效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float SnowMmPerHour = 0.f;

	/** 季节偏移叠加前的基准气温。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	float TemperatureC = 10.f;

	bool IsValid() const;
};

/** 边界由闭区间格号定义。流量是整个矩形的总上限，受实际可接纳或排出水量限制。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterBoundary
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FIntPoint First = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FIntPoint Last = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	bool bOutlet = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float FlowM3PerSecond = 0.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	bool bLimitLevel = false;

	/** 绝对水面高程。入水只补至目标水位，出口只排出尾水位以上的部分。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(Units="cm"))
	float WaterLevelCm = 0.0f;
};

/** 单层土壤与地表水的可选配置。禁用时不分配新状态，保留原有水文与暴雨生泥规则。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterCycleConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	bool bEnabled = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FWSFWaterWeather Weather;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	TArray<FWSFWaterBoundary> Boundaries;

	/** 土壤可储存的等效水深。设为零可模拟无土壤的硬质表面。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float SoilCapacityMm = 60.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0", ClampMax="1"))
	float InitialSaturation = 0.25f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float InfiltrationMmPerHour = 12.0f;

	/** 按主地表编号缩放入渗率，未填取 1，零表示不透水铺装。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	TArray<float> InfiltrationScales;

	/** 高于田间持水比例的部分允许向系统外深排，计入排水量。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0", ClampMax="1"))
	float FieldCapacity = 0.6f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float DrainageMmPerHour = 1.0f;

	/** 陆地截留容量。未溢出时不写明水层，不启动漫灌。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float RetentionMm = 2.0f;

	/** 达到此饱和度后泥泞，低于阈值五个百分点后解除。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0.01", ClampMax="1"))
	float MudThreshold = 0.8f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water", meta=(ClampMin="0"))
	float MudCost = 1.5f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FWSFWaterSupplyConfig Supply;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FWSFWaterWorks Works;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water")
	FWSFWaterSeasonConfig Season;

	bool Validate(const FWSFBattleField25D& Field, FString& Error) const;
	void AppendChecksum(FWSFChecksum& Sum) const;
};

/** 本次配置以来的累计收支，单位立方米。入渗和截留是内部转移，深排才离开本系统。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterBudget
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double InitialM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double RainM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double InflowM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double ExternalM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double EvaporationM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double DrainageM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double OutflowM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double SurfaceM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double SoilM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double RetainedM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double RemainderM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double ResidualM3 = 0.0;

	/** 累计降雪水当量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double SnowfallM3 = 0.0;

	/** 当前积雪水当量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double SnowM3 = 0.0;

	/** 累计融雪量，属于内部转移。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double SnowmeltM3 = 0.0;

	/** 当前分区地下水总量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double GroundwaterM3 = 0.0;

	/** 深排中实际进入含水层的累计量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double RechargeM3 = 0.0;

	/** 累计出泉量，属于内部转移。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double SpringM3 = 0.0;

	/** 累计灌溉量，属于内部转移。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double IrrigationM3 = 0.0;

	/** 植被根系累计实际蒸腾量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double TranspirationM3 = 0.0;

	/** 城镇累计实际耗水量。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water")
	double ConsumptionM3 = 0.0;

	bool HasExtendedVolumes() const;

	void UpdateResidual();
	void AppendChecksum(FWSFChecksum& Sum) const;
};

/** 可跨战略时段保存的水情。高程、地表和坝墙由地图提供，战时火烟与临时求解缓存不进入水情。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterState
{
	GENERATED_BODY()

	UPROPERTY(SaveGame)
	FWSFWaterCycleConfig Config;

	UPROPERTY(SaveGame)
	int32 GridWidth = 0;

	UPROPERTY(SaveGame)
	int32 GridHeight = 0;

	UPROPERTY(SaveGame)
	float CellSize = 0.0f;

	UPROPERTY(SaveGame)
	FVector2f Origin2D = FVector2f::ZeroVector;

	UPROPERTY(SaveGame)
	TArray<float> DepthCm;

	UPROPERTY(SaveGame)
	TArray<float> SoilMm;

	UPROPERTY(SaveGame)
	TArray<float> RetainedMm;

	/** 逐格保留气象积分舍入误差，深水上的微小蒸发不会因浮点精度被永久吞掉。 */
	UPROPERTY(SaveGame)
	TArray<float> RemainderMm;

	UPROPERTY(SaveGame)
	TArray<uint8> Frozen;

	UPROPERTY(SaveGame)
	TArray<uint8> Muddy;

	/** 初始河床按常水区处理，不将已有河水当作刚落到陆地的新雨反复入渗。 */
	UPROPERTY(SaveGame)
	TArray<uint8> Riverbed;

	bool Validate(FString& Error) const;
	bool Validate(const FWSFBattleField25D& Field, FString& Error) const;
	void AppendChecksum(FWSFChecksum& Sum) const;

	UPROPERTY(SaveGame)
	FWSFWaterBudget Budget;

	UPROPERTY(SaveGame)
	FWSFWaterSupplyState Supply;

	UPROPERTY(SaveGame)
	FWSFWaterSeasonState Season;

	/** 仅使用原水情字段的城池仍能写入既有存档格式。 */
	bool HasExtendedState() const;
};

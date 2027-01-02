// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFWaterSupply.generated.h"

class FWSFChecksum;

/** 矩形浅层含水区。格号包含两端，分区不相交。只有区内土壤深排可回补该层，超出容量的部分离开地图。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFAquifer
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer")
	FIntPoint First = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer")
	FIntPoint Last = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer", meta=(ClampMin="0"))
	double CapacityM3 = 100.0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer", meta=(ClampMin="0"))
	double InitialM3 = 0.0;

	/** 空库水位的绝对高程。给水度表示水位变动时每单位含水层体积可释放的水量比例。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer")
	float BaseLevelCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer", meta=(ClampMin="0.001", ClampMax="1"))
	float SpecificYield = 0.2f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer")
	bool bSpring = false;

	/** 可选泉口必须在本区内。按实际仿真秒和泉口的正水头差共同限流。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer", meta=(EditCondition="bSpring"))
	FIntPoint SpringCell = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Aquifer", meta=(EditCondition="bSpring", ClampMin="0"))
	float SpringM3PerSecond = 0.f;
};

/** 一个有限供水点。按配置顺序分配，同一口井先供生活用水，再用剩余流量灌溉。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterUse
{
	GENERATED_BODY()

	/** 引用含水区的零基序号。井的最低抽水高程与该区地下水位共用厘米坐标。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(ClampMin="0"))
	int32 Zone = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use")
	float WellMinLevelCm = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(ClampMin="0"))
	float WellM3PerSecond = 0.f;

	/** 每气象小时生活消耗的净需求，不含另行转入农田的灌溉水。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(ClampMin="0"))
	float DemandM3PerHour = 0.f;

	/** 可选用水地块不相交。井流量为零仍可模拟仅靠降雨供水的植被。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use")
	bool bIrrigate = false;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(EditCondition="bIrrigate"))
	FIntPoint First = FIntPoint::ZeroValue;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(EditCondition="bIrrigate"))
	FIntPoint Last = FIntPoint::ZeroValue;

	/** 补至目标饱和度为止，不能从地下直接生成地表积水。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(EditCondition="bIrrigate", ClampMin="0", ClampMax="1"))
	float TargetSaturation = 0.6f;

	/** 从当前气象蒸散需求中预留给根区的份额上限，不能另外消耗一份潜在蒸散。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Use", meta=(EditCondition="bIrrigate", ClampMin="0"))
	float TranspirationMmPerHour = 0.f;
};

/** 空配置延续原有深排外流行为，不分配全图地下水数组。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterSupplyConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Supply")
	TArray<FWSFAquifer> Aquifers;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Supply")
	TArray<FWSFWaterUse> Uses;

	bool IsEmpty() const { return Aquifers.IsEmpty() && Uses.IsEmpty(); }
	bool Validate(int32 Width, int32 Height, FString& Error) const;
	double RootDemandMm(int32 X, int32 Y, double Hours, double DemandMm) const;
	void AppendChecksum(FWSFChecksum& Sum) const;
};

/** 累计需求和实际转移量。生活用水、根系蒸腾离开系统，灌溉只把地下水转入土壤。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterUseState
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Use")
	double DemandM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Use")
	double ConsumptionM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Use")
	double IrrigationM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Use")
	double TranspirationM3 = 0.0;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Use")
	double PotentialTranspirationM3 = 0.0;

	/** 无需求时按未受缺水限制处理。作物可用根系供水满足率缩放生长量。 */
	double GetSupplyRatio() const;
	double GetGrowthRatio() const;
};

USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterSupplyState
{
	GENERATED_BODY()

	UPROPERTY(SaveGame)
	TArray<double> StorageM3;

	UPROPERTY(SaveGame)
	TArray<FWSFWaterUseState> Uses;

	void Initialize(const FWSFWaterSupplyConfig& Config);
	bool Validate(const FWSFWaterSupplyConfig& Config, FString& Error) const;
	double TotalM3() const;
	void AppendChecksum(FWSFChecksum& Sum) const;
};

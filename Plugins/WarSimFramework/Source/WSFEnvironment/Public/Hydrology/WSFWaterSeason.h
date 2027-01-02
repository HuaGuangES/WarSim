// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "WSFWaterSeason.generated.h"

struct FWSFBattleField25D;
struct FWSFCellElementState;
class FWSFChecksum;
struct FWSFEnvironmentRows;

/** 可选的季节、积雪与冰面过程。关闭时沿用环境寒冷度的即时冻融，不占用逐格存储。 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterSeasonConfig
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season")
	bool bEnabled = false;

	/** 一季的气象小时数。零表示完全采用外部气温。大于零时从春季开始，四季等长循环。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season", meta=(ClampMin="0"))
	float SeasonHours = 0.f;

	/** 各季在基础气温上叠加的摄氏度数。输入已是实际气温时将 SeasonHours 设为零。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season")
	float SpringOffsetC = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season")
	float SummerOffsetC = 10.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season")
	float AutumnOffsetC = 0.f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season")
	float WinterOffsetC = -15.f;

	/** 每高于冰点一摄氏度，每小时最多融化的雪水当量（毫米）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season", meta=(ClampMin="0"))
	float SnowMeltMmPerDegreeHour = 0.25f;

	/** 冰厚为现有水深中的冻结部分。冰点以下增长、以上消融，单位厘米每度小时。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season", meta=(ClampMin="0"))
	float IceGrowthCmPerDegreeHour = 0.05f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season", meta=(ClampMin="0"))
	float IceMeltCmPerDegreeHour = 0.1f;

	/** 达到此厚度才按冰面阻流和通行。未达到设定厚度的浅水仍可保留薄冰。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category="WSF|Water|Season", meta=(ClampMin="0.001"))
	float FreezeThicknessCm = 2.f;

	bool IsEnabled() const { return bEnabled; }
	bool Validate(const FWSFBattleField25D& Field, FString& Error) const;
	bool Validate(int32 Width, int32 Height, FString& Error) const;
	void AppendChecksum(FWSFChecksum& Sum) const;
};

/** 一个气象时段可从任意季中开始。整年和余段分别至多覆盖五个季段，不按年份数分配。 */
struct FWSFWaterSeasonChanges
{
	double Deltas[10] = {};
	double WholeYears = 0.0;
	int32 YearEnd = 0;
	int32 Count = 0;

	double Apply(double Initial, double Upper) const;
};

/**
 * 区域降雪与气温均匀，故全图共用一份单位面积雪储量。各格冰厚受实际水深、火源和破冰影响。
 * 雪是独立的储水层，冰只改变明水的相态，绝不能再把冰厚累加到水量账本。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFWaterSeasonState
{
	GENERATED_BODY()

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Season")
	double SnowMm = 0.0;

	/** 当前年内已经走过的气象小时，按四季周期折返。无自动季节时恒为零。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category="WSF|Water|Season")
	double YearHour = 0.0;

	/** 常速 5 Hz 下零度附近的融冰量可小于单精度的半个末位，须在双精度厚度上连续积分。 */
	UPROPERTY(SaveGame)
	TArray<double> IceCm;

	void Initialize(const FWSFWaterSeasonConfig& Config, TConstArrayView<float> DepthCm, TConstArrayView<FWSFCellElementState> Elements);
	bool Validate(const FWSFWaterSeasonConfig& Config, int32 NumCells, FString& Error) const;
	bool IsIceValid(const FWSFWaterSeasonConfig& Config, int32 Index, float DepthCm, bool bFrozen) const;
	void AppendChecksum(FWSFChecksum& Sum) const;

	/** 输入独立的降雪水当量强度。返回本时段转入液态水通量的毫米数，不能作为新降雨再次记账。 */
	double Advance(const FWSFWaterSeasonConfig& Config, double Hours, double TemperatureC, double SnowMmPerHour);

	/** 漫灌之后按活动行推进冰厚。即使水面已静止也要推进。只有通行与阻流标志变化才返回真。 */
	bool StepIce(const FWSFWaterSeasonConfig& Config, const FWSFBattleField25D& Field, const FWSFEnvironmentRows& Rows,
		TConstArrayView<float> DepthCm, TArrayView<FWSFCellElementState> Elements, float MaxFreezableDepth,
		bool* bOutThicknessChanged = nullptr);

	/** 处理外部技能、破冰和水深改写，显式清除冰位后不能残留旧厚度。 */
	void ResetIce(int32 Index);
	void SyncIceCell(const FWSFWaterSeasonConfig& Config, int32 Index, float DepthCm, bool bFrozen);
	void SyncIce(const FWSFWaterSeasonConfig& Config, TConstArrayView<float> DepthCm, TConstArrayView<FWSFCellElementState> Elements);

private:
	/** 只在同一步的气象与水面阶段之间传递，下一次 Advance 必定重写，不进入存档和指纹。 */
	FWSFWaterSeasonChanges IceChanges;
	bool bAllowNeighborHeat = false;
};

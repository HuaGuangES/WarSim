// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "GameplayTagContainer.h"
#include "WSFBattleEnvironmentState.generated.h"

/**
 * 常用全天归一化时刻语义常量（范围 [0.0, 1.0)，0.0 对应每日 00:00 子夜零点）。
 * 供测试脚本、沙盒抽屉快捷按钮或默认配表直接使用，不限制游戏传入任意连续时刻（如 0.23 = 05:31 清晨奇袭）。
 */
namespace WSFTimeOfDayNormalized
{
	inline constexpr float Midnight = 0.00f; // 00:00 子夜
	inline constexpr float Dawn     = 0.25f; // 06:00 破晓
	inline constexpr float Noon     = 0.50f; // 12:00 正午白昼
	inline constexpr float Dusk     = 0.75f; // 18:00 黄昏

	/** 纯 IEEE-754 四则与 Floor 环绕归一化至 [0.0, 1.0)，零 libm Fmod 依赖。 */
	FORCEINLINE float WrapNormalized(float InTimeNormalized)
	{
		const float Wrapped = InTimeNormalized - FMath::FloorToFloat(InTimeNormalized);
		return (Wrapped >= 1.0f || Wrapped < 0.0f) ? 0.0f : Wrapped;
	}
}

/**
 * 单局战场全局天象快照（天气标签 + 风矢量 + 整场锁定的连续归一化天时 FixedTimeOfDayNormalized）。
 * - 天气与风向可在战前/战中由军师技或天气变迁实时改写；
 * - FixedTimeOfDayNormalized 在切入单局战场瞬间从战略大地图时钟（FWSFCampaignClock::GetNormalizedTimeOfDay）继承并整场锁定。
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFBattleEnvironmentState
{
	GENERATED_BODY()

	/**
	 * 开战瞬间锁定的全天归一化连续时刻 ∈ [0.0, 1.0)：
	 * 0.00 = 00:00 子夜，0.25 = 06:00 破晓，0.50 = 12:00 正午，0.75 = 18:00 黄昏。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Noon;

	/**
	 * 夜战判定半窗口半径（以距离子夜 0.0/1.0 的归一化时间差计量）：
	 * - 默认 0.18（约对应 19:40 ~ 次日 04:20 为夜战时段，自动开启“火光即视野”篝火/火把动态照明规则）；
	 * - 设为 < 0（如 -1.0）可在特殊题材地图中禁用夜战视野规则；设为 >= 0.5 则整日均为永夜战场。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float NightHalfWindowNormalized = 0.18f;

	/** 当前生效的天气标签（例如 WSF.Weather.Clear、WSF.Weather.HeavyRain、WSF.Weather.FreezingSnow）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	FGameplayTag WeatherTag;

	/** 战场 XY 平面上的归一化风向矢量（按 UE 5.9 UHT 铁律，FVector2f 不标记 BlueprintReadWrite）。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Environment")
	FVector2f WindDirection = FVector2f(1.0f, 0.0f);

	/** 风力强度 [0.0 = 无风 .. 1.0 = 烈风]，驱动顺风火势蔓延加速与抛射弹道射程加成。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float WindStrength = 0.0f;

	/** 全局基础视野半径倍率（例如晴朗白昼 1.0，子夜或浓雾 0.45）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float GlobalVisionMultiplier = 1.0f;

	/** 环境潮湿度 [0..1]（由降雨驱动，抑制火焰点燃并软化低洼泥沼）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float AmbientWetness = 0.0f;

	/** 环境严寒度 [0..1]（达标后触发浅水河道冰封通行）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float AmbientColdness = 0.0f;

	FVector2f GetWindVector() const { return WindDirection.GetSafeNormal() * WindStrength; }

	float GetWrappedTimeOfDay() const
	{
		return WSFTimeOfDayNormalized::WrapNormalized(FixedTimeOfDayNormalized);
	}

	/** 距离子夜零点（0.0 / 1.0）的最短环形归一化时间距离 ∈ [0.0, 0.5]。 */
	float GetDistanceFromMidnight() const
	{
		const float Wrapped = GetWrappedTimeOfDay();
		return FMath::Min(Wrapped, 1.0f - Wrapped);
	}

	/** 当前单局是否处于夜战天光窗口（执行“火光即视野”规则）。 */
	bool IsNightBattle() const
	{
		return (NightHalfWindowNormalized >= 0.0f) && (GetDistanceFromMidnight() <= NightHalfWindowNormalized);
	}

	/** 是否处于清晨破晓低角度冷光时段（用于表现层天光渲染参考）。 */
	bool IsDawnWindow() const
	{
		const float Wrapped = GetWrappedTimeOfDay();
		return !IsNightBattle() && Wrapped < 0.36f;
	}

	/** 是否处于傍晚黄昏斜阳暖光时段（用于表现层暖色残阳与提前点亮火把视觉参考）。 */
	bool IsDuskWindow() const
	{
		const float Wrapped = GetWrappedTimeOfDay();
		return !IsNightBattle() && Wrapped > 0.64f;
	}

	/** 格式化为 24 小时制时钟字符串（如 "00:00"、"12:00"、"18:00"），便于 HUD 与调试显示。 */
	FString Format24HourClock() const
	{
		const int32 TotalMinutes = FMath::Clamp(FMath::RoundToInt32(GetWrappedTimeOfDay() * 1440.0f), 0, 1439);
		return FString::Printf(TEXT("%02d:%02d"), TotalMinutes / 60, TotalMinutes % 60);
	}

	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddFloat(GetWrappedTimeOfDay());
		Checksum.AddFloat(NightHalfWindowNormalized);
		Checksum.AddTag(WeatherTag);
		Checksum.AddVector2f(WindDirection);
		Checksum.AddFloat(WindStrength);
		Checksum.AddFloat(GlobalVisionMultiplier);
		Checksum.AddFloat(AmbientWetness);
		Checksum.AddFloat(AmbientColdness);
	}
};

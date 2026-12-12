// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFFixedTickClock.generated.h"

/**
 * @file WSFFixedTickClock.h
 * @brief WSF 零业务定制的双尺度通用时间底座：
 *        1. FWSFFixedStepAccumulator：单局纯整数逻辑帧固定步长时钟（正交暂停 + 无级浮点倍速）；
 *        2. FWSFCampaignClock：战略大地图可配置历法时钟（任意每日阶段数 PhasesPerDay + [0, 1) 连续天时 + 正交暂停/无级倍速/防跳月保护）。
 */

/**
 * 单局战场纯整数逻辑帧固定步长累加器（默认 30Hz，即每逻辑帧 1/30 秒）。
 *
 * 架构与确定性铁律：
 * 1. 正交变速模型：将“暂停状态（bPaused）”与“时间流速倍率（float TimeScale）”彻底解耦，不硬编码任何倍速档位枚举。
 *    暂停与恢复不会覆盖原有的 TimeScale；子弹时间（如 0.1x / 0.15x）与快进倍率（1.5x / 2x / 4x / 8x）完全由上层规则或 UI 自由传入浮点数；
 * 2. 帧率无关轨迹：将底层物理推挤、弹道积分、水火元胞自动机与可变渲染帧率（FPS）彻底隔离，
 *    确保在任意 TimeScale 及任意显示器刷新率下跑出逐比特一致的逻辑轨迹；
 * 3. 纯整数帧驱动：仿真内部所有冷却（CD）、Buff 到期（ExpireAtTick）、技能关键帧与子系统降频（如 5Hz 环境步 = 每 6 帧）
 *    一律基于纯整数 CurrentTickIndex 驱动，严禁在仿真逻辑内部使用 `Timer += DeltaSeconds` 浮点累加比较。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFFixedStepAccumulator
{
	GENERATED_BODY()

public:
	/** 单步固定仿真时长（秒），默认 30Hz = 1.0f / 30.0f ≈ 0.0333333s。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock", meta = (ClampMin = "0.001"))
	float FixedDeltaSeconds = 1.0f / 30.0f;

	/** 单渲染帧允许追赶的最大逻辑步数上限（防止机器瞬时卡顿时陷入“死亡螺旋”无限追帧）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock", meta = (ClampMin = "1"))
	int32 MaxSubStepsPerFrame = 8;

	/** 允许设置的最大时间流速上限（安全保护，默认最高 16x）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock", meta = (ClampMin = "1.0"))
	float MaxAllowedTimeScale = 16.0f;

	/** 正交暂停开关（为 true 时冻结逻辑帧推进，但完整保留当前 TimeScale 倍速值以便恢复）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|Clock")
	bool bPaused = false;

	/** 当前非暂停态下的浮点时间缩放倍率（恒 > 0，例如 0.1 = 子弹时间，1.0 = 标准，2.0 / 4.0 = 快进）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|Clock", meta = (ClampMin = "0.001"))
	float TimeScale = 1.0f;

	/** 尚未凑够一个完整逻辑步的残余缩放真实时间（仅用于驱动渲染层平滑插值，绝不泄漏进仿真逻辑！）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float AccumulatedSeconds = 0.0f;

	/** 自单局开战以来已精确执行的纯整数逻辑帧计数（仿真世界唯一权威时间轴）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|Clock")
	int64 CurrentTickIndex = 0;

public:
	/** 重置累加器、暂停态、倍速与整数帧号至开局零时刻。 */
	void Reset(float InFixedDeltaSeconds = 1.0f / 30.0f);

	/** 设置暂停或恢复状态（不改变已配置的 TimeScale 倍率）。 */
	void SetPaused(bool bInPaused) { bPaused = bInPaused; }

	/** 翻转暂停状态并返回翻转后的最新暂停布尔值。 */
	bool TogglePaused()
	{
		bPaused = !bPaused;
		return bPaused;
	}

	/** 当前是否处于暂停态。 */
	bool IsPaused() const { return bPaused || TimeScale <= KINDA_SMALL_NUMBER; }

	/**
	 * 设置无级浮点时间缩放倍率：
	 * - 若传入 InTimeScale <= 0.0f，等价于开启暂停（bPaused = true），且不破坏原有正数 TimeScale；
	 * - 若传入 InTimeScale > 0.0f，自动钳制在 [0.001f, MaxAllowedTimeScale] 区间内更新 TimeScale；
	 * - @param bAutoUnpause 为 true 时若传入正倍率则同步解除暂停态。
	 */
	void SetTimeScale(float InTimeScale, bool bAutoUnpause = false);

	/** 获取配置的非暂停目标时间倍率。 */
	float GetTimeScale() const { return TimeScale; }

	/** 获取结合暂停开关后的实际生效时间倍率（暂停时返回 0.0f）。 */
	float GetEffectiveTimeScale() const { return IsPaused() ? 0.0f : TimeScale; }

	/**
	 * 吞入当前渲染帧的真实可变帧间隔（RealDeltaSeconds），返回本帧应当串行推进的固定逻辑帧步数。
	 * CurrentTickIndex 会随消费步数自动递增。
	 */
	int32 ConsumeFrame(float RealDeltaSeconds);

	/**
	 * 获取上一逻辑帧到当前逻辑帧之间的渲染插值权重 Alpha ∈ [0.0, 1.0]，
	 * 供表现层在高刷屏幕上（尤其在低倍率子弹时间下）插值出丝滑视觉位移。
	 */
	float GetRenderInterpolationAlpha() const;

	/** 纯由整数逻辑帧号导出的精确仿真已流逝秒数（无任何多帧累加误差）。 */
	double GetElapsedLogicSeconds() const
	{
		return static_cast<double>(CurrentTickIndex) * static_cast<double>(FixedDeltaSeconds);
	}

	/** 将配表配置的时长（秒）四舍五入量化为纯整数逻辑帧数（Tick 数）。 */
	int32 SecondsToTicksRound(float DurationSeconds) const;

	/** 将配表配置的时长（秒）向上取整量化为纯整数逻辑帧数（保证极短非零持续时间至少生效 1 帧）。 */
	int32 SecondsToTicksCeil(float DurationSeconds) const;

	/** 将纯整数逻辑帧数还原为理论逻辑秒数（用于 UI 倒计时文本展示）。 */
	float TicksToSeconds(int64 TickCount) const;

	/** 基于当前逻辑帧 CurrentTickIndex 生成未来的纯整数到期帧号（DurationSeconds < 0 时返回 -1 代表永久有效）。 */
	int64 MakeExpireTick(float DurationSeconds) const;

	/**
	 * 判断给定帧号（默认当前帧 CurrentTickIndex）是否命中降频周期触发点：
	 * 满足 `(TickToTest >= 0) && ((TickToTest + PhaseOffsetTicks) % PeriodTicks == 0)`。
	 */
	bool IsPeriodicTick(int32 PeriodTicks, int32 PhaseOffsetTicks = 0) const
	{
		return IsPeriodicTickAt(CurrentTickIndex, PeriodTicks, PhaseOffsetTicks);
	}

	static bool IsPeriodicTickAt(int64 TickToTest, int32 PeriodTicks, int32 PhaseOffsetTicks = 0);

	/** 将权威仿真帧状态（CurrentTickIndex 与 FixedDeltaSeconds，不含客户端渲染余量与倍速偏好）馈入确定性校验指纹。 */
	void AppendLogicChecksum(FWSFChecksum& Checksum) const;
};

/**
 * 战略大地图通用可配置历法与无级变速时钟。
 *
 * 通用性设计：
 * 1. 不绑死任何固定时辰枚举：通过 `PhasesPerDay` 支持任意日内粒度（1 = 纯按天推进，4 = 四时段，12 = 十二时辰，24 = 二十四小时制）；
 * 2. 连续天时桥接：`GetNormalizedTimeOfDay()` 自动输出 `[0.0, 1.0)` 归一化全天时刻（0.0 = 00:00 子夜，0.25 = 06:00 清晨，0.50 = 12:00 正午，0.75 = 18:00 傍晚），
 *    供切入单局战场时直接锁定连续太阳高度角与夜战规则；
 * 3. 对称流速控制：与战术时钟一致内置 `bPaused`、`TimeScale` 无级放缩及 `MaxPhasesPerAdvance` 防卡顿跳月保护。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFCampaignClock
{
	GENERATED_BODY()

public:
	/** 当前纪年（从第 1 年起步）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 Year = 1;

	/** 当前月份 [1 .. MonthsPerYear]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 Month = 1;

	/** 当前日期 [1 .. DaysPerMonth]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 Day = 1;

	/** 每日包含的离散阶段总数（1 = 纯日制，4 = 四时段，12 = 十二时辰，24 = 24 小时制）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 PhasesPerDay = 4;

	/** 当前处于当天的第几个阶段 [0 .. PhasesPerDay - 1]（约定 0 从每日零点 00:00 起步）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "0"))
	int32 PhaseOfDay = 2;

	/** 在 1.0x 标准战略流速下，推进 1 个日内阶段所需的真实秒数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock", meta = (ClampMin = "0.1"))
	float SecondsPerPhase = 15.0f;

	/** 每月包含的天数（默认 30 天制，可按题材配置）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 DaysPerMonth = 30;

	/** 每年包含的月数（默认 12 个月）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 MonthsPerYear = 12;

	/** 战略时钟正交暂停开关（大地图部署内政、配伍军团或弹出军情事件时冻结时间，不覆盖原有 TimeScale）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock")
	bool bPaused = false;

	/** 战略时钟非暂停态下的浮点时间流速倍率（例如 1.0x 常规巡视、2.0x / 4.0x / 8.0x 长途行军快进）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock", meta = (ClampMin = "0.001"))
	float TimeScale = 1.0f;

	/** 战略时钟允许设置的最大流速上限（默认最高 32x）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock", meta = (ClampMin = "1.0"))
	float MaxAllowedTimeScale = 32.0f;

	/** 单次 Advance 允许连续跨越的最大阶段数上限（防止机器后台卡顿恢复后一口气跳过数月战局）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock", meta = (ClampMin = "1"))
	int32 MaxPhasesPerAdvance = 16;

	/** 当前阶段内部已累积的进度秒数 [0, SecondsPerPhase)。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CampaignClock")
	float PhaseProgressSeconds = 0.0f;

	/** 自开档以来累计跨越的纯整数阶段总数（用于大地图长周期 Buff、外交盟约到期与事件确定性触发）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CampaignClock")
	int64 TotalElapsedPhases = 0;

public:
	/** 设置战略时钟暂停或恢复状态（不破坏已配置的 TimeScale）。 */
	void SetPaused(bool bInPaused) { bPaused = bInPaused; }

	/** 翻转战略时钟暂停状态并返回最新暂停布尔值。 */
	bool TogglePaused()
	{
		bPaused = !bPaused;
		return bPaused;
	}

	/** 当前战略时钟是否处于暂停态。 */
	bool IsPaused() const { return bPaused || TimeScale <= KINDA_SMALL_NUMBER; }

	/**
	 * 设置战略大地图时间缩放倍率：
	 * - 若 InTimeScale <= 0.0f，等价于开启暂停（bPaused = true）；
	 * - 若 InTimeScale > 0.0f，钳制在 [0.001f, MaxAllowedTimeScale] 更新 TimeScale；
	 * - @param bAutoUnpause 为 true 时若传入正倍率则同步解除暂停。
	 */
	void SetTimeScale(float InTimeScale, bool bAutoUnpause = false);

	/** 获取配置的非暂停目标战略流速倍率。 */
	float GetTimeScale() const { return TimeScale; }

	/** 获取结合暂停开关后的实际生效战略流速倍率。 */
	float GetEffectiveTimeScale() const { return IsPaused() ? 0.0f : TimeScale; }

	/**
	 * 输入未缩放的真实帧耗时（RealDeltaSeconds），内部自动结合 bPaused、TimeScale 与 MaxPhasesPerAdvance 推进战略历法，
	 * 输出本次步进是否跨越了阶段、日、月、年边界，并返回本次实际跨越的离散阶段数。
	 */
	int32 Advance(
		float RealDeltaSeconds,
		bool& bOutPhaseChanged,
		bool& bOutDayChanged,
		bool& bOutMonthChanged,
		bool& bOutYearChanged);

	/** 获取当前单个阶段内部的归一化进度百分比 [0.0, 1.0)。 */
	float GetPhaseNormalizedProgress() const;

	/**
	 * 获取全天连续归一化时刻 ∈ [0.0, 1.0)：
	 * 0.00 = 00:00 子夜零点，0.25 = 06:00 清晨，0.50 = 12:00 正午，0.75 = 18:00 傍晚。
	 * 可在两军遭遇开战时直接赋值给单局环境 FWSFBattleEnvironmentState::FixedTimeOfDayNormalized。
	 */
	float GetNormalizedTimeOfDay() const;

	/** 将历法权威状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

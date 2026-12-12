// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "WSFFixedTickClock.generated.h"

/**
 * @file WSFFixedTickClock.h
 * @brief WSF 双尺度时间系统：单局纯整数逻辑帧固定步长时钟（30Hz）与战略大地图日程/昼夜循环时钟。
 */

/**
 * 离散昼夜时辰阶段枚举。
 * - 在战略大地图（WSFCampaign）上随日程时钟连续流转（破晓 -> 白昼 -> 黄昏 -> 子夜）；
 * - 在切入战术单局战场（WSFBattle）瞬间继承当前时辰并整场锁定（FixedTimeOfDay），
 *   例如在“子夜”接战则整场 90 秒战斗均为夜战，全程执行“火光即视野”的篝火/火把/火海动态照明规则。
 */
UENUM(BlueprintType)
enum class EWSFTimeOfDay : uint8
{
	Dawn     UMETA(DisplayName = "Dawn (破晓)"),
	Day      UMETA(DisplayName = "Day (白昼)"),
	Dusk     UMETA(DisplayName = "Dusk (黄昏)"),
	Midnight UMETA(DisplayName = "Midnight (子夜)")
};

/**
 * 战术单局标准时间倍率预设档位：
 * 支撑即时战术暂停（0x）、瞄准释放武将技时的战术子弹时间（0.1x）、常规速度（1x）以及战局快进（2x / 4x）。
 */
UENUM(BlueprintType)
enum class EWSFBattleSpeedPreset : uint8
{
	Paused         UMETA(DisplayName = "Paused (暂停 0x)"),
	TacticalSlowMo UMETA(DisplayName = "Tactical Bullet-Time (战术子弹时间 0.1x)"),
	Normal1x       UMETA(DisplayName = "Normal (标准 1x)"),
	Fast2x         UMETA(DisplayName = "Fast (快进 2x)"),
	Fast4x         UMETA(DisplayName = "Very Fast (极速 4x)")
};

/**
 * 单局战场纯整数逻辑帧固定步长累加器（默认 30Hz，即每逻辑帧 1/30 秒）。
 *
 * 确定性铁律：
 * 1. 将底层物理推挤、弹道积分、水火元胞自动机与可变渲染帧率（FPS）彻底解耦，
 *    确保在 0.1x 子弹时间、1x、2x、4x 及任意显示器刷新率下跑出完全相同的逻辑轨迹；
 * 2. 仿真内部所有冷却（CD）、Buff 到期（ExpireAtTick）、技能关键帧触发与子系统降频（如 5Hz 环境步 = 每 6 帧）
 *    一律基于纯整数 CurrentTickIndex 驱动，严禁在仿真逻辑内部使用 `Timer += DeltaSeconds` 浮点累加比较！
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFFixedStepAccumulator
{
	GENERATED_BODY()

public:
	/** 单步固定仿真时长（秒），默认 30Hz = 1.0f / 30.0f ≈ 0.0333333s。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float FixedDeltaSeconds = 1.0f / 30.0f;

	/** 单渲染帧允许追赶的最大逻辑步数上限（防止机器瞬时卡顿时陷入“死亡螺旋”无限追帧）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	int32 MaxSubStepsPerFrame = 8;

	/** 当前时间缩放倍率（0 = 暂停，0.1 = 技能瞄准子弹时间，1 / 2 / 4 = 正常与快进）。 */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float TimeScale = 1.0f;

	/** 尚未凑够一个完整逻辑步的残余缩放真实时间（仅用于驱动渲染层平滑插值，绝不泄漏进仿真逻辑！）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float AccumulatedSeconds = 0.0f;

	/** 自单局开战以来已精确执行的纯整数逻辑帧计数（仿真世界唯一权威时间轴）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|Clock")
	int64 CurrentTickIndex = 0;

public:
	/** 重置累加器与整数帧号至开局零时刻。 */
	void Reset(float InFixedDeltaSeconds = 1.0f / 30.0f);

	/** 应用标准战术倍速预设档位。 */
	void SetSpeedPreset(EWSFBattleSpeedPreset Preset);

	/** 设置自定义时间缩放倍率（自动钳制在 [0.0, 16.0] 安全区间）。 */
	void SetCustomTimeScale(float InTimeScale);

	/** 当前是否处于战术暂停态。 */
	bool IsPaused() const { return TimeScale <= KINDA_SMALL_NUMBER; }

	/**
	 * 吞入当前渲染帧的真实可变帧间隔（RealDeltaSeconds），返回本帧应当串行推进的固定逻辑帧步数。
	 * 注意：CurrentTickIndex 会随消费步数自动递增；若调用方需要逐 Tick 精确帧号，可从 (CurrentTickIndex - Steps + StepIdx) 推算，
	 * 或使用 StepSingleTick 手动步进。
	 */
	int32 ConsumeFrame(float RealDeltaSeconds);

	/**
	 * 获取上一逻辑帧到当前逻辑帧之间的渲染插值权重 Alpha ∈ [0.0, 1.0]，
	 * 供表现层（WSFBattleView）在 60/120/144Hz 高刷屏幕上尤其在 0.1x 子弹时间下插值出丝滑视觉位移。
	 */
	float GetRenderInterpolationAlpha() const;

	/** 纯由整数逻辑帧号导出的精确仿真已流逝秒数（无任何多帧累加误差）。 */
	double GetElapsedLogicSeconds() const
	{
		return static_cast<double>(CurrentTickIndex) * static_cast<double>(FixedDeltaSeconds);
	}

	/**
	 * 将配表配置的时长（秒）四舍五入量化为纯整数逻辑帧数（Tick 数）。
	 * 例如在 30Hz 下：1.5s -> 45 Ticks；<= 0s -> 0 Ticks。
	 */
	int32 SecondsToTicksRound(float DurationSeconds) const;

	/**
	 * 将配表配置的时长（秒）向上取整量化为纯整数逻辑帧数（保证极短非零持续时间至少生效 1 帧）。
	 */
	int32 SecondsToTicksCeil(float DurationSeconds) const;

	/** 将纯整数逻辑帧数还原为理论逻辑秒数（用于 UI 倒计时文本展示）。 */
	float TicksToSeconds(int64 TickCount) const;

	/**
	 * 基于当前逻辑帧 CurrentTickIndex 生成未来的纯整数到期帧号（ExpireAtTick）：
	 * 若 DurationSeconds < 0，返回 -1（约定代表永久有效、永不到期）。
	 */
	int64 MakeExpireTick(float DurationSeconds) const;

	/**
	 * 判断给定帧号（默认当前帧 CurrentTickIndex）是否命中降频周期触发点：
	 * 满足 `(TickToTest >= 0) && ((TickToTest + PhaseOffsetTicks) % PeriodTicks == 0)`。
	 * 例如：30Hz 下每 6 帧执行一次 5Hz 环境水火解算 -> `IsPeriodicTick(6)`；
	 *       将不同军团的流场寻路均匀错峰打散到 6 帧内 -> `IsPeriodicTick(6, SquadIndex % 6)`。
	 */
	bool IsPeriodicTick(int32 PeriodTicks, int32 PhaseOffsetTicks = 0) const
	{
		return IsPeriodicTickAt(CurrentTickIndex, PeriodTicks, PhaseOffsetTicks);
	}

	static bool IsPeriodicTickAt(int64 TickToTest, int32 PeriodTicks, int32 PhaseOffsetTicks = 0);

	/** 将权威仿真帧状态（CurrentTickIndex 与 FixedDeltaSeconds，不含纯渲染插值余量）馈入确定性校验指纹。 */
	void AppendLogicChecksum(FWSFChecksum& Checksum) const;
};

/**
 * 战略大地图（WSFCampaign）宏观历法与昼夜连续流转时钟。
 * 支撑大地图行军粮草结算、节气天气轮转、城池月度/季度税收征兵以及切入单局战场时的昼夜时辰锁定。
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFCampaignClock
{
	GENERATED_BODY()

public:
	/** 当前纪年（从第 1 年起步）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock")
	int32 Year = 1;

	/** 当前月份 [1 .. MonthsPerYear]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock")
	int32 Month = 1;

	/** 当前日期 [1 .. DaysPerMonth]。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock")
	int32 Day = 1;

	/** 当前所处的昼夜时辰阶段（破晓 / 白昼 / 黄昏 / 子夜）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignClock")
	EWSFTimeOfDay TimeOfDay = EWSFTimeOfDay::Day;

	/** 在 1x 大地图标准流速下，推进一个昼夜时辰阶段所需的真实秒数。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	float SecondsPerPhase = 15.0f;

	/** 每月包含的天数（默认 30 天制，可按题材配置）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 DaysPerMonth = 30;

	/** 每年包含的月数（默认 12 个月）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 MonthsPerYear = 12;

	/** 当前时辰阶段内部已累积的进度秒数 [0, SecondsPerPhase)。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CampaignClock")
	float PhaseProgressSeconds = 0.0f;

	/** 自开档以来累计跨越的纯整数时辰总数（用于大地图长周期 Buff、外交盟约到期与事件确定性触发）。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CampaignClock")
	int64 TotalElapsedPhases = 0;

public:
	/**
	 * 推进战略大地图时钟，并输出本次步进是否跨越了时辰、日、月、年边界（供上层触发发饷、征兵、季节更替事件）。
	 */
	void Advance(
		float ScaledDeltaSeconds,
		bool& bOutPhaseChanged,
		bool& bOutDayChanged,
		bool& bOutMonthChanged,
		bool& bOutYearChanged);

	/** 获取当前时辰阶段内部的归一化进度百分比 [0.0, 1.0]，供大地图昼夜天光平滑过渡使用。 */
	float GetPhaseNormalizedProgress() const;

	/** 当前是否处于子夜夜战时段。 */
	bool IsNightTime() const { return TimeOfDay == EWSFTimeOfDay::Midnight; }

	/** 将历法权威状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;
};

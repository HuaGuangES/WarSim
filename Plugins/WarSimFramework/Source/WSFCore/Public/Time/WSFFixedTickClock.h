// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFFixedTickClock.generated.h"

/**
 * Discrete time-of-day phases.
 * Continuously advances on the strategic campaign map, and locks to a single fixed phase
 * for the duration of a 60~120s tactical battle (e.g. Midnight night-raid battle).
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
 * Standard tactical time-scale presets supporting instant pause, command bullet-time, and fast-forward.
 */
UENUM(BlueprintType)
enum class EWSFBattleSpeedPreset : uint8
{
	Paused         UMETA(DisplayName = "Paused (0x)"),
	TacticalSlowMo UMETA(DisplayName = "Tactical Bullet-Time (0.1x)"),
	Normal1x       UMETA(DisplayName = "Normal (1x)"),
	Fast2x         UMETA(DisplayName = "Fast (2x)"),
	Fast4x         UMETA(DisplayName = "Very Fast (4x)")
};

/**
 * Deterministic fixed-timestep accumulator (default 30Hz) for single-battle simulation.
 * Decouples simulation physics, crowd pushing, and cellular automata from variable render FPS,
 * ensuring identical simulation behavior across 0.1x bullet-time, 1x, 2x, and 4x speeds.
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFFixedStepAccumulator
{
	GENERATED_BODY()

public:
	/** Fixed simulation delta time per logic step (default 1/30s = 0.0333333s). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float FixedDeltaSeconds = 1.0f / 30.0f;

	/** Guard cap preventing spiral-of-death on hitches. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	int32 MaxSubStepsPerFrame = 8;

	/** Current time dilation multiplier (0 = paused, 0.1 = bullet-time, 1/2/4 = normal/fast). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float TimeScale = 1.0f;

	/** Unconsumed scaled time carried into the next frame for render interpolation. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	float AccumulatedSeconds = 0.0f;

	/** Total executed fixed simulation ticks since battle start. */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Clock")
	int64 CurrentTickIndex = 0;

public:
	void Reset(float InFixedDeltaSeconds = 1.0f / 30.0f);

	void SetSpeedPreset(EWSFBattleSpeedPreset Preset);
	void SetCustomTimeScale(float InTimeScale);
	bool IsPaused() const { return TimeScale <= KINDA_SMALL_NUMBER; }

	/**
	 * Feeds real variable frame DeltaSeconds into the accumulator and returns
	 * how many fixed logic steps should execute this frame.
	 */
	int32 ConsumeFrame(float RealDeltaSeconds);

	/**
	 * Fractional interpolation alpha in [0, 1) between previous and current logic state
	 * for smooth 60/120+ Hz visual transform interpolation.
	 */
	float GetRenderInterpolationAlpha() const;

	/** Exact elapsed simulation time in seconds derived purely from tick count. */
	double GetElapsedLogicSeconds() const
	{
		return static_cast<double>(CurrentTickIndex) * static_cast<double>(FixedDeltaSeconds);
	}
};

/**
 * Strategic campaign calendar & day-night cycle clock.
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFCampaignClock
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 Year = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 Month = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 Day = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	EWSFTimeOfDay TimeOfDay = EWSFTimeOfDay::Day;

	/** Real-time seconds (at 1x campaign speed) required to advance one TimeOfDay phase. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	float SecondsPerPhase = 15.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 DaysPerMonth = 30;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignClock")
	int32 MonthsPerYear = 12;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|CampaignClock")
	float PhaseProgressSeconds = 0.0f;

public:
	/**
	 * Advances the campaign clock and outputs bit/flags indicating crossed boundaries.
	 */
	void Advance(
		float ScaledDeltaSeconds,
		bool& bOutPhaseChanged,
		bool& bOutDayChanged,
		bool& bOutMonthChanged,
		bool& bOutYearChanged);

	bool IsNightTime() const { return TimeOfDay == EWSFTimeOfDay::Midnight; }
};

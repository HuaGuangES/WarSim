// Copyright WarSim Team. All Rights Reserved.

#include "Time/WSFFixedTickClock.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFFixedTickClock)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFFixedStepAccumulator::Reset(float InFixedDeltaSeconds)
{
	FixedDeltaSeconds = FMath::Max(InFixedDeltaSeconds, 0.001f);
	AccumulatedSeconds = 0.0f;
	CurrentTickIndex = 0;
	bPaused = false;
	TimeScale = 1.0f;
}

void FWSFFixedStepAccumulator::SetTimeScale(float InTimeScale, bool bAutoUnpause)
{
	if (InTimeScale <= KINDA_SMALL_NUMBER)
	{
		bPaused = true;
		return;
	}

	const float SafeMaxScale = FMath::Max(1.0f, MaxAllowedTimeScale);
	TimeScale = FMath::Clamp(InTimeScale, 0.001f, SafeMaxScale);
	if (bAutoUnpause)
	{
		bPaused = false;
	}
}

int32 FWSFFixedStepAccumulator::ConsumeFrame(float RealDeltaSeconds)
{
	if (IsPaused() || RealDeltaSeconds <= 0.0f)
	{
		return 0;
	}

	const float SafeFixedDt = FMath::Max(FixedDeltaSeconds, 0.001f);
	const int32 SafeMaxSteps = FMath::Max(1, MaxSubStepsPerFrame);
	const float MaxAllowedAccumulation = SafeFixedDt * static_cast<float>(SafeMaxSteps);

	const float ScaledDelta = RealDeltaSeconds * TimeScale;
	AccumulatedSeconds = FMath::Min(AccumulatedSeconds + ScaledDelta, MaxAllowedAccumulation);

	int32 StepsToRun = 0;
	while (AccumulatedSeconds >= SafeFixedDt && StepsToRun < SafeMaxSteps)
	{
		AccumulatedSeconds -= SafeFixedDt;
		++CurrentTickIndex;
		++StepsToRun;
	}

	return StepsToRun;
}

float FWSFFixedStepAccumulator::GetRenderInterpolationAlpha() const
{
	const float SafeFixedDt = FMath::Max(FixedDeltaSeconds, 0.001f);
	return FMath::Clamp(AccumulatedSeconds / SafeFixedDt, 0.0f, 1.0f);
}

int32 FWSFFixedStepAccumulator::SecondsToTicksRound(float DurationSeconds) const
{
	if (DurationSeconds <= 0.0f)
	{
		return 0;
	}
	const float SafeFixedDt = FMath::Max(FixedDeltaSeconds, 0.001f);
	return FMath::Max(0, FMath::RoundToInt32(DurationSeconds / SafeFixedDt));
}

int32 FWSFFixedStepAccumulator::SecondsToTicksCeil(float DurationSeconds) const
{
	if (DurationSeconds <= 0.0f)
	{
		return 0;
	}
	const float SafeFixedDt = FMath::Max(FixedDeltaSeconds, 0.001f);
	return FMath::Max(1, FMath::CeilToInt32(DurationSeconds / SafeFixedDt));
}

float FWSFFixedStepAccumulator::TicksToSeconds(int64 TickCount) const
{
	if (TickCount <= 0)
	{
		return 0.0f;
	}
	return static_cast<float>(TickCount) * FMath::Max(FixedDeltaSeconds, 0.001f);
}

int64 FWSFFixedStepAccumulator::MakeExpireTick(float DurationSeconds) const
{
	if (DurationSeconds < 0.0f)
	{
		return -1;
	}
	return CurrentTickIndex + static_cast<int64>(SecondsToTicksRound(DurationSeconds));
}

bool FWSFFixedStepAccumulator::IsPeriodicTickAt(int64 TickToTest, int32 PeriodTicks, int32 PhaseOffsetTicks)
{
	if (TickToTest < 0 || PeriodTicks <= 0)
	{
		return false;
	}
	if (PeriodTicks == 1)
	{
		return true;
	}

	const int64 SafeOffset = ((static_cast<int64>(PhaseOffsetTicks) % PeriodTicks) + PeriodTicks) % PeriodTicks;
	return ((TickToTest + SafeOffset) % static_cast<int64>(PeriodTicks)) == 0;
}

void FWSFFixedStepAccumulator::AppendLogicChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt64(CurrentTickIndex);
	Checksum.AddFloat(FixedDeltaSeconds);
}

void FWSFCampaignClock::SetTimeScale(float InTimeScale, bool bAutoUnpause)
{
	if (InTimeScale <= KINDA_SMALL_NUMBER)
	{
		bPaused = true;
		return;
	}

	const float SafeMaxScale = FMath::Max(1.0f, MaxAllowedTimeScale);
	TimeScale = FMath::Clamp(InTimeScale, 0.001f, SafeMaxScale);
	if (bAutoUnpause)
	{
		bPaused = false;
	}
}

int32 FWSFCampaignClock::Advance(
	float RealDeltaSeconds,
	bool& bOutPhaseChanged,
	bool& bOutDayChanged,
	bool& bOutMonthChanged,
	bool& bOutYearChanged)
{
	bOutPhaseChanged = false;
	bOutDayChanged = false;
	bOutMonthChanged = false;
	bOutYearChanged = false;

	if (IsPaused() || RealDeltaSeconds <= 0.0f)
	{
		return 0;
	}

	const int32 SafePhasesPerDay = FMath::Max(1, PhasesPerDay);
	const int32 SafeDaysPerMonth = FMath::Max(1, DaysPerMonth);
	const int32 SafeMonthsPerYear = FMath::Max(1, MonthsPerYear);
	const int32 SafeMaxPhases = FMath::Max(1, MaxPhasesPerAdvance);
	const float SafePhaseDuration = FMath::Max(SecondsPerPhase, 0.1f);
	const float MaxAllowedAccumulation = SafePhaseDuration * static_cast<float>(SafeMaxPhases);

	// 修正可能越界的初始配置阶段号
	PhaseOfDay = FMath::Clamp(PhaseOfDay, 0, SafePhasesPerDay - 1);

	const float ScaledDelta = RealDeltaSeconds * TimeScale;
	PhaseProgressSeconds = FMath::Min(PhaseProgressSeconds + ScaledDelta, MaxAllowedAccumulation);

	int32 PhasesAdvanced = 0;
	while (PhaseProgressSeconds >= SafePhaseDuration && PhasesAdvanced < SafeMaxPhases)
	{
		PhaseProgressSeconds -= SafePhaseDuration;
		++TotalElapsedPhases;
		++PhasesAdvanced;
		bOutPhaseChanged = true;

		++PhaseOfDay;
		if (PhaseOfDay >= SafePhasesPerDay)
		{
			PhaseOfDay = 0;
			++Day;
			bOutDayChanged = true;

			if (Day > SafeDaysPerMonth)
			{
				Day = 1;
				++Month;
				bOutMonthChanged = true;

				if (Month > SafeMonthsPerYear)
				{
					Month = 1;
					++Year;
					bOutYearChanged = true;
				}
			}
		}
	}

	return PhasesAdvanced;
}

float FWSFCampaignClock::GetPhaseNormalizedProgress() const
{
	const float SafePhaseDuration = FMath::Max(SecondsPerPhase, 0.1f);
	return FMath::Clamp(PhaseProgressSeconds / SafePhaseDuration, 0.0f, 1.0f);
}

float FWSFCampaignClock::GetNormalizedTimeOfDay() const
{
	const int32 SafePhasesPerDay = FMath::Max(1, PhasesPerDay);
	const int32 ClampedPhase = FMath::Clamp(PhaseOfDay, 0, SafePhasesPerDay - 1);
	const float Normalized = (static_cast<float>(ClampedPhase) + GetPhaseNormalizedProgress()) / static_cast<float>(SafePhasesPerDay);
	return FMath::Clamp(Normalized, 0.0f, 1.0f - KINDA_SMALL_NUMBER);
}

void FWSFCampaignClock::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(Year);
	Checksum.AddInt32(Month);
	Checksum.AddInt32(Day);
	Checksum.AddInt32(PhasesPerDay);
	Checksum.AddInt32(PhaseOfDay);
	Checksum.AddInt64(TotalElapsedPhases);
	Checksum.AddFloat(PhaseProgressSeconds);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

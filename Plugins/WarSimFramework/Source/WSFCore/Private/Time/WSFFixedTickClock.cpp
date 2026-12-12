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
	TimeScale = 1.0f;
}

void FWSFFixedStepAccumulator::SetSpeedPreset(EWSFBattleSpeedPreset Preset)
{
	switch (Preset)
	{
	case EWSFBattleSpeedPreset::Paused:
		TimeScale = 0.0f;
		break;
	case EWSFBattleSpeedPreset::TacticalSlowMo:
		TimeScale = 0.1f;
		break;
	case EWSFBattleSpeedPreset::Normal1x:
		TimeScale = 1.0f;
		break;
	case EWSFBattleSpeedPreset::Fast2x:
		TimeScale = 2.0f;
		break;
	case EWSFBattleSpeedPreset::Fast4x:
		TimeScale = 4.0f;
		break;
	default:
		TimeScale = 1.0f;
		break;
	}
}

void FWSFFixedStepAccumulator::SetCustomTimeScale(float InTimeScale)
{
	TimeScale = FMath::Clamp(InTimeScale, 0.0f, 16.0f);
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

void FWSFCampaignClock::Advance(
	float ScaledDeltaSeconds,
	bool& bOutPhaseChanged,
	bool& bOutDayChanged,
	bool& bOutMonthChanged,
	bool& bOutYearChanged)
{
	bOutPhaseChanged = false;
	bOutDayChanged = false;
	bOutMonthChanged = false;
	bOutYearChanged = false;

	if (ScaledDeltaSeconds <= 0.0f)
	{
		return;
	}

	const float SafePhaseDuration = FMath::Max(SecondsPerPhase, 0.1f);
	PhaseProgressSeconds += ScaledDeltaSeconds;

	while (PhaseProgressSeconds >= SafePhaseDuration)
	{
		PhaseProgressSeconds -= SafePhaseDuration;
		++TotalElapsedPhases;
		bOutPhaseChanged = true;

		switch (TimeOfDay)
		{
		case EWSFTimeOfDay::Dawn:
			TimeOfDay = EWSFTimeOfDay::Day;
			break;
		case EWSFTimeOfDay::Day:
			TimeOfDay = EWSFTimeOfDay::Dusk;
			break;
		case EWSFTimeOfDay::Dusk:
			TimeOfDay = EWSFTimeOfDay::Midnight;
			break;
		case EWSFTimeOfDay::Midnight:
		default:
			TimeOfDay = EWSFTimeOfDay::Dawn;
			++Day;
			bOutDayChanged = true;

			if (Day > FMath::Max(1, DaysPerMonth))
			{
				Day = 1;
				++Month;
				bOutMonthChanged = true;

				if (Month > FMath::Max(1, MonthsPerYear))
				{
					Month = 1;
					++Year;
					bOutYearChanged = true;
				}
			}
			break;
		}
	}
}

float FWSFCampaignClock::GetPhaseNormalizedProgress() const
{
	const float SafePhaseDuration = FMath::Max(SecondsPerPhase, 0.1f);
	return FMath::Clamp(PhaseProgressSeconds / SafePhaseDuration, 0.0f, 1.0f);
}

void FWSFCampaignClock::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(Year);
	Checksum.AddInt32(Month);
	Checksum.AddInt32(Day);
	Checksum.AddUInt8(static_cast<uint8>(TimeOfDay));
	Checksum.AddInt64(TotalElapsedPhases);
	Checksum.AddFloat(PhaseProgressSeconds);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

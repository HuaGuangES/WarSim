// Copyright WarSim Team. All Rights Reserved.

#include "WSFBattleWorldSubsystem.h"

#include "Engine/World.h"
#include "Stats/Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleWorldSubsystem)

void UWSFBattleWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FallbackRuleConfig = NewObject<UWSFBattleRuleConfig>(this);
	StepAccumulator.Reset(1.0f / 30.0f);
	CurrentSpeedPreset = EWSFBattleSpeedPreset::Normal1x;
	PreAimSpeedPreset = EWSFBattleSpeedPreset::Normal1x;
	StepAccumulator.SetSpeedPreset(CurrentSpeedPreset);
	bIsAimingSlowMo = false;
	bHasActiveSession = false;
	bBroadcastedFinish = false;
}

void UWSFBattleWorldSubsystem::Deinitialize()
{
	bHasActiveSession = false;
	bBroadcastedFinish = false;
	FallbackRuleConfig = nullptr;

	Super::Deinitialize();
}

bool UWSFBattleWorldSubsystem::DoesSupportWorldType(const EWorldType::Type WorldType) const
{
	return WorldType == EWorldType::Game
		|| WorldType == EWorldType::PIE
		|| WorldType == EWorldType::GamePreview;
}

TStatId UWSFBattleWorldSubsystem::GetStatId() const
{
	RETURN_QUICK_DECLARE_CYCLE_STAT(UWSFBattleWorldSubsystem, STATGROUP_Tickables);
}

void UWSFBattleWorldSubsystem::StartNewBattleSession(
	const FWSFBattleInitContext& InContext,
	const FWSFBattleField25D& InField,
	const TMap<FName, FWSFTroopTableRow>& InTroopTable,
	const TMap<FName, FWSFHeroTableRow>& InHeroTable,
	const UWSFElementReactionMatrix* InReactionMatrix)
{
	if (FallbackRuleConfig == nullptr)
	{
		FallbackRuleConfig = NewObject<UWSFBattleRuleConfig>(this);
	}

	FWSFBattleInitContext EffectiveContext = InContext;
	if (EffectiveContext.RuleConfigOverride == nullptr)
	{
		EffectiveContext.RuleConfigOverride = FallbackRuleConfig;
	}

	StepAccumulator.Reset(1.0f / 30.0f);
	bIsAimingSlowMo = false;
	CurrentSpeedPreset = EWSFBattleSpeedPreset::Normal1x;
	PreAimSpeedPreset = EWSFBattleSpeedPreset::Normal1x;
	StepAccumulator.SetSpeedPreset(CurrentSpeedPreset);

	bHasActiveSession = true;
	bBroadcastedFinish = false;

	Simulation.InitializeBattle(EffectiveContext, InField, InTroopTable, InHeroTable, InReactionMatrix);
	OnBattlePhaseChanged.Broadcast(Simulation.GetPhase());
}

bool UWSFBattleWorldSubsystem::BeginCombatPhase()
{
	if (!bHasActiveSession)
	{
		return false;
	}

	const EWSFBattlePhase PrevPhase = Simulation.GetPhase();
	if (!Simulation.StartCombat())
	{
		return false;
	}

	const EWSFBattlePhase NewPhase = Simulation.GetPhase();
	if (NewPhase != PrevPhase)
	{
		OnBattlePhaseChanged.Broadcast(NewPhase);
	}
	return true;
}

void UWSFBattleWorldSubsystem::SetBattleSpeedPreset(EWSFBattleSpeedPreset NewPreset)
{
	CurrentSpeedPreset = NewPreset;
	bIsAimingSlowMo = (NewPreset == EWSFBattleSpeedPreset::TacticalSlowMo);
	if (!bIsAimingSlowMo)
	{
		PreAimSpeedPreset = NewPreset;
	}
	StepAccumulator.SetSpeedPreset(NewPreset);
}

void UWSFBattleWorldSubsystem::SetTacticalAimingSlowMo(bool bAimingActive)
{
	if (bAimingActive == bIsAimingSlowMo)
	{
		return;
	}

	bIsAimingSlowMo = bAimingActive;
	if (bIsAimingSlowMo)
	{
		PreAimSpeedPreset = CurrentSpeedPreset;
		if (CurrentSpeedPreset != EWSFBattleSpeedPreset::Paused)
		{
			CurrentSpeedPreset = EWSFBattleSpeedPreset::TacticalSlowMo;
			StepAccumulator.SetSpeedPreset(EWSFBattleSpeedPreset::TacticalSlowMo);
		}
	}
	else
	{
		CurrentSpeedPreset = PreAimSpeedPreset;
		StepAccumulator.SetSpeedPreset(CurrentSpeedPreset);
	}
}

void UWSFBattleWorldSubsystem::Tick(float DeltaTime)
{
	if (!bHasActiveSession || DeltaTime <= 0.0f)
	{
		return;
	}

	// Always decay transient HitStop, banner callout, hit flashes, and camera feel on real frame dt
	Simulation.TickPresentationDecay(DeltaTime);

	// Brief HitStop impact pause freezes fixed logic steps while keeping visuals responsive
	if (Simulation.GetFeelFeedback().HitStopRemainingSeconds > 0.0f)
	{
		return;
	}

	const EWSFBattlePhase PhaseAtFrameStart = Simulation.GetPhase();
	if (PhaseAtFrameStart == EWSFBattlePhase::PreBattleDeployment
		|| PhaseAtFrameStart == EWSFBattlePhase::EnvironmentSetup
		|| PhaseAtFrameStart == EWSFBattlePhase::CombatActive
		|| PhaseAtFrameStart == EWSFBattlePhase::Pursuit)
	{
		const int32 StepsToExecute = StepAccumulator.ConsumeFrame(DeltaTime);
		for (int32 StepIdx = 0; StepIdx < StepsToExecute; ++StepIdx)
		{
			const EWSFBattlePhase PhaseBeforeStep = Simulation.GetPhase();
			Simulation.StepFixedTick(StepAccumulator.FixedDeltaSeconds);
			const EWSFBattlePhase PhaseAfterStep = Simulation.GetPhase();

			if (PhaseAfterStep != PhaseBeforeStep)
			{
				OnBattlePhaseChanged.Broadcast(PhaseAfterStep);
			}

			if (PhaseAfterStep == EWSFBattlePhase::Settlement)
			{
				break;
			}
		}
	}

	if (Simulation.GetPhase() == EWSFBattlePhase::Settlement && !bBroadcastedFinish)
	{
		bBroadcastedFinish = true;
		OnBattleFinished.Broadcast(Simulation.GetSettlementResult());
	}
}

// Copyright WarSim Team. All Rights Reserved.

#include "WSFBattleWorldSubsystem.h"
#include "Determinism/WSFFloatDeterminism.h"

#include "Engine/World.h"
#include "Engine/AssetManager.h"
#include "Stats/Stats.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleWorldSubsystem)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


void UWSFBattleWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FallbackRuleConfig = NewObject<UWSFBattleRuleConfig>(this);
	StepAccumulator.Reset(1.0f / 30.0f);
	UserTimeScale = 1.0f;
	bIsAimingSlowMo = false;
	SyncAccumulatorTimeScale();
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

bool UWSFBattleWorldSubsystem::StartNewBattleSession(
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

	// 宿主预载结果优先。只在会话准备阶段补齐缺项，同一 ID 最多尝试一次。
	for (const FWSFHeroInstance& Hero : EffectiveContext.ParticipatingHeroes)
	{
		for (const FPrimaryAssetId& Id : Hero.EquippedSkillIds)
		{
			if (Id.IsValid() && !EffectiveContext.ResolvedSkills.Contains(Id))
			{
				const FSoftObjectPath Path = UAssetManager::Get().GetPrimaryAssetPath(Id);
				EffectiveContext.ResolvedSkills.Add(Id, Path.IsValid() ? Cast<UWSFSkillDataAsset>(Path.TryLoad()) : nullptr);
			}
		}
	}
	if (!Simulation.InitializeBattle(EffectiveContext, InField, InTroopTable, InHeroTable, InReactionMatrix))
	{
		return false;
	}

	StepAccumulator.Reset(1.0f / 30.0f);
	UserTimeScale = 1.0f;
	bIsAimingSlowMo = false;

	bHasActiveSession = true;
	bBroadcastedFinish = false;

	SyncAccumulatorTimeScale();
	OnBattlePhaseChanged.Broadcast(Simulation.GetPhase());
	return true;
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

void UWSFBattleWorldSubsystem::SetBattlePaused(bool bInPaused)
{
	StepAccumulator.SetPaused(bInPaused);
}

bool UWSFBattleWorldSubsystem::ToggleBattlePaused()
{
	return StepAccumulator.TogglePaused();
}

void UWSFBattleWorldSubsystem::SetBattleTimeScale(float NewTimeScale, bool bAutoUnpause)
{
	if (NewTimeScale <= KINDA_SMALL_NUMBER)
	{
		StepAccumulator.SetPaused(true);
		return;
	}

	bIsAimingSlowMo = false;
	UserTimeScale = FMath::Clamp(NewTimeScale, 0.001f, StepAccumulator.MaxAllowedTimeScale);
	if (bAutoUnpause)
	{
		StepAccumulator.SetPaused(false);
	}
	SyncAccumulatorTimeScale();
}

float UWSFBattleWorldSubsystem::GetAimingBulletTimeScale() const
{
	const UWSFBattleRuleConfig* ActiveRules = bHasActiveSession ? Simulation.GetRuleConfig() : FallbackRuleConfig.Get();
	const float ConfiguredScale = ActiveRules ? ActiveRules->AimingBulletTimeScale : 0.1f;
	return FMath::Clamp(ConfiguredScale, 0.01f, 1.0f);
}

void UWSFBattleWorldSubsystem::SetTacticalAimingSlowMo(bool bAimingActive)
{
	if (bAimingActive == bIsAimingSlowMo)
	{
		return;
	}

	bIsAimingSlowMo = bAimingActive;
	SyncAccumulatorTimeScale();
}

void UWSFBattleWorldSubsystem::SyncAccumulatorTimeScale()
{
	const float DesiredScale = bIsAimingSlowMo ? GetAimingBulletTimeScale() : UserTimeScale;
	StepAccumulator.SetTimeScale(DesiredScale, /*bAutoUnpause=*/false);
}

void UWSFBattleWorldSubsystem::Tick(float DeltaTime)
{
	if (!bHasActiveSession || DeltaTime <= 0.0f)
	{
		return;
	}

	Simulation.TickPresentationDecay(DeltaTime);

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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

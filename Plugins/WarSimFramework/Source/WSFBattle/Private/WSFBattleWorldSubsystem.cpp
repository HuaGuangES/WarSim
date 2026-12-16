// Copyright WarSim Team. All Rights Reserved.

#include "WSFBattleWorldSubsystem.h"

#include "Determinism/WSFFloatDeterminism.h"

#include "Engine/World.h"
#include "Engine/AssetManager.h"
#include "Stats/Stats.h"
#include "UObject/UObjectGlobals.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleWorldSubsystem)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void UWSFBattleWorldSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);

	FallbackRuleConfig = NewObject<UWSFBattleRuleConfig>(this);
	StepAccumulator.Reset(1.0f / 30.0f);
	UserTimeScale = 1.0f;
	bIsAimingSlowMo = false;
	bManualSlowMo = false;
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
	// 每局只修改自己的规则。未指定资产时由仿真创建默认实例，世界默认值仅供未开局时查询。
	FWSFBattleInitContext EffectiveContext = InContext;
	if (InContext.RuleConfigOverride)
	{
		EffectiveContext.RuleConfigOverride = DuplicateObject<UWSFBattleRuleConfig>(InContext.RuleConfigOverride.Get(), this);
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
	bManualSlowMo = false;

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
	// 接近零的倍率按暂停处理，保留上次有效倍率供恢复时使用。
	if (NewTimeScale <= KINDA_SMALL_NUMBER)
	{
		StepAccumulator.SetPaused(true);
		return;
	}

	// 玩家显式改速会退出临时减速，是否同时解除暂停由调用方决定。
	bIsAimingSlowMo = false;
	bManualSlowMo = false;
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

void UWSFBattleWorldSubsystem::SetManualSlowMo(bool bEnabled)
{
	bManualSlowMo = bEnabled;
	SyncAccumulatorTimeScale();
}

void UWSFBattleWorldSubsystem::SyncAccumulatorTimeScale()
{
	const float DesiredScale = IsSlowMoActive() ? GetAimingBulletTimeScale() : UserTimeScale;
	StepAccumulator.SetTimeScale(DesiredScale, /*bAutoUnpause=*/false);
}

void UWSFBattleWorldSubsystem::Tick(float DeltaTime)
{
	if (!bHasActiveSession || !FMath::IsFinite(DeltaTime) || DeltaTime <= 0.0f)
	{
		return;
	}

	// 顿帧按真实时间消耗。一次渲染帧可能跨过顿帧起止点，只把剩余时间交给固定步长时钟。
	float Remaining = DeltaTime;
	int32 Budget = StepAccumulator.MaxSubStepsPerFrame;
	while (Remaining > 0.0f && Budget > 0 && Simulation.GetPhase() != EWSFBattlePhase::Settlement)
	{
		const float Frozen = FMath::Min(Remaining, Simulation.GetFeelFeedback().HitStopRemainingSeconds);
		if (Frozen > 0.0f)
		{
			Simulation.TickPresentationDecay(Frozen);
			Remaining -= Frozen;
		}
		if (Remaining <= 0.0f || StepAccumulator.IsPaused())
		{
			break;
		}

		// 在副本上计算本段可执行步数。正式时钟逐步提交，确保阶段回调看见的帧号与仿真一致。
		FWSFFixedStepAccumulator Plan = StepAccumulator;
		Plan.MaxSubStepsPerFrame = Budget;
		const int32 Steps = Plan.ConsumeFrame(Remaining);
		bool bInterrupted = false;
		for (int32 Index = 0; Index < Steps; ++Index)
		{
			const float UntilStep = (Plan.FixedDeltaSeconds - StepAccumulator.AccumulatedSeconds) / Plan.TimeScale;
			const float Slice = FMath::Clamp(UntilStep, 0.0f, Remaining);
			Simulation.TickPresentationDecay(Slice);
			Remaining -= Slice;
			StepAccumulator.AccumulatedSeconds = 0.0f;
			++StepAccumulator.CurrentTickIndex;
			--Budget;

			const EWSFBattlePhase Before = Simulation.GetPhase();
			Simulation.StepFixedTick(Plan.FixedDeltaSeconds);
			const EWSFBattlePhase After = Simulation.GetPhase();
			if (After != Before)
			{
				OnBattlePhaseChanged.Broadcast(After);
			}
			if (After == EWSFBattlePhase::Settlement || Simulation.GetFeelFeedback().HitStopRemainingSeconds > 0.0f
				|| StepAccumulator.IsPaused() || StepAccumulator.TimeScale != Plan.TimeScale)
			{
				bInterrupted = true;
				break;
			}
		}
		if (!bInterrupted)
		{
			StepAccumulator.AccumulatedSeconds = Plan.AccumulatedSeconds;
			break;
		}
	}
	Simulation.TickPresentationDecay(Remaining);

	if (Simulation.GetPhase() == EWSFBattlePhase::Settlement && !bBroadcastedFinish)
	{
		bBroadcastedFinish = true;
		OnBattleFinished.Broadcast(Simulation.GetSettlementResult());
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

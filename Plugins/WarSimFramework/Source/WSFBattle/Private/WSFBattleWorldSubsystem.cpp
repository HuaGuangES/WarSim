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
	Simulation.bManagedByWorld = true;
	Simulation.OnSkillDispatchComplete.BindUObject(this, &UWSFBattleWorldSubsystem::FlushPendingEnd);

	FallbackRuleConfig = NewObject<UWSFBattleRuleConfig>(this);
	StepAccumulator.Reset(1.0f / 30.0f);
	UserTimeScale = 1.0f;
	bIsAimingSlowMo = false;
	bManualSlowMo = false;
	SyncAccumulatorTimeScale();
	bHasActiveSession = false;
}

void UWSFBattleWorldSubsystem::Deinitialize()
{
	// 世界卸载期间其他子系统可能已经销毁，不再派发会话结束事件。
	Simulation.OnSkillDispatchComplete.Unbind();
	OnBattleStep.Clear();
	OnBattlePhaseChanged.Clear();
	OnBattleFinished.Clear();
	PendingSettlement.Reset();
	EndBattleSession();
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
	const UWSFElementReactionMatrix* InReactionMatrix,
	TFunction<bool(FWSFBattleSimulation&)> PrepareDeployment)
{
	if (!CanReplaceSession() || (PrepareDeployment && bHasActiveSession))
	{
		return false;
	}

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

	if (PrepareDeployment)
	{
		TGuardValue<bool> Guard(bPreparingDeployment, true);
		if (!PrepareDeployment(Simulation))
		{
			Simulation.ReleaseSession();
			return false;
		}
	}

	StepAccumulator.Reset(1.0f / 30.0f);
	UserTimeScale = 1.0f;
	bIsAimingSlowMo = false;
	bManualSlowMo = false;

	++SessionRevision;
	bHasActiveSession = true;
	bHoldCurrentSnapshot = false;

	SyncAccumulatorTimeScale();
	OnBattlePhaseChanged.Broadcast(Simulation.GetPhase());
	return true;
}

bool UWSFBattleWorldSubsystem::CanReplaceSession() const
{
	return !bPreparingDeployment && !Simulation.bInFixedTick && !Simulation.bDispatchingSkill && !PendingSettlement.IsSet();
}

void UWSFBattleWorldSubsystem::EndBattleSession()
{
	RequestEndBattleSession(SessionRevision);
}

bool UWSFBattleWorldSubsystem::RequestEndBattleSession(uint64 ExpectedSession)
{
	if (!bHasActiveSession || ExpectedSession != SessionRevision)
	{
		return false;
	}
	PendingEndSession = ExpectedSession;
	FlushPendingEnd();
	return true;
}

void UWSFBattleWorldSubsystem::FlushPendingEnd()
{
	if (!PendingEndSession || !CanReplaceSession())
	{
		return;
	}
	const uint64 Expected = PendingEndSession;
	PendingEndSession = 0;
	if (!bHasActiveSession || Expected != SessionRevision)
	{
		return;
	}

	++SessionRevision;
	bHasActiveSession = false;
	bHoldCurrentSnapshot = false;
	bIsAimingSlowMo = false;
	bManualSlowMo = false;
	UserTimeScale = 1.0f;
	StepAccumulator.Reset(1.0f / 30.0f);
	Simulation.ReleaseSession();
	OnBattlePhaseChanged.Broadcast(EWSFBattlePhase::None);
}

bool UWSFBattleWorldSubsystem::StepPausedBattle()
{
	if (!bHasActiveSession || bAdvancing || !StepAccumulator.IsPaused()
		|| Simulation.bInFixedTick || Simulation.bDispatchingSkill || Simulation.GetPhase() == EWSFBattlePhase::Settlement)
	{
		return false;
	}
	TGuardValue<bool> Guard(bAdvancing, true);
	if (AdvanceOneStep())
	{
		BroadcastSettlement();
	}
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
	bHoldCurrentSnapshot |= bInPaused;
}

bool UWSFBattleWorldSubsystem::ToggleBattlePaused()
{
	SetBattlePaused(!IsBattlePaused());
	return IsBattlePaused();
}

void UWSFBattleWorldSubsystem::SetBattleTimeScale(float NewTimeScale, bool bAutoUnpause)
{
	// 接近零的倍率按暂停处理，保留上次有效倍率供恢复时使用。
	if (NewTimeScale <= KINDA_SMALL_NUMBER)
	{
		SetBattlePaused(true);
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

bool UWSFBattleWorldSubsystem::AdvanceOneStep()
{
	const uint64 Revision = SessionRevision;
	const EWSFBattlePhase Before = Simulation.GetPhase();
	++StepAccumulator.CurrentTickIndex;
#if WITH_DEV_AUTOMATION_TESTS
	const double StepBegin = FPlatformTime::Seconds();
#endif
	Simulation.AdvanceFixedTick(StepAccumulator.FixedDeltaSeconds);
#if WITH_DEV_AUTOMATION_TESTS
	Simulation.TestProbe.LastWorldStepMs = (FPlatformTime::Seconds() - StepBegin) * 1000;
#endif
	FlushPendingEnd();
	if (Revision != SessionRevision)
	{
		return false;
	}
	bHoldCurrentSnapshot = StepAccumulator.IsPaused();
	const EWSFBattlePhase After = Simulation.GetPhase();
	if (After != Before)
	{
		// 固定步内主动请求的退出已在上方处理。仅自然进入结算的那一步冻结战报，
		// 两个末步通知都在原会话内完成，监听者可以请求结束但不能抢先切换会话。
		if (After == EWSFBattlePhase::Settlement)
		{
			PendingSettlement.Emplace(Simulation.GetSettlementResult());
		}
		OnBattlePhaseChanged.Broadcast(After);
	}
	if (Revision == SessionRevision)
	{
		OnBattleStep.Broadcast();
	}
	return Revision == SessionRevision;
}

void UWSFBattleWorldSubsystem::Tick(float DeltaTime)
{
	if (!bHasActiveSession || bAdvancing || !CanReplaceSession() || !FMath::IsFinite(DeltaTime) || DeltaTime <= 0.0f)
	{
		return;
	}
	TGuardValue<bool> Guard(bAdvancing, true);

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
			--Budget;
			if (!AdvanceOneStep())
			{
				return;
			}
			if (Simulation.GetPhase() == EWSFBattlePhase::Settlement || Simulation.GetFeelFeedback().HitStopRemainingSeconds > 0.0f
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
	BroadcastSettlement();
}

void UWSFBattleWorldSubsystem::BroadcastSettlement()
{
	if (PendingSettlement.IsSet())
	{
		// 广播前取走唯一副本并解除换局保护。完成监听者可同步重开，后续监听者仍读原战报。
		const FWSFBattleResult Result = MoveTemp(PendingSettlement.GetValue());
		PendingSettlement.Reset();
		OnBattleFinished.Broadcast(Result);
		// 若回调已切换战局，会话号检查会丢弃旧局的延迟结束请求。
		FlushPendingEnd();
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

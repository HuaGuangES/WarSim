// Copyright WarSim Team. All Rights Reserved.

#include "Behavior/WSFBehaviorProfile.h"
#include "Behavior/WSFTactic.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBehaviorProfile)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBehaviorInternal
{
	/** 距离和比例都不得为负，自定义条件的标量参数可由宿主另行约定。 */
	static bool IsValidCondition(const FWSFBehaviorCondition& Condition)
	{
		const auto Test = Condition.Test;
		if (Test > EWSFBehaviorTest::Avoiding || !FMath::IsFinite(Condition.Threshold))
		{
			return false;
		}
		if (Test >= EWSFBehaviorTest::HasTag && Test <= EWSFBehaviorTest::Custom)
		{
			return Condition.Tag.IsValid();
		}
		if (Test == EWSFBehaviorTest::HealthBelow || Test == EWSFBehaviorTest::MoraleBelow)
		{
			return Condition.Threshold >= 0.0f && Condition.Threshold <= 1.0f;
		}
		return Condition.Threshold >= 0.0f;
	}

	static bool IsValidFilter(const FWSFBehaviorFilter& Filter)
	{
		const auto Invalid = [](const FWSFBehaviorCondition& Item) { return !IsValidCondition(Item); };
		return !Filter.All.ContainsByPredicate(Invalid) && !Filter.Any.ContainsByPredicate(Invalid);
	}
}

bool FWSFBehaviorExtensions::RegisterCondition(FGameplayTag Tag, FCondition Handler)
{
	if (!Tag.IsValid())
	{
		return false;
	}
	if (!Handler)
	{
		return Conditions.Remove(Tag) > 0;
	}
	Conditions.Add(Tag, Handler);
	return true;
}

bool FWSFBehaviorExtensions::RegisterAction(FGameplayTag Tag, FGameplayTag RequiredCapability, FAction Handler)
{
	if (!Tag.IsValid())
	{
		return false;
	}
	if (!Handler)
	{
		return Actions.Remove(Tag) > 0;
	}
	if (!RequiredCapability.IsValid())
	{
		return false;
	}
	Actions.Add(Tag, FBinding{ RequiredCapability, Handler });
	return true;
}

bool UWSFBehaviorProfile::ValidateRules(const TArray<FWSFBehaviorRule>& Entries, FString& OutError)
{
	TSet<FName> Names;
	for (int32 Index = 0; Index < Entries.Num(); ++Index)
	{
		const auto& Rule = Entries[Index];
		if (Rule.Name.IsNone() || Names.Contains(Rule.Name))
		{
			OutError = FString::Printf(TEXT("行为规则 %d 的名称为空或与前面的规则重复"), Index + 1);
			return false;
		}
		Names.Add(Rule.Name);
		if (Rule.Move > EWSFBehaviorMove::Charge || Rule.Attack > EWSFBehaviorAttack::Shield
			|| !FMath::IsFinite(Rule.Distance) || Rule.Distance < 0.0f || Rule.MinimumFrames < 0
			|| Rule.CustomActions.ContainsByPredicate([](const FGameplayTag& Tag) { return !Tag.IsValid(); }))
		{
			OutError = FString::Printf(TEXT("行为规则 %s 的动作、距离或持续帧数无效"), *Rule.Name.ToString());
			return false;
		}
		if (!WSFBehaviorInternal::IsValidFilter(Rule.Enter) || !WSFBehaviorInternal::IsValidFilter(Rule.Sustain))
		{
			OutError = FString::Printf(TEXT("行为规则 %s 的条件类型、标签或阈值无效"), *Rule.Name.ToString());
			return false;
		}
	}
	OutError.Reset();
	return true;
}

bool FWSFCombatDiscipline::Validate(FString& OutError) const
{
	const bool bOff = Limit == 0 && FreeRadius == 0 && ReleaseRadius == 0;
	const bool bRadii = FMath::IsFinite(Limit) && Limit > FreeRadius && FreeRadius > ReleaseRadius && ReleaseRadius >= 0;
	const bool bRetreat = RetreatRatio > 0 && RetreatRatio <= 1 && FMath::IsFinite(RetreatDistance) && RetreatDistance > 0;
	if ((!bOff && !bRadii) || ((RetreatRatio != 0 || RetreatDistance != 0) && (!bRetreat || bOff)))
	{
		OutError = TEXT("纪律半径须满足外圈 > 自由圈 > 解除圈 ≥ 0，整体后撤需同时指定比例和距离");
		return false;
	}
	return true;
}

bool UWSFBehaviorProfile::Validate(FString& OutError) const
{
	if (!Discipline.Validate(OutError))
	{
		return false;
	}
	if (!FMath::IsFinite(NearRatio) || !FMath::IsFinite(FarRatio) || !FMath::IsFinite(FormedFireRatio)
		|| NearRatio < 0 || FarRatio > 1 || NearRatio >= FarRatio || FormedFireRatio <= 0 || FormedFireRatio > 1)
	{
		OutError = TEXT("理想距离比例须在零到一内由小到大，驻射覆盖比例必须大于零且不超过一");
		return false;
	}
	if (!FMath::IsFinite(DetectionDistance) || !FMath::IsFinite(EngagementDistance)
		|| DetectionDistance < 0 || EngagementDistance < 0 || !FMath::IsFinite(PursuitDistance) || PursuitDistance < 0
		|| (DetectionDistance > 0 && EngagementDistance > DetectionDistance))
	{
		OutError = TEXT("军团感知、接战与追击距离必须是非负有限数，主动接战距离不得超过显式感知距离");
		return false;
	}
	if (!FMath::IsFinite(AvoidDistance) || !FMath::IsFinite(SafeDistance) || AvoidDistance < 0.0f
		|| (AvoidDistance == 0.0f ? SafeDistance != 0.0f : SafeDistance <= AvoidDistance))
	{
		OutError = TEXT("启用个人退避时，安全距离必须大于进入距离");
		return false;
	}
	if (Rules.IsEmpty())
	{
		OutError = TEXT("行为模式没有可供选择的规则");
		return false;
	}

	// 单个兵种只有一种普通攻击弹道。允许在规则中列出可选分支，不能同时要求两种互斥的武器。
	if (RequiredCapabilities.HasTagExact(WSFTags::Capability::Melee)
		&& (RequiredCapabilities.HasTagExact(WSFTags::Capability::Ranged)
			|| RequiredCapabilities.HasTagExact(WSFTags::Capability::MovingFire)))
	{
		OutError = TEXT("行为模式不能同时要求近战和远程武器");
		return false;
	}

	if (!ValidateRules(Rules, OutError))
	{
		return false;
	}
	TSet<FName> Strategies;
	for (const auto& Choice : Tactics)
	{
		if (!Choice || Strategies.Contains(Choice->Name))
		{
			OutError = TEXT("行为模式中存在未指定或重名的策略");
			return false;
		}
		if (Choice->Discipline.Limit > 0 && Discipline.Limit == 0)
		{
			OutError = TEXT("覆盖策略纪律前须先配置行为模式的基础纪律");
			return false;
		}
		if (!Choice->Validate(OutError))
		{
			return false;
		}
		Strategies.Add(Choice->Name);
	}
	OutError.Reset();
	return true;
}

bool UWSFBehaviorProfile::ValidateForTroop(const FWSFTroopTableRow& Row, FString& OutError) const
{
	if (!Validate(OutError))
	{
		return false;
	}
	if (Row.TrajectoryType > EWSFProjectileTrajectory::ParabolicArc)
	{
		OutError = TEXT("兵种的普通攻击弹道类型无效");
		return false;
	}

	FWSFCapabilitySet Capabilities;
	Capabilities.Initialize(Row);
	const bool bRanged = Row.bUseAttackModes
		? Row.AttackModes.ContainsByPredicate([](const auto& Mode) { return Mode.Trajectory != EWSFProjectileTrajectory::None; })
		: Row.TrajectoryType != EWSFProjectileTrajectory::None;
	const bool bMelee = Row.bUseAttackModes
		? Row.AttackModes.ContainsByPredicate([](const auto& Mode) { return Mode.Trajectory == EWSFProjectileTrajectory::None; })
		: !bRanged;
	// 模式与策略共用兵种能力边界。显式授权不会改变武器弹道，移动射击也不能替代远程攻击。
	const auto Compatible = [bRanged, bMelee](FGameplayTag Tag)
	{
		return (bMelee || Tag != WSFTags::Capability::Melee)
			&& (bRanged || (Tag != WSFTags::Capability::Ranged && Tag != WSFTags::Capability::MovingFire));
	};
	const auto Granted = [&](FGameplayTag Tag)
	{
		return Capabilities.Has(Tag) && (Tag != WSFTags::Capability::MovingFire || Capabilities.Has(WSFTags::Capability::Ranged));
	};
	for (const FGameplayTag& Tag : RequiredCapabilities)
	{
		if (!Compatible(Tag))
		{
			OutError = FString::Printf(TEXT("兵种弹道与行为模式要求的能力 %s 不兼容"), *Tag.ToString());
			return false;
		}
		if (!Granted(Tag))
		{
			OutError = FString::Printf(TEXT("兵种缺少行为模式要求的基础能力 %s"), *Tag.ToString());
			return false;
		}
	}

	// 即使未填写必需能力，纯射击规则也不能绑定给仅能近战的兵种。让目标与威胁就绪，
	// 复用运行时的武器和授权判断，不求值现场条件。项目动作的注册表只在战局内可用。
	FWSFBehaviorContext Context;
	Context.bRanged = bRanged;
	Context.bTarget = true;
	Context.bThreat = true;
	Context.AttackRange = Row.AttackRange;
	FWSFBehaviorIntent Intent;
	const auto CanCompose = [&](const FWSFBehaviorRule& Rule)
	{
		if (!Rule.CustomActions.IsEmpty())
		{
			return true;
		}
		if (!bMelee && !bRanged && (Rule.Attack == EWSFBehaviorAttack::Melee
			|| Rule.Attack == EWSFBehaviorAttack::Ranged || Rule.Attack == EWSFBehaviorAttack::Auto))
		{
			return false;
		}
		Context.bRanged = bRanged;
		if (TryCompose(Rule, Context, Capabilities, Intent))
		{
			return true;
		}
		Context.bRanged = false;
		return bRanged && bMelee && TryCompose(Rule, Context, Capabilities, Intent);
	};
	// 可选动作允许降级。每个阶段仍须有可执行的路径，不能因默认规则可用而漏过整个失效阶段。
	for (const auto& Choice : Tactics)
	{
		for (const FGameplayTag& Tag : Choice->RequiredCapabilities)
		{
			if (!Compatible(Tag) || !Granted(Tag))
			{
				OutError = FString::Printf(TEXT("策略 %s 要求兵种具备 %s"), *Choice->Name.ToString(), *Tag.ToString());
				return false;
			}
		}
		for (const auto& Step : Choice->Stages)
		{
			// 支援名额只授予能执行任务的成员。先检查兵种上限，战局内再逐人扣除临时禁用。
			if (Step.SupportLimit > 0)
			{
				if (!Granted(WSFTags::Capability::Move) || !Granted(WSFTags::Capability::Target)
					|| (Step.SupportCapabilities.IsEmpty() && (!bMelee || !Granted(WSFTags::Capability::Melee))))
				{
					OutError = FString::Printf(TEXT("阶段 %s 缺少支援所需的基础能力"), *Step.Name.ToString());
					return false;
				}
				for (const FGameplayTag& Tag : Step.SupportCapabilities)
				{
					if (!Compatible(Tag) || !Granted(Tag))
					{
						OutError = FString::Printf(TEXT("阶段 %s 的支援任务要求兵种具备 %s"), *Step.Name.ToString(), *Tag.ToString());
						return false;
					}
				}
			}
			if (!Step.Rules.ContainsByPredicate(CanCompose))
			{
				OutError = FString::Printf(TEXT("策略 %s 阶段 %s 没有符合兵种能力的动作"), *Choice->Name.ToString(), *Step.Name.ToString());
				return false;
			}
		}
	}
	for (const auto& Rule : Rules)
	{
		if (CanCompose(Rule))
		{
			return true;
		}
	}
	OutError = TEXT("行为模式中没有符合兵种弹道与基础能力的动作组合");
	return false;
}

bool UWSFBehaviorProfile::Matches(const FWSFBehaviorFilter& Filter, const FWSFBehaviorContext& Context,
	const FWSFCapabilitySet& Capabilities, bool bPreferThreat, int32& OutMatchedAny) const
{
	OutMatchedAny = INDEX_NONE;
	const auto Pass = [&](const FWSFBehaviorCondition& Condition)
	{
		const float Value = Condition.Threshold;
		const auto Tag = Condition.Tag;
		bool bResult;
		switch (Condition.Test)
		{
		case EWSFBehaviorTest::Avoiding:        bResult = Context.bAvoiding; break;
		case EWSFBehaviorTest::Supporting:       bResult = Context.bSupporting; break;
		case EWSFBehaviorTest::InContact:        bResult = Context.bInContact; break;
		case EWSFBehaviorTest::SquadInContact:   bResult = Context.bSquadInContact; break;
		case EWSFBehaviorTest::IncomingCharge:   bResult = Context.bIncoming; break;
		case EWSFBehaviorTest::Combat:           bResult = Context.bCombat; break;
		case EWSFBehaviorTest::Routing:          bResult = Context.bRouting; break;
		case EWSFBehaviorTest::LeaderSelf:       bResult = Context.bLeaderSelf; break;
		case EWSFBehaviorTest::LeaderActive:     bResult = Context.Leader == EWSFLeaderState::Active; break;
		case EWSFBehaviorTest::LeaderSeparated:  bResult = Context.Leader == EWSFLeaderState::Separated; break;
		case EWSFBehaviorTest::LeaderFallen:     bResult = Context.Leader == EWSFLeaderState::Fallen; break;
		case EWSFBehaviorTest::LeaderUnassigned: bResult = Context.Leader == EWSFLeaderState::Unassigned; break;
		case EWSFBehaviorTest::Target:           bResult = Context.bTarget; break;
		case EWSFBehaviorTest::Threat:           bResult = Context.bThreat; break;
		case EWSFBehaviorTest::LeaderInMelee:   bResult = Context.bLeaderInMelee; break;
		case EWSFBehaviorTest::RetreatBlocked:  bResult = Context.bRetreatBlocked; break;
		case EWSFBehaviorTest::TargetCharging:
			bResult = bPreferThreat
				? Context.bThreat && Context.bThreatCharging
				: Context.bTarget && Context.bTargetCharging;
			break;
		case EWSFBehaviorTest::Ready:            bResult = Context.bReady; break;
		case EWSFBehaviorTest::HealthBelow:      bResult = Context.HealthRatio < Value; break;
		case EWSFBehaviorTest::MoraleBelow:      bResult = Context.MoraleRatio < Value; break;
		case EWSFBehaviorTest::SlotBeyond:       bResult = Context.SlotDistance > Value; break;
		case EWSFBehaviorTest::LeaderBeyond:     bResult = Context.LeaderDistance > Value; break;
		case EWSFBehaviorTest::TargetWithin:     bResult = Context.bTarget && Context.TargetDistance <= Value; break;
		case EWSFBehaviorTest::ThreatWithin:     bResult = Context.bThreat && Context.ThreatDistance <= Value; break;
		case EWSFBehaviorTest::HasTag:           bResult = Context.Tags.HasTagExact(Tag); break;
		case EWSFBehaviorTest::HasCapability:    bResult = Capabilities.Has(Tag); break;
		case EWSFBehaviorTest::Enabled:          bResult = Capabilities.IsEnabled(Tag); break;
		case EWSFBehaviorTest::InRange:
			// 同时存在常规目标和领袖威胁时，不能用身旁敌人的距离替代被拦截目标的距离。
			bResult = (bPreferThreat ? Context.ThreatDistance : Context.TargetDistance) >= Context.MinimumRange
				&& (bPreferThreat
				? Context.bThreat && Context.ThreatDistance <= (Context.ThreatRange >= 0.0f ? Context.ThreatRange : Context.AttackRange)
				: Context.bTarget && Context.TargetDistance <= Context.AttackRange);
			break;
		case EWSFBehaviorTest::Custom:
		{
			const auto* Handler = Context.Extensions ? Context.Extensions->Conditions.Find(Tag) : nullptr;
			if (!Handler)
			{
				return false;
			}
			bResult = (*Handler)(Context, Capabilities, Value);
			break;
		}
		default:
			return false;
		}
		return bResult != Condition.bNegate;
	};

	for (const auto& Condition : Filter.All)
	{
		if (!Pass(Condition))
		{
			return false;
		}
	}
	OutMatchedAny = Filter.Any.IndexOfByPredicate(Pass);
	return Filter.Any.IsEmpty() || OutMatchedAny != INDEX_NONE;
}

bool UWSFBehaviorProfile::TryCompose(const FWSFBehaviorRule& Rule, const FWSFBehaviorContext& Context,
	const FWSFCapabilitySet& Capabilities, FWSFBehaviorIntent& OutIntent) const
{
	FWSFBehaviorIntent Intent{ Rule.Name, Rule.Move, Rule.Attack, Rule.bFaceTarget, Rule.bPreferThreat, Rule.Distance };
	for (const FGameplayTag& Action : Rule.CustomActions)
	{
		const auto* Binding = Context.Extensions ? Context.Extensions->Actions.Find(Action) : nullptr;
		if (!Binding || !Capabilities.IsEnabled(Binding->Capability) || !Binding->Handler(Context, Capabilities, Intent))
		{
			return false;
		}
	}
	if (!FMath::IsFinite(Intent.Distance) || Intent.Distance < 0.0f || Intent.Move > EWSFBehaviorMove::Charge
		|| Intent.Attack > EWSFBehaviorAttack::Shield || (Intent.bPreferThreat && !Context.bThreat))
	{
		return false;
	}

	// 先合并各通道的授权，再进行一次位测试。自定义动作不能绕过基础攻击、转向或移动授权。
	// 失去主动移动能力时仍可在原地自卫。Default 不能借军令继续产生主动位移。
	if (Intent.Move == EWSFBehaviorMove::Default && !Capabilities.CanUseAll(EWSFCapability::Move))
	{
		Intent.Move = EWSFBehaviorMove::Hold;
	}
	const auto Move = Intent.Move;
	const bool bMobile = Move != EWSFBehaviorMove::Hold && Move != EWSFBehaviorMove::Default;
	const bool bTargeted = Intent.bFaceTarget || Intent.bPreferThreat || Move == EWSFBehaviorMove::Approach
		|| Move == EWSFBehaviorMove::KeepDistance || Move == EWSFBehaviorMove::Charge || Move == EWSFBehaviorMove::Withdraw;
	if (bTargeted && !Intent.bPreferThreat && !Context.bTarget)
	{
		return false;
	}
	EWSFCapability Required = bMobile ? EWSFCapability::Move : EWSFCapability::None;
	if (Intent.bFaceTarget)
	{
		Required |= EWSFCapability::Turn;
	}
	if (bTargeted)
	{
		Required |= EWSFCapability::Target;
	}
	if (Move == EWSFBehaviorMove::Slot)
	{
		Required |= EWSFCapability::Follow;
	}
	if (Move == EWSFBehaviorMove::Charge)
	{
		Required |= EWSFCapability::Charge;
	}

	// 攻击意图可在接敌途中建立。最终攻击仍由战斗系统按射程、遮挡与冷却逐帧判定。
	const auto Attack = Intent.Attack == EWSFBehaviorAttack::Auto
		? (Context.bRanged ? EWSFBehaviorAttack::Ranged : EWSFBehaviorAttack::Melee) : Intent.Attack;
	switch (Attack)
	{
	case EWSFBehaviorAttack::Melee:
		if (Context.bRanged)
		{
			return false;
		}
		Required |= EWSFCapability::Target | EWSFCapability::Melee;
		break;
	case EWSFBehaviorAttack::Ranged:
		if (!Context.bRanged)
		{
			return false;
		}
		Required |= EWSFCapability::Target | EWSFCapability::Ranged;
		if (bMobile)
		{
			Required |= EWSFCapability::MovingFire;
		}
		break;
	case EWSFBehaviorAttack::Brace:
		Required |= EWSFCapability::Brace;
		break;
	case EWSFBehaviorAttack::Shield:
		Required |= EWSFCapability::Shield;
		break;
	default:
		break;
	}
	if (!Capabilities.CanUseAll(Required))
	{
		return false;
	}
	// 老资产维持原来的射程语义。有军团策略时把零保留给移动阶段，
	// 按最终目标和当前武器计算近、远端。显式距离和扩展动作的非零指定值始终优先。
	if (Move == EWSFBehaviorMove::KeepDistance && Intent.Distance == 0.0f && Tactics.IsEmpty())
	{
		Intent.Distance = Intent.bPreferThreat && Context.ThreatRange >= 0.0f ? Context.ThreatRange : Context.AttackRange;
	}
	Intent.Rule = Rule.Name;
	OutIntent = Intent;
	return true;
}

const TArray<FWSFBehaviorRule>& UWSFBehaviorProfile::RulesFor(int32 StrategyIndex, int32 StageIndex) const
{
	if (Tactics.IsValidIndex(StrategyIndex) && Tactics[StrategyIndex]
		&& Tactics[StrategyIndex]->Stages.IsValidIndex(StageIndex))
	{
		return Tactics[StrategyIndex]->Stages[StageIndex].Rules;
	}
	return Rules;
}

FWSFBehaviorIntent UWSFBehaviorProfile::Evaluate(const FWSFBehaviorContext& Context,
	const FWSFCapabilitySet& Capabilities, FWSFBehaviorMemory& Memory) const
{
	const auto& Candidates = RulesFor(Context.StrategyIndex, Context.StageIndex);
	// 始终先复核当前规则。即便处在不可打断期，失去武器或领袖后也不得继续执行失效的指令。
	FWSFBehaviorIntent Intent;
	if (!Capabilities.CanUseAll(EWSFCapability::Move))
	{
		Intent.Move = EWSFBehaviorMove::Hold;
	}
	// 命中的条件与候选意图一起提交。高优先级分支即使条件满足，若授权不足也不能污染最终显示。
	Memory.bUsedSustain = false;
	Memory.MatchedAny = INDEX_NONE;
	int32 MatchedAny = INDEX_NONE;
	int32 Best = INDEX_NONE;
	bool bHolding = false;
	const int32 Previous = Memory.SinceFrame >= 0 && Context.Frame >= Memory.SinceFrame
		? Memory.RuleIndex : INDEX_NONE;
	if (Candidates.IsValidIndex(Previous))
	{
		const auto& Rule = Candidates[Previous];
		const auto& Filter = Rule.Sustain.IsEmpty() ? Rule.Enter : Rule.Sustain;
		if (Matches(Filter, Context, Capabilities, Rule.bPreferThreat, MatchedAny)
			&& TryCompose(Rule, Context, Capabilities, Intent))
		{
			Best = Previous;
			Memory.bUsedSustain = !Rule.Sustain.IsEmpty();
			Memory.MatchedAny = MatchedAny;
			bHolding = Context.Frame - Memory.SinceFrame < Rule.MinimumFrames;
			if (bHolding && !Rule.bInterruptible)
			{
				return Intent;
			}
		}
	}

	// 不为单个单位分配候选数组。资产原序就是同优先级的稳定裁决顺序。
	for (int32 Index = 0; Index < Candidates.Num(); ++Index)
	{
		const auto& Rule = Candidates[Index];
		if (Index == Previous)
		{
			continue;
		}
		if (Best != INDEX_NONE && (Rule.Priority < Candidates[Best].Priority
			|| (Rule.Priority == Candidates[Best].Priority && (bHolding || Index > Best))))
		{
			continue;
		}
		if (Matches(Rule.Enter, Context, Capabilities, Rule.bPreferThreat, MatchedAny)
			&& TryCompose(Rule, Context, Capabilities, Intent))
		{
			Best = Index;
			Memory.bUsedSustain = false;
			Memory.MatchedAny = MatchedAny;
			bHolding = false;
		}
	}
	if (Best != Previous || Memory.RuleIndex != Previous)
	{
		Memory.RuleIndex = Best;
		Memory.SinceFrame = Context.Frame;
	}
	return Intent;
}

namespace WSFBehaviorInternal
{
	using ETest = EWSFBehaviorTest;
	using EMove = EWSFBehaviorMove;
	using EAttack = EWSFBehaviorAttack;

	static FWSFBehaviorCondition Check(ETest Test, float Threshold = 0.0f, bool bNegate = false)
	{
		FWSFBehaviorCondition Condition;
		Condition.Test = Test;
		Condition.Threshold = Threshold;
		Condition.bNegate = bNegate;
		return Condition;
	}

	static FWSFBehaviorCondition Not(ETest Test)
	{
		return Check(Test, 0.0f, true);
	}

	/** 模板只负责填充可编辑数据。相同的随军、脱队和领袖丢失条件统一生成，方便项目继续调整。 */
	struct FTemplate
	{
		explicit FTemplate(UWSFBehaviorProfile& Profile, const TCHAR* Title)
			: Rules(Profile.Rules)
		{
			Profile.DisplayName = FText::FromString(Title);
			Profile.RequiredCapabilities.Reset();
			Profile.Tactics.Reset();
			Profile.AvoidDistance = Profile.SafeDistance = 0.0f;
			Profile.DetectionDistance = Profile.EngagementDistance = Profile.PursuitDistance = 0.0f;
			Profile.NearRatio = 0.6f;
			Profile.FarRatio = 0.85f;
			Profile.FormedFireRatio = 0.5f;
			Profile.Discipline = {};
			Rules.Reset();
			Add(TEXT("溃退"), 1000, { Check(ETest::Routing) }, EMove::Default);
			Add(TEXT("重新集结"), 950, { Check(ETest::LeaderSeparated), Not(ETest::LeaderSelf) }, EMove::Slot);
			Add(TEXT("随队行军"), 920, { Not(ETest::Combat), Check(ETest::LeaderActive), Not(ETest::LeaderSelf) }, EMove::Slot);
			Add(TEXT("按令行军"), 910, { Not(ETest::Combat) }, EMove::Default);

			// 离阵距离按自身槽位计算，避免长纵队的末排因距领袖较远而被永久判为脱队。
			auto& Return = Add(TEXT("归队"), 900,
				{ Check(ETest::LeaderActive), Not(ETest::LeaderSelf), Check(ETest::SlotBeyond, 1100) }, EMove::Slot);
			Return.Sustain.All = { Check(ETest::LeaderActive), Not(ETest::LeaderSelf), Check(ETest::SlotBeyond, 420) };
		}

		FWSFBehaviorRule& Add(const TCHAR* Name, int32 Priority, TArray<FWSFBehaviorCondition> Conditions,
			EMove Move, EAttack Attack = EAttack::None, bool bThreat = false)
		{
			auto& Rule = Rules.AddDefaulted_GetRef();
			Rule.Name = FName(Name);
			Rule.Priority = Priority;
			Rule.Enter.All = MoveTemp(Conditions);
			Rule.Move = Move;
			Rule.Attack = Attack;
			Rule.bPreferThreat = bThreat;
			Rule.bFaceTarget = bThreat || Move == EMove::Approach || Move == EMove::KeepDistance
				|| Move == EMove::Charge || Attack == EAttack::Melee || Attack == EAttack::Ranged;
			return Rule;
		}

		void Finish()
		{
			Add(TEXT("保持阵型"), 80, { Check(ETest::LeaderActive), Not(ETest::LeaderSelf) }, EMove::Slot);
			Add(TEXT("失去领袖"), 50, { Check(ETest::LeaderFallen) }, EMove::Default, EAttack::Auto);
			Add(TEXT("独立行动"), 40, {}, EMove::Default, EAttack::Auto);
			Add(TEXT("听令"), 0, {}, EMove::Default);
		}

		TArray<FWSFBehaviorRule>& Rules;
	};
}

void UWSFBehaviorProfile::SetupEscort()
{
	using namespace WSFBehaviorInternal;
	FTemplate Template(*this, TEXT("护卫型"));
	RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
	const auto Active = Check(ETest::LeaderActive);
	const auto Follower = Not(ETest::LeaderSelf);
	const auto Close = Check(ETest::ThreatWithin, 550);

	// 盾牌、架枪与冲锋分别按实际授权降级。进入近战范围后优先还击，避免一直停在防御状态。
	Template.Add(TEXT("贴身护卫"), 830, { Active, Follower, Check(ETest::InRange) }, EMove::Approach, EAttack::Melee, true);
	Template.Add(TEXT("近身还击"), 825, { Check(ETest::InRange) }, EMove::Approach, EAttack::Melee);
	Template.Add(TEXT("迎击冲锋"), 820, { Active, Follower, Close, Check(ETest::TargetCharging) }, EMove::Hold, EAttack::Brace, true);
	// 冲锋到来时先架枪。敌人已经贴住领袖时，护卫从各自一侧接敌，避免后排一直举盾旁观。
	Template.Add(TEXT("支援领袖"), 815, { Active, Follower, Check(ETest::LeaderInMelee), Check(ETest::Target) },
		EMove::Approach, EAttack::Melee);
	Template.Add(TEXT("举盾"), 810, { Active, Follower, Close }, EMove::Hold, EAttack::Shield, true);
	Template.Add(TEXT("架枪"), 800, { Active, Follower, Close }, EMove::Hold, EAttack::Brace, true);
	Template.Add(TEXT("冲锋拦截"), 790, { Active, Follower, Check(ETest::Threat) }, EMove::Charge, EAttack::Melee, true);
	Template.Add(TEXT("拦截"), 780, { Active, Follower, Check(ETest::Threat) }, EMove::Approach, EAttack::Melee, true);

	Template.Add(TEXT("近身防御"), 490, { Check(ETest::TargetWithin, 320) }, EMove::Approach, EAttack::Melee);
	Template.Add(TEXT("自主接敌"), 60, { Check(ETest::Target) }, EMove::Approach, EAttack::Melee);
	Template.Finish();
}

void UWSFBehaviorProfile::SetupRanged()
{
	using namespace WSFBehaviorInternal;
	FTemplate Template(*this, TEXT("远程型"));
	RequiredCapabilities.AddTag(WSFTags::Capability::Ranged);
	// 随队弓手接近归队边界时先停步还击。退到脱队后再沿原路迎着敌人跑回，会反复失去射击机会。
	auto& Cover = Template.Add(TEXT("依阵还击"), 870,
		{ Check(ETest::LeaderActive), Not(ETest::LeaderSelf), Check(ETest::SlotBeyond, 800), Check(ETest::InRange) },
		EMove::Hold, EAttack::Ranged);
	Cover.Sustain.All = Cover.Enter.All;
	Cover.Sustain.All[2].Threshold = 600;

	// 退路被封时允许停步射击。保留原有的起退和停止距离差，避免在同一条边界反复切换。
	Template.Add(TEXT("背水还击"), 860, { Check(ETest::RetreatBlocked), Check(ETest::InRange), Check(ETest::TargetWithin, 450) },
		EMove::Hold, EAttack::Ranged);
	auto& Retreat = Template.Add(TEXT("拉开距离"), 850, { Check(ETest::TargetWithin, 260) }, EMove::Withdraw);
	Retreat.Enter.All.Add({ ETest::Enabled, 0.0f, WSFTags::Capability::Ranged });
	Retreat.Sustain.All = Retreat.Enter.All;
	Retreat.Sustain.All[0].Threshold = 450;
	Template.Add(TEXT("护卫射击"), 830, { Check(ETest::LeaderActive), Check(ETest::InRange) }, EMove::Hold, EAttack::Ranged, true);
	Template.Add(TEXT("移动射击"), 820, { Check(ETest::InRange) }, EMove::KeepDistance, EAttack::Ranged);
	Template.Add(TEXT("驻足射击"), 810, { Check(ETest::InRange) }, EMove::Hold, EAttack::Ranged);
	Template.Add(TEXT("进入射程"), 75, { Check(ETest::Target), { ETest::Enabled, 0.0f, WSFTags::Capability::Ranged } },
		EMove::KeepDistance);
	Template.Finish();
}

void UWSFBehaviorProfile::SetupAssault()
{
	using namespace WSFBehaviorInternal;
	FTemplate Template(*this, TEXT("突击型"));
	RequiredCapabilities.AddTag(WSFTags::Capability::Melee);
	RequiredCapabilities.AddTag(WSFTags::Capability::Charge);
	Template.Add(TEXT("冲锋"), 850, { Check(ETest::Target) }, EMove::Charge, EAttack::Melee);
	Template.Add(TEXT("突击"), 840, { Check(ETest::Target) }, EMove::Approach, EAttack::Melee);
	Template.Finish();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

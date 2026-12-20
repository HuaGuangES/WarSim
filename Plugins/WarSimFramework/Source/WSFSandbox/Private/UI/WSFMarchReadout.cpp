// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchReadout.h"

/**
 * @file WSFMarchReadout.cpp
 * @brief 将本局行为表和仿真决策快照译为面板文字。只说明决策当时命中的条件，不用当前距离反推过去的结果。
 */

namespace WSFMarchSandbox
{
	static FString DescribeCondition(const FWSFBehaviorCondition& Condition)
	{
		using ETest = EWSFBehaviorTest;
		const float Value = Condition.Threshold;
		FString Caption;
		switch (Condition.Test)
		{
		case ETest::Supporting:       Caption = TEXT("受派增援"); break;
		case ETest::InContact:        Caption = TEXT("自身接战"); break;
		case ETest::SquadInContact:   Caption = TEXT("军团接战"); break;
		case ETest::Avoiding:         Caption = TEXT("尚未脱险"); break;
		case ETest::IncomingCharge:   Caption = TEXT("冲锋逼近"); break;
		case ETest::LeaderInMelee:    Caption = TEXT("领袖已接战"); break;
		case ETest::RetreatBlocked:   Caption = TEXT("后退受阻"); break;
		case ETest::Combat:           Caption = TEXT("交战中"); break;
		case ETest::Routing:          Caption = TEXT("溃逃中"); break;
		case ETest::LeaderSelf:       Caption = TEXT("自己是领袖"); break;
		case ETest::LeaderActive:     Caption = TEXT("领袖在位"); break;
		case ETest::LeaderSeparated:  Caption = TEXT("领袖失联"); break;
		case ETest::LeaderFallen:     Caption = TEXT("领袖阵亡"); break;
		case ETest::LeaderUnassigned: Caption = TEXT("无领袖"); break;
		case ETest::Target:           Caption = TEXT("有目标"); break;
		case ETest::Threat:           Caption = TEXT("领袖有威胁"); break;
		case ETest::TargetCharging:   Caption = TEXT("目标冲锋中"); break;
		case ETest::Ready:            Caption = TEXT("攻击就绪"); break;
		case ETest::InRange:          Caption = TEXT("在攻击范围内"); break;
		case ETest::HealthBelow:      Caption = FString::Printf(TEXT("生命 < %g%%"), Value * 100.0f); break;
		case ETest::MoraleBelow:      Caption = FString::Printf(TEXT("士气 < %g%%"), Value * 100.0f); break;
		case ETest::SlotBeyond:       Caption = FString::Printf(TEXT("离槽 > %g m"), Value * 0.01f); break;
		case ETest::LeaderBeyond:     Caption = FString::Printf(TEXT("距领袖 > %g m"), Value * 0.01f); break;
		case ETest::TargetWithin:     Caption = FString::Printf(TEXT("距目标 ≤ %g m"), Value * 0.01f); break;
		case ETest::ThreatWithin:     Caption = FString::Printf(TEXT("距威胁 ≤ %g m"), Value * 0.01f); break;
		case ETest::HasTag:           Caption = TEXT("标签 ") + Condition.Tag.ToString(); break;
		case ETest::HasCapability:
		case ETest::Enabled:
		{
			const auto* Known = CombatCapabilities().FindByPredicate([&](const FCapability& Item) { return Item.Tag == Condition.Tag; });
			Caption = (Known ? FString(Known->Name) : Condition.Tag.ToString())
				+ (Condition.Test == ETest::Enabled ? TEXT("可用") : TEXT("已授权"));
			break;
		}
		case ETest::Custom:
			Caption = FString::Printf(TEXT("%s (%g)"), *Condition.Tag.ToString(), Value);
			break;
		default: Caption = TEXT("未知条件"); break;
		}
		return Condition.bNegate ? TEXT("非(") + Caption + TEXT(")") : Caption;
	}

	FString FTacticalView::TacticReason() const
	{
		if (!Profile || !Profile->Tactics.IsValidIndex(Tactic.StrategyIndex) || !Profile->Tactics[Tactic.StrategyIndex])
		{
			return {};
		}
		const auto& Filter = Profile->Tactics[Tactic.StrategyIndex]->Enter;
		static const TCHAR* const Labels[] = {
			TEXT("在场"), TEXT("发现敌人"), TEXT("接战"), TEXT("左侧接战"), TEXT("右侧接战"), TEXT("冲锋逼近"),
			TEXT("冲锋中"), TEXT("硬直"), TEXT("发现比例"), TEXT("接战比例"), TEXT("归槽率"), TEXT("就绪率"),
			TEXT("士气"), TEXT("领袖在位"), TEXT("领袖接敌"), TEXT("可射击"), TEXT("退避中"), TEXT("离阵"), TEXT("离阵比例")
		};
		static_assert(UE_ARRAY_COUNT(Labels) == static_cast<int32>(EWSFTacticFact::OutsideRatio) + 1);
		FString Reason;
		const auto Describe = [&](const FWSFTacticCondition& Item)
		{
			const float Value = Tactic.EntryFacts.Read(Item.Fact);
			if ((Value < Item.Threshold) != Item.bBelow)
			{
				return false;
			}
			if (!Reason.IsEmpty())
			{
				Reason += TEXT(" · ");
			}
			Reason += FString::Printf(TEXT("%s %g %s %g"), Labels[static_cast<int32>(Item.Fact)],
				Value, Item.bBelow ? TEXT("<") : TEXT("≥"), Item.Threshold);
			return true;
		};
		for (const auto& Item : Filter.All)
		{
			Describe(Item);
		}
		for (const auto& Item : Filter.Any)
		{
			if (Describe(Item))
			{
				break;
			}
		}
		return Reason.IsEmpty() ? TEXT("默认策略") : Reason;
	}

	void FTacticalView::DescribeConditions(FString& All, FString& Any) const
	{
		All.Reset();
		Any.Reset();
		const auto* Active = Focus();
		const auto* Entries = Profile ? &Profile->RulesFor(Tactic.StrategyIndex, Tactic.StageIndex) : nullptr;
		if (!Active || !Entries || !Entries->IsValidIndex(Active->RuleIndex))
		{
			All = TEXT("尚未命中行为规则");
			return;
		}
		const auto& Rule = (*Entries)[Active->RuleIndex];
		if (Rule.Name != Active->Rule)
		{
			All = TEXT("规则已更新，等待下次决策");
			return;
		}

		const auto& Filter = Active->bUsedSustain && !Rule.Sustain.IsEmpty() ? Rule.Sustain : Rule.Enter;
		for (const auto& Condition : Filter.All)
		{
			if (!All.IsEmpty())
			{
				All += TEXT(" · ");
			}
			All += DescribeCondition(Condition);
		}
		if (Filter.Any.IsValidIndex(Active->MatchedAny))
		{
			Any = FString::Printf(TEXT("第 %d 项 · %s"), Active->MatchedAny + 1,
				*DescribeCondition(Filter.Any[Active->MatchedAny]));
		}
		if (Filter.IsEmpty())
		{
			All = TEXT("无附加条件");
		}
	}

	FString FTacticalView::ConditionLabel() const
	{
		FString All, Any;
		DescribeConditions(All, Any);
		const FString Stage = Focus() && Focus()->bUsedSustain ? TEXT("持续") : TEXT("进入");
		return Stage + TEXT("  ") + All + (Any.IsEmpty() ? FString() : TEXT("  任一命中 ") + Any);
	}

	static FString DescribeActions(EWSFBehaviorMove Move, EWSFBehaviorAttack Attack, const TCHAR* DefaultMotion)
	{
		FString Motion;
		switch (Move)
		{
		case EWSFBehaviorMove::Slot: Motion = TEXT("入槽"); break;
		case EWSFBehaviorMove::Hold: Motion = TEXT("驻守"); break;
		case EWSFBehaviorMove::Approach: Motion = TEXT("接近"); break;
		case EWSFBehaviorMove::Withdraw: Motion = TEXT("撤离"); break;
		case EWSFBehaviorMove::KeepDistance: Motion = TEXT("控距"); break;
		case EWSFBehaviorMove::Charge: Motion = TEXT("冲锋"); break;
		default: Motion = DefaultMotion; break;
		}
		switch (Attack)
		{
		case EWSFBehaviorAttack::Auto: Motion += TEXT(" + 普攻"); break;
		case EWSFBehaviorAttack::Melee: Motion += TEXT(" + 近战"); break;
		case EWSFBehaviorAttack::Ranged: Motion += TEXT(" + 射击"); break;
		case EWSFBehaviorAttack::Brace: Motion += TEXT(" + 架枪"); break;
		case EWSFBehaviorAttack::Shield: Motion += TEXT(" + 举盾"); break;
		default: break;
		}
		return Motion;
	}

	FString FTacticalView::IntentLabel() const
	{
		const auto* Active = Focus();
		if (!Active)
		{
			return TEXT("主队已离场");
		}
		FString Result = DescribeActions(Active->Move, Active->Attack, TEXT("听令"));
		if (Active->bFaceTarget)
		{
			Result += TEXT(" · 面向目标");
		}
		if (Active->bPreferThreat)
		{
			Result += TEXT(" · 优先拦截");
		}
		return Result;
	}

	FString FTacticalView::ExecutionLabel(const FWSFTacticalStatus& Status)
	{
		const TCHAR* Idle = TEXT("移动");
		if (Status.bStaggered)
		{
			Idle = TEXT("硬直");
		}
		else if (Status.bRouting)
		{
			Idle = TEXT("溃逃");
		}
		else if (Status.bMarchOrdered)
		{
			Idle = TEXT("行军");
		}
		const auto Move = Status.ExecutedMove == EWSFBehaviorMove::Hold && (Status.bStaggered || Status.bRouting)
			? EWSFBehaviorMove::Default : Status.ExecutedMove;
		FString Result = DescribeActions(Move, Status.ExecutedAttack, Idle);
		if (Status.AttackMode != INDEX_NONE)
		{
			Result += FString::Printf(TEXT(" · 方式%d 切换%d 准备%d"), Status.AttackMode + 1,
				Status.SwitchRemaining, Status.PreparingFrames);
		}
		if (Status.bUnderMeleePressure)
		{
			Result += TEXT(" · 近战受压");
		}
		if (Status.LimitedFrames > 0 || Status.StalledFrames >= 9)
		{
			Result += FString::Printf(TEXT(" · 受限%d 停滞%d"), Status.LimitedFrames, Status.StalledFrames);
		}
		return Result;
	}

	FString FTacticalView::ExecutionLabel() const
	{
		return Focus() ? ExecutionLabel(*Focus()) : TEXT("已离场");
	}
}

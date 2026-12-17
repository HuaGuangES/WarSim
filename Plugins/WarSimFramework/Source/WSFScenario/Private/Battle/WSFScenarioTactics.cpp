// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFBattleScenario.h"

#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFScenarioTactics.cpp
 * @brief 场景只转交本局军团句柄和编制内成员编号。领袖、编队和能力状态由战局统一持有。
 *        暂停时也允许调整战术配置。指令回执与行军状态共用队列，避免蓝图回调重入时颠倒通知顺序。
 */

bool AWSFBattleScenario::UsesAutomaticContact() const
{
	return ActivePreset && !ActivePreset->Groups.IsEmpty() && ActivePreset->TacticalContactDistance > 0.0f;
}

bool AWSFBattleScenario::BeginCombat()
{
	return StartScenarioCombat(true);
}

bool AWSFBattleScenario::StartScenarioCombat(bool bResume)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	const uint64 PreviousSession = OwnedSession;
	auto* Battle = GetBattle();
	if (!IsReady() || !Battle->BeginCombatPhase())
	{
		return Reject(TEXT("请在布阵阶段开始交战"));
	}
	// 阶段广播可能已经结束或替换战局，不能解除新局暂停。
	if (!IsReady() || OwnedSession != PreviousSession)
	{
		return false;
	}
	if (bResume)
	{
		Battle->SetBattlePaused(false);
	}
	++Revision;
	LastMessage = bResume ? TEXT("开始交战，部队自主行动") : TEXT("已接敌，部队自主交战");
	ObserveMarches(false);
	return true;
}

void AWSFBattleScenario::AcceptTactic(FWSFSquadId Squad, EWSFScenarioTacticChange Change, const TCHAR* Message, int32 Member)
{
	++Revision;
	LastMessage = Message;
	auto& Event = EnqueueNotification(ENotification::Tactics);
	Event.Squad = Squad;
	Event.Tactic = Change;
	Event.Member = Member;
	ObserveMarches(false);
}

bool AWSFBattleScenario::SetLeader(FWSFSquadId Squad, int32 Member)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !GetBattle()->GetSimulation().SetGroupLeader(Squad, Member))
	{
		return Reject(TEXT("无法指定领袖，请检查编组及成员状态"));
	}
	AcceptTactic(Squad, EWSFScenarioTacticChange::Leader,
		Member == INDEX_NONE ? TEXT("已解除领袖") : TEXT("已指定新领袖"), Member);
	return true;
}

bool AWSFBattleScenario::SetHeroLeader(FWSFSquadId Squad, FWSFHeroId Hero)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !GetBattle()->GetSimulation().SetGroupHero(Squad, Hero))
	{
		return Reject(TEXT("无法由该武将领队，请检查阵营、武将状态及阵型净空"));
	}
	AcceptTactic(Squad, EWSFScenarioTacticChange::HeroLeader, TEXT("已由武将领队"));
	return true;
}

bool AWSFBattleScenario::SetFormationProfile(FWSFSquadId Squad, UWSFFormationProfile* Profile)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !IsValid(Profile)
		|| (!ActivePreset->FormationChoices.IsEmpty() && !ActivePreset->FormationChoices.Contains(Profile))
		|| !GetBattle()->GetSimulation().SetSquadLayout(Squad, Profile))
	{
		return Reject(TEXT("当前军团无法切换到指定阵型，请检查编组、净空及阵型候选"));
	}
	AcceptTactic(Squad, EWSFScenarioTacticChange::Formation, TEXT("已切换编队阵型"));
	return true;
}

UWSFBehaviorProfile* AWSFBattleScenario::GetBehaviorProfile(FWSFSquadId Squad) const
{
	return IsReady() ? GetBattle()->GetSimulation().GetSquadBehavior(Squad) : nullptr;
}

UWSFFormationProfile* AWSFBattleScenario::GetFormationProfile(FWSFSquadId Squad) const
{
	return IsReady() ? GetBattle()->GetSimulation().GetSquadLayout(Squad) : nullptr;
}

bool AWSFBattleScenario::ChangeCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability, EWSFCapabilityChange Change)
{
	if (!CanApplyCommand())
	{
		return false;
	}
	if (!IsReady() || !GetBattle()->GetSimulation().ChangeCapability(Squad, Member, Capability, Change))
	{
		return Reject(TEXT("无法调整该项能力，请检查成员与授权状态"));
	}
	AcceptTactic(Squad, EWSFScenarioTacticChange::Capability, TEXT("已调整成员能力"), Member);
	return true;
}

bool AWSFBattleScenario::HasCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const
{
	return IsReady() && GetBattle()->GetSimulation().HasCapability(Squad, Member, Capability);
}

bool AWSFBattleScenario::IsCapabilityEnabled(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const
{
	return IsReady() && GetBattle()->GetSimulation().IsCapabilityEnabled(Squad, Member, Capability);
}

bool AWSFBattleScenario::GetTacticalStatus(FWSFSquadId Squad, int32 Member, FWSFTacticalStatus& Out) const
{
	Out = {};
	return IsReady() && GetBattle()->GetSimulation().GetTacticalStatus(Squad, Member, Out);
}

void AWSFBattleScenario::ObserveLeaders()
{
	if (ActivePreset->Groups.IsEmpty())
	{
		return;
	}
	const auto& Sim = GetBattle()->GetSimulation();
	// 只采样每个军团的第一名成员。编制序号在成员阵亡后仍然稳定，不随槽位重排而改变。
	for (const auto& Squad : Sim.GetSquads())
	{
		FWSFTacticalStatus Status;
		if (Squad.TacticalGroup == INDEX_NONE || !Sim.GetTacticalStatus(Squad.SquadId, 0, Status))
		{
			continue;
		}
		// 失联属于当前成员，不能把一人掉队解释成整队失去领袖。
		if (Status.Leader == EWSFLeaderState::Separated)
		{
			Status.Leader = EWSFLeaderState::Active;
		}
		auto* Previous = LeaderBySquad.Find(Squad.SquadId);
		if (!Previous)
		{
			LeaderBySquad.Add(Squad.SquadId, Status.Leader);
		}
		else if (*Previous != Status.Leader)
		{
			*Previous = Status.Leader;
			auto& Event = EnqueueNotification(ENotification::LeaderState);
			Event.Squad = Squad.SquadId;
			Event.LeaderState = Status.Leader;
		}
	}
}

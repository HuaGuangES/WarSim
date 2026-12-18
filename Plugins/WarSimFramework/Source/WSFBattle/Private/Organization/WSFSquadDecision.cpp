// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"

/**
 * @file WSFSquadDecision.cpp
 * @brief 一个军团只汇总一次敌情。先固定个人目标与接触事实，再分派支援，最后由单兵分别求值。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::UpdateSquadDecision(FTacticalSquad& Member, const FTacticalGroup& Group,
	bool bAdvance, bool bActive)
{
	const auto& Squad = Squads[Member.Index];
	auto& State = Member.Tactic;
	const int32 Leader = Units.bAlive.IsValidIndex(Group.Leader) && Units.bAlive[Group.Leader] ? Group.Leader : INDEX_NONE;
	const bool bSuspend = !bActive;
	const bool bReset = Member.LastLeader != Leader || Member.bSuspended != bSuspend;
	Member.LastLeader = Leader;
	Member.bSuspended = bSuspend;
	if (!bActive && !bReset)
	{
		return;
	}

	// 旧模式仍按单位错峰。有策略的军团按同一快照求值，每三帧采样一次，伤亡和换令立即更新。
	if (bActive && !bReset && bAdvance && TacticalFrame - State.SampleFrame < 3
		&& State.Facts.Alive == Squad.AliveCount && (Member.Focus == INDEX_NONE || Units.bAlive[Member.Focus]))
	{
		return;
	}
	if (bReset)
	{
		State = {};
		Member.Focus = INDEX_NONE;
	}
	auto& Facts = State.Facts;
	Facts = {};
	Facts.bLeaderActive = Leader != INDEX_NONE;
	Facts.bLeaderInMelee = Group.bLeaderInMelee;
	Facts.MoraleRatio = Squad.CurrentMorale / FMath::Max(1.0f, Squad.MaxMorale);
	float Sin, Cos;
	WSFFloatMath::SinCosRad(Leader != INDEX_NONE ? Group.Heading : Squad.FacingRad, Sin, Cos);
	const FVector2f Right(-Sin, Cos);
	const auto IsCharging = [&](int32 Index)
	{
		return ChargeRuns.IsValidIndex(Index) && ChargeRuns[Index].Phase == FChargeRun::EPhase::Charging;
	};
	const auto Reach = [&](int32 Index)
	{
		const int32 Owner = Units.SquadIndex[Index];
		return !Squads.IsValidIndex(Owner) || Squads[Owner].TrajectoryType == EWSFProjectileTrajectory::None
			? Units.AttackRange[Index] : 0.0f;
	};

	int32 Focus = INDEX_NONE;
	float Best = MAX_flt;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Unit])
		{
			continue;
		}
		auto& Agent = TacticalUnits[Unit];
		Agent.bContact = Agent.bIncoming = false;
		Agent.bDirty = true;
		if (!bActive)
		{
			Agent.LocalTarget = INDEX_NONE;
			continue;
		}
		const FVector2f Origin = Units.Pos2D[Unit];
		++Facts.Alive;
		Facts.Formed += FVector2f::DistSquared(Origin, Agent.Slot) <= 10000.0f;
		Facts.Staggered += Units.StaggerTimer[Unit] > 0.0f;
		Facts.Ready += Units.StaggerTimer[Unit] <= 0.0f && Units.AttackCooldown[Unit] <= 0.0f;
		Facts.Charging += IsCharging(Unit);
		if (!UnitCapabilities(Unit).CanUseAll(EWSFCapability::Target))
		{
			Agent.LocalTarget = INDEX_NONE;
			continue;
		}

		// 与个人索敌共用一次空间查询。视野内隔墙目标可供绕路，但不能算近战接触。
		const float Radius = FMath::Max(1250.0f, Units.AttackRange[Unit] * 1.25f);
		Agent.LocalTarget = FindTacticalTarget(Unit, Origin, Radius, INDEX_NONE, false, Agent.LocalTarget);
		if (Agent.LocalTarget == INDEX_NONE)
		{
			continue;
		}
		++Facts.Targets;
		int32 Contact = INDEX_NONE;
		float Nearest = MAX_flt;
		for (const int32 Other : QueryNeighborScratch)
		{
			if (!Units.bAlive[Other] || Units.FactionId[Other] == Units.FactionId[Unit])
			{
				continue;
			}
			const int32 Enemy = Units.SquadIndex[Other];
			if (Squads.IsValidIndex(Enemy) ? !Squads[Enemy].bVisibleToEnemy : !Heroes[Units.HeroRuntimeIndex[Other]].bVisibleToEnemy)
			{
				continue;
			}
			const FVector2f Delta = Units.Pos2D[Other] - Origin;
			const float Distance = Delta.SizeSquared();
			const float Reachable = FMath::Max(Reach(Unit), Reach(Other));
			const bool bMelee = Reachable > 0.0f
				&& Distance <= FMath::Square(Reachable + Units.Radius[Unit] + Units.Radius[Other]);
			const bool bClosing = IsCharging(Other) && FVector2f::DotProduct(Units.Vel2D[Other], Delta) < 0.0f;
			if ((!bClosing && !bMelee) || !ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other]))
			{
				continue;
			}
			Agent.bIncoming |= bClosing;
			if (bMelee && (Distance < Nearest || (Distance == Nearest && Other < Contact)))
			{
				Contact = Other;
				Nearest = Distance;
			}
		}
		Facts.Incoming += Agent.bIncoming;
		if (Contact != INDEX_NONE)
		{
			++Facts.Contacts;
			Agent.bContact = true;
			Agent.LocalTarget = Contact;
			const float Side = FVector2f::DotProduct(Units.Pos2D[Contact] - Squad.AnchorPos2D, Right);
			Facts.LeftContacts += Side < 0.0f;
			Facts.RightContacts += Side > 0.0f;
			// 先续用仍在接战的支援目标，防止几个距离相近的接触点轮流抽调后排。
			const float Cost = Contact == Member.Focus ? -1.0f : Nearest;
			if (Cost < Best || (Cost == Best && Contact < Focus))
			{
				Focus = Contact;
				Best = Cost;
			}
		}
	}
	const bool bChanged = bActive && State.Update(*Squad.BehaviorProfile, Squad.BaseCapabilities, TacticalFrame, bAdvance);
	State.SampleFrame = TacticalFrame;
	const bool bKeep = !bReset && !bChanged && Member.Focus == Focus;
	Member.Focus = Focus;
	State.SupportCount = 0;
	const int32 Limit = Focus != INDEX_NONE && State.StrategyIndex != INDEX_NONE
		? Squad.BehaviorProfile->Tactics[State.StrategyIndex]->Stages[State.StageIndex].SupportLimit : 0;

	// 优先续任。候选同距按稳定的单位编号裁决，只有配置了支援名额且存在接触点时才构造列表。
	struct FCandidate
	{
		int32 Unit;
		float Cost;
	};
	TArray<FCandidate, TInlineAllocator<32>> Candidates;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		auto& Agent = TacticalUnits[Unit];
		const bool bAssigned = Agent.bSupporting;
		if (Limit > 0 && Unit != Leader && Units.bAlive[Unit] && !Agent.bContact && Units.StaggerTimer[Unit] <= 0.0f
			&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Target | EWSFCapability::Move | EWSFCapability::Melee))
		{
			const float Cost = bKeep && bAssigned ? -1.0f : FVector2f::DistSquared(Units.Pos2D[Unit], Units.Pos2D[Focus]);
			Candidates.Add({ Unit, Cost });
		}
		else
		{
			Agent.bSupporting = false;
		}
		if (bReset || bChanged || (bAssigned && !Agent.bSupporting))
		{
			Agent.Memory = {};
		}
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{
		return A.Cost == B.Cost ? A.Unit < B.Unit : A.Cost < B.Cost;
	});
	State.SupportCount = FMath::Min(Limit, Candidates.Num());
	// 续任同一任务时保留规则计时。只有阶段切换、任务结束或改派目标才清除对应记忆。
	for (int32 I = State.SupportCount; I < Candidates.Num(); ++I)
	{
		auto& Agent = TacticalUnits[Candidates[I].Unit];
		if (Agent.bSupporting)
		{
			Agent.Memory = {};
			Agent.bSupporting = false;
		}
	}
	for (int32 I = 0; I < State.SupportCount; ++I)
	{
		auto& Agent = TacticalUnits[Candidates[I].Unit];
		if (!bKeep || !Agent.bSupporting)
		{
			Agent.Memory = {};
		}
		Agent.bSupporting = true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

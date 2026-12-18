// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Organization/WSFChargeThreat.h"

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
	const auto& Profile = *Squad.BehaviorProfile;
	const bool bStationary = GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::HoldAndBrace;
	const bool bSuspend = !bActive;
	const bool bReset = Member.LastLeader != Leader || Member.bSuspended != bSuspend;
	Member.LastLeader = Leader;
	Member.bSuspended = bSuspend;
	if (!bActive && !bReset)
	{
		return;
	}

	// 旧模式仍按单位错峰。有策略的军团按同一快照求值，每三帧采样一次，伤亡和换令立即更新。
	if (bActive && !bReset && bAdvance && State.bStationary == bStationary
		&& TacticalFrame - Member.LastDecisionFrame < 3
		&& State.Facts.Alive == Squad.AliveCount && (Member.Focus == INDEX_NONE || Units.bAlive[Member.Focus]))
	{
		return;
	}
	if (bReset)
	{
		State = {};
		Member.Focus = INDEX_NONE;
	}
	State.bStationary = bStationary;
	if (bAdvance || bReset)
	{
		Member.LastDecisionFrame = TacticalFrame;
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
		const bool bContinue = !bReset && Agent.bAvoiding;
		Agent.bAvoiding = false;
		Agent.bDirty = true;
		if (!bActive)
		{
			Agent.LocalTarget = INDEX_NONE;
			continue;
		}
		const FVector2f Origin = Units.Pos2D[Unit];
		++Facts.Alive;
		Facts.Outside += Agent.Discipline.Limit > 0
			&& FVector2f::DistSquared(Origin, Agent.Slot) > FMath::Square(Agent.Discipline.FreeRadius);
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
		const float Radius = FMath::Max(FMath::Max(1250.0f, Profile.SafeDistance), Units.AttackRange[Unit] * 1.25f);
		Agent.LocalTarget = FindTacticalTarget(Unit, Origin, Radius, INDEX_NONE, false, Agent.LocalTarget);
		if (Agent.LocalTarget == INDEX_NONE)
		{
			continue;
		}
		++Facts.Targets;
		int32 Incoming = INDEX_NONE;
		float FirstImpact = MAX_flt;
		const float Danger = bContinue ? Profile.SafeDistance : Profile.AvoidDistance;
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
			// 仅距离缩短不能证明骑兵正冲向本成员。将运动射线投影到两圆盘的接触带，
			// 按预计抵达时间和稳定编号选择迎击对象，避免侧翼掠过时全军架枪。
			const float Time = IsCharging(Other)
				? WSFChargeThreat::TimeToContact(Delta, Units.Vel2D[Other], Units.Radius[Unit] + Units.Radius[Other])
				: MAX_flt;
			const bool bClosing = Time < MAX_flt;
			const bool bDanger = Danger > 0 && Distance <= FMath::Square(Danger);
			if ((!bClosing && !bMelee && !bDanger) || !ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other]))
			{
				continue;
			}
			Agent.bAvoiding |= bDanger;
			if (bClosing)
			{
				if (Time < FirstImpact || (Time == FirstImpact && Other < Incoming))
				{
					Incoming = Other;
					FirstImpact = Time;
				}
			}
			if (bMelee && (Distance < Nearest || (Distance == Nearest && Other < Contact)))
			{
				Contact = Other;
				Nearest = Distance;
			}
		}
		Agent.bIncoming = Incoming != INDEX_NONE;
		Agent.bAvoiding |= Profile.AvoidDistance > 0 && (Agent.bIncoming || Contact != INDEX_NONE);
		Facts.Avoiding += Agent.bAvoiding;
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
		if (Agent.bIncoming)
		{
			Agent.LocalTarget = Incoming;
		}

		// 射击窗口要求同一名成员同时具备目标、距离、射角和授权。遮挡与实际出手仍由战斗层复核。
		const int32 Target = Agent.LocalTarget;
		const auto& Grants = UnitCapabilities(Unit);
		if (Squad.TrajectoryType != EWSFProjectileTrajectory::None && Units.StaggerTimer[Unit] <= 0.0f
			&& Units.AttackCooldown[Unit] <= 0.0f && Grants.CanUseAll(EWSFCapability::Ranged | EWSFCapability::Turn)
			&& (Units.Vel2D[Unit].SizeSquared() <= 400.0f || Grants.CanUseAll(EWSFCapability::MovingFire)))
		{
			const auto Aim = Units.Pos2D[Target] - Origin;
			if (Aim.SizeSquared() <= FMath::Square(GetAttackRangeAgainst(Unit, Target)))
			{
				FVector2f Facing;
				WSFFloatMath::SinCosRad(Units.FacingRad[Unit], Facing.Y, Facing.X);
				Facts.Shooters += FVector2f::DotProduct(Facing, Aim.GetSafeNormal()) + 0.000001f >= Units.AttackArcCos[Unit];
			}
		}
	}
	const bool bChanged = bActive && State.Update(*Squad.BehaviorProfile, Squad.BaseCapabilities, TacticalFrame, bAdvance);
	State.SampleFrame = TacticalFrame;
	const bool bKeep = !bReset && !bChanged && Member.Focus == Focus;
	Member.Focus = Focus;
	State.SupportCount = 0;
	const auto* Stage = !bStationary && Focus != INDEX_NONE && State.StrategyIndex != INDEX_NONE
		? &Profile.Tactics[State.StrategyIndex]->Stages[State.StageIndex] : nullptr;
	const int32 Limit = Stage ? Stage->SupportLimit : 0;
	const float SupportRadius = Stage && Profile.Tactics[State.StrategyIndex]->Discipline.Limit > 0
		? Profile.Tactics[State.StrategyIndex]->Discipline.Limit : Profile.Discipline.Limit;
	const auto CanSupport = [&](const FWSFCapabilitySet& Grants)
	{
		if (!Grants.CanUseAll(EWSFCapability::Target | EWSFCapability::Move))
		{
			return false;
		}
		if (Stage->SupportCapabilities.IsEmpty())
		{
			return Grants.CanUseAll(EWSFCapability::Melee);
		}
		for (const FGameplayTag& Tag : Stage->SupportCapabilities)
		{
			if (!Grants.IsEnabled(Tag))
			{
				return false;
			}
		}
		return true;
	};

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
			&& !Agent.bRegrouping && CanSupport(UnitCapabilities(Unit))
			&& (SupportRadius == 0 || FVector2f::DistSquared(Agent.Slot, Units.Pos2D[Focus])
				<= FMath::Square(SupportRadius + Units.AttackRange[Unit] + Units.Radius[Unit] + Units.Radius[Focus])))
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

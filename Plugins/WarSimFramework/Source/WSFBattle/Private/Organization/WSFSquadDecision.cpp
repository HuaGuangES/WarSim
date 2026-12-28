// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Organization/WSFChargeThreat.h"

/**
 * @file WSFSquadDecision.cpp
 * @brief 一个军团只汇总一次敌情。先固定个人目标与接触事实，再分派支援，最后由单兵分别求值。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

float FWSFBattleSimulation::MeleeReach(int32 Unit) const
{
	const int32 Owner = Units.SquadIndex[Unit];
	if (Squads.IsValidIndex(Owner) && (Squads[Owner].bIsRouting
		|| Squads[Owner].bUnarmed || UnitTrajectory(Unit) != EWSFProjectileTrajectory::None
		|| (WeaponClocks.IsValidIndex(Unit) && WeaponClocks[Unit].ReadyAt > WeaponFrame)
		|| !UnitCapabilities(Unit).CanUseAll(EWSFCapability::Melee | EWSFCapability::Target)))
	{
		return 0.0f;
	}
	return Units.AttackRange[Unit];
}

float FWSFBattleSimulation::MaxMeleeReach() const
{
	float MaxReach = 0;
	for (int32 I = 0; I < Units.NumUnits; ++I)
	{
		if (Units.bAlive[I] && Units.AttackRange[I] > MaxReach)
		{
			MaxReach = FMath::Max(MaxReach, MeleeReach(I));
		}
	}
	return MaxReach;
}

// 接触武器以内外两圈之间的身体净距为准，重叠的圆盘也不能穿过短兵器的零下限。
bool FWSFBattleSimulation::InMeleeRange(int32 Unit, int32 Other, float DistanceSq, float Reach) const
{
	const float Contact = Units.Radius[Unit] + Units.Radius[Other];
	if (Reach <= 0 || DistanceSq > FMath::Square(Contact + Reach))
	{
		return false;
	}
	const auto* Mode = ActiveWeapon(Unit);
	return !Mode || Mode->MinimumRange <= 0 || DistanceSq >= FMath::Square(Contact + Mode->MinimumRange);
}

// 选武器时查询一次，实际发射前按推挤后的空间哈希复核。换靶不能绕开近身压力。
bool FWSFBattleSimulation::HasFiringSpace(int32 Unit, float MaxReach, const FWSFAttackMode* Mode)
{
	const auto* Profile = Squads[Units.SquadIndex[Unit]].BehaviorProfile.Get();
	if (Mode ? !Mode->bNeedsFiringSpace : !Profile || !Profile->bNeedsFiringSpace || Profile->AvoidDistance <= 0)
	{
		return true;
	}
	const auto Origin = Units.Pos2D[Unit];
	QueryNeighborScratch.Reset();
	SpatialHash.QueryOverlappingDiscs(Origin, Units.Radius[Unit] + MaxReach, Units.Pos2D, Units.Radius, QueryNeighborScratch, Unit);
	for (const int32 Other : QueryNeighborScratch)
	{
		if (Units.bAlive[Other] && Units.FactionId[Other] != Units.FactionId[Unit])
		{
			const float Reach = MeleeReach(Other);
			if (InMeleeRange(Other, Unit, FVector2f::DistSquared(Origin, Units.Pos2D[Other]), Reach)
				&& ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other]))
			{
				return false;
			}
		}
	}
	return true;
}

// 沿合力及两侧试探一个身位，避开静态阻挡，优先从同伴间的空隙脱离。
// 相同评分保留枚举靠前的方向。仅在每次战术采样时计算，最终位移仍由运动学和推挤处理。
void FWSFBattleSimulation::UpdateEscapeRoute(int32 Unit, FVector2f Away, float Clearance, bool bContinue, bool bAdvance)
{
	auto& Agent = TacticalUnits[Unit];
	const auto Origin = Units.Pos2D[Unit];
	// 仅剩安全距离的滞回时，优先保住已取得的空间，避免为凑足安全半径沿纪律边界横移。
	const float LimitRadius = Agent.Discipline.Limit;
	if (Agent.PressingEnemy == INDEX_NONE && !Agent.bIncoming && LimitRadius > 0
		&& FVector2f::DistSquared(Origin, Agent.Slot) >= FMath::Square(LimitRadius * 0.85f))
	{
		Agent.EscapeDirection = FVector2f::ZeroVector;
		return;
	}
	const bool bRetry = Agent.bPinned && bAdvance && TacticalFrame >= Agent.RetryEscapeFrame;
	if (!bContinue || bRetry || Clearance >= Agent.BestClearance + Units.Radius[Unit] * 0.5f)
	{
		Agent.BestClearance = Clearance;
		Agent.LastEscapeProgress = TacticalFrame;
		Agent.bPinned = false;
	}
	else if (bAdvance && !Agent.bPinned && (Agent.StalledFrames >= 9 || TacticalFrame - Agent.LastEscapeProgress >= 24))
	{
		// 敌人紧追时即使跑了很远也可能没有净收益。改为允许还击，威胁解除或间距改善后再次评估。
		Agent.bPinned = true;
		Agent.RetryEscapeFrame = TacticalFrame + 15;
	}

	const auto Back = Away.IsNearlyZero() ? (Origin - Units.Pos2D[Agent.LocalTarget]).GetSafeNormal() : Away.GetSafeNormal();
	const FVector2f Side(-Back.Y, Back.X);
	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetMovementBody(Unit, Costs);
	// 威胁聚合已完成。只收集可能挡住候选落点的近邻，避免每个方向重复遍历远射范围内的所有单位。
	QueryNeighborScratch.Reset();
	// 重试时会降低上一条路线的得分。若原本仍有向内退路，不能因这一轮降权就误认自己已经被围死。
	const bool bTrapped = bRetry && Agent.PressingEnemy != INDEX_NONE && Agent.EscapeDirection.IsNearlyZero();
	const float Radius = bTrapped
		? FMath::Max(Body.Radius * 3.0f, Clearance + 2.0f * Body.Radius) : Body.Radius * 3.0f;
	SpatialHash.QueryOverlappingDiscs(Origin, Radius, Units.Pos2D, Units.Radius, QueryNeighborScratch, Unit);
	float Best = -MAX_flt;
	FVector2f Chosen = FVector2f::ZeroVector;
	FVector2f EdgeExit = FVector2f::ZeroVector;
	float BestExit = -MAX_flt;
	for (const auto Direction : { Back, (Back + Side).GetSafeNormal(), (Back - Side).GetSafeNormal(), Side, -Side })
	{
		const auto Point = Origin + Direction * (Body.Radius * 2.0f);
		if (!ObstacleField.IsCorridorClear(BattleField, Origin, Point, Body))
		{
			continue;
		}
		// 保留接近边界时的预防性收束。受压者若沿斜向侧移一个身位仍在纪律圈内，
		// 且能拉开和最近近战威胁的间距，就不能只因有少量向外分量而否决整条退路。
		// 必须从起步就远离最近的威胁。只比终点距离会允许先贴近敌人再绕到另一侧，
		// 实际上下一轮决策前可能只能走出几厘米，导致越退越危险。
		const float Limit = Agent.Discipline.Limit;
		const auto Offset = Origin - Agent.Slot;
		const bool bEdge = Limit > 0 && Offset.SizeSquared() >= FMath::Square(Limit * 0.95f)
			&& FVector2f::DotProduct(Offset, Direction) > 0.0f;
		if (bEdge && (!bTrapped || !Chosen.IsNearlyZero()
			|| FVector2f::DistSquared(Point, Agent.Slot) > FMath::Square(Limit)
			|| FVector2f::DotProduct(Direction, Origin - Units.Pos2D[Agent.PressingEnemy]) <= 0.0f))
		{
			continue;
		}
		float Score = FVector2f::DotProduct(Direction, Back)
			+ (bRetry ? -0.75f : 0.25f) * FVector2f::DotProduct(Direction, Agent.EscapeDirection);
		for (const int32 Other : QueryNeighborScratch)
		{
			if (Units.bAlive[Other]
				&& FVector2f::DistSquared(Point, Units.Pos2D[Other]) < FMath::Square(Body.Radius + Units.Radius[Other]))
			{
				Score -= Units.FactionId[Other] == Units.FactionId[Unit] ? 0.8f : 2.0f;
			}
		}
		if (bEdge)
		{
			// 只有极少数边界重试需要看落点周围。用同一空间索引确认最近敌人的间距确有净增益。
			if (Score > BestExit && Score > -0.5f && !QueryNeighborScratch.ContainsByPredicate([&](int32 Other)
				{
					return Units.bAlive[Other] && Units.FactionId[Other] != Units.FactionId[Unit]
						&& FVector2f::DistSquared(Point, Units.Pos2D[Other]) <= FMath::Square(Clearance);
				}))
			{
				BestExit = Score;
				EdgeExit = Direction;
			}
		}
		else if (Score > Best && Score > -0.5f)
		{
			Best = Score;
			Chosen = Direction;
		}
	}
	Agent.EscapeDirection = Chosen.IsNearlyZero() ? EdgeExit : Chosen;
}

// 军团写回新目标之前冻结上轮请求。只记录当前仍可见、仍够得到友军的敌人。
// 压力大的一侧优先，同一敌人只占一项。无领袖的单军团同样可以自行组织掩护。
void FWSFBattleSimulation::CollectFireRequests(FTacticalGroup& Group)
{
	auto& Requests = Group.FireRequests;
	Requests.Reset();
	// 队形沿用主武器。收集掩护需求时须包含可切入远射的副武器，具体分派仍检查个人当前方式与授权。
	if (!Group.Members.ContainsByPredicate([this](const FTacticalSquad& M)
	{
		const auto& Squad = Squads[M.Index];
		return Squad.TrajectoryType != EWSFProjectileTrajectory::None
			|| Squad.AttackModes.ContainsByPredicate([](const FWSFAttackMode& Mode)
				{ return Mode.Trajectory != EWSFProjectileTrajectory::None; });
	}))
	{
		return;
	}
	for (const auto& Member : Group.Members)
	{
		if (Member.bSuspended || !Member.Tactic.Facts.Contacts)
		{
			continue;
		}
		for (const int32 Unit : Squads[Member.Index].MemberUnitIndices)
		{
			const auto& A = TacticalUnits[Unit];
			const int32 Enemy = A.PressingEnemy;
			if (!Units.bAlive[Unit] || Enemy == INDEX_NONE || !Units.bAlive[Enemy])
			{
				continue;
			}
			const int32 Owner = Units.SquadIndex[Enemy];
			const float Reach = MeleeReach(Enemy);
			if (Reach <= 0 || (Squads.IsValidIndex(Owner) ? !Squads[Owner].bVisibleToEnemy
				: !Heroes[Units.HeroRuntimeIndex[Enemy]].bVisibleToEnemy)
				|| !InMeleeRange(Enemy, Unit, FVector2f::DistSquared(Units.Pos2D[Unit], Units.Pos2D[Enemy]), Reach)
				|| !ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[Unit], Units.Pos2D[Enemy]))
			{
				continue;
			}
			const int32 Weight = A.PressureCount + (Unit == Group.Leader ? 1 : 0);
			int32 Weakest = 0;
			bool bFound = false;
			for (int32 I = 0; I < Requests.Num(); ++I)
			{
				if (Requests[I].Enemy == Enemy)
				{
					Requests[I].Weight = FMath::Max(Weight, Requests[I].Weight);
					bFound = true;
					break;
				}
				if (Requests[I].Weight < Requests[Weakest].Weight)
				{
					Weakest = I;
				}
			}
			if (!bFound && Requests.Num() < 4)
			{
				Requests.Add({Enemy, Weight, 0});
			}
			else if (!bFound && Weight > Requests[Weakest].Weight)
			{
				Requests[Weakest] = {Enemy, Weight, 0};
			}
		}
	}
}

/** 同一轮采样只保留前四处不同接触点。候选顺序来自成员名册，供本轮支援分配使用。 */
struct FWSFBattleSimulation::FSquadContactSample
{
	int32 Focus = INDEX_NONE;
	TArray<int32, TInlineAllocator<4>> Contacts;
};

void FWSFBattleSimulation::UpdateSquadDecision(FTacticalSquad& Member, FTacticalGroup& Group,
	bool bAdvance, bool bActive)
{
	const auto& Squad = Squads[Member.Index];
	auto& State = Member.Tactic;
	const int32 Leader = Units.bAlive.IsValidIndex(Group.Leader) && Units.bAlive[Group.Leader] ? Group.Leader : INDEX_NONE;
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
		&& State.Facts.Alive == Squad.AliveCount && (Member.Focus == INDEX_NONE || Units.bAlive[Member.Focus])
		&& (State.Facts.Situation.ObservedUnit == INDEX_NONE || Units.bAlive[State.Facts.Situation.ObservedUnit]))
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

	// 先采集全队同一时刻的事实，再切换策略并派遣支援，不让新任务倒过来影响本轮观察。
	FSquadContactSample Sample;
	SampleSquadContacts(Member, Group, bAdvance, bReset, Sample);
	const bool bChanged = bActive && State.Update(*Squad.BehaviorProfile, Squad.BaseCapabilities, TacticalFrame, bAdvance);
	State.SampleFrame = TacticalFrame;
	const bool bResetMemory = bReset || bChanged;
	const bool bKeep = !bResetMemory && Member.Focus == Sample.Focus;
	Member.Focus = Sample.Focus;
	AssignSquadSupport(Member, Sample.Contacts, bStationary, bResetMemory, bKeep);
}

void FWSFBattleSimulation::SampleSquadContacts(FTacticalSquad& Member, FTacticalGroup& Group,
	bool bAdvance, bool bReset, FSquadContactSample& Sample)
{
	const auto& Squad = Squads[Member.Index];
	const auto& Profile = *Squad.BehaviorProfile;
	const int32 Leader = Member.LastLeader;
	const bool bActive = !Member.bSuspended;
	auto& Facts = Member.Tactic.Facts;
	// 军团观察同一批单位，近战能力由当前武器、换装、授权和溃退状态共同决定。
	// 这些输入在本轮观察期间不变。按需在第一次采样时生成，跳过采样的帧不扫描全军。
	if (bActive && DecisionMeleeReach.IsEmpty())
	{
		DecisionMeleeReach.SetNumUninitialized(Units.NumUnits, EAllowShrinking::No);
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			DecisionMeleeReach[I] = Units.bAlive[I] ? MeleeReach(I) : 0.f;
		}
	}
	const auto PreviousSight = Facts.Situation;
	Facts = {};
	const float Search = FMath::Max3(1250.0f, Profile.SafeDistance, FMath::Max(Squad.SoldierDefaults.AttackRange, Squad.MaxWeaponRange) * 1.25f);
	Facts.Situation.DetectionDistance = Profile.DetectionDistance > 0 ? Profile.DetectionDistance
		: FMath::Max(Search, Profile.EngagementDistance);
	Facts.Situation.EngagementDistance = Profile.EngagementDistance > 0 ? Profile.EngagementDistance
		: Facts.Situation.DetectionDistance;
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

	int32& Focus = Sample.Focus;
	auto& Contacts = Sample.Contacts;
	float Best = MAX_flt;
	FVector2f Pressure = FVector2f::ZeroVector;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Unit])
		{
			continue;
		}
		auto& Agent = TacticalUnits[Unit];
		Agent.bContact = Agent.bIncoming = false;
		Agent.PressingEnemy = INDEX_NONE;
		Agent.PressureCount = 0;
		Agent.CoverTarget = INDEX_NONE;
		const bool bContinue = !bReset && Agent.bAvoiding;
		Agent.bAvoiding = false;
		if (!bContinue)
		{
			Agent.EscapeDirection = FVector2f::ZeroVector;
			Agent.bPinned = false;
		}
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
		// 近身自卫不因人为缩短警戒距离失效。整队观察仍严格受感知上限约束。
		const float Radius = FMath::Max(Facts.Situation.DetectionDistance, FMath::Max(Search, Units.AttackRange[Unit] * 1.25f));
		Agent.LocalTarget = FindTacticalTarget(Unit, Origin, Radius, INDEX_NONE, false, Agent.LocalTarget);
		if (Agent.LocalTarget == INDEX_NONE)
		{
			continue;
		}
		int32 Incoming = INDEX_NONE;
		float FirstImpact = MAX_flt;
		const float Danger = bContinue ? Profile.SafeDistance : Profile.AvoidDistance;
		FVector2f Away = FVector2f::ZeroVector;
		float Clearance = MAX_flt;
		int32 Contact = INDEX_NONE;
		const float OwnReach = DecisionMeleeReach[Unit];
		float ClosestThreat = MAX_flt;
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
			const float EnemyReach = DecisionMeleeReach[Other];
			const bool bPressed = InMeleeRange(Other, Unit, Distance, EnemyReach);
			const bool bMelee = bPressed || InMeleeRange(Unit, Other, Distance, OwnReach);
			// 仅距离缩短不能证明骑兵正冲向本成员。将运动射线投影到两圆盘的接触带，
			// 按预计抵达时间和稳定编号选择迎击对象，避免侧翼掠过时全军架枪。
			const float Time = IsCharging(Other)
				? WSFChargeThreat::TimeToContact(Delta, Units.Vel2D[Other], Units.Radius[Unit] + Units.Radius[Other])
				: MAX_flt;
			const bool bClosing = Time < MAX_flt;
			// 沿敌人当前闭合方向预留反应时间。预测不能扩大到安全圈以外，横穿或远离者不提前触发。
			if (!bClosing && !bMelee && (Danger <= 0 || Distance > FMath::Square(Profile.SafeDistance)))
			{
				continue;
			}
			const float Gap = FMath::Sqrt(Distance);
			const float Closing = FVector2f::DotProduct(Units.Vel2D[Unit] - Units.Vel2D[Other], Delta) / FMath::Max(1.0f, Gap);
			const bool bDanger = EnemyReach > 0 && Danger > 0 && Gap <= Profile.SafeDistance
				&& Gap <= Danger + FMath::Max(0.0f, Closing) * 0.4f;
			if ((!bClosing && !bMelee && !bDanger) || !ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other])
				|| (!bMelee && !HasUnitSight(Unit, Other)))
			{
				continue;
			}
			Agent.bAvoiding |= bDanger;
			if (bPressed)
			{
				++Agent.PressureCount;
				if (Distance < ClosestThreat || (Distance == ClosestThreat && Other < Agent.PressingEnemy))
				{
					Agent.PressingEnemy = Other;
					ClosestThreat = Distance;
				}
			}
			if (Profile.AvoidDistance > 0)
			{
				// 近处威胁权重大。整体撤离按人员实际重心判断，避免领袖在队首时把前方来敌误判成背袭。
				const float Weight = 1.0f / FMath::Max(1.0f, FMath::Max(Gap, Units.Radius[Unit]));
				Away -= Delta * (Weight * Weight);
				Pressure += (Squad.AnchorPos2D - Units.Pos2D[Other]).GetSafeNormal() * Weight;
				Clearance = FMath::Min(Clearance, Gap);
			}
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
		Agent.bAvoiding |= Profile.AvoidDistance > 0 && (Agent.bIncoming || Agent.PressingEnemy != INDEX_NONE);
		Facts.Avoiding += Agent.bAvoiding;
		Facts.Incoming += Agent.bIncoming;
		if (Contact != INDEX_NONE)
		{
			++Facts.Contacts;
			if (Contacts.Num() < 4)
			{
				Contacts.AddUnique(Contact);
			}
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
		if (Agent.bAvoiding)
		{
			UpdateEscapeRoute(Unit, Away, Clearance, bContinue, bAdvance);
		}

		// 射击窗口要求同一名成员同时具备目标、距离、射角、视线和授权。移动后的实际出手由战斗层复核。
		const auto& Grants = UnitCapabilities(Unit);
		// 安全成员可以原地转火。用预计可投入人数摊薄重复投入，续瞄有小幅优势。
		// 选敌不授予移动或射击，具体动作仍由阶段规则裁决。
		if (!Agent.bAvoiding && !Agent.bContact && !Agent.bIncoming
			&& UnitTrajectory(Unit) != EWSFProjectileTrajectory::None && !Group.FireRequests.IsEmpty()
			&& Grants.CanUseAll(EWSFCapability::Ranged | EWSFCapability::Turn))
		{
			float Priority = 0;
			FTacticalGroup::FFireRequest* Chosen = nullptr;
			for (auto& Request : Group.FireRequests)
			{
				const int32 Enemy = Request.Enemy;
				const float Range = GetAttackRangeAgainst(Unit, Enemy);
				const float DistSq = FVector2f::DistSquared(Origin, Units.Pos2D[Enemy]);
				const auto* Weapon = ActiveWeapon(Unit);
				if (Range <= 0 || DistSq > FMath::Square(Range) || (Weapon && DistSq < FMath::Square(Weapon->MinimumRange)))
				{
					continue;
				}
				const float Score = Request.Weight * (Agent.Target == Enemy ? 1.15f : 1.0f)
					/ ((1 + Request.Reserved) * (1 + DistSq / FMath::Square(Range)));
				if ((Score > Priority || (Score == Priority && Chosen && Enemy < Chosen->Enemy)) && HasUnitSight(Unit, Enemy))
				{
					Chosen = &Request;
					Priority = Score;
				}
			}
			if (Chosen)
			{
				Agent.CoverTarget = Chosen->Enemy;
#if WITH_DEV_AUTOMATION_TESTS
				++TestProbe.CoverAssignments;
#endif
				++Chosen->Reserved;
			}
		}
	}
	Member.EscapeDirection = Pressure.GetSafeNormal();
	if (bActive)
	{
		ResolveSquadSight(Member, FVector2f(Cos, Sin), PreviousSight);
		ResolveEngagement(Member, PreviousSight);
	}
}

void FWSFBattleSimulation::AssignSquadSupport(FTacticalSquad& Member, TConstArrayView<int32> Contacts,
	bool bStationary, bool bResetMemory, bool bKeep)
{
	const auto& Squad = Squads[Member.Index];
	const auto& Profile = *Squad.BehaviorProfile;
	const int32 Leader = Member.LastLeader;
	auto& State = Member.Tactic;
	State.SupportCount = 0;
	const auto* Stage = !bStationary && Member.Focus != INDEX_NONE && State.StrategyIndex != INDEX_NONE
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

	// 每名候选只保留一个可达的接触点。不同缺口共享阶段人数上限，避免把所有援军派向同一人。
	struct FCandidate
	{
		int32 Unit;
		int32 Enemy;
		float Cost;
	};
	TArray<FCandidate, TInlineAllocator<32>> Candidates;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		auto& Agent = TacticalUnits[Unit];
		const bool bAssigned = Agent.bSupporting;
		int32 Selected = INDEX_NONE;
		float Cost = MAX_flt;
		if (Limit > 0 && Unit != Leader && Units.bAlive[Unit] && !Agent.bContact && !Agent.bIncoming
			&& Units.StaggerTimer[Unit] <= 0.0f && !Agent.bRegrouping && CanSupport(UnitCapabilities(Unit)))
		{
			for (const int32 Enemy : Contacts)
			{
				if (SupportRadius > 0 && FVector2f::DistSquared(Agent.Slot, Units.Pos2D[Enemy])
					> FMath::Square(SupportRadius + Units.AttackRange[Unit] + Units.Radius[Unit] + Units.Radius[Enemy]))
				{
					continue;
				}
				const bool bResume = bKeep && bAssigned && Agent.SupportTarget == Enemy;
				if (bResume && Agent.StalledFrames >= 15)
				{
					continue;
				}
				const float Value = bResume ? -1.0f : FVector2f::DistSquared(Units.Pos2D[Unit], Units.Pos2D[Enemy]);
				if (Value < Cost || (Value == Cost && Enemy < Selected))
				{
					Selected = Enemy;
					Cost = Value;
				}
			}
		}
		if (Selected != INDEX_NONE)
		{
			Candidates.Add({ Unit, Selected, Cost });
		}
		else
		{
			Agent.bSupporting = false;
		}
		if (bResetMemory || (bAssigned && !Agent.bSupporting))
		{
			Agent.Memory = {};
		}
	}
	Candidates.Sort([](const FCandidate& A, const FCandidate& B)
	{
		return A.Cost == B.Cost ? A.Unit < B.Unit : A.Cost < B.Cost;
	});
	State.SupportCount = FMath::Min(Limit, Candidates.Num());
	// 先覆盖不同的可达缺口，再用剩余名额补足最近的接战点。
	TArray<int32, TInlineAllocator<4>> Covered;
	for (int32 I = 0; I < State.SupportCount && Covered.Num() < Contacts.Num(); ++I)
	{
		int32 Next = I;
		while (Next < Candidates.Num() && Covered.Contains(Candidates[Next].Enemy))
		{
			++Next;
		}
		if (Next == Candidates.Num())
		{
			break;
		}
		Covered.Add(Candidates[Next].Enemy);
		for (; Next > I; --Next)
		{
			Candidates.Swap(Next, Next - 1);
		}
	}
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
		if (!bKeep || !Agent.bSupporting || Agent.SupportTarget != Candidates[I].Enemy)
		{
			Agent.Memory = {};
		}
		Agent.bSupporting = true;
		Agent.SupportTarget = Candidates[I].Enemy;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

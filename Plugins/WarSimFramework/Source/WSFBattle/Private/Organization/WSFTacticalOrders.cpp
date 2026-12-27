// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Simulation/WSFBattleSimulationInternal.h"

/**
 * @file WSFTacticalOrders.cpp
 * @brief 每步更新领袖参考系、外层军团位置和成员槽位。行为规则分帧求值，移动只修改期望方向，
 *        所有主动位移最终都由同一套地表、坡度、障碍扫掠与双向推挤求解。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::RebuildTacticalSlots(FWSFSquadRuntime& Squad)
{
	const auto& Group = TacticalGroups[Squad.TacticalGroup];
	const auto* Binding = FindGroupMember(Squad.SquadId);
	int32 Next = 0;
	int32 LeaderSlot = INDEX_NONE;
	int32 OldCenter = INDEX_NONE;
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (Group.Leader == Unit)
		{
			OldCenter = Units.SlotIndexInSquad[Unit];
			LeaderSlot = Units.bAlive[Unit] ? Next : INDEX_NONE;
		}
		Next += Units.bAlive[Unit] != 0;
		TacticalUnits[Unit].bDirty = true;
	}
	// 原点插入位置随存活名册变化。先保留仍然有效的随员槽次序，再按名册让溢出者填空。
	// 两趟线性扫描，只在人数变化时运行。领袖刚刚阵亡时也要先从旧次序中扣掉原点。
	TArray<uint8, TInlineAllocator<64>> Occupied;
	Occupied.SetNumZeroed(Next);
	if (LeaderSlot != INDEX_NONE)
	{
		Occupied[LeaderSlot] = 1;
	}
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		auto& Slot = Units.SlotIndexInSquad[Unit];
		if (!Units.bAlive[Unit] || Unit == Group.Leader)
		{
			Slot = Units.bAlive[Unit] ? LeaderSlot : INDEX_NONE;
			continue;
		}
		const int32 Rank = Slot - int32(OldCenter != INDEX_NONE && Slot > OldCenter);
		const int32 Desired = Rank + int32(LeaderSlot != INDEX_NONE && Rank >= LeaderSlot);
		Slot = INDEX_NONE;
		if (Occupied.IsValidIndex(Desired) && !Occupied[Desired])
		{
			Slot = Desired;
			Occupied[Slot] = 1;
		}
	}
	int32 Free = 0;
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[Unit] && Units.SlotIndexInSquad[Unit] == INDEX_NONE)
		{
			while (Occupied[Free])
			{
				++Free;
			}
			Units.SlotIndexInSquad[Unit] = Free++;
		}
	}
	Squad.AliveCount = Next;
	if (Next == 0)
	{
		Squad.LocalSlotOffsets.Reset();
	}
	else if (!Binding->Formation->BuildSlots(Next, LeaderSlot, Squad.LocalSlotOffsets, Units.Radius[Squad.MemberUnitIndices[0]]))
	{
		// 仅防御运行中资产被外部热改或自定义位置不足。保持槽号有效，不能让减员后的成员访问旧数组。
		Squad.RebuildFormationSlots();
	}
}

bool FWSFBattleSimulation::HasEnemyContact(FWSFSquadId Id, float Distance)
{
	if (bInFixedTick || bDispatchingSkill || !FMath::IsFinite(Distance) || Distance <= 0.0f)
	{
		return false;
	}
	const auto* Squad = Squads.FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
	return Squad && Squad->MemberUnitIndices.ContainsByPredicate([&](int32 Index)
	{
		return Units.bAlive[Index] && FindTacticalTarget(Index, Units.Pos2D[Index], Distance, INDEX_NONE, true) != INDEX_NONE;
	});
}

int32 FWSFBattleSimulation::FindTacticalTarget(int32 Index, FVector2f Origin, float Range, int32 Protect, bool bCheckContact, int32 Previous, bool bTargetOnly)
{
	int32 Best = INDEX_NONE;
	float BestDistance = MAX_FLT;
	bool bAttacking = false;
	// 近战部队仍可依阵营情报绕墙接近。远射部队和可切换远射的成员要用自己的观察位置选靶。
	const int32 Owner = Units.SquadIndex[Index];
	const bool bNeedsSight = !bCheckContact && Squads.IsValidIndex(Owner)
		&& (Squads[Owner].TrajectoryType != EWSFProjectileTrajectory::None
			|| Squads[Owner].AttackModes.ContainsByPredicate([](const FWSFAttackMode& Mode)
				{ return Mode.Trajectory != EWSFProjectileTrajectory::None; }));
	// 普通索敌按距离决胜。上次的目标仍合法时，比它更远的候选不可能胜出。
	// 只缩小宽相范围，包含旧目标本身和所有同距者。护卫优先级、接触试探仍查询整个圆。
	float QueryRange = Range;
	bool bSightVerified = false;
	// 队伍观察还会读取完整邻域聚合接触与压力，只有独占结果的个人查询才允许裁剪。
	if (bTargetOnly && !bCheckContact && Protect == INDEX_NONE && Units.bAlive.IsValidIndex(Previous)
		&& Units.bAlive[Previous] && Units.FactionId[Previous] != Units.FactionId[Index])
	{
		const int32 OldSquad = Units.SquadIndex[Previous];
		const bool bVisible = Squads.IsValidIndex(OldSquad) ? Squads[OldSquad].bVisibleToEnemy
			: Heroes[Units.HeroRuntimeIndex[Previous]].bVisibleToEnemy;
		const float Upper = FVector2f::Distance(Origin, Units.Pos2D[Previous]) + 1.0f;
		if (bVisible && Upper < Range && (!bNeedsSight || HasUnitSight(Index, Previous)))
		{
			QueryRange = Upper;
			bSightVerified = bNeedsSight;
		}
	}
	QueryNeighborScratch.Reset();
#if WITH_DEV_AUTOMATION_TESTS
	const int32 OldCapacity = QueryNeighborScratch.Max();
#endif
	SpatialHash.QueryRadius(Origin, QueryRange, Units.Pos2D, QueryNeighborScratch, Index);
	// 旧目标还须真实存在于本轮索引中。若桶已失效或坐标边界发生舍入，重新走完整查询。
	if (QueryRange < Range && !QueryNeighborScratch.Contains(Previous))
	{
		QueryNeighborScratch.Reset();
		SpatialHash.QueryRadius(Origin, Range, Units.Pos2D, QueryNeighborScratch, Index);
	}
#if WITH_DEV_AUTOMATION_TESTS
	TestProbe.NeighborVisits += QueryNeighborScratch.Num();
	TestProbe.ScratchGrowth += QueryNeighborScratch.Max() > OldCapacity;
#endif
	// 先复核和上次相同的候选，为其余人提供距离上界。在过门时同一侧往往有几十名较远成员，
	// 不能按分桶顺序越找越近、逐人验射线。仍按原始优先级、距离和编号比较，邻居数组保留原序。
	const bool bSeed = bNeedsSight && Previous != INDEX_NONE && QueryNeighborScratch.Contains(Previous);
	for (int32 Slot = bSeed ? -1 : 0; Slot < QueryNeighborScratch.Num(); ++Slot)
	{
		const int32 Other = Slot < 0 ? Previous : QueryNeighborScratch[Slot];
		if (Slot >= 0 && bSeed && Other == Previous)
		{
			continue;
		}
		if (!Units.bAlive[Other] || Units.FactionId[Index] == Units.FactionId[Other])
		{
			continue;
		}
		const int32 Squad = Units.SquadIndex[Other];
		if (Squads.IsValidIndex(Squad) ? !Squads[Squad].bVisibleToEnemy : !Heroes[Units.HeroRuntimeIndex[Other]].bVisibleToEnemy)
		{
			continue;
		}
		// 主动接敌必须排除隔墙目标。普通索敌仍允许选取需要绕行或可以抛射的敌人。
		if (bCheckContact)
		{
			if (ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other]))
			{
				return Other;
			}
			continue;
		}
		// 保留仍可见且仍在搜索范围内的旧目标。只有新目标明显更近时才换敌，防止两侧的微小推挤反复改变朝向。
		const float DistSq = FVector2f::DistSquared(Origin, Units.Pos2D[Other]);
		float Distance = DistSq;
		if (Other == Previous)
		{
			Distance = FMath::Square(FMath::Max(0.0f, FMath::Sqrt(Distance) - Units.Radius[Index]));
		}
		const bool bAttacksLeader = Protect != INDEX_NONE && Units.LastTargetUnitIndex[Other] == Protect;
		if (bAttacksLeader != bAttacking ? bAttacksLeader
			: Distance < BestDistance || (Distance == BestDistance && Other < Best))
		{
			// 只有能替代当前目标的候选才需要精确射线。已经贴身的敌人仍可使人感知到近战压力，
			// 但这类感知不能授权隔烟发射，出手时还要用移动后的坐标复核视线。
			if (bNeedsSight && !(Other == Previous && bSightVerified) && !HasUnitSight(Index, Other)
				&& ((!InMeleeRange(Other, Index, DistSq, MeleeReach(Other))
					&& !InMeleeRange(Index, Other, DistSq, MeleeReach(Index)))
					|| !ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other])))
			{
				continue;
			}
			Best = Other;
			BestDistance = Distance;
			bAttacking = bAttacksLeader;
		}
	}
	return Best;
}

void FWSFBattleSimulation::EvaluateTactics(int32 Index, const FTacticalSquad& Member, const FTacticalGroup& Group, bool bCombat)
{
	auto& Agent = TacticalUnits[Index];
	const auto& Squad = Squads[Member.Index];
	const auto& Capabilities = UnitCapabilities(Index);
	const FVector2f Position = Units.Pos2D[Index];
	const bool bTargeting = bCombat && Capabilities.CanUseAll(EWSFCapability::Target);
	int32 Threat = bTargeting ? Group.Threat : INDEX_NONE;
	if (Threat != INDEX_NONE && UnitTrajectory(Index) != EWSFProjectileTrajectory::None && !HasUnitSight(Index, Threat))
	{
		Threat = INDEX_NONE;
	}
	const bool bShared = !Member.bSuspended && !Squad.BehaviorProfile->Tactics.IsEmpty();
	const auto& Sight = Member.Tactic.Facts.Situation;
	const bool bLocal = Agent.bContact || Agent.bIncoming || Agent.bAvoiding || Agent.bSupporting || Agent.CoverTarget != INDEX_NONE;
	const bool bLimit = Squad.BehaviorProfile->DetectionDistance > 0 || Squad.BehaviorProfile->EngagementDistance > 0;
	const bool bTeam = bShared && (Squad.BehaviorProfile->Discipline.Limit > 0 || bLimit)
		&& !bLocal && CurrentPhase == EWSFBattlePhase::CombatActive;
	Agent.AssignedEnemy = INDEX_NONE;
	Agent.LineDirection = FVector2f::ZeroVector;
	int32 Target = INDEX_NONE;
	if (bTargeting)
	{
		Target = bShared ? (Agent.bSupporting ? Agent.SupportTarget
			: Agent.CoverTarget != INDEX_NONE ? Agent.CoverTarget : Agent.LocalTarget)
			: FindTacticalTarget(Index, Position, FMath::Max(1250.0f, FMath::Max(Units.AttackRange[Index], Squad.MaxWeaponRange) * 1.25f),
				INDEX_NONE, false, Agent.Target, /*bTargetOnly=*/true);
		// 先接受明确的护卫、自卫与掩护任务。其余成员沿用本次军团采样时已经核实过的目标。
		if (bTeam)
		{
			Target = Agent.LineTarget;
			if (Sight.ObservedUnit != INDEX_NONE && Units.bAlive[Sight.ObservedUnit])
			{
				Agent.AssignedEnemy = TacticalEnemyKey(Sight.ObservedUnit);
			}
		}
		if (Target != INDEX_NONE && !Units.bAlive[Target])
		{
			Target = INDEX_NONE;
		}
	}

	FWSFBehaviorContext Context;
	Context.Frame = TacticalFrame;
	Context.StrategyIndex = Member.Tactic.StrategyIndex;
	Context.StageIndex = Member.Tactic.StageIndex;
	Context.bSupporting = Agent.bSupporting;
	Context.bInContact = Agent.bContact;
	Context.bSquadInContact = Member.Tactic.Facts.Contacts > 0;
	Context.bIncoming = Agent.bIncoming;
	Context.bAvoiding = Agent.bAvoiding;
	Context.Extensions = &BehaviorExtensions;
	Context.bCombat = bCombat;
	Context.Leader = Agent.Leader;
	Context.bLeaderSelf = Group.Leader == Index;
	Context.bRouting = Squad.bIsRouting;
	Context.bTarget = Target != INDEX_NONE;
	Context.bThreat = Threat != INDEX_NONE;
	Context.bReady = Units.AttackCooldown[Index] <= 0.0f && Units.StaggerTimer[Index] <= 0.0f;
	Context.bRanged = UnitTrajectory(Index) != EWSFProjectileTrajectory::None;
	if (const auto* Mode = ActiveWeapon(Index))
	{
		Context.MinimumRange = Mode->MinimumRange;
		Context.bReady &= !WeaponClocks.IsValidIndex(Index) || WeaponClocks[Index].ReadyAt <= WeaponFrame;
	}
	Context.HealthRatio = Units.Health[Index] / FMath::Max(1.0f, Units.MaxHealth[Index]);
	Context.MoraleRatio = Squad.CurrentMorale / FMath::Max(1.0f, Squad.MaxMorale);
	Context.SlotDistance = (Agent.Slot - Position).Size();
	Context.LeaderDistance = Group.Leader == INDEX_NONE ? 0.0f : (Units.Pos2D[Group.Leader] - Position).Size();
	Context.AttackRange = Units.AttackRange[Index];
	if (Squad.TroopCategoryTag.IsValid())
	{
		Context.Tags.AddTag(Squad.TroopCategoryTag);
	}
	if (Squad.bIsRouting)
	{
		Context.Tags.AddTag(WSFTags::State::Routing);
	}
	if (Squad.bIsBracing)
	{
		Context.Tags.AddTag(WSFTags::State::Braced);
	}
	// 近战射程从两圆盘边缘计，远程按中心距并随高差和风变化，避免贴身后仍停留在举盾条件。
	const auto DistanceTo = [&](int32 Other)
	{
		const float Distance = (Position - Units.Pos2D[Other]).Size();
		return Context.bRanged ? Distance : FMath::Max(0.0f, Distance - Units.Radius[Index] - Units.Radius[Other]);
	};
	if (Context.bTarget)
	{
		Context.TargetDistance = DistanceTo(Target);
		Context.AttackRange = GetAttackRangeAgainst(Index, Target);
		if (Context.bRanged && Context.TargetDistance <= Context.AttackRange)
		{
			const FVector2f Back = (Position - Units.Pos2D[Target]).GetSafeNormal();
			FWSFNavTerrainCostProfile Costs;
			const auto Body = GetMovementBody(Index, Costs);
			Context.bRetreatBlocked = Agent.bAvoiding
				? Agent.bPinned || Agent.EscapeDirection.IsNearlyZero()
				: Back.IsNearlyZero() || !ObstacleField.IsCorridorClear(
					BattleField, Position, Position + Back * (2.0f * Body.Radius), Body);
		}
	}
	if (Context.bThreat)
	{
		Context.ThreatDistance = DistanceTo(Threat);
		Context.bLeaderInMelee = Group.bLeaderInMelee;
	}
	Context.ThreatRange = Context.bThreat ? GetAttackRangeAgainst(Index, Threat) : Context.AttackRange;
	Context.bTargetCharging = Context.bTarget && Units.AnimState[Target] == EWSFUnitAnimState::Charge;
	Context.bThreatCharging = Context.bThreat && Units.AnimState[Threat] == EWSFUnitAnimState::Charge;
	Agent.Intent = Squad.BehaviorProfile->Evaluate(Context, Capabilities, Agent.Memory);
	if (bTeam)
	{
		auto& Intent = Agent.Intent;
		const auto Cmd = GetFactionMacroCommand(Squad.FactionId);
		const bool bAdvanceLine = Cmd == EWSFMacroCommandType::AdvanceAndEngage || Cmd == EWSFMacroCommandType::AllOutCharge;
		const bool bDefensive = Intent.Attack == EWSFBehaviorAttack::Brace || Intent.Attack == EWSFBehaviorAttack::Shield;
		const bool bMove = bAdvanceLine && Squad.BehaviorProfile->Discipline.Limit > 0
			&& Capabilities.CanUseAll(EWSFCapability::Move) && !bDefensive;
		const bool bKnown = Sight.ObservedUnit != INDEX_NONE && Units.bAlive[Sight.ObservedUnit];
		if (Intent.bPreferThreat)
		{
			Agent.AssignedEnemy = INDEX_NONE;
		}
		// 守位和进军只约束移动。阶段没有授权攻击时，即使已经进入射程，也绝不打开攻击通道。
		if (bLimit && (!bKnown || Sight.Distance > Sight.EngagementDistance) && !bDefensive && !Intent.bPreferThreat)
		{
			Intent.Attack = EWSFBehaviorAttack::None;
			if (Squad.BehaviorProfile->Discipline.Limit <= 0 && Intent.Move == EWSFBehaviorMove::Default)
			{
				// 没有移动纪律的守点资产失去瞄准目标时，不能让空规则回退为自主行军。
				Intent.Move = EWSFBehaviorMove::Hold;
			}
			else if (Intent.Move == EWSFBehaviorMove::Charge || Intent.Move == EWSFBehaviorMove::Approach)
			{
				Intent.Move = bAdvanceLine ? EWSFBehaviorMove::Default : EWSFBehaviorMove::Hold;
			}
		}
		const auto& Facts = Member.Tactic.Facts;
		const bool bFollow = Group.Leader != INDEX_NONE && Units.bAlive[Group.Leader] && Group.Leader != Index;
		const bool bMayAdvance = bMove && !Facts.Avoiding && !Intent.bPreferThreat && Intent.Move != EWSFBehaviorMove::Withdraw;
		// 战术阶段的兜底守位不能盖过正在执行的推进令。前哨刚发现敌人、尚不足以改变全队方向时，
		// 仍沿原军令行进，不按少数人的目标转向。接战后失去观察则必须先重整，不能借此重置追击距离。
		const bool bScouting = Sight.Action == EWSFSquadAction::Close && Sight.Observers * 2 < Facts.Alive
			&& !Sight.Coverage;
		const bool bExplicit = Squad.FactionId == LeftFactionId ? bLeftCommandIssued : bRightCommandIssued;
		if (bExplicit && bMayAdvance && !Member.bEngaged && !Facts.Contacts && !Facts.Incoming
			&& (Sight.Action == EWSFSquadAction::March || Sight.Action == EWSFSquadAction::Watch || bScouting))
		{
			Intent.Move = bFollow ? (Capabilities.CanUseAll(EWSFCapability::Follow)
				? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold) : EWSFBehaviorMove::Default;
			if (Context.bLeaderSelf)
			{
				// 宏观目标是全队重心的前导点。纵深队形的领袖可能早就在该点前方，
				// 直接把它当领袖的个人槽位会让领袖后退、随员追随、重心再后退。
				// 只借用军令给出的行军方向，阵型仍随领袖的实际位置移动。
				Agent.LineDirection = (Squad.TargetAnchorPos2D - Squad.AnchorPos2D).GetSafeNormal();
				Intent.Move = Agent.LineDirection.IsNearlyZero() ? EWSFBehaviorMove::Hold : EWSFBehaviorMove::Approach;
			}
		}
		else if (bMayAdvance && Sight.Action == EWSFSquadAction::Regroup)
		{
			// 仅重整移动通道，受到贴身威胁、已获支援任务和执行强制行军者在上层仲裁。
			Intent.Move = Capabilities.CanUseAll(EWSFCapability::Follow) ? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold;
		}
		else if (bKnown && bMayAdvance && Intent.Move != EWSFBehaviorMove::Charge)
		{
			const bool bOut = Sight.Action == EWSFSquadAction::Close || Sight.Action == EWSFSquadAction::Deploy;
			const bool bStand = Sight.Action == EWSFSquadAction::Engage && Sight.bFireLine && Context.bRanged;
			if (bStand && Intent.Move != EWSFBehaviorMove::Slot)
			{
				Intent.Move = EWSFBehaviorMove::Hold;
			}
			else if (Sight.Action == EWSFSquadAction::Withdraw && Sight.InsideMinimum > 0 && Context.bRanged && Context.bTarget)
			{
				Intent.Move = EWSFBehaviorMove::Withdraw;
			}
			else if (Sight.Action == EWSFSquadAction::Watch)
			{
				// 未发起战斗前只允许原军令的行进，不让单兵自行离阵追击。
				Intent.Move = bFollow ? (Capabilities.CanUseAll(EWSFCapability::Follow)
					? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold) : EWSFBehaviorMove::Default;
			}
			else if (Sight.Action == EWSFSquadAction::Pursue && !Member.Tactic.Facts.Avoiding
				&& Sight.Observers * 2 >= Member.Tactic.Facts.Alive && !Member.Tactic.Facts.Contacts)
			{
				// 阵心只按集体确认的方向移动。已掉队者先跟上，不允许单个前哨透支整支队伍的距离。
				Intent.Move = Capabilities.CanUseAll(EWSFCapability::Follow) ? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold;
			}
			else if (bOut && Sight.Available > 0 && !Member.bEngaged && !Member.Tactic.Facts.Avoiding
				&& !Member.Tactic.Facts.Contacts && !Member.Tactic.Facts.Incoming
				&& Sight.Observers * 2 >= Member.Tactic.Facts.Alive
				&& !(Sight.bFireLine && Sight.Coverage && Member.Tactic.Facts.Shooters > 0))
			{
				// 全队沿同一方向接近。编组随员按槽位跟随，独立队只在通路受阻时才用局部寻路。
				if (bFollow)
				{
					Intent.Move = Capabilities.CanUseAll(EWSFCapability::Follow) ? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold;
				}
				else
				{
					Agent.LineDirection = (Sight.Position - Squad.AnchorPos2D).GetSafeNormal();
					Intent.Move = EWSFBehaviorMove::Approach;
				}
			}
		}
	}
	const int32 NextTarget = Agent.Intent.bPreferThreat ? Threat : Target;
	if (Agent.Target != NextTarget)
	{
		// 旧敌人的绕行路点不能带到新目标上，助跑和近战状态则由实际接触决定。
		Agent.Approach.Reset();
		Agent.NextPlan = 0;
		Agent.Target = NextTarget;
		Agent.StalledFrames = 0;
	}

	// 条件可能按领袖威胁而非最近敌人求值。快照必须和命中的规则使用同一参考对象与量纲。
	Agent.DecisionFrame = Context.Frame;
	Agent.SlotDistance = Context.SlotDistance;
	Agent.AttackRange = Agent.Intent.bPreferThreat ? Context.ThreatRange : Context.AttackRange;
	Agent.TargetDistance = Agent.Target == INDEX_NONE ? -1.0f
		: Agent.Intent.bPreferThreat ? Context.ThreatDistance : Context.TargetDistance;
	Agent.bDirty = false;
	Agent.bCombat = bCombat;
}

void FWSFBattleSimulation::PrepareMeleeContacts()
{
	// 已经能够近战的成员优先保留实际位置。后到者再按稳定的单位索引选择接触面，
	// 不按每帧变化的距离排序，避免相邻成员互换位置。
	MeleeContacts.Init(FMeleeContact(), Units.NumUnits);
	for (int32 Index = 0; Index < Units.NumUnits; ++Index)
	{
		if (!Units.bAlive[Index] || !IsTacticalUnit(Index) || IsCombatMarching(Index))
		{
			continue;
		}
		const int32 Target = TacticalUnits[Index].Target;
		if (Target == INDEX_NONE || !Units.bAlive[Target] || UnitTrajectory(Index) != EWSFProjectileTrajectory::None)
		{
			continue;
		}
		const float Reach = Units.Radius[Index] + Units.Radius[Target] + Units.AttackRange[Index];
		if (FVector2f::DistSquared(Units.Pos2D[Index], Units.Pos2D[Target]) <= FMath::Square(Reach))
		{
			ReserveMeleeContact(Index, Target, Units.Pos2D[Index]);
		}
	}
}

void FWSFBattleSimulation::ReserveMeleeContact(int32 Index, int32 Target, FVector2f Point)
{
	auto& Claim = MeleeContacts[Index];
	Claim.Point = Point;
	Claim.Next = MeleeContacts[Target].First;
	MeleeContacts[Target].First = Index;
}

bool FWSFBattleSimulation::IsMeleeContactFree(int32 Index, int32 Target, FVector2f Point) const
{
	for (int32 Other = MeleeContacts[Target].First; Other != INDEX_NONE; Other = MeleeContacts[Other].Next)
	{
		const float Spacing = Units.Radius[Index] + Units.Radius[Other];
		if (FVector2f::DistSquared(Point, MeleeContacts[Other].Point) < FMath::Square(Spacing))
		{
			return false;
		}
	}
	return true;
}

FVector2f FWSFBattleSimulation::FollowWaypoint(int32 Unit, FVector2f Goal, FVector2f Fallback, float Contact)
{
	auto& Agent = TacticalUnits[Unit];
	const FVector2f From = Units.Pos2D[Unit];
	FWSFTacticalPathParams Params;
	Params.BodySpec = GetMovementBody(Unit, Params.TerrainCosts);

	// 接敌点在目标圆盘外缘。已经进入射程的成员不再抢占侧面，直行完成冲击或转入近战。
	// 远处的成员依次尝试正面、左右斜侧和两翼，候选点必须满足地形净空且能直接接触敌人。
	if (Contact > 0.0f)
	{
		const FVector2f Normal = (From - Goal).GetSafeNormal();
		const FVector2f Side(-Normal.Y, Normal.X);
		const bool bInRange = FVector2f::DistSquared(From, Goal) <= FMath::Square(Contact + Units.AttackRange[Unit]);
		const auto TryContact = [&](FVector2f Point)
		{
			if ((!bInRange && !IsMeleeContactFree(Unit, Agent.Target, Point))
				|| !ObstacleField.IsFree(BattleField, Point, Params.BodySpec)
				|| !ObstacleField.CanInteractLocally(BattleField, Point, Goal))
			{
				return false;
			}
			if (!bInRange)
			{
				ReserveMeleeContact(Unit, Agent.Target, Point);
			}
			Goal = Point;
			return true;
		};

		if (!TryContact(Goal + Normal * Contact))
		{
			const float Offset = Contact / FMath::Sqrt(2.0f);
			if (!TryContact(Goal + (Normal + Side) * Offset) && !TryContact(Goal + (Normal - Side) * Offset)
				&& !TryContact(Goal + Side * Contact) && !TryContact(Goal - Side * Contact))
			{
				// 隔着短墙时，前半圈可能全部落在障碍内。只在确实隔墙时探测背面，开阔地不绕到敌人身后。
				const bool bBlocked = !ObstacleField.CanInteractLocally(BattleField, From, Goal);
				if (!bBlocked || (!TryContact(Goal + (Side - Normal) * Offset)
					&& !TryContact(Goal - (Normal + Side) * Offset) && !TryContact(Goal - Normal * Contact)))
				{
					// 前排已满时先靠近至武器可达的位置。已经在射程内的单位不能因此向后折返。
					const float Gap = bInRange ? 0.0f : Units.AttackRange[Unit] * 0.85f;
					Goal += Normal * (Contact + Gap);
				}
			}
		}
	}
	if (ObstacleField.IsCorridorClear(BattleField, From, Goal, Params.BodySpec))
	{
		Agent.Approach.Reset();
		Agent.NextPlan = 0;
		return Goal - From;
	}

	// 有军令时优先复用已规划的绕行折线。没有军令的侧翼或战时离队成员共享寻路工作区，
	// 只在直达失败时低频重算，动态门关闭后再次检查旧路点净空，不能沿过期路线穿越屏障。
	if (!Fallback.IsNearlyZero())
	{
		return Fallback;
	}
	if (TacticalFrame >= Agent.NextPlan)
	{
		Agent.NextPlan = TacticalFrame + 12 + Unit % 5;
		Agent.Approach.Reset();
		// 同一只读阶段内，通行组决定代价表和爬坡能力，成员半径决定净空。按原顺序即时消费结果。
#if WITH_DEV_AUTOMATION_TESTS
		FScopedDurationTimer Timer(TestProbe.FollowSeconds);
		++TestProbe.PathRebuilds;
#endif
		const int32 Group = MovementGroup(Unit);
		if (Group != FollowGroup || FollowRadius != Params.BodySpec.Radius)
		{
			FollowPlanner.Begin(BattleField, ObstacleField, Params);
			FollowGroup = Group;
			FollowRadius = Params.BodySpec.Radius;
		}
		if (FollowPlanner.Plan(From, Goal, FollowRoute)
			&& !FollowRoute.Waypoints.IsEmpty())
		{
			Agent.Approach = FollowRoute.Waypoints[0];
		}
	}

	// 无路时不施加主动加速度。上一步的速度由运动学逐步衰减，直达恢复时仍可立即起步。
	if (!Agent.Approach.IsSet())
	{
		return FVector2f::ZeroVector;
	}
	if (!ObstacleField.IsCorridorClear(BattleField, From, *Agent.Approach, Params.BodySpec))
	{
		Agent.Approach.Reset();
		return FVector2f::ZeroVector;
	}
	return *Agent.Approach - From;
}

void FWSFBattleSimulation::MatchTacticalSlots(FWSFSquadRuntime& Squad, int32 Leader, FVector2f Center,
	float Cos, float Sin, FWSFSquadMarch* March)
{
	// 锁定领袖，保留原名册、生命、技能及行为记录。列按当前占用者排列，等价解优先沿用现有槽号。
	TArray<int32, TInlineAllocator<64>> Members, Slots;
	TArray<FVector2f, TInlineAllocator<64>> Goals;
	const float Scale = March ? March->SlotScale : 1.0f;
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Unit] || Unit == Leader)
		{
			continue;
		}
		const int32 Slot = Units.SlotIndexInSquad[Unit];
		Members.Add(Unit);
		Slots.Add(Slot);
		Goals.Add(Center + WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[Slot], Cos, Sin) * Scale);
	}

	// 匈牙利算法。每条增广路径可让先前已经匹配的成员让位，最小化全部成员的直线距离之和。
	// 最坏时间复杂度 O(N³)，临时空间 O(N)。只在转向、换阵或重新集结时求解，不在候选边上运行寻路。
	const int32 Count = Members.Num();
	struct FNode
	{
		double RowPotential = 0.0;
		double ColumnPotential = 0.0;
		double Slack = 0.0;
		int32 Owner = 0;
		int32 Previous = 0;
		bool bVisited = false;
	};
	TArray<FNode, TInlineAllocator<65>> Nodes;
	Nodes.SetNum(Count + 1);
	for (int32 Row = 1; Row <= Count; ++Row)
	{
		Nodes[0].Owner = Row;
		int32 Column = 0;
		for (auto& Node : Nodes)
		{
			Node.Slack = TNumericLimits<double>::Max();
			Node.bVisited = false;
		}
		do
		{
			Nodes[Column].bVisited = true;
			const int32 From = Nodes[Column].Owner;
			const FVector2f Position = Units.Pos2D[Members[From - 1]];
			double Delta = TNumericLimits<double>::Max();
			int32 Next = 0;
			for (int32 J = 1; J <= Count; ++J)
			{
				auto& Node = Nodes[J];
				if (Node.bVisited)
				{
					continue;
				}
				const double Cost = (FVector2D(Position) - FVector2D(Goals[J - 1])).Size();
				const double Reduced = Cost - Nodes[From].RowPotential - Node.ColumnPotential;
				if (Reduced < Node.Slack)
				{
					Node.Slack = Reduced;
					Node.Previous = Column;
				}
				if (Node.Slack < Delta || (Node.Slack == Delta && J == Row))
				{
					Delta = Node.Slack;
					Next = J;
				}
			}
			for (auto& Node : Nodes)
			{
				if (Node.bVisited)
				{
					Nodes[Node.Owner].RowPotential += Delta;
					Node.ColumnPotential -= Delta;
				}
				else
				{
					Node.Slack -= Delta;
				}
			}
			Column = Next;
		}
		while (Nodes[Column].Owner != 0);

		do
		{
			const int32 Previous = Nodes[Column].Previous;
			Nodes[Column].Owner = Nodes[Previous].Owner;
			Column = Previous;
		}
		while (Column != 0);
	}

	for (int32 J = 1; J <= Count; ++J)
	{
		const int32 Unit = Members[Nodes[J].Owner - 1];
		if (Units.SlotIndexInSquad[Unit] != Slots[J - 1])
		{
			Units.SlotIndexInSquad[Unit] = Slots[J - 1];
			auto& State = TacticalUnits[Unit];
			State.Approach.Reset();
			State.NextPlan = 0;
			State.bDirty = true;
		}
	}
	if (!March)
	{
		return;
	}

	// 行军快照和动态跟随必须指向同一槽号。只为实际改换终点的成员更新折线，其他人保留推进游标。
	float EndSin, EndCos;
	WSFFloatMath::SinCosRad(March->ArrivalHeading, EndSin, EndCos);
	TArray<FWSFTacticalPathfinder25D::FRouteRequest, TInlineAllocator<32>> Routes;
	for (auto& Member : March->Members)
	{
		const int32 Unit = Member.UnitIndex;
		const auto Offset = WSFBattleSimInternal::RotateVector2D(
			Squad.LocalSlotOffsets[Units.SlotIndexInSquad[Unit]], EndCos, EndSin) * Scale;
		if (Member.Offset != Offset)
		{
			Member.Offset = Offset;
			Member.Next = 0;
			Member.StalledTicks = 0;
			Member.YieldOffset = FVector2f::ZeroVector;
			Routes.Add({Units.Pos2D[Unit], March->Goal + Offset, Member.Route});
		}
	}
	if (!Routes.IsEmpty())
	{
		FWSFTacticalPathParams Params;
		Params.BodySpec = GetSquadMovementBody(Squad.SquadId, Params.TerrainCosts);
		March->Pathfinder.PlanRoutes(BattleField, ObstacleField, Params, Routes);
#if WITH_DEV_AUTOMATION_TESTS
		TestProbe.PathRebuilds += Routes.Num();
#endif
	}
}

void FWSFBattleSimulation::ResolveBlockedSlots(const FWSFSquadRuntime& Squad, const FTacticalGroup& Group,
	FVector2f Center, float Cos, float Sin, float Scale, const FWSFMovementBodySpec& Body, bool bAutonomous)
{
	// 先保留可用的正式槽位。临时位置不能占用后续成员的正常目标，也不能改变正式槽号。
	// 外层军团以自己的锚点为中心，避免一侧受阻时把整个侧翼拉进领袖所在的军团。
	const FVector2f Origin = Units.Pos2D[Group.Leader];
	const float Pitch = Body.Radius * 2.0f + 8.0f;
	// 常规补位先覆盖归队圈，墙角空间不足才扩展到脱队边界。无论编制多大都不沿单列向后延伸。
	const float Limit = Group.SeparationDistance;
	const float Inner = FMath::Min(Limit, FMath::Max(Group.RegroupDistance, Pitch * 6.0f));
	const float LimitSq = FMath::Square(Limit);
	TArray<FVector2f, TInlineAllocator<64>> Reserved;
	TArray<int32, TInlineAllocator<32>> Pending;
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Unit] || Unit == Group.Leader)
		{
			continue;
		}
		auto& State = TacticalUnits[Unit];
		const FVector2f Offset = Squad.LocalSlotOffsets[Units.SlotIndexInSquad[Unit]] * Scale;
		const FVector2f Slot = Center + WSFBattleSimInternal::RotateVector2D(Offset, Cos, Sin);
		const bool bBlocked = !ObstacleField.IsFree(BattleField, Slot, Body);
		const FVector2f Position = Units.Pos2D[Unit];

		// 自主近战已经形成接触面时，以当前站位作为临时槽。目标死亡、隔墙、真正脱队或收到
		// 新军令后立即交还控制权。远程射程不能用来豁免归队，领袖也不能被自己的槽位牵制。
		const int32 Target = State.Target;
		if (bAutonomous && (bBlocked || State.bCompressed) && Target != INDEX_NONE && Units.bAlive[Target]
			&& Squad.TrajectoryType == EWSFProjectileTrajectory::None
			&& FVector2f::DistSquared(Position, Center) <= LimitSq
			&& FVector2f::DistSquared(Position, Units.Pos2D[Target])
				<= FMath::Square(Body.Radius + Units.Radius[Target] + GetAttackRangeAgainst(Unit, Target))
			&& ObstacleField.CanInteractLocally(BattleField, Position, Units.Pos2D[Target])
			&& ObstacleField.IsFree(BattleField, Position, Body))
		{
			State.Slot = Position;
			State.bCompressed = true;
			Reserved.Add(Position);
		}
		else if (bBlocked)
		{
			Pending.Add(Unit);
		}
		else
		{
			State.Slot = Slot;
			State.bCompressed = false;
			Reserved.Add(Slot);
		}
	}
	if (Pending.IsEmpty())
	{
		return;
	}

	// 以两个身体半径为最小净距。优先续用仍在附近的旧位置，先完成所有续用再填空，
	// 防止排在前面的新受阻者抢走后排的位置。固定世界坐标也能吸收领袖贴墙时的微小转动。
	const auto Available = [&](FVector2f Point)
	{
		return FVector2f::DistSquared(Point, Origin) >= FMath::Square(Body.Radius + Units.Radius[Group.Leader])
			&& !Reserved.ContainsByPredicate([&](FVector2f Other)
			{
				return FVector2f::DistSquared(Point, Other) < FMath::Square(2.0f * Body.Radius);
			});
	};
	for (int32 Unit : Pending)
	{
		auto& State = TacticalUnits[Unit];
		if (State.bCompressed && FVector2f::DistSquared(State.Slot, Center) <= LimitSq
			&& Available(State.Slot) && ObstacleField.IsCorridorClear(BattleField, Center, State.Slot, Body))
		{
			Reserved.Add(State.Slot);
		}
		else
		{
			State.bCompressed = false;
		}
	}

	// 网格步长大于体径，取走一点后其余点仍互不重叠。每层只生成一次，按固定次序枚举，
	// 外圈不重复扫描内圈的候选。最多向每侧探测十个体位，避免按全场面积分配寻路数据。
	TArray<FVector2f, TInlineAllocator<128>> Candidates;
	float Searched = 0.0f;
	for (int32 Unit : Pending)
	{
		auto& State = TacticalUnits[Unit];
		if (State.bCompressed)
		{
			continue;
		}
		while (Candidates.IsEmpty() && Searched < Limit)
		{
			const float Radius = Searched < Inner ? Inner : Limit;
			const int32 Reach = FMath::FloorToInt(FMath::Min(10.0f, Radius / Pitch));
			for (int32 Y = -Reach; Y <= Reach; ++Y)
			{
				for (int32 X = -Reach; X <= Reach; ++X)
				{
					const FVector2f Delta = FVector2f(X, Y) * Pitch;
					const FVector2f Point = Center + Delta;
					if (Delta.SizeSquared() > FMath::Square(Searched) && Delta.SizeSquared() <= FMath::Square(Radius)
						&& Available(Point) && ObstacleField.IsCorridorClear(BattleField, Center, Point, Body))
					{
						Candidates.Add(Point);
					}
				}
			}
			Searched = Radius;
		}

		// 优先选择距离成员最近的候选点。等距时取数组中较早的位置。
		// 空间耗尽时就地等候下一步，不把场外原槽或穿墙目标交给行为层。
		const FVector2f Position = Units.Pos2D[Unit];
		int32 Best = INDEX_NONE;
		float Cost = MAX_FLT;
		for (int32 I = 0; I < Candidates.Num(); ++I)
		{
			const float Distance = FVector2f::DistSquared(Position, Candidates[I]);
			if (Distance < Cost)
			{
				Best = I;
				Cost = Distance;
			}
		}
		State.bCompressed = true;
		State.Slot = Position;
		if (Best != INDEX_NONE)
		{
			State.Slot = Candidates[Best];
			Candidates.RemoveAtSwap(Best, EAllowShrinking::No);
		}
	}
}

void FWSFBattleSimulation::UpdateTacticalOrders(float FixedDt, bool bCombat, TArrayView<FWSFSquadMarch> Marches)
{
	FollowGroup = INDEX_NONE;
	DecisionMeleeReach.Reset();
	// 暂停下的配置变化也需要立即提供可读快照，但不能偷走一个逻辑帧或推进路径游标。
	const bool bAdvance = FixedDt > 0.0f;
	TacticalFrame += bAdvance ? 1 : 0;
	for (auto& Group : TacticalGroups)
	{
		const int32 Leader = Group.Leader;
		const bool bActive = Leader != INDEX_NONE && Units.bAlive[Leader];
		const int32 Source = bActive ? Units.SquadIndex[Leader] : INDEX_NONE;
		const FVector2f Origin = bActive ? Units.Pos2D[Leader] : FVector2f::ZeroVector;
		// 未受令时保留编组自身的朝向。领袖转身、挥砍或让行不再带动全队重新排位。
		float Heading = Group.Heading;
		bool bAtGoal = false;
		bool bGroupOrder = false;
		if (bActive && !Marches.IsEmpty() && (!bCombat || !Squads.IsValidIndex(Source) || !Squads[Source].bIsRouting))
		{
			// 每组只接受一处集结点。若受令军团由独立武将或其他军团的成员统领，
			// 按外层偏移反推出领袖的终点。领袖自己仍以真实身体半径寻路，不能跟随自己的槽位。
			for (const auto& Member : Group.Members)
			{
				const auto& Squad = Squads[Member.Index];
				const auto* Order = Marches.FindByPredicate([&](const auto& Item) { return Item.SquadId == Squad.SquadId; });
				if (!Order)
				{
					continue;
				}
				bGroupOrder = true;
				if (bAdvance && bCombat)
				{
					CombatMarchUnits[Leader] = true;
				}
				float EndSin, EndCos;
				WSFFloatMath::SinCosRad(Order->ArrivalHeading, EndSin, EndCos);
				const FVector2f Goal = Member.Index == Source ? Order->Goal
					: Order->Goal - WSFBattleSimInternal::RotateVector2D(Member.Offset, EndCos, EndSin);
				if (bAdvance && Member.Index != Source)
				{
					MarchScratch[Leader] = FollowWaypoint(Leader, Goal, FVector2f::ZeroVector);
				}
				// 各段按领袖路线转向，进入末段后只认净空校验过的进场方向。避免到位前的细小
				// 偏移反复改变整个阵型，战中转移也不会让后排为了一次后撤横穿前排。
				bAtGoal = Origin.Equals(Goal, 0.1f);
				Heading = Order->ArrivalHeading;
				if (bAdvance && !bCombat && !bAtGoal && Member.Index == Source)
				{
					const auto* Route = Order->Members.FindByPredicate([Leader](const auto& Row) { return Row.UnitIndex == Leader; });
					if (Route && Route->Route.Waypoints.IsValidIndex(Route->Next + 1))
					{
						const auto Direction = Route->Route.Waypoints[Route->Next] - Origin;
						if (Direction.SizeSquared() > FMath::Square(Units.Radius[Leader]))
						{
							Heading = WSFFloatMath::Atan2Rad(Direction.Y, Direction.X);
						}
					}
				}
				break;
			}
		}
		if (bCombat && bActive)
		{
			if (TacticalFrame % 3 == 1 || !bAdvance || (Group.Threat != INDEX_NONE && !Units.bAlive[Group.Threat]))
			{
				Group.Threat = FindTacticalTarget(Leader, Origin, Group.GuardRadius, Leader, false, Group.Threat);
				Group.bLeaderInMelee = false;
				if (Group.Threat != INDEX_NONE)
				{
					// 弓手的远射范围不能让全队提前解除防御。只有任意一方的近战武器能够触及时才算接战。
					const FVector2f Threat = Units.Pos2D[Group.Threat];
					const float DistanceSq = FVector2f::DistSquared(Origin, Threat);
					Group.bLeaderInMelee = (InMeleeRange(Leader, Group.Threat, DistanceSq, MeleeReach(Leader))
						|| InMeleeRange(Group.Threat, Leader, DistanceSq, MeleeReach(Group.Threat)))
						&& ObstacleField.CanInteractLocally(BattleField, Origin, Threat);
				}
			}
		}
		else
		{
			Group.Threat = INDEX_NONE;
			Group.bLeaderInMelee = false;
		}
		Group.Heading = bAtGoal ? Heading : WSFBattleSimInternal::InterpAngleRad(Group.Heading, Heading,
			FixedDt, Group.Members[0].Formation->TurnRate);
		float Sin, Cos;
		WSFFloatMath::SinCosRad(Group.Heading, Sin, Cos);
		const float Turn = FMath::Abs(WSFFloatMath::WrapAnglePi(Group.Heading - Group.LastSlotHeading));
		const bool bTurning = FMath::Abs(WSFFloatMath::WrapAnglePi(Heading - Group.Heading)) > 0.01f;
		const bool bMatch = Group.bMatchSlots || (bAdvance && bActive
			&& (Turn >= UE_PI / 12.0f || (Group.bTurning && !bTurning && Turn >= UE_PI / 24.0f)));
		if (bMatch)
		{
			Group.LastSlotHeading = Group.Heading;
			Group.bMatchSlots = false;
		}
		Group.bTurning = bTurning;
		if (bCombat && !bGroupOrder)
		{
			CollectFireRequests(Group);
		}
		else
		{
			Group.FireRequests.Reset();
		}
		float Pace = 1.0f;
		for (auto& Member : Group.Members)
		{
			auto& Squad = Squads[Member.Index];
			if (Squad.LocalSlotOffsets.Num() != Squad.AliveCount)
			{
				RebuildTacticalSlots(Squad);
			}
			// 军令按军团读取一次。无领袖时仅直接受令的成员按固定路线移动。
			auto* March = Marches.FindByPredicate([&](const auto& Order) { return Order.SquadId == Squad.SquadId; });
			const bool bOrdered = !Squad.bIsRouting && (bGroupOrder || March);
			const auto& Profile = *Squad.BehaviorProfile;
			const bool bDecide = bCombat && !bOrdered && !Squad.bIsRouting
				&& GetFactionMacroCommand(Squad.FactionId) != EWSFMacroCommandType::SoundRetreat;
			const bool bConstrain = bDecide && Profile.Discipline.Limit > 0 && CurrentPhase != EWSFBattlePhase::Pursuit;
			FVector2f Base = bActive ? Origin : Squad.TargetAnchorPos2D;
			const FVector2f Outer = bActive && Member.Index != Source ? Member.Offset : FVector2f::ZeroVector;
			float LocalSin = Sin, LocalCos = Cos;
			if (!bActive)
			{
				WSFFloatMath::SinCosRad(Squad.FacingRad, LocalSin, LocalCos);
			}
			FWSFNavTerrainCostProfile Costs;
			const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
			// 军令期间由路线持有阵心。无领袖队伍在首次接敌前按全队重心行军，
			// 接敌后冻结参考点，避免个别追兵反过来拖动全军。零步刷新不消耗后撤距离。
			if (!bConstrain)
			{
				Member.bEngaged = Member.bAnchored = Member.bFallingBack = false;
				Member.LastReformFrame = TacticalFrame;
				Member.ReformTarget = INDEX_NONE;
				Member.EngagedSquad = INDEX_NONE;
				Member.Retreated = 0.0f;
				Member.Advanced = 0.0f;
			}
			else
			{
				const bool bLeading = bActive && !Profile.Tactics.IsEmpty() && !TacticalUnits[Leader].LineDirection.IsNearlyZero();
				if (!Member.bAnchored || (!Member.bEngaged && bAdvance && (!bActive || bLeading)))
				{
					Member.CombatAnchor = bActive ? Origin : Squad.AnchorPos2D;
					Member.bAnchored = true;
					Member.bEngaged |= bActive && Profile.Tactics.IsEmpty();
				}
				const auto& Decision = Member.Tactic;
				const auto& Rules = Profile.Tactics.IsValidIndex(Decision.StrategyIndex)
					&& Profile.Tactics[Decision.StrategyIndex]->Discipline.Limit > 0
					? Profile.Tactics[Decision.StrategyIndex]->Discipline : Profile.Discipline;
				const auto& Facts = Decision.Facts;
				// 统一使用上次采样。过半压力解除后才停止，禁止每帧根据单兵的移动来回换向。
				const float Ratio = Rules.RetreatRatio * (Member.bFallingBack ? 0.5f : 1.0f);
				Member.bFallingBack = Ratio > 0 && Facts.Alive > 0 && Facts.Avoiding >= Ratio * Facts.Alive
					&& Member.Retreated < Rules.RetreatDistance && Squad.BaseCapabilities.CanUseAll(EWSFCapability::Move)
					&& GetFactionMacroCommand(Squad.FactionId) != EWSFMacroCommandType::HoldAndBrace;
				if (Member.bFallingBack && bAdvance)
				{
					Member.ReformTarget = INDEX_NONE;
					const float Step = FMath::Min(Rules.RetreatDistance - Member.Retreated,
						FMath::Max(0.0f, Squad.SoldierDefaults.MoveSpeed) * FixedDt * 0.55f);
					const auto Next = Member.CombatAnchor + Member.EscapeDirection * Step;
					if (!Member.EscapeDirection.IsNearlyZero() && ObstacleField.IsCorridorClear(BattleField, Member.CombatAnchor, Next, Body))
					{
						Member.CombatAnchor = Next;
						Member.Retreated += Step;
					}
					else
					{
						Member.bFallingBack = false;
					}
				}
				else if (bAdvance && Member.bEngaged && Rules.RetreatRatio == 0
					&& GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::AdvanceAndEngage)
				{
					AdvanceCombatAnchor(Member, Rules, Body, FixedDt, bActive);
				}
				else if (bAdvance)
				{
					Member.ReformTarget = INDEX_NONE;
				}
				Base = Member.CombatAnchor;
			}
			const float Scale = March ? March->SlotScale : 1.0f;
			bool bRegroup = false;
			if (March && bAdvance && March->bMatchArrival)
			{
				bRegroup = !bActive;
				March->bMatchArrival = false;
			}
			if (bAdvance && March && bActive && bOrdered && Member.Formation->bCompressAtObstacles)
			{
				// 以实际行军路线和领袖周围的槽位共同判断瓶颈。即便领袖已出门，
				// 仍须等待队尾脱离最后一个转角，避免两侧成员为追逐移动中的阵型互相穿插。
				const bool bObstructed = Squad.LocalSlotOffsets.ContainsByPredicate([&](FVector2f Offset)
				{
					const auto Slot = Base + WSFBattleSimInternal::RotateVector2D(Outer + Offset * Scale, LocalCos, LocalSin);
					return !ObstacleField.IsFree(BattleField, Slot, Body);
				});
				const bool bNearCorner = March->Members.ContainsByPredicate([&](const auto& Row)
				{
					return Row.Route.Waypoints.IsValidIndex(Row.Next + 1)
						&& FVector2f::DistSquared(Units.Pos2D[Row.UnitIndex], Row.Route.Waypoints[Row.Next])
							<= FMath::Square(6.0f * Body.Radius);
				});
				if (March->bPassing || bObstructed || bNearCorner)
				{
					const bool bClear = UpdateMarchPassage(*March, Body);
					bRegroup = March->bPassing && bClear && !bObstructed;
					March->bPassing = bObstructed || !bClear;
				}
			}
			const bool bPassing = March && March->bPassing && bOrdered && bActive;
			// 密集阵型抵达时，先到者可能把后到者封在内圈。只在首次判定持续受阻时
			// 重新匹配，允许内圈成员就近补位，不让相互推挤的成员每帧交换目标。
			if (bAdvance && bAtGoal && March && !bPassing && March->Members.ContainsByPredicate([](const auto& Row)
			{
				return Row.StalledTicks == FWSFMarchMember::BlockedThreshold - 1;
			}))
			{
				bRegroup = true;
			}
			if ((bMatch || bRegroup) && Member.Formation->Layout != EWSFSlotLayout::Custom)
			{
				const auto Center = Base + WSFBattleSimInternal::RotateVector2D(Outer, LocalCos, LocalSin);
				MatchTacticalSlots(Squad, bActive ? Leader : INDEX_NONE, Center, LocalCos, LocalSin, March);
			}
			// 变成多排后，成员换到另一侧本就需要穿过若干排。按外层相对首排增加的跨度
			// 抵扣这段队内调整距离，避免领袖因等待横向归槽而长期堵在门口。
			float Extent = 0.0f;
			if (bAdvance && bOrdered && bActive && Group.bWait && Member.Formation->Layout != EWSFSlotLayout::Custom)
			{
				for (const FVector2f& Offset : Squad.LocalSlotOffsets)
				{
					Extent = FMath::Max(Extent, Offset.SizeSquared());
				}
			}
			const float FirstRank = FMath::Max(Member.Formation->Spacing, Member.Formation->RowSpacing);
			const float Allowance = FMath::Max(0.0f, FMath::Sqrt(Extent) - FirstRank) * Scale * 2.0f;
			const bool bResolve = bActive && !bPassing && Member.Formation->bCompressAtObstacles;
			if (bResolve)
			{
				const auto Center = Base + WSFBattleSimInternal::RotateVector2D(Outer, LocalCos, LocalSin);
				ResolveBlockedSlots(Squad, Group, Center, LocalCos, LocalSin, Scale, Body, bCombat && !bOrdered);
			}
			for (int32 Unit : Squad.MemberUnitIndices)
			{
				if (!Units.bAlive[Unit])
				{
					continue;
				}
				auto& State = TacticalUnits[Unit];
				if (bAdvance)
				{
					State.Execution = {};
					State.Execution.bOrdered = bOrdered;
				}
				// 阵型偏角跟随槽号，不跟随单位编号。圆心没有径向，自定义槽表也不含队内领袖。
				const int32 SlotIndex = Units.SlotIndexInSquad[Unit];
				const auto SlotOffset = Squad.LocalSlotOffsets[SlotIndex];
				State.SlotFacing = bActive ? Group.Heading : Squad.FacingRad;
				if (Member.Formation->Layout == EWSFSlotLayout::Ring && Member.Formation->bRingFacesOutward && !SlotOffset.IsNearlyZero())
				{
					State.SlotFacing += WSFFloatMath::Atan2Rad(SlotOffset.Y, SlotOffset.X);
				}
				else if (Member.Formation->Layout == EWSFSlotLayout::Custom && Unit != Leader && !Member.Formation->CustomFacingDegrees.IsEmpty())
				{
					const bool bSkipLeader = bActive && Member.Index == Source && SlotIndex > Units.SlotIndexInSquad[Leader];
					const int32 Rank = SlotIndex - (bSkipLeader ? 1 : 0);
					if (Member.Formation->CustomFacingDegrees.IsValidIndex(Rank))
					{
						State.SlotFacing += FMath::DegreesToRadians(Member.Formation->CustomFacingDegrees[Rank]);
					}
				}
				State.SlotFacing = WSFFloatMath::WrapAnglePi(State.SlotFacing);
				const auto Slot = Base + WSFBattleSimInternal::RotateVector2D(
					Outer + SlotOffset * Scale, LocalCos, LocalSin);
				if (!bResolve || Unit == Leader)
				{
					State.Slot = Slot;
					State.bCompressed = false;
				}
				if (bPassing && Unit != Leader)
				{
					// 只发布本步真实的行军目标，等待时目标就在脚下。正式槽位仍由军令持有。
					const FVector2f Position = Units.Pos2D[Unit];
					State.Slot = Position;
					if (bAdvance)
					{
						// 地形代价和各自的起终点可能让同队成员选择不同开口。先通过者在归队距离外
						// 等待领袖追上，不能因沿独立路线冲到敌前而提前触发整队接战。
						// 仍在入口绕墙的成员可能横向远离槽位，只有更接近终点才算领先。
						auto& Step = MarchScratch[Unit];
						if (Group.bWait && !bAtGoal && FVector2f::DotProduct(Position - Slot, Step) > 0.0f
							&& FVector2f::DistSquared(Position, Slot) > FMath::Square(Group.RegroupDistance)
							&& FVector2f::DistSquared(Position, March->Goal) < FVector2f::DistSquared(Origin, March->Goal))
						{
							Step = FVector2f::ZeroVector;
						}
						State.Slot += Step;
					}
					State.bCompressed = true;
				}
			}

			// 所有槽位确定后再采集。响应者的选择不得受到同一轮其他成员新意图的影响。
			const bool bConfigured = !Profile.Tactics.IsEmpty();
			if (bConfigured)
			{
				UpdateSquadDecision(Member, Group, bAdvance, bDecide);
				// 旧战线结束后，独立军团重新执行原推进令。新主敌已进入观察圈时，也应能接续推进。
				// 原目标尚存时要等新方向持续稳定，短暂遮挡或换装不能返还追击距离。
				const auto& Facts = Member.Tactic.Facts;
				const auto& Sight = Facts.Situation;
				const int32 Enemy = Squad.TargetEnemySquadIndex;
				const bool bCleared = Squads.IsValidIndex(Member.EngagedSquad)
					? Squads[Member.EngagedSquad].AliveCount == 0 || Squads[Member.EngagedSquad].bIsRouting
					: Member.EngagedSquad < INDEX_NONE && !Units.bAlive[Heroes[-2 - Member.EngagedSquad].UnitSoAIndex];
				const bool bReassigned = Enemy != Member.EngagedSquad && TacticalFrame - Member.PrimarySince >= 30;
				if (bAdvance && bConstrain && Member.bEngaged && (!bActive || Group.Members.Num() == 1) && !Member.bFallingBack
					&& GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::AdvanceAndEngage
					&& (bCleared || bReassigned || (Profile.PursuitDistance == 0 && !Facts.Targets
						&& TacticalFrame - Member.PrimarySince >= 30 && Member.Advanced < Sight.PursuitLimit))
					&& Squads.IsValidIndex(Enemy) && Squads[Enemy].AliveCount > 0 && Squads[Enemy].bVisibleToEnemy
					&& Facts.Alive > 0 && !Facts.Contacts && !Facts.Incoming && !Facts.Avoiding && Facts.Outside * 4 <= Facts.Alive
					&& (Sight.ObservedUnit == INDEX_NONE || Sight.EnemySquad == Enemy || (Squads.IsValidIndex(Sight.EnemySquad) && Squads[Sight.EnemySquad].bIsRouting))
					&& Squad.MemberUnitIndices.ContainsByPredicate([this](int32 Unit)
					{
						return Units.bAlive[Unit] && Units.StaggerTimer[Unit] <= 0
							&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Target | EWSFCapability::Move);
					}))
				{
					Member.bEngaged = false;
					Member.EngagedSquad = INDEX_NONE;
					Member.ReformTarget = INDEX_NONE;
					if (bCleared || bReassigned)
					{
						Member.Advanced = 0.0f;
						Member.Retreated = 0.0f;
					}
				}
			}
			const auto* Strategy = Profile.Tactics.IsValidIndex(Member.Tactic.StrategyIndex)
				? Profile.Tactics[Member.Tactic.StrategyIndex].Get() : nullptr;
			const auto& Limits = Strategy && Strategy->Discipline.Limit > 0 ? Strategy->Discipline : Profile.Discipline;
			for (int32 Unit : Squad.MemberUnitIndices)
			{
				if (!Units.bAlive[Unit])
				{
					continue;
				}
				auto& State = TacticalUnits[Unit];
				State.Discipline = bConstrain ? Limits : FWSFCombatDiscipline{};
				State.bPursuitSpent = bConstrain && Member.Advanced >= (bConfigured && Profile.PursuitDistance > 0
				? Profile.PursuitDistance : Limits.Limit);
				State.bLimited = false;
#if WITH_DEV_AUTOMATION_TESTS
				State.bStoppedByDiscipline = false;
#endif
				State.bFallingBack = Member.bFallingBack;
				if (!bConstrain)
				{
					State.bRegrouping = false;
				}
				// 脱队和归队条件按当前可用槽位判断，临时压缩队形时也能完成集结。
				const float Error = (Units.Pos2D[Unit] - State.Slot).Size();
				const float Threshold = State.Leader == EWSFLeaderState::Separated
					? Group.RegroupDistance : Group.SeparationDistance;
				const EWSFLeaderState Current = Leader == INDEX_NONE ? EWSFLeaderState::Unassigned
					: !bActive ? EWSFLeaderState::Fallen
					: Error > Threshold ? EWSFLeaderState::Separated : EWSFLeaderState::Active;
				if (State.Leader != Current || State.bCombat != bCombat)
				{
					State.Leader = Current;
					State.Memory = {};
					State.bDirty = true;
				}
				if (State.bDirty || (State.Target != INDEX_NONE && !Units.bAlive[State.Target])
					|| (bAdvance && (!bConfigured || !bDecide) && (TacticalFrame + Unit) % 3 == 0))
				{
					EvaluateTactics(Unit, Member, Group, bCombat);
				}

				if (!bConfigured && bConstrain && State.Target != INDEX_NONE && Units.bAlive[State.Target]
					&& State.TargetDistance >= 0 && State.TargetDistance <= State.AttackRange)
				{
					Member.bEngaged = true;
					Member.EngagedSquad = Units.SquadIndex[State.Target];
				}

				// 接敌前允许默认军团推进。阵心锁定后，失去目标的独立成员只归位，
				// 避免默认寻敌方向与归队解除圈交替接管。保留原始攻击授权和规则记忆。
				if (bConstrain && Member.bEngaged && State.Target == INDEX_NONE
					&& State.Intent.Move == EWSFBehaviorMove::Default)
				{
					State.Intent.Move = UnitCapabilities(Unit).CanUseAll(EWSFCapability::Follow)
						? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold;
				}

				// 有领袖时全组跟随同一道军令。失去领袖后只有直接受令的军团继续沿已规划路线行进。
				// 保留行为的攻击通道和冷却，移动通道临时服从军令，不能让追敌、举盾或退避把人拉回去。
				if (bAdvance && bCombat && bGroupOrder && !Squad.bIsRouting)
				{
					CombatMarchUnits[Unit] = true;
				}
				if (bAdvance && (!bCombat || IsCombatMarching(Unit)))
				{
					const auto Move = !bCombat ? State.Intent.Move
						: bGroupOrder && UnitCapabilities(Unit).CanUseAll(EWSFCapability::Follow)
							? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Default;
					State.Execution.Move = Unit == Leader ? EWSFBehaviorMove::Default : Move;
					if (Move == EWSFBehaviorMove::Hold || !UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move))
					{
						MarchScratch[Unit] = FVector2f::ZeroVector;
					}
					else if (Move == EWSFBehaviorMove::Slot && Unit != Leader)
					{
						// 战中撤回时，贴边收拢的队员可能正挡在领袖的去路上。若归槽需要迎面穿过领袖，
						// 先沿自己的军令路线让开，等领袖通过后再归槽。终点按最新分配的槽号入位。
						const FVector2f Offset = Units.Pos2D[Unit] - Origin;
						const FVector2f ToSlot = State.Slot - Units.Pos2D[Unit];
						if (bCombat && bGroupOrder && bActive && !bAtGoal
							&& FVector2f::DotProduct(Offset, MarchScratch[Leader]) > 0.0f
							&& FVector2f::DotProduct(Offset, State.Slot - Origin) < 0.0f
							&& FMath::Square(FVector2f::CrossProduct(Offset, ToSlot))
								< FMath::Square(Body.Radius + Units.Radius[Leader]) * ToSlot.SizeSquared())
						{
							// 先到终点的队员在原地等候。让行者已经在前方，不能再让领袖为它减速。
							continue;
						}
						if (!bPassing)
						{
							MarchScratch[Unit] = FollowWaypoint(Unit, State.Slot, MarchScratch[Unit]);
						}
						if (Group.bWait && bActive && !MarchScratch[Unit].IsNearlyZero())
						{
							// 过门时的临时目标会跳变，按常规槽位的偏差调节速度。
							const auto& Original = Squad.LocalSlotOffsets[Units.SlotIndexInSquad[Unit]];
							const auto Slot = Base + WSFBattleSimInternal::RotateVector2D(Outer + Original * Scale, LocalCos, LocalSin);
							// 前方成员等领袖追上时不能反过来让领袖减速。
							if (bPassing && FVector2f::DotProduct(Units.Pos2D[Unit] - Slot, MarchScratch[Unit]) > 0.0f
								&& FVector2f::DistSquared(Units.Pos2D[Unit], March->Goal) < FVector2f::DistSquared(Origin, March->Goal))
							{
								continue;
							}
							const float Lag = State.bCompressed ? (Units.Pos2D[Unit] - Slot).Size() : Error;
							const float Response = FMath::Clamp(1.0f - (Lag - Allowance) / Group.SeparationDistance, 0.25f, 0.95f);
							Pace = FMath::Min(Pace, Response * Units.MoveSpeed[Unit] / FMath::Max(1.0f, Units.MoveSpeed[Leader]));
						}
					}
				}
			}
		}
		if (bActive)
		{
			TacticalUnits[Leader].Pace = FMath::Clamp(Pace, 0.25f, 1.0f);
		}
	}
}

// 只读取上一步已执行的近战意图。过半编制在同一方向追击，且前排离开自由圈后，允许阵心有限跟进。
// 个人追击不能刷新额度。推进令下独立军团重整后仍受射击，才按可见敌情重新组织有限推进。
void FWSFBattleSimulation::AdvanceCombatAnchor(FTacticalSquad& Member, const FWSFCombatDiscipline& Rules,
	const FWSFMovementBodySpec& Body, float FixedDt, bool bActiveLeader)
{
	const auto& Squad = Squads[Member.Index];
	const bool bConfigured = !Squad.BehaviorProfile->Tactics.IsEmpty();
	const auto& Facts = Member.Tactic.Facts;
	const auto& Sight = Facts.Situation;
	const float Budget = bConfigured && Squad.BehaviorProfile->PursuitDistance > 0
		? Squad.BehaviorProfile->PursuitDistance : Rules.Limit;
	if (bConfigured && Sight.Action == EWSFSquadAction::Pursue && Facts.Alive > 0 && !Facts.Contacts && !Facts.Avoiding
		&& Sight.Observers * 2 >= Facts.Alive && !Facts.Incoming && Sight.ObservedUnit != INDEX_NONE
		// 单军团的领袖也跟随本队阵心。共享领袖时不允许任一随队军团自行拉走整个编组。
		&& (!bActiveLeader || TacticalGroups[Squad.TacticalGroup].Members.Num() == 1)
		&& Units.bAlive[Sight.ObservedUnit])
	{
		Member.ReformTarget = INDEX_NONE;
		// 按上一份共同确认的位置跟进。不沿着丢失视野的目标实时坐标追击。
		const float Speed = FMath::Max(0.0f, Squad.SoldierDefaults.MoveSpeed) * 0.75f;
		const float Travel = FMath::Min3(Budget - Member.Advanced, Sight.Distance - Sight.FarDistance, Speed * FixedDt);
		if (Travel <= 0 || Facts.Outside * 2 > Facts.Alive)
		{
			return;
		}
		int32 Mobile = 0;
		for (const int32 Unit : Squad.MemberUnitIndices)
		{
			Mobile += Units.bAlive[Unit] && Units.StaggerTimer[Unit] <= 0
				&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move | EWSFCapability::Follow);
		}
		const auto Direction = (Sight.Position - Member.CombatAnchor).GetSafeNormal();
		const auto Next = Member.CombatAnchor + Direction * Travel;
		if (Mobile * 2 > Facts.Alive && !Direction.IsNearlyZero()
			&& ObstacleField.IsCorridorClear(BattleField, Member.CombatAnchor, Next, Body))
		{
			Member.CombatAnchor = Next;
			Member.Advanced += Travel;
		}
		return;
	}
	if ((bConfigured ? Sight.bFireLine : Squad.TrajectoryType != EWSFProjectileTrajectory::None)
		|| !Squad.BaseCapabilities.CanUseAll(EWSFCapability::Move))
	{
		Member.ReformTarget = INDEX_NONE;
		return;
	}
	FVector2f Heading = FVector2f::ZeroVector;
	int32 Engaged = 0;
	int32 Formed = 0;
	int32 Eligible = 0;
	const bool bUnderFire =
#if WITH_DEV_AUTOMATION_TESTS
		!TestProbe.bSkipReform &&
#endif
		Squad.LastFireFrame >= Member.LastReformFrame && TacticalFrame - Squad.LastFireFrame <= 90
		&& !bActiveLeader && Squads.IsValidIndex(Squad.TargetEnemySquadIndex)
		&& Squads[Squad.TargetEnemySquadIndex].AliveCount > 0
		&& Squads[Squad.TargetEnemySquadIndex].bVisibleToEnemy;
	bool bStretch = false;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		const auto& Agent = TacticalUnits[Unit];
		// 只给当前真正能用近战武器的成员投票。副远射射程、换装中的武器都不算近战触及。
		if (!Units.bAlive[Unit] || Units.StaggerTimer[Unit] > 0
			|| !UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move))
		{
			continue;
		}
		const float Reach = MeleeReach(Unit);
		if (Reach <= 0)
		{
			continue;
		}
		// 仍看得见阵线外的敌人时，耗尽追击额度的成员可能已在槽位旁停住。
		// 这些成员也算完成重整，否则持续受击反而要等目标完全脱离视野后才能再推进。
		const bool bCheckedByLine = Agent.bPursuitSpent && Agent.bLimited
			&& Agent.Intent.Move == EWSFBehaviorMove::Approach && Agent.TargetDistance > Agent.AttackRange;
		if (bUnderFire && UnitCapabilities(Unit).CanUseAll(EWSFCapability::Follow))
		{
			++Eligible;
			Formed += (Agent.Target == INDEX_NONE || bCheckedByLine)
				&& FVector2f::DistSquared(Units.Pos2D[Unit], Agent.Slot) <= FMath::Square(Rules.FreeRadius);
		}
		if (Agent.Target == INDEX_NONE || !Units.bAlive[Agent.Target]
			|| Agent.Intent.Move != EWSFBehaviorMove::Approach || Agent.bRegrouping)
		{
			continue;
		}
		const auto Delta = Units.Pos2D[Agent.Target] - Units.Pos2D[Unit];
		if (Delta.SizeSquared() <= FMath::Square(Units.Radius[Unit] + Units.Radius[Agent.Target] + Reach))
		{
			Engaged += InMeleeRange(Unit, Agent.Target, Delta.SizeSquared(), Reach)
				&& ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[Unit], Units.Pos2D[Agent.Target]);
			continue;
		}
		Heading += Delta.GetSafeNormal();
		bStretch |= FVector2f::DistSquared(Units.Pos2D[Unit], Agent.Slot) > FMath::Square(Rules.FreeRadius);
	}
	// 重整时按归槽人数表决。随后前排先索到敌人不应取消全队刚开始的推进。
	// 接敌、火力中止、换目标、失去多数行动能力或走完本段，均需重新表决。
	if (!bUnderFire || Engaged > 0 || Eligible * 2 <= Squad.AliveCount || Member.Advanced >= Budget
		|| Member.ReformTarget != Squad.TargetEnemySquadIndex)
	{
		Member.ReformTarget = INDEX_NONE;
	}
	if (Engaged * 2 > Squad.AliveCount && (!bConfigured || Squad.BehaviorProfile->PursuitDistance == 0))
	{
		Member.Advanced = 0.0f;
		return;
	}
	if (bUnderFire && Engaged == 0 && Formed * 4 >= Squad.AliveCount * 3 && Formed > 0)
	{
		if ((!bConfigured || Squad.BehaviorProfile->PursuitDistance == 0) && Member.Advanced >= Budget && Squad.LastFireFrame > Member.LastReformFrame)
		{
			Member.Advanced = 0;
			Member.LastReformFrame = Squad.LastFireFrame;
		}
		if (Member.Advanced < Budget)
		{
			Member.ReformTarget = Squad.TargetEnemySquadIndex;
		}
	}
	if (Member.ReformTarget != INDEX_NONE)
	{
		Heading = (Squads[Member.ReformTarget].AnchorPos2D - Member.CombatAnchor).GetSafeNormal() * Eligible;
		bStretch = true;
	}
	if (Member.Advanced >= Budget || !bStretch || Heading.SizeSquared() <= FMath::Square(0.5f * Squad.AliveCount))
	{
		return;
	}
	const float Step = FMath::Min(Budget - Member.Advanced, FMath::Max(0.0f, Squad.SoldierDefaults.MoveSpeed) * FixedDt * 0.75f);
	const auto Next = Member.CombatAnchor + Heading.GetSafeNormal() * Step;
	if (ObstacleField.IsCorridorClear(BattleField, Member.CombatAnchor, Next, Body))
	{
#if WITH_DEV_AUTOMATION_TESTS
		TestProbe.ReformSteps += Member.ReformTarget != INDEX_NONE && Step > 0.0f;
#endif
		Member.CombatAnchor = Next;
		Member.Advanced += Step;
	}
}

// 先保留行为产生的攻击与朝向，再约束主动位移。只衰减背离槽位的分量，
// 绕行和横向让位仍然可用。被推到圈外时走正常寻路，不把单位瞬移回槽。
void FWSFBattleSimulation::ConstrainTacticalMovement(int32 Index, FVector2f& Direction, float& Speed)
{
	auto& Agent = TacticalUnits[Index];
	const auto& Rules = Agent.Discipline;
	if (!UnitCapabilities(Index).CanUseAll(EWSFCapability::Move))
	{
		return;
	}
	// 选择退路不依赖离阵限制。未启用纪律时仍可从侧面脱离。
	const bool bWithdraw = Agent.Intent.Move == EWSFBehaviorMove::Withdraw;
	if (bWithdraw && Agent.bAvoiding)
	{
		Direction = Agent.EscapeDirection;
	}
	if (Rules.Limit <= 0)
	{
		return;
	}

	const auto Position = Units.Pos2D[Index];
	const auto Offset = Position - Agent.Slot;
	const float Distance = Offset.Size();
	const bool bThreat = Agent.Target != INDEX_NONE && Units.bAlive[Agent.Target];
	const auto ToEnemy = bThreat ? Units.Pos2D[Agent.Target] - Position : FVector2f::ZeroVector;
	const bool bUnsafe = bThreat && FVector2f::DotProduct(ToEnemy, Offset) < 0
		&& (Agent.bAvoiding || ToEnemy.SizeSquared() < FMath::Square(
			FMath::Max(300.0f, Units.Radius[Index] + Units.Radius[Agent.Target] + 100.0f)));

	// 仍被贴身压迫时不迎敌折返。安全成员在整体撤退期间跟随移动阵心。
	const bool bFollow = UnitCapabilities(Index).CanUseAll(EWSFCapability::Follow);
	// 超出本人的可接敌范围时保留对敌观察，停止向外追赶。重新进入范围前不能因归队而再次扑出。
	const bool bPursue = Agent.Intent.Move == EWSFBehaviorMove::Approach || Agent.Intent.Move == EWSFBehaviorMove::Charge;
	const bool bBeyond = bThreat && bPursue
		&& Agent.LineDirection.IsNearlyZero() && (Agent.Leader != EWSFLeaderState::Unassigned || Agent.bPursuitSpent)
		&& Agent.TargetDistance > Agent.AttackRange
		&& FVector2f::DistSquared(Units.Pos2D[Agent.Target], Agent.Slot)
			> FMath::Square(Rules.Limit + Agent.AttackRange + Units.Radius[Index] + Units.Radius[Agent.Target]);
	// 敌人已离开个人追击圈，成员可能恰停在自由圈与归队释放圈之间。
	// 连续半秒无法推进后消化这段偏移，沿既有归队路径收拢。目标仍可观察，
	// 不增加全队追击距离。贴身交战、无法跟随或退路不安全仍由下方的保护条件裁决。
	const bool bStranded = bBeyond && Agent.StalledFrames >= 15 && Distance > Rules.ReleaseRadius;
	const bool bRecover = bStranded || (Distance >= Rules.Limit && !bPursue) || (Distance > Rules.FreeRadius
		&& (bBeyond || (Agent.bFallingBack && !Agent.bAvoiding) || !bThreat));
	const bool bInMelee = bThreat && bPursue && Agent.Intent.Attack == EWSFBehaviorAttack::Melee
		&& ToEnemy.SizeSquared() <= FMath::Square(Units.Radius[Index] + Units.Radius[Agent.Target] + Agent.AttackRange)
		&& ObstacleField.CanInteractLocally(BattleField, Position, Units.Pos2D[Agent.Target]);
	Agent.bRegrouping = bFollow && !bUnsafe && !bInMelee && (Agent.bRegrouping
		? Distance > Rules.ReleaseRadius && (!bThreat || !bPursue || bBeyond) : bRecover);
	if (Agent.bRegrouping)
	{
		Direction = FollowWaypoint(Index, Agent.Slot, FVector2f::ZeroVector).GetSafeNormal();
		Speed = FMath::Clamp(Distance / 100.0f, 0.25f, 1.0f);
		return;
	}

	if (bBeyond)
	{
		Agent.bLimited = true;
#if WITH_DEV_AUTOMATION_TESTS
		Agent.bStoppedByDiscipline = true;
#endif
		Direction = FVector2f::ZeroVector;
		Speed = 0.0f;
		return;
	}
	if (Distance <= Rules.FreeRadius)
	{
		return;
	}
	const auto Normal = Offset / Distance;
	const float Outward = FVector2f::DotProduct(Direction, Normal);
	if (Outward > 0)
	{
		Agent.bLimited = true;
		const float Fade = FMath::Clamp((Distance - Rules.FreeRadius) / (Rules.Limit - Rules.FreeRadius), 0.0f, 1.0f);
		Direction -= Normal * (Outward * Fade);
		Speed *= Direction.Size();
#if WITH_DEV_AUTOMATION_TESTS
		Agent.bStoppedByDiscipline = Speed <= UE_SMALL_NUMBER;
#endif
		Direction = Direction.GetSafeNormal();
	}
}

void FWSFBattleSimulation::ApplyTacticalMovement(int32 Index, FVector2f& Direction, float& Speed, bool& bBrace)
{
	const auto& Squad = Squads[Units.SquadIndex[Index]];
	const auto& Agent = TacticalUnits[Index];
	const auto& Intent = Agent.Intent;
	const auto Command = GetFactionMacroCommand(Squad.FactionId);
	// 鸣金、溃逃只决定期望方向，不能解除禁行。被动冲量和推挤由运动学另行处理。
	if (!UnitCapabilities(Index).CanUseAll(EWSFCapability::Move))
	{
		Direction = FVector2f::ZeroVector;
		Speed = 0.0f;
		bBrace = IsUnitBracing(Index) || IsUnitShielding(Index);
		return;
	}
	if (Squad.bIsRouting || Command == EWSFMacroCommandType::SoundRetreat)
	{
		return;
	}
	bBrace = IsUnitBracing(Index) || IsUnitShielding(Index);
	if (Command == EWSFMacroCommandType::HoldAndBrace
		|| Intent.Move == EWSFBehaviorMove::Hold || bBrace)
	{
		Direction = FVector2f::ZeroVector;
		Speed = 0.0f;
		return;
	}
	if (Intent.Move == EWSFBehaviorMove::Default)
	{
		return;
	}

	// 归队不能沿冲向敌方的流场前进。直达或共享寻路的下一路点仍要经最终圆盘扫掠。
	const FVector2f Position = Units.Pos2D[Index];
	Speed = 1.0f;
	if (Intent.Move == EWSFBehaviorMove::Slot)
	{
		const FVector2f Delta = FollowWaypoint(Index, Agent.Slot, FVector2f::ZeroVector);
		Direction = Delta.SizeSquared() > 144.0f ? Delta.GetSafeNormal() : FVector2f::ZeroVector;
		Speed = FMath::Clamp(Delta.Size() / 90.0f, 0.3f, 1.0f);
		return;
	}
	if (!Agent.LineDirection.IsNearlyZero() && Intent.Move == EWSFBehaviorMove::Approach)
	{
		Direction = Agent.LineDirection;
		if (Agent.StalledFrames >= 6 && Agent.Target != INDEX_NONE && Units.bAlive[Agent.Target])
		{
			Direction = FollowWaypoint(Index, Units.Pos2D[Agent.Target], Direction).GetSafeNormal();
		}
		return;
	}
	if (Agent.Target == INDEX_NONE || !Units.bAlive[Agent.Target])
	{
		Direction = FVector2f::ZeroVector;
		return;
	}

	const FVector2f Target = Units.Pos2D[Agent.Target];
	const FVector2f Delta = Target - Position;
	const float Distance = Delta.Size();
	const bool bRanged = UnitTrajectory(Index) != EWSFProjectileTrajectory::None;
	const auto Phase = ChargeRuns[Index].Phase;
	const bool bCharge = Intent.Move == EWSFBehaviorMove::Charge && Phase != FChargeRun::EPhase::Melee;
	const float Contact = bRanged ? 0.0f : Units.Radius[Index] + Units.Radius[Agent.Target];
	const auto* Weapon = ActiveWeapon(Index);
	const float Minimum = Weapon ? Weapon->MinimumRange : 0.0f;
	const float Range = GetAttackRangeAgainst(Index, Agent.Target);
	const bool bUseBand = !Squad.BehaviorProfile->Tactics.IsEmpty() && Intent.Distance <= 0.0f;
	const float Desired = Contact + (Intent.Distance > 0.0f ? Intent.Distance
		: bUseBand ? FMath::Lerp(Minimum, Range, Squad.BehaviorProfile->FarRatio)
		: FMath::Max(Range * 0.85f, (Minimum + Range) * 0.5f));
	const float NearEdge = bUseBand ? Contact + FMath::Lerp(Minimum, Range, Squad.BehaviorProfile->NearRatio) : Desired * 0.85f;

	// 冲击只认朝向目标的闭合速度，口径与碰撞结算一致。贴身后被挤开数厘米时，
	// 已失去冲势的单位按普通近战距离驻留，避免在推挤的每一步重新起冲。
	const bool bClosing = bCharge && Phase == FChargeRun::EPhase::Charging
		&& FVector2f::DotProduct(Units.Vel2D[Index], Delta) > WSFBattleSimInternal::MinImpactSpeed * Distance;
	if (Intent.Move == EWSFBehaviorMove::Withdraw
		|| (!bCharge && Minimum > 0 && Distance < Contact + Minimum)
		|| (Intent.Move == EWSFBehaviorMove::KeepDistance && Distance < NearEdge))
	{
		Direction = -Delta.GetSafeNormal();
	}
	else if (Distance > (bClosing ? Contact : Desired)
		|| (!bRanged && !ObstacleField.CanInteractLocally(BattleField, Position, Target)))
	{
		// 冲锋要带速撞上接触面，不能按普通近战射程提前刹车。相碰后交给推挤和冲击结算。
		Direction = FollowWaypoint(Index, Target, Direction, Contact).GetSafeNormal();
		Speed = bCharge ? 1.2f : 1.0f;
	}
	else
	{
		Direction = FVector2f::ZeroVector;
	}
}

bool FWSFBattleSimulation::IsUnitBracing(int32 Index) const
{
	const int32 Squad = Units.SquadIndex[Index];
	if (!Squads.IsValidIndex(Squad) || Squads[Squad].bIsRouting || IsCombatMarching(Index))
	{
		return false;
	}
	if (!IsTacticalUnit(Index))
	{
		return Squads[Squad].bIsBracing && (!Squads[Squad].bExplicitCapabilities
			|| Squads[Squad].BaseCapabilities.CanUseAll(EWSFCapability::Brace));
	}
	const auto Attack = TacticalUnits[Index].Intent.Attack;
	return (Attack == EWSFBehaviorAttack::Brace
		|| (Squads[Squad].bIsBracing && UnitCapabilities(Index).CanUseAll(EWSFCapability::Brace)))
		&& Units.StaggerTimer[Index] <= 0.0f;
}

bool FWSFBattleSimulation::IsUnitShielding(int32 Index) const
{
	return IsTacticalUnit(Index) && !IsCombatMarching(Index) && !Squads[Units.SquadIndex[Index]].bIsRouting && Units.StaggerTimer[Index] <= 0.0f
		&& TacticalUnits[Index].Intent.Attack == EWSFBehaviorAttack::Shield;
}

bool FWSFBattleSimulation::CanCharge(int32 Index) const
{
	if (IsCombatMarching(Index))
	{
		return false;
	}
	const int32 Squad = Units.SquadIndex[Index];
	if (!IsTacticalUnit(Index))
	{
		return !Squads.IsValidIndex(Squad) || !Squads[Squad].bExplicitCapabilities
			|| Squads[Squad].BaseCapabilities.CanUseAll(EWSFCapability::Charge);
	}
	return !TacticalUnits[Index].bRegrouping && !Squads[Squad].bIsRouting && UnitCapabilities(Index).CanUseAll(EWSFCapability::Charge)
		&& (TacticalUnits[Index].Intent.Move == EWSFBehaviorMove::Charge
			|| GetFactionMacroCommand(Units.FactionId[Index]) == EWSFMacroCommandType::AllOutCharge);
}

bool FWSFBattleSimulation::CanUnitAttack(int32 Index, FWSFCombatTrace::ECheck* Reason) const
{
	using ECheck = FWSFCombatTrace::ECheck;
	const auto Reject = [Reason](ECheck Cause)
	{
		if (Reason)
		{
			*Reason = Cause;
		}
		return false;
	};
	const int32 Squad = Units.SquadIndex[Index];
	const bool bTactical = IsTacticalUnit(Index);
	if (!bTactical && (!Squads.IsValidIndex(Squad) || !Squads[Squad].bExplicitCapabilities))
	{
		return true;
	}
	const auto Attack = bTactical ? TacticalUnits[Index].Intent.Attack : EWSFBehaviorAttack::Auto;
	const auto* Mode = ActiveWeapon(Index);
	if (Squads[Squad].bUnarmed)
	{
		return Reject(ECheck::Unarmed);
	}
	if (Mode && (!WeaponClocks.IsValidIndex(Index) || WeaponClocks[Index].ReadyAt > WeaponFrame))
	{
		return Reject(ECheck::Switching);
	}
	if (Mode && Mode->bStationary && Units.Vel2D[Index].SizeSquared() > 400.0f)
	{
		return Reject(ECheck::Stationary);
	}
	const bool bRanged = UnitTrajectory(Index) != EWSFProjectileTrajectory::None;
	if (Attack != EWSFBehaviorAttack::Auto && Attack != (bRanged ? EWSFBehaviorAttack::Ranged : EWSFBehaviorAttack::Melee))
	{
		return Reject(ECheck::Orders);
	}
	// 行军、退避和推挤均可能留下速度。只有获得移动射击授权的单位才可在移动中发射。
	EWSFCapability Required = EWSFCapability::Target | (bRanged ? EWSFCapability::Ranged : EWSFCapability::Melee);
	if (bRanged && Units.Vel2D[Index].SizeSquared() > 400.0f)
	{
		Required |= EWSFCapability::MovingFire;
	}
	if (!UnitCapabilities(Index).CanUseAll(Required))
	{
		return Reject(bRanged && UnitCapabilities(Index).CanUseAll(EWSFCapability::Target | EWSFCapability::Ranged)
			? ECheck::Stationary : ECheck::WithoutGrant);
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

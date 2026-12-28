// Copyright WarSim Team. All Rights Reserved.

// 按可见候选和接触条件选择目标，形成单位意图。最终移动受军令和纪律限制。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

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
		if (!bShared)
		{
			const float SearchRange = FMath::Max(1250.0f, FMath::Max(Units.AttackRange[Index], Squad.MaxWeaponRange) * 1.25f);
			Target = FindTacticalTarget(Index, Position, SearchRange, INDEX_NONE, false, Agent.Target, /*bTargetOnly=*/true);
		}
		else if (Agent.bSupporting)
		{
			Target = Agent.SupportTarget;
		}
		else
		{
			Target = Agent.CoverTarget != INDEX_NONE ? Agent.CoverTarget : Agent.LocalTarget;
		}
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

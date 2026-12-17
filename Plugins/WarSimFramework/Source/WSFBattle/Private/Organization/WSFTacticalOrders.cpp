// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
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
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[Unit] && Group.Leader == Unit)
		{
			LeaderSlot = Next;
		}
		Units.SlotIndexInSquad[Unit] = Units.bAlive[Unit] ? Next++ : INDEX_NONE;
		TacticalUnits[Unit].bDirty = true;
	}
	Squad.AliveCount = Next;
	if (Next == 0)
	{
		Squad.LocalSlotOffsets.Reset();
	}
	else if (!Binding->Formation->BuildSlots(Next, LeaderSlot, Squad.LocalSlotOffsets))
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

int32 FWSFBattleSimulation::FindTacticalTarget(int32 Index, FVector2f Origin, float Range, int32 Protect, bool bCheckContact, int32 Previous)
{
	QueryNeighborScratch.Reset();
	SpatialHash.QueryRadius(Origin, Range, Units.Pos2D, QueryNeighborScratch, Index);
	int32 Best = INDEX_NONE;
	float BestDistance = MAX_FLT;
	bool bAttacking = false;
	for (int32 Other : QueryNeighborScratch)
	{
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
		float Distance = FVector2f::DistSquared(Origin, Units.Pos2D[Other]);
		if (Other == Previous)
		{
			Distance = FMath::Square(FMath::Max(0.0f, FMath::Sqrt(Distance) - Units.Radius[Index]));
		}
		const bool bAttacksLeader = Protect != INDEX_NONE && Units.LastTargetUnitIndex[Other] == Protect;
		if (bAttacksLeader != bAttacking ? bAttacksLeader
			: Distance < BestDistance || (Distance == BestDistance && Other < Best))
		{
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
	const int32 Threat = bTargeting ? Group.Threat : INDEX_NONE;
	const int32 Target = bTargeting ? FindTacticalTarget(Index, Position,
		FMath::Max(1250.0f, Units.AttackRange[Index] * 1.25f), INDEX_NONE, false, Agent.Target) : INDEX_NONE;

	FWSFBehaviorContext Context;
	Context.Frame = TacticalFrame;
	Context.Extensions = &BehaviorExtensions;
	Context.bCombat = bCombat;
	Context.Leader = Agent.Leader;
	Context.bLeaderSelf = Group.Leader == Index;
	Context.bRouting = Squad.bIsRouting;
	Context.bTarget = Target != INDEX_NONE;
	Context.bThreat = Threat != INDEX_NONE;
	Context.bReady = Units.AttackCooldown[Index] <= 0.0f && Units.StaggerTimer[Index] <= 0.0f;
	Context.bRanged = Squad.TrajectoryType != EWSFProjectileTrajectory::None;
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
			Context.bRetreatBlocked = Back.IsNearlyZero() || !ObstacleField.IsCorridorClear(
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
	const int32 NextTarget = Agent.Intent.bPreferThreat ? Threat : Target;
	if (Agent.Target != NextTarget)
	{
		// 旧敌人的绕行路点不能带到新目标上，助跑和近战状态则由实际接触决定。
		Agent.Approach.Reset();
		Agent.NextPlan = 0;
		Agent.Target = NextTarget;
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
		if (Target == INDEX_NONE || !Units.bAlive[Target] || Squads[Units.SquadIndex[Index]].TrajectoryType != EWSFProjectileTrajectory::None)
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
		FollowPlanner.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
		if (FollowPlanner.PlanRoute(BattleField, ObstacleField, From, Goal, Params, FollowRoute)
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

void FWSFBattleSimulation::UpdateTacticalOrders(float FixedDt, bool bCombat, TArrayView<FWSFSquadMarch> Marches)
{
	// 暂停下的配置变化也需要立即提供可读快照，但不能偷走一个逻辑帧或推进路径游标。
	const bool bAdvance = FixedDt > 0.0f;
	TacticalFrame += bAdvance ? 1 : 0;
	for (auto& Group : TacticalGroups)
	{
		const int32 Leader = Group.Leader;
		const bool bActive = Leader != INDEX_NONE && Units.bAlive[Leader];
		const int32 Source = bActive ? Units.SquadIndex[Leader] : INDEX_NONE;
		const FVector2f Origin = bActive ? Units.Pos2D[Leader] : FVector2f::ZeroVector;
		// 接敌后领袖会转身挥砍。队形保持最后的行军朝向，避免一次转身让外圈成员横穿整支队伍归槽。
		float Heading = bActive && !bCombat ? Units.FacingRad[Leader] : Group.Heading;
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
				WSFFloatMath::SinCosRad(Squad.FacingRad, EndSin, EndCos);
				const FVector2f Goal = Member.Index == Source ? Order->Goal
					: Order->Goal - WSFBattleSimInternal::RotateVector2D(Member.Offset, EndCos, EndSin);
				if (bAdvance && Member.Index != Source)
				{
					MarchScratch[Leader] = FollowWaypoint(Leader, Goal, FVector2f::ZeroVector);
				}
				// 战中转移保持下令时的阵型朝向，避免后撤时后排绕到迎敌侧再绕回。布阵行军仅在临近终点转回。
				bAtGoal = Origin.Equals(Goal, 0.1f);
				if (bCombat || FVector2f::DistSquared(Origin, Goal) < FMath::Square(350.0f))
				{
					Heading = Squad.FacingRad;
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
					const auto MeleeReach = [this](int32 Unit)
					{
						const int32 Squad = Units.SquadIndex[Unit];
						return !Squads.IsValidIndex(Squad) || Squads[Squad].TrajectoryType == EWSFProjectileTrajectory::None
							? Units.AttackRange[Unit] : 0.0f;
					};
					const float Reach = Units.Radius[Leader] + Units.Radius[Group.Threat]
						+ FMath::Max(MeleeReach(Leader), MeleeReach(Group.Threat));
					const FVector2f Threat = Units.Pos2D[Group.Threat];
					Group.bLeaderInMelee = FVector2f::DistSquared(Origin, Threat) <= FMath::Square(Reach)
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
		float Pace = 1.0f;
		for (const auto& Member : Group.Members)
		{
			auto& Squad = Squads[Member.Index];
			if (Squad.LocalSlotOffsets.Num() != Squad.AliveCount)
			{
				RebuildTacticalSlots(Squad);
			}
			// 军令按军团读取一次。无领袖时仅直接受令的成员按固定路线移动。
			const bool bOrdered = !Squad.bIsRouting && (bGroupOrder || Marches.ContainsByPredicate([&](const auto& Order)
			{
				return Order.SquadId == Squad.SquadId;
			}));
			const FVector2f Base = bActive ? Origin : Squad.TargetAnchorPos2D;
			const FVector2f Outer = bActive && Member.Index != Source ? Member.Offset : FVector2f::ZeroVector;
			float LocalSin = Sin, LocalCos = Cos;
			if (!bActive)
			{
				WSFFloatMath::SinCosRad(Squad.FacingRad, LocalSin, LocalCos);
			}
			FWSFNavTerrainCostProfile Costs;
			const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
			int32 Rank = 0;
			int32 CompressedRank = 0;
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
				const FVector2f Local = Outer + Squad.LocalSlotOffsets[Units.SlotIndexInSquad[Unit]];
				const FVector2f Slot = Base + WSFBattleSimInternal::RotateVector2D(Local, LocalCos, LocalSin);
				State.Slot = Slot;
				State.bCompressed = false;
				if (bActive && Unit != Leader)
				{
					++Rank;
					if (Member.Formation->bCompressAtObstacles && !ObstacleField.IsFree(BattleField, Slot, Body))
					{
						// 行军过门时按原序单列跟进。接战后只有槽位落在场外或障碍内的成员需要补位，
						// 不能仅因编制序号靠后就被拉到领袖数十米以外。
						const int32 TrailRank = bCombat && !bOrdered ? ++CompressedRank : Rank;
						const float Depth = TrailRank * (2.0f * Body.Radius + 8.0f);
						const FVector2f Trail = Origin - FVector2f(Cos, Sin) * Depth;
						// 仅改变本步期望位置，不提前宣布到达，也不改写军团的正式槽位。
						if (ObstacleField.IsFree(BattleField, Trail, Body))
						{
							State.Slot = Trail;
							State.bCompressed = true;
						}
					}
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
					|| (bAdvance && (TacticalFrame + Unit) % 3 == 0))
				{
					EvaluateTactics(Unit, Member, Group, bCombat);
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
						: bGroupOrder ? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Default;
					State.Execution.Move = Unit == Leader ? EWSFBehaviorMove::Default : Move;
					if (Move == EWSFBehaviorMove::Hold || !UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move))
					{
						MarchScratch[Unit] = FVector2f::ZeroVector;
					}
					else if (Move == EWSFBehaviorMove::Slot && Unit != Leader)
					{
						// 战中撤回时，贴边收拢的队员可能正挡在领袖的去路上。若归槽需要迎面穿过领袖，
						// 先沿自己的军令路线让开，等领袖通过后再归槽。终点仍按原编制逐一入位。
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
						MarchScratch[Unit] = FollowWaypoint(Unit, State.Slot, MarchScratch[Unit]);
						if (Group.bWait && bActive && !MarchScratch[Unit].IsNearlyZero())
						{
							// 行军节奏按原编制的落后距离计算。过门时临时槽位会跳变，不能带着领袖忽快忽慢。
							const float Lag = State.bCompressed ? (Units.Pos2D[Unit] - Slot).Size() : Error;
							const float Response = FMath::Clamp(1.0f - Lag / Group.SeparationDistance, 0.25f, 0.95f);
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

void FWSFBattleSimulation::ApplyTacticalMovement(int32 Index, FVector2f& Direction, float& Speed, bool& bBrace)
{
	const auto& Squad = Squads[Units.SquadIndex[Index]];
	const auto& Agent = TacticalUnits[Index];
	const auto& Intent = Agent.Intent;
	const auto Command = GetFactionMacroCommand(Squad.FactionId);
	if (Squad.bIsRouting || Command == EWSFMacroCommandType::SoundRetreat)
	{
		return;
	}
	bBrace = IsUnitBracing(Index) || IsUnitShielding(Index);
	if (!UnitCapabilities(Index).CanUseAll(EWSFCapability::Move) || Command == EWSFMacroCommandType::HoldAndBrace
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
	if (Agent.Target == INDEX_NONE || !Units.bAlive[Agent.Target])
	{
		Direction = FVector2f::ZeroVector;
		return;
	}

	const FVector2f Target = Units.Pos2D[Agent.Target];
	const FVector2f Delta = Target - Position;
	const float Distance = Delta.Size();
	const bool bRanged = Squad.TrajectoryType != EWSFProjectileTrajectory::None;
	const auto Phase = ChargeRuns[Index].Phase;
	const bool bCharge = Intent.Move == EWSFBehaviorMove::Charge && Phase != FChargeRun::EPhase::Melee;
	const float Contact = bRanged ? 0.0f : Units.Radius[Index] + Units.Radius[Agent.Target];
	const float Desired = Contact + (Intent.Distance > 0.0f ? Intent.Distance
		: GetAttackRangeAgainst(Index, Agent.Target) * 0.85f);

	// 冲击只认朝向目标的闭合速度，口径与碰撞结算一致。贴身后被挤开数厘米时，
	// 已失去冲势的单位按普通近战距离驻留，避免在推挤的每一步重新起冲。
	const bool bClosing = bCharge && Phase == FChargeRun::EPhase::Charging
		&& FVector2f::DotProduct(Units.Vel2D[Index], Delta) > WSFBattleSimInternal::MinImpactSpeed * Distance;
	if (Intent.Move == EWSFBehaviorMove::Withdraw
		|| (Intent.Move == EWSFBehaviorMove::KeepDistance && Distance < Desired * 0.85f))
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
	return !Squads[Squad].bIsRouting && UnitCapabilities(Index).CanUseAll(EWSFCapability::Charge)
		&& (TacticalUnits[Index].Intent.Move == EWSFBehaviorMove::Charge
			|| GetFactionMacroCommand(Units.FactionId[Index]) == EWSFMacroCommandType::AllOutCharge);
}

bool FWSFBattleSimulation::CanUnitAttack(int32 Index) const
{
	const int32 Squad = Units.SquadIndex[Index];
	const bool bTactical = IsTacticalUnit(Index);
	if (!bTactical && (!Squads.IsValidIndex(Squad) || !Squads[Squad].bExplicitCapabilities))
	{
		return true;
	}
	const auto Attack = bTactical ? TacticalUnits[Index].Intent.Attack : EWSFBehaviorAttack::Auto;
	const bool bRanged = Squads[Units.SquadIndex[Index]].TrajectoryType != EWSFProjectileTrajectory::None;
	if (Attack != EWSFBehaviorAttack::Auto && Attack != (bRanged ? EWSFBehaviorAttack::Ranged : EWSFBehaviorAttack::Melee))
	{
		return false;
	}
	// 行军、退避和推挤均可能留下速度。只有获得移动射击授权的单位才可在移动中发射。
	EWSFCapability Required = EWSFCapability::Target | (bRanged ? EWSFCapability::Ranged : EWSFCapability::Melee);
	if (bRanged && Units.Vel2D[Index].SizeSquared() > 400.0f)
	{
		Required |= EWSFCapability::MovingFire;
	}
	return UnitCapabilities(Index).CanUseAll(Required);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

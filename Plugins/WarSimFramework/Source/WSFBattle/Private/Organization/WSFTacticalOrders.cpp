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

/** 一组成员共享领袖、朝向和行军状态。暂停预览允许更新槽位，不得推进路线或消耗追击额度。 */
struct FWSFBattleSimulation::FTacticalGroupFrame
{
	int32 Leader;
	int32 Source;
	FVector2f Origin;
	float Sin;
	float Cos;
	float FixedDt;
	bool bAdvance;
	bool bCombat;
	bool bActive;
	bool bGroupOrder;
	bool bAtGoal;
	bool bMatch;
};

/** 一支军团在本步的阵型参考系。March 借用当前军令，使用期止于本军团执行完成。 */
struct FWSFBattleSimulation::FTacticalSlotFrame
{
	FWSFSquadMarch* March;
	FVector2f Base;
	FVector2f Outer;
	float LocalCos;
	float LocalSin;
	bool bOrdered;
	bool bConstrain;
	bool bDecide;
	float Scale = 1.0f;
	float Allowance = 0.0f;
	bool bPassing = false;
};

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
		const FTacticalGroupFrame Frame{Leader, Source, Origin, Sin, Cos, FixedDt,
			bAdvance, bCombat, bActive, bGroupOrder, bAtGoal, bMatch};
		float Pace = 1.0f;
		for (auto& Member : Group.Members)
		{
			UpdateMemberOrders(Group, Member, Frame, Marches, Pace);
		}
		if (bActive)
		{
			TacticalUnits[Leader].Pace = FMath::Clamp(Pace, 0.25f, 1.0f);
		}
	}
}

void FWSFBattleSimulation::UpdateMemberOrders(
	FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
	TArrayView<FWSFSquadMarch> Marches, float& Pace)
{
	auto& Squad = Squads[Member.Index];
	if (Squad.LocalSlotOffsets.Num() != Squad.AliveCount)
	{
		RebuildTacticalSlots(Squad);
	}
	// 军令按军团读取一次。无领袖时仅直接受令的成员按固定路线移动。
	auto* March = Marches.FindByPredicate([&](const auto& Order) { return Order.SquadId == Squad.SquadId; });
	const bool bOrdered = !Squad.bIsRouting && (Frame.bGroupOrder || March);
	const auto& Profile = *Squad.BehaviorProfile;
	const bool bDecide = Frame.bCombat && !bOrdered && !Squad.bIsRouting
		&& GetFactionMacroCommand(Squad.FactionId) != EWSFMacroCommandType::SoundRetreat;
	const bool bConstrain = bDecide && Profile.Discipline.Limit > 0 && CurrentPhase != EWSFBattlePhase::Pursuit;
	FVector2f Base = Frame.bActive ? Frame.Origin : Squad.TargetAnchorPos2D;
	const FVector2f Outer = Frame.bActive && Member.Index != Frame.Source ? Member.Offset : FVector2f::ZeroVector;
	float LocalSin = Frame.Sin;
	float LocalCos = Frame.Cos;
	if (!Frame.bActive)
	{
		WSFFloatMath::SinCosRad(Squad.FacingRad, LocalSin, LocalCos);
	}
	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
	// 军令期间由路线持有阵心。无领袖队伍在首次接敌前按全队重心行军，
	// 接敌后冻结参考点，避免个别追兵反过来拖动全军。零步刷新不消耗后撤距离。
	if (!bConstrain)
	{
		Member.bFallingBack = false;
		Member.bAnchored = false;
		Member.bEngaged = false;
		Member.LastReformFrame = TacticalFrame;
		Member.ReformTarget = INDEX_NONE;
		Member.EngagedEnemy = {};
		Member.Retreated = 0.0f;
		Member.Advanced = 0.0f;
	}
	else
	{
		const bool bLeading = Frame.bActive && !Profile.Tactics.IsEmpty() && !TacticalUnits[Frame.Leader].LineDirection.IsNearlyZero();
		if (!Member.bAnchored || (!Member.bEngaged && Frame.bAdvance && (!Frame.bActive || bLeading)))
		{
			Member.CombatAnchor = Frame.bActive ? Frame.Origin : Squad.AnchorPos2D;
			Member.bAnchored = true;
			Member.bEngaged |= Frame.bActive && Profile.Tactics.IsEmpty();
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
		if (Member.bFallingBack && Frame.bAdvance)
		{
			Member.ReformTarget = INDEX_NONE;
			const float Step = FMath::Min(Rules.RetreatDistance - Member.Retreated,
				FMath::Max(0.0f, Squad.SoldierDefaults.MoveSpeed) * Frame.FixedDt * 0.55f);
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
		else if (Frame.bAdvance && Member.bEngaged && Rules.RetreatRatio == 0
			&& GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::AdvanceAndEngage)
		{
			AdvanceCombatAnchor(Member, Rules, Body, Frame.FixedDt, Frame.bActive);
		}
		else if (Frame.bAdvance)
		{
			Member.ReformTarget = INDEX_NONE;
		}
		Base = Member.CombatAnchor;
	}

	FTacticalSlotFrame Slots{March, Base, Outer, LocalCos, LocalSin, bOrdered, bConstrain, bDecide};
	PublishTacticalSlots(Group, Member, Frame, Slots, Body);

	// 所有槽位确定后再采集。响应者的选择不得受到同一轮其他成员新意图的影响。
	if (!Profile.Tactics.IsEmpty())
	{
		UpdateSquadDecision(Member, Group, Frame.bAdvance, bDecide);
		TryResumeSquadAdvance(Group, Member, Frame, bConstrain);
	}
	ApplyMemberOrders(Group, Member, Frame, Slots, Body, Pace);
}

void FWSFBattleSimulation::TryResumeSquadAdvance(const FTacticalGroup& Group, FTacticalSquad& Member,
	const FTacticalGroupFrame& Frame, bool bConstrain)
{
	const auto& Squad = Squads[Member.Index];
	const auto& Facts = Member.Tactic.Facts;
	const auto& Sight = Facts.Situation;
	const int32 Enemy = Squad.TargetEnemySquadIndex;
	const int32 PreviousSquad = Member.EngagedEnemy.SquadIndex();
	const bool bCleared = Squads.IsValidIndex(PreviousSquad)
		? Squads[PreviousSquad].AliveCount == 0 || Squads[PreviousSquad].bIsRouting
		: Member.EngagedEnemy.IsHero() && !Units.bAlive[Heroes[Member.EngagedEnemy.HeroIndex()].UnitSoAIndex];
	constexpr int64 StableTargetFrames = 30;
	const bool bReassigned = FTacticalEnemyKey::FromSquad(Enemy) != Member.EngagedEnemy
		&& TacticalFrame - Member.PrimarySince >= StableTargetFrames;

	// 只有独立推进的军团可以解除当前战线。暂停刷新、集体编组和主动后撤都不改写接战状态。
	const bool bIndependentAdvance = Frame.bAdvance && bConstrain && Member.bEngaged
		&& (!Frame.bActive || Group.Members.Num() == 1) && !Member.bFallingBack
		&& GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::AdvanceAndEngage;
	if (!bIndependentAdvance)
	{
		return;
	}

	// 原目标尚存时要等新方向稳定。默认追击距离下也可沿原战线继续前进，此时仍使用剩余额度。
	const bool bCanLeaveLine = bCleared || bReassigned
		|| (Squad.BehaviorProfile->PursuitDistance == 0 && !Facts.Targets
			&& TacticalFrame - Member.PrimarySince >= StableTargetFrames && Member.Advanced < Sight.PursuitLimit);
	if (!bCanLeaveLine || !Squads.IsValidIndex(Enemy) || Squads[Enemy].AliveCount <= 0 || !Squads[Enemy].bVisibleToEnemy)
	{
		return;
	}

	const bool bFormationReady = Facts.Alive > 0 && !Facts.Contacts && !Facts.Incoming && !Facts.Avoiding
		&& Facts.Outside * 4 <= Facts.Alive;
	if (!bFormationReady)
	{
		return;
	}

	// 新主敌进入观察圈允许接续推进，另一支仍在交战的军团或独立武将则会阻止转移。
	const bool bSightAllowsAdvance = Sight.ObservedUnit == INDEX_NONE || Sight.EnemySquad == Enemy
		|| (Squads.IsValidIndex(Sight.EnemySquad) && Squads[Sight.EnemySquad].bIsRouting);
	if (!bSightAllowsAdvance)
	{
		return;
	}
	const bool bCanAct = Squad.MemberUnitIndices.ContainsByPredicate([this](int32 Unit)
	{
		return Units.bAlive[Unit] && Units.StaggerTimer[Unit] <= 0
			&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Target | EWSFCapability::Move);
	});
	if (!bCanAct)
	{
		return;
	}

	Member.bEngaged = false;
	Member.EngagedEnemy = {};
	Member.ReformTarget = INDEX_NONE;
	if (bCleared || bReassigned)
	{
		Member.Advanced = 0.0f;
		Member.Retreated = 0.0f;
	}
}

void FWSFBattleSimulation::PublishTacticalSlots(
	FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
	FTacticalSlotFrame& Slots, const FWSFMovementBodySpec& Body)
{
	auto& Squad = Squads[Member.Index];
	Slots.Scale = Slots.March ? Slots.March->SlotScale : 1.0f;
	bool bRegroup = false;
	if (Slots.March && Frame.bAdvance && Slots.March->bMatchArrival)
	{
		bRegroup = !Frame.bActive;
		Slots.March->bMatchArrival = false;
	}
	if (Frame.bAdvance && Slots.March && Frame.bActive && Slots.bOrdered && Member.Formation->bCompressAtObstacles)
	{
		// 以实际行军路线和领袖周围的槽位共同判断瓶颈。即便领袖已出门，
		// 仍须等待队尾脱离最后一个转角，避免两侧成员为追逐移动中的阵型互相穿插。
		const bool bObstructed = Squad.LocalSlotOffsets.ContainsByPredicate([&](FVector2f Offset)
		{
			const auto Slot = Slots.Base + WSFBattleSimInternal::RotateVector2D(Slots.Outer + Offset * Slots.Scale, Slots.LocalCos, Slots.LocalSin);
			return !ObstacleField.IsFree(BattleField, Slot, Body);
		});
		const bool bNearCorner = Slots.March->Members.ContainsByPredicate([&](const auto& Row)
		{
			return Row.Route.Waypoints.IsValidIndex(Row.Next + 1)
				&& FVector2f::DistSquared(Units.Pos2D[Row.UnitIndex], Row.Route.Waypoints[Row.Next])
					<= FMath::Square(6.0f * Body.Radius);
		});
		if (Slots.March->bPassing || bObstructed || bNearCorner)
		{
			const bool bClear = UpdateMarchPassage(*Slots.March, Body);
			bRegroup = Slots.March->bPassing && bClear && !bObstructed;
			Slots.March->bPassing = bObstructed || !bClear;
		}
	}
	Slots.bPassing = Slots.March && Slots.March->bPassing && Slots.bOrdered && Frame.bActive;
	// 密集阵型抵达时，先到者可能把后到者封在内圈。只在首次判定持续受阻时
	// 重新匹配，允许内圈成员就近补位，不让相互推挤的成员每帧交换目标。
	if (Frame.bAdvance && Frame.bAtGoal && Slots.March && !Slots.bPassing && Slots.March->Members.ContainsByPredicate([](const auto& Row)
	{
		return Row.StalledTicks == FWSFMarchMember::BlockedThreshold - 1;
	}))
	{
		bRegroup = true;
	}
	if ((Frame.bMatch || bRegroup) && Member.Formation->Layout != EWSFSlotLayout::Custom)
	{
		const auto Center = Slots.Base + WSFBattleSimInternal::RotateVector2D(Slots.Outer, Slots.LocalCos, Slots.LocalSin);
		MatchTacticalSlots(Squad, Frame.bActive ? Frame.Leader : INDEX_NONE, Center, Slots.LocalCos, Slots.LocalSin, Slots.March);
	}
	// 变成多排后，成员换到另一侧本就需要穿过若干排。按外层相对首排增加的跨度
	// 抵扣这段队内调整距离，避免领袖因等待横向归槽而长期堵在门口。
	float Extent = 0.0f;
	if (Frame.bAdvance && Slots.bOrdered && Frame.bActive && Group.bWait && Member.Formation->Layout != EWSFSlotLayout::Custom)
	{
		for (const FVector2f& Offset : Squad.LocalSlotOffsets)
		{
			Extent = FMath::Max(Extent, Offset.SizeSquared());
		}
	}
	const float FirstRank = FMath::Max(Member.Formation->Spacing, Member.Formation->RowSpacing);
	Slots.Allowance = FMath::Max(0.0f, FMath::Sqrt(Extent) - FirstRank) * Slots.Scale * 2.0f;
	const bool bResolve = Frame.bActive && !Slots.bPassing && Member.Formation->bCompressAtObstacles;
	if (bResolve)
	{
		const auto Center = Slots.Base + WSFBattleSimInternal::RotateVector2D(Slots.Outer, Slots.LocalCos, Slots.LocalSin);
		ResolveBlockedSlots(Squad, Group, Center, Slots.LocalCos, Slots.LocalSin, Slots.Scale, Body, Frame.bCombat && !Slots.bOrdered);
	}
	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Unit])
		{
			continue;
		}
		auto& State = TacticalUnits[Unit];
		if (Frame.bAdvance)
		{
			State.Execution = {};
			State.Execution.bOrdered = Slots.bOrdered;
		}
		// 阵型偏角跟随槽号，不跟随单位编号。圆心没有径向，自定义槽表也不含队内领袖。
		const int32 SlotIndex = Units.SlotIndexInSquad[Unit];
		const auto SlotOffset = Squad.LocalSlotOffsets[SlotIndex];
		State.SlotFacing = Frame.bActive ? Group.Heading : Squad.FacingRad;
		if (Member.Formation->Layout == EWSFSlotLayout::Ring && Member.Formation->bRingFacesOutward && !SlotOffset.IsNearlyZero())
		{
			State.SlotFacing += WSFFloatMath::Atan2Rad(SlotOffset.Y, SlotOffset.X);
		}
		else if (Member.Formation->Layout == EWSFSlotLayout::Custom && Unit != Frame.Leader && !Member.Formation->CustomFacingDegrees.IsEmpty())
		{
			const bool bSkipLeader = Frame.bActive && Member.Index == Frame.Source && SlotIndex > Units.SlotIndexInSquad[Frame.Leader];
			const int32 Rank = SlotIndex - (bSkipLeader ? 1 : 0);
			if (Member.Formation->CustomFacingDegrees.IsValidIndex(Rank))
			{
				State.SlotFacing += FMath::DegreesToRadians(Member.Formation->CustomFacingDegrees[Rank]);
			}
		}
		State.SlotFacing = WSFFloatMath::WrapAnglePi(State.SlotFacing);
		const auto Slot = Slots.Base + WSFBattleSimInternal::RotateVector2D(
			Slots.Outer + SlotOffset * Slots.Scale, Slots.LocalCos, Slots.LocalSin);
		if (!bResolve || Unit == Frame.Leader)
		{
			State.Slot = Slot;
			State.bCompressed = false;
		}
		if (Slots.bPassing && Unit != Frame.Leader)
		{
			// 只发布本步真实的行军目标，等待时目标就在脚下。正式槽位仍由军令持有。
			const FVector2f Position = Units.Pos2D[Unit];
			State.Slot = Position;
			if (Frame.bAdvance)
			{
				// 地形代价和各自的起终点可能让同队成员选择不同开口。先通过者在归队距离外
				// 等待领袖追上，不能因沿独立路线冲到敌前而提前触发整队接战。
				// 仍在入口绕墙的成员可能横向远离槽位，只有更接近终点才算领先。
				auto& Step = MarchScratch[Unit];
				if (Group.bWait && !Frame.bAtGoal && FVector2f::DotProduct(Position - Slot, Step) > 0.0f
					&& FVector2f::DistSquared(Position, Slot) > FMath::Square(Group.RegroupDistance)
					&& FVector2f::DistSquared(Position, Slots.March->Goal) < FVector2f::DistSquared(Frame.Origin, Slots.March->Goal))
				{
					Step = FVector2f::ZeroVector;
				}
				State.Slot += Step;
			}
			State.bCompressed = true;
		}
	}
}

void FWSFBattleSimulation::ApplyMemberOrders(
	FTacticalGroup& Group, FTacticalSquad& Member, const FTacticalGroupFrame& Frame,
	const FTacticalSlotFrame& Slots, const FWSFMovementBodySpec& Body, float& Pace)
{
	auto& Squad = Squads[Member.Index];
	const auto& Profile = *Squad.BehaviorProfile;
	const bool bConfigured = !Profile.Tactics.IsEmpty();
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
		State.Discipline = Slots.bConstrain ? Limits : FWSFCombatDiscipline{};
		State.bPursuitSpent = Slots.bConstrain && Member.Advanced >= (bConfigured && Profile.PursuitDistance > 0
		? Profile.PursuitDistance : Limits.Limit);
		State.bLimited = false;
		State.bFallingBack = Member.bFallingBack;
		if (!Slots.bConstrain)
		{
			State.bRegrouping = false;
		}
		// 脱队和归队条件按当前可用槽位判断，临时压缩队形时也能完成集结。
		const float Error = (Units.Pos2D[Unit] - State.Slot).Size();
		const float Threshold = State.Leader == EWSFLeaderState::Separated
			? Group.RegroupDistance : Group.SeparationDistance;
		EWSFLeaderState Current = EWSFLeaderState::Unassigned;
		if (Frame.Leader != INDEX_NONE)
		{
			Current = EWSFLeaderState::Fallen;
			if (Frame.bActive)
			{
				Current = Error > Threshold ? EWSFLeaderState::Separated : EWSFLeaderState::Active;
			}
		}
		if (State.Leader != Current || State.bCombat != Frame.bCombat)
		{
			State.Leader = Current;
			State.Memory = {};
			State.bDirty = true;
		}
		if (State.bDirty || (State.Target != INDEX_NONE && !Units.bAlive[State.Target])
			|| (Frame.bAdvance && (!bConfigured || !Slots.bDecide) && (TacticalFrame + Unit) % 3 == 0))
		{
			EvaluateTactics(Unit, Member, Group, Frame.bCombat);
		}

		if (!bConfigured && Slots.bConstrain && State.Target != INDEX_NONE && Units.bAlive[State.Target]
			&& State.TargetDistance >= 0 && State.TargetDistance <= State.AttackRange)
		{
			Member.bEngaged = true;
			// 未启用整队策略的旧模板只记录军团，独立武将沿用无军团的旧语义。
			Member.EngagedEnemy = FTacticalEnemyKey::FromSquad(Units.SquadIndex[State.Target]);
		}

		// 接敌前允许默认军团推进。阵心锁定后，失去目标的独立成员只归位，
		// 避免默认寻敌方向与归队解除圈交替接管。保留原始攻击授权和规则记忆。
		if (Slots.bConstrain && Member.bEngaged && State.Target == INDEX_NONE
			&& State.Intent.Move == EWSFBehaviorMove::Default)
		{
			State.Intent.Move = UnitCapabilities(Unit).CanUseAll(EWSFCapability::Follow)
				? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Hold;
		}

		// 有领袖时全组跟随同一道军令。失去领袖后只有直接受令的军团继续沿已规划路线行进。
		// 保留行为的攻击通道和冷却，移动通道临时服从军令，不能让追敌、举盾或退避把人拉回去。
		if (Frame.bAdvance && Frame.bCombat && Frame.bGroupOrder && !Squad.bIsRouting)
		{
			CombatMarchUnits[Unit] = true;
		}
		if (Frame.bAdvance && (!Frame.bCombat || IsCombatMarching(Unit)))
		{
			const auto Move = !Frame.bCombat ? State.Intent.Move
				: Frame.bGroupOrder && UnitCapabilities(Unit).CanUseAll(EWSFCapability::Follow)
					? EWSFBehaviorMove::Slot : EWSFBehaviorMove::Default;
			State.Execution.Move = Unit == Frame.Leader ? EWSFBehaviorMove::Default : Move;
			if (Move == EWSFBehaviorMove::Hold || !UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move))
			{
				MarchScratch[Unit] = FVector2f::ZeroVector;
			}
			else if (Move == EWSFBehaviorMove::Slot && Unit != Frame.Leader)
			{
				// 战中撤回时，贴边收拢的队员可能正挡在领袖的去路上。若归槽需要迎面穿过领袖，
				// 先沿自己的军令路线让开，等领袖通过后再归槽。终点按最新分配的槽号入位。
				const FVector2f Offset = Units.Pos2D[Unit] - Frame.Origin;
				const FVector2f ToSlot = State.Slot - Units.Pos2D[Unit];
				if (Frame.bCombat && Frame.bGroupOrder && Frame.bActive && !Frame.bAtGoal
					&& FVector2f::DotProduct(Offset, MarchScratch[Frame.Leader]) > 0.0f
					&& FVector2f::DotProduct(Offset, State.Slot - Frame.Origin) < 0.0f
					&& FMath::Square(FVector2f::CrossProduct(Offset, ToSlot))
						< FMath::Square(Body.Radius + Units.Radius[Frame.Leader]) * ToSlot.SizeSquared())
				{
					// 先到终点的队员在原地等候。让行者已经在前方，不能再让领袖为它减速。
					continue;
				}
				if (!Slots.bPassing)
				{
					MarchScratch[Unit] = FollowWaypoint(Unit, State.Slot, MarchScratch[Unit]);
				}
				if (Group.bWait && Frame.bActive && !MarchScratch[Unit].IsNearlyZero())
				{
					// 过门时的临时目标会跳变，按常规槽位的偏差调节速度。
					const auto& Original = Squad.LocalSlotOffsets[Units.SlotIndexInSquad[Unit]];
					const auto Slot = Slots.Base + WSFBattleSimInternal::RotateVector2D(Slots.Outer + Original * Slots.Scale, Slots.LocalCos, Slots.LocalSin);
					// 前方成员等领袖追上时不能反过来让领袖减速。
					if (Slots.bPassing && FVector2f::DotProduct(Units.Pos2D[Unit] - Slot, MarchScratch[Unit]) > 0.0f
						&& FVector2f::DistSquared(Units.Pos2D[Unit], Slots.March->Goal) < FVector2f::DistSquared(Frame.Origin, Slots.March->Goal))
					{
						continue;
					}
					const float Lag = State.bCompressed ? (Units.Pos2D[Unit] - Slot).Size() : Error;
					const float Response = FMath::Clamp(1.0f - (Lag - Slots.Allowance) / Group.SeparationDistance, 0.25f, 0.95f);
					Pace = FMath::Min(Pace, Response * Units.MoveSpeed[Unit] / FMath::Max(1.0f, Units.MoveSpeed[Frame.Leader]));
				}
			}
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

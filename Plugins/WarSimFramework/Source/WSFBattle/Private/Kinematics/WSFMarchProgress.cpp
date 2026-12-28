// Copyright WarSim Team. All Rights Reserved.

// 布阵与战中行军共用的推进、让行与交令条件。实际位移仍由运动学求解。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFBattleSimulation::StepDeploymentMarch(TArrayView<FWSFSquadMarch> Marches, float FixedDt)
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill
		|| bManagedByWorld || !MarchOrders.IsEmpty() || Marches.IsEmpty()
		|| !FMath::IsFinite(FixedDt) || FixedDt <= 0.0f)
	{
		return false;
	}

	// 外部批次先整批核对。拒绝其他模拟器或旧会话的军令，换阵与瞬时部署后也必须重新规划。
	TBitArray<TInlineAllocator<4>> Submitted(false, Squads.Num());
	for (const auto& March : Marches)
	{
		if (March.Session != MarchSession || March.Members.IsEmpty())
		{
			return false;
		}
		const int32 SquadIndex = Units.SquadIndex[March.Members[0].UnitIndex];
		if (!Squads.IsValidIndex(SquadIndex) || Submitted[SquadIndex])
		{
			return false;
		}
		const auto& Squad = Squads[SquadIndex];
		if (Squad.SquadId != March.SquadId || Squad.DeploymentRevision != March.DeploymentRevision
			|| March.Members.Num() != Squad.AliveCount)
		{
			return false;
		}
		Submitted[SquadIndex] = true;
	}

	TGuardValue<bool> Guard(bInFixedTick, true);
	Units.PrevPos2D = Units.Pos2D;
	UpdateMarchRoutes(Marches);
	AdvanceMarches(Marches, FixedDt);
	RefreshVisibility();
	return true;
}

bool FWSFBattleSimulation::UpdateMarchPassage(FWSFSquadMarch& March, const FWSFMovementBodySpec& Body)
{
	// 路点是通道内的可行样本，并非所有人的必经点。前方一段已有净空时，
	// 保留成员当前的横向位置，允许多个圆盘并排通过。只在临近拐角时探测，不能抄近路跳过远处的绕行。
	const float Width = 2.0f * Body.Radius;
	bool bClear = true;
	for (auto& Member : March.Members)
	{
		const auto& Points = Member.Route.Waypoints;
		if (!Member.Route.IsSuccess() || !Points.IsValidIndex(Member.Next + 1))
		{
			continue;
		}
		const int32 Unit = Member.UnitIndex;
		const FVector2f From = Units.Pos2D[Unit];
		const FVector2f Corner = Points[Member.Next];
		if (FVector2f::DistSquared(From, Corner) > FMath::Square(3.0f * Width))
		{
			// 远处的下一道弯不能让整队在两处瓶颈之间一直脱离领袖。
			continue;
		}

		auto& Step = MarchScratch[Unit];
		const FVector2f Next = Points[Member.Next + 1];
		if (ObstacleField.IsCorridorClear(BattleField, From, Next, Body))
		{
			++Member.Next;
			Step = Next - From;
			bClear &= !Points.IsValidIndex(Member.Next + 1)
				|| FVector2f::DistSquared(From, Next) > FMath::Square(3.0f * Width);
			continue;
		}

		bClear = false;
		const FVector2f Forward = (Next - Corner).GetSafeNormal();
		const float Ahead = FVector2f::DotProduct(Next - From, Forward);
		const FVector2f Lane = From + Forward * FMath::Min(Width, Ahead);
		if (Ahead > 0.0f && FVector2f::DotProduct(Corner - From, Forward) > 0.0f
			&& ObstacleField.IsCorridorClear(BattleField, From, Lane, Body)
			&& ObstacleField.IsCorridorClear(BattleField, Lane, Next, Body))
		{
			Step = Lane - From;
		}

		// 净空收窄时仅给同向、同列且实际更靠前的成员让路。前排离开后立即跟进，
		// 不按名册编号向后补位，也不阻止反向军令或相邻列从侧面通过。
		const FVector2f Direction = Step.GetSafeNormal();
		QueryNeighborScratch.Reset();
		SpatialHash.QueryOverlappingDiscs(From, Body.Radius + Width * 0.25f,
			Units.Pos2D, Units.Radius, QueryNeighborScratch, Unit);
		for (int32 Other : QueryNeighborScratch)
		{
			const FVector2f Gap = Units.Pos2D[Other] - From;
			if (Units.bAlive[Other] && Units.SquadIndex[Other] == Units.SquadIndex[Unit]
				&& FVector2f::DotProduct(Gap, Direction) > Width * 0.75f
				&& FMath::Abs(FVector2f::CrossProduct(Gap, Direction)) < Body.Radius
				&& FVector2f::DotProduct(MarchScratch[Other], Direction) > 0.0f
				&& ObstacleField.CanInteractLocally(BattleField, From, Units.Pos2D[Other]))
			{
				Step = FVector2f::ZeroVector;
				break;
			}
		}
	}
	return bClear;
}

FVector2f FWSFBattleSimulation::FindMarchYieldOffset(int32 UnitIndex)
{
	// 只查接触中的友军。并排行进、队尾追赶及隔墙单位都不参与迎面让行。
	const FVector2f Position = Units.Pos2D[UnitIndex];
	const auto Direction = [](FVector2f Vector)
	{
		const float LengthSq = Vector.SizeSquared();
		return LengthSq > SMALL_NUMBER ? Vector / FMath::Sqrt(LengthSq) : FVector2f::ZeroVector;
	};
	const FVector2f Heading = Direction(MarchScratch[UnitIndex]);
	QueryNeighborScratch.Reset();
	SpatialHash.QueryOverlappingDiscs(Position, Units.Radius[UnitIndex] + 0.1f,
		Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitIndex);
	for (int32 Other : QueryNeighborScratch)
	{
		if (!Units.bAlive[Other] || Units.FactionId[UnitIndex] != Units.FactionId[Other]
			|| !Squads.IsValidIndex(Units.SquadIndex[Other]))
		{
			continue;
		}
		const FVector2f Opposite = Units.Pos2D[Other];
		const FVector2f Normal = Direction(Opposite - Position);
		if (FVector2f::DotProduct(Heading, Normal) < 0.9f
			|| FVector2f::DotProduct(Direction(MarchScratch[Other]), Normal) > -0.9f
			|| !ObstacleField.CanInteractLocally(BattleField, Position, Opposite))
		{
			continue;
		}

		// 两人都从本步结束时的只读快照仲裁。先由编号较大的军团让行，同军团则按槽号。
		const auto Id = Squads[Units.SquadIndex[UnitIndex]].SquadId;
		const auto OtherId = Squads[Units.SquadIndex[Other]].SquadId;
		const bool bYield = Id == OtherId ? Units.SlotIndexInSquad[UnitIndex] > Units.SlotIndexInSquad[Other] : OtherId < Id;
		const FVector2f Side = FVector2f(-Normal.Y, Normal.X) * (Units.Radius[UnitIndex] + Units.Radius[Other]);
		FWSFNavTerrainCostProfile Costs, OtherCosts;
		const auto Body = GetMovementBody(UnitIndex, Costs);
		const auto OtherBody = GetMovementBody(Other, OtherCosts);
		auto FreeSide = [&](FVector2f Start, const FWSFMovementBodySpec& Probe)
		{
			for (const FVector2f Offset : {Side, -Side})
			{
				if (ObstacleField.IsCorridorClear(BattleField, Start, Start + Offset, Probe))
				{
					return Offset;
				}
			}
			return FVector2f::ZeroVector;
		};
		const FVector2f Offset = FreeSide(Position, Body);
		if (!bYield && !FreeSide(Opposite, OtherBody).IsNearlyZero())
		{
			return FVector2f::ZeroVector;
		}
		if (!Offset.IsNearlyZero())
		{
			return Offset;
		}
		if (bYield && !FreeSide(Opposite, OtherBody).IsNearlyZero())
		{
			return FVector2f::ZeroVector;
		}

		// 通道两侧分别只够让出半个身位时，双方沿各自前进方向的同一侧错身。
		for (const FVector2f Half : {Side * 0.5f, Side * -0.5f})
		{
			if (ObstacleField.IsCorridorClear(BattleField, Position, Position + Half, Body)
				&& ObstacleField.IsCorridorClear(BattleField, Opposite, Opposite - Half, OtherBody))
			{
				return Half;
			}
		}
	}
	return FVector2f::ZeroVector;
}

// 行军时整队策略已挂起，按本步成员仍能观察到的目标判断是否交令。发令和推进共用一套分母与敌队归并规则。
// 发令只确认当前射程，行进时还要满足理想距离、路线方向和安全距离。冷却、驻定要求与硬直不影响站位判断。
int32 FWSFBattleSimulation::GetMarchFireTarget(const FWSFSquadMarch& Order, const FWSFSquadRuntime& Squad, bool bOnRequest)
{
	if (Squad.bUnarmed)
	{
		return INDEX_NONE;
	}
	const auto& Profile = *Squad.BehaviorProfile;
	const float Reach = Profile.EngagementDistance > 0 ? Profile.EngagementDistance
		: Profile.DetectionDistance > 0 ? Profile.DetectionDistance
		: FMath::Max3(1250.0f, Profile.SafeDistance, FMath::Max(Squad.SoldierDefaults.AttackRange, Squad.MaxWeaponRange) * 1.25f);
	// 与战术采样分时复用同一块空间。只清空本步实际收到报告的项，不在每支队伍的行军步扫描全场军团。
	const int32 Count = Squads.Num() + Heroes.Num();
	if (ObservationScratch.Num() < Count)
	{
		ObservationScratch.SetNum(Count);
		ObservedEnemies.Reserve(Count);
	}
	ObservedEnemies.Reset();
	int32 Available = 0, Melee = 0;
	for (const auto& Row : Order.Members)
	{
		const int32 Unit = Row.UnitIndex;
		if (!Units.bAlive[Unit])
		{
			continue;
		}
		const auto& Grants = UnitCapabilities(Unit);
		if (UnitTrajectory(Unit) == EWSFProjectileTrajectory::None)
		{
			Melee += Grants.CanUseAll(EWSFCapability::Melee | EWSFCapability::Target);
			continue;
		}
		if (!Grants.CanUseAll(EWSFCapability::Ranged | EWSFCapability::Target))
		{
			continue;
		}
		++Available;
		const int32 Target = TacticalUnits[Unit].Target;
		if (Target == INDEX_NONE || !Units.bAlive[Target] || !Grants.CanUseAll(EWSFCapability::Turn))
		{
			continue;
		}
		const auto Position = Units.Pos2D[Unit];
		const auto Enemy = Units.Pos2D[Target] - Position;
		const float DistanceSq = Enemy.SizeSquared();
		if (!bOnRequest)
		{
			// 敌人须在进军方向上且目标点会侵入安全距离。撤离、横移或在射程内调整阵位仍执行原令。
			const auto ToGoal = Order.Goal + Row.Offset - Position;
			const float Along = FVector2f::DotProduct(ToGoal, Enemy);
			if (!Row.Route.IsSuccess() || Along <= 0 || DistanceSq > FMath::Square(Reach))
			{
				continue;
			}
			const float Error = ToGoal.Size();
			if (Error < Profile.AvoidDistance || Along >= Error * (Error + Profile.SafeDistance)
				|| FMath::Abs(FVector2f::CrossProduct(ToGoal, Enemy)) >= Error * Profile.SafeDistance)
			{
				continue;
			}
		}
		const auto* Mode = ActiveWeapon(Unit);
		const float Inner = Mode ? Mode->MinimumRange : 0.0f;
		const float Outer = GetAttackRangeAgainst(Unit, Target);
		const float Far = bOnRequest ? Outer : FMath::Lerp(Inner, Outer, Profile.FarRatio);
		if (Outer <= 0 || Outer < Inner || DistanceSq < FMath::Square(Inner) || DistanceSq > FMath::Square(Far)
			|| !HasUnitSight(Unit, Target))
		{
			continue;
		}
		const int32 Owner = Units.SquadIndex[Target];
		const int32 Key = Owner != INDEX_NONE ? Owner : Squads.Num() + Units.HeroRuntimeIndex[Target];
		auto& EnemyRow = ObservationScratch[Key];
		if (EnemyRow.Witnesses++ == 0)
		{
			ObservedEnemies.Add(Key);
		}
		EnemyRow.DistanceSq = FMath::Min(EnemyRow.DistanceSq, DistanceSq);
	}
	// 有效票数优先，票数相同优先续用，其次比较距离和编号。跨帧保存的武将编号不受增援新军团影响。
	const float Required = Profile.FormedFireRatio * Available;
	int32 Best = INDEX_NONE, Votes = 0;
	float NearestSq = MAX_flt;
	for (const int32 Key : ObservedEnemies)
	{
		auto& Row = ObservationScratch[Key];
		const int32 Enemy = Key < Squads.Num() ? Key : -2 - (Key - Squads.Num());
		const bool bPrefer = Enemy == Order.ApproachEnemy || (Best != Order.ApproachEnemy
			&& (Row.DistanceSq < NearestSq || (Row.DistanceSq == NearestSq && Enemy < Best)));
		if (Row.Witnesses >= Required && (Row.Witnesses > Votes || (Row.Witnesses == Votes && bPrefer)))
		{
			Best = Enemy;
			Votes = Row.Witnesses;
			NearestSq = Row.DistanceSq;
		}
		Row = {};
	}
	// 两种方式人数相同，沿用当前军团主方式，与自由交战的裁决一致。
	return Melee > Available || (Melee == Available && Squad.TrajectoryType == EWSFProjectileTrajectory::None)
		? INDEX_NONE : Best;
}

// 战中允许军令交还控制权，但不伪造任何人的到达状态。战前精确布阵、未启用纪律的旧模式不走此路径。
void FWSFBattleSimulation::CheckCombatArrival(FWSFSquadMarch& Order, const FWSFSquadRuntime& Squad)
{
	if (Squad.TacticalGroup == INDEX_NONE || !Squad.BehaviorProfile || Squad.BehaviorProfile->Discipline.Limit <= 0)
	{
		return;
	}
	const auto& Group = TacticalGroups[Squad.TacticalGroup];
	const int32 Leader = Group.Leader;
	const bool bLed = Units.bAlive.IsValidIndex(Leader) && Units.bAlive[Leader];
	const auto& Profile = *Squad.BehaviorProfile;
	// 指定朝向和联合调动保持原目标。是否驻射按当前武器、授权与同一目标的有效覆盖判定。
	const bool bApproach = Order.bStopOnContact && !Order.bFixedFacing && !Order.bJoint && Group.Members.Num() == 1
		&& Profile.AvoidDistance > 0
		&& !Profile.Tactics.IsEmpty();
	int32 Arrived = 0;
	float Remaining = 0.0f;
	bool bLeaderReady = !bLed;
	for (const auto& Row : Order.Members)
	{
		const int32 Unit = Row.UnitIndex;
		const float Error = (Order.Goal + Row.Offset - Units.Pos2D[Unit]).Size();
		Remaining = FMath::Max(Remaining, Error);
		Arrived += Error <= Units.Radius[Unit];
		bLeaderReady |= Unit == Leader && Error <= Units.Radius[Unit];
	}
	// 同一主敌连续满足两个采样周期。目标换队重新计时，同队换人保留计时，短暂失去覆盖也要重置。
	const int32 Enemy = bApproach ? GetMarchFireTarget(Order, Squad, false) : INDEX_NONE;
	if (Enemy == INDEX_NONE)
	{
		Order.ApproachFrames = 0;
	}
	else
	{
		Order.ApproachFrames = Enemy == Order.ApproachEnemy ? Order.ApproachFrames + 1 : 1;
	}
	Order.ApproachEnemy = Enemy;
	// 只在队形已基本就位且尾兵仍在编组范围内时容许局部补位。穿门途中不可丢下远端成员。
	if (!bLeaderReady || Arrived * 4 < Order.Members.Num() * 3 || Remaining > Group.RegroupDistance
		|| Remaining + 1.0f < Order.BestRemaining)
	{
		Order.BestRemaining = Remaining;
		Order.StaleFrames = 0;
	}
	else
	{
		++Order.StaleFrames;
	}
	Order.bReleaseToCombat = Order.ApproachFrames >= 6 || Order.StaleFrames >= 15;
}

void FWSFBattleSimulation::AdvanceMarches(TArrayView<FWSFSquadMarch> Marches, float FixedDt)
{
	const bool bCombat = CurrentPhase == EWSFBattlePhase::CombatActive;
	if (bCombat)
	{
		CombatMarchUnits.Init(false, Units.NumUnits);
	}
	else
	{
		bMovedDuringDeployment = true;
	}
	MarchScratch.Reset(Units.NumUnits);
	MarchScratch.AddZeroed(Units.NumUnits);
	for (auto& March : Marches)
	{
		FWSFTacticalPathParams Params;
		Params.BodySpec = GetSquadMovementBody(March.SquadId, Params.TerrainCosts);
		for (auto& Member : March.Members)
		{
			if (bCombat)
			{
				CombatMarchUnits[Member.UnitIndex] = true;
			}
			const FVector2f Position = Units.Pos2D[Member.UnitIndex];
			const FVector2f Destination = March.Goal + Member.Offset;
			// 脚下突然禁行时运动学会执行脱困步。重新进入可站立区域时只重算刚脱困的成员。
			if (Member.Route.Outcome == EWSFTacticalPathOutcome::InvalidEndpoints && Member.ActualSpeed > 0.0f
				&& ObstacleField.IsFree(BattleField, Position, Params.BodySpec)
				&& ObstacleField.IsFree(BattleField, Destination, Params.BodySpec))
			{
				March.Pathfinder.PlanRoute(BattleField, ObstacleField, Position, Destination, Params, Member.Route);
#if WITH_DEV_AUTOMATION_TESTS
				++TestProbe.PathRebuilds;
#endif
				Member.Next = 0;
			}
			if (!Member.Route.IsSuccess() || Position.Equals(Destination, 0.1f))
			{
				continue;
			}
			auto& Points = Member.Route.Waypoints;
			// 跟随移动槽位可能偏离原折线。若圆盘停在墙角，静态屏障裁剪不会设置友军推挤标记，
			// 回退到旧路点时就会一直顶墙。对停住的编组成员错峰复查，只有当前路段失效才单独重算。
			const bool bCheckStopped = IsTacticalUnit(Member.UnitIndex)
				&& Member.ActualSpeed <= Units.MoveSpeed[Member.UnitIndex] * 0.01f
				&& (TacticalFrame + Member.UnitIndex) % 12 == 0;
			if (Member.IsArrived() || ((Member.bPushed || bCheckStopped) && !ObstacleField.IsCorridorClear(
				BattleField, Position, Points[Member.Next], Params.BodySpec)))
			{
				March.Pathfinder.PlanRoute(BattleField, ObstacleField, Position, Destination, Params, Member.Route);
#if WITH_DEV_AUTOMATION_TESTS
				++TestProbe.PathRebuilds;
#endif
				Member.Next = 0;
			}
			// 路点描述通道转折，不是编队槽位。多个圆盘挤在同一个拐点时不可能同时占据其格心。
			// 在一个体宽内且直通下一段才允许前移游标，最后一个槽位仍要求真实到达。
			const float Near = FMath::Min(BattleField.CellSize * 1.5f, Params.BodySpec.Radius * 2);
			while (Points.IsValidIndex(Member.Next + 1)
				&& FVector2f::DistSquared(Position, Points[Member.Next]) <= Near * Near
				&& ObstacleField.IsCorridorClear(BattleField, Position, Points[Member.Next + 1], Params.BodySpec))
			{
				++Member.Next;
			}
			if (Member.Route.IsSuccess() && Points.IsValidIndex(Member.Next))
			{
				const FVector2f Corner = Points[Member.Next];
				FVector2f Aim = Corner;
				// 极窄通道中，整段尚不可见时先瞄准转角后的短段。每次都检查实际圆盘的扫掠净空，
				// 前排可以逐步进入通道，后排不必与前排争抢同一个转角格心。
				if (Points.IsValidIndex(Member.Next + 1) && FVector2f::DistSquared(Position, Corner) <= Near * Near)
				{
					const FVector2f Exit = Corner + (Points[Member.Next + 1] - Corner).GetClampedToMaxSize(Near);
					if (ObstacleField.IsCorridorClear(BattleField, Position, Exit, Params.BodySpec))
					{
						Aim = Exit;
					}
				}
				// 让行只修正一步期望方向，随后继续原路线，不能直接改坐标或跳过圆盘扫掠。
				MarchScratch[Member.UnitIndex] = Member.YieldOffset.IsNearlyZero() ? Aim - Position : Member.YieldOffset;
				Member.YieldOffset = FVector2f::ZeroVector;
			}
		}
	}

	// 已下达的静态军令保留整条路线。动态跟随只替换本步目标，受阻后可继续沿原路线通过瓶颈。
	if (!TacticalGroups.IsEmpty())
	{
		UpdateTacticalOrders(FixedDt, bCombat, Marches);
	}
	StepUnitMovementAndSC2Collision(FixedDt, MarchScratch);
	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);

	for (auto& March : Marches)
	{
		for (auto& Member : March.Members)
		{
			const int32 Index = Member.UnitIndex;
			const FVector2f Position = Units.Pos2D[Index];
			Member.Position = Position;
			Member.ActualSpeed = (Position - Units.PrevPos2D[Index]).Size() / FixedDt;
			Member.bMoving = Member.ActualSpeed > 1.0f;
			Member.bPushed = !Position.Equals(BeforePushPositions[Index], 0.01f);
			Member.Facing = FMath::RadiansToDegrees(Units.FacingRad[Index]);
			// 先到的成员被随后到达的友军挤离槽位时，本帧就撤销到达状态，防止全队提前停表。
			if (Member.IsArrived() && !Position.Equals(March.Goal + Member.Offset, 0.1f) && Member.Next > 0)
			{
				--Member.Next;
			}
			if (Member.Route.IsSuccess() && !Member.IsArrived())
			{
				const auto& Points = Member.Route.Waypoints;
				if (Position.Equals(March.Goal + Member.Offset, 0.1f))
				{
					Member.Next = Points.Num();
				}
				else if (Position.Equals(Points[Member.Next], 0.1f))
				{
					++Member.Next;
				}
			}

			// 短暂挤压不改变路线状态。连续八步几乎原地踏步才检查让行，持续受阻后每秒重试一次。
			if (Member.bPushed && Member.Route.IsSuccess() && !Member.IsArrived()
				&& Member.ActualSpeed <= Units.MoveSpeed[Index] * 0.01f)
			{
				if (++Member.StalledTicks == 8 || Member.StalledTicks == 2 * FWSFMarchMember::BlockedThreshold)
				{
					Member.YieldOffset = FindMarchYieldOffset(Index);
					Member.StalledTicks = FMath::Min(Member.StalledTicks, FWSFMarchMember::BlockedThreshold);
				}
				if (Member.IsBlocked())
				{
					Units.AnimState[Index] = EWSFUnitAnimState::Idle;
				}
			}
			else
			{
				Member.StalledTicks = 0;
			}
		}
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		if (bCombat)
		{
			CheckCombatArrival(March, Squad);
		}
		Squad.TargetAnchorPos2D = March.bReleaseToCombat ? Squad.AnchorPos2D : March.Goal;
	}

	// 交战中的重心平滑和士气由战术步骤统一维护，不能在推挤后用瞬时重心覆盖。
	if (bCombat)
	{
		return;
	}

	// 整个战场共同完成推挤。没有收到军令的军团也可能移动，选军和照明都必须使用最终重心。
	// 不随被动位移改写驻守目标，进入交战时再统一结束布阵期的临时目标。
	for (auto& Squad : Squads)
	{
		FVector2f Center = FVector2f::ZeroVector;
		int32 Count = 0;
		for (int32 Index : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[Index])
			{
				Center += Units.Pos2D[Index];
				++Count;
			}
		}
		if (Count > 0)
		{
			Squad.AnchorPos2D = Center / static_cast<float>(Count);
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

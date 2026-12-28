// Copyright WarSim Team. All Rights Reserved.

// 槽位重建、分配与避障。军团及单位的正式槽位仍由战局持有。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif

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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

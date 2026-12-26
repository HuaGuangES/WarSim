// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFSquadMarch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Async/ParallelFor.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Terrain/WSFTerrainProfile.h"

/**
 * @file WSFSquadMarch.cpp
 * @brief 布阵与交战共用的整队行军。路径层提供下一路点，所有位移统一交给战局运动学求解。
 *        受挤偏离路线后只重算受影响的成员，不在每帧重铺军团流场。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFSquadMarchInternal
{
	/** 向交互层返回可直接显示的首个失败原因，避免关卡重复编写相同的净空与阵型校验。 */
	static bool Reject(FString* Reason, const TCHAR* Text)
	{
		if (Reason)
		{
			*Reason = Text;
		}
		return false;
	}
}

bool FWSFBattleSimulation::IsDeploymentObstacleOccupied(FWSFObstacleId ObstacleId) const
{
	const auto* Shape = ObstacleField.FindObstacle(ObstacleId);
	if (!Shape)
	{
		return false;
	}
	auto Candidate = *Shape;
	Candidate.bEnabled = true;
	for (int32 Index = 0; Index < Units.NumUnits; ++Index)
	{
		if (!Units.bAlive[Index])
		{
			continue;
		}
		FWSFNavTerrainCostProfile Costs;
		const auto Body = GetMovementBody(Index, Costs);
		const float GroundZ = BattleField.SampleGroundHeight(Units.Pos2D[Index]);
		const float Bottom = GroundZ + Body.BottomClearance;
		const float Top = GroundZ + FMath::Max(Body.BottomClearance, Body.BodyHeight);
		if (FWSFObstacleField25D::DoesShapeBlockDisc25D(Candidate, Units.Pos2D[Index], Body.Radius,
			Bottom, Top, Body.BodyHeight <= 0.0f, Body.BlockingLayerMask))
		{
			return true;
		}
	}
	return false;
}

bool FWSFBattleSimulation::SetDeploymentObstacleEnabled(FWSFObstacleId ObstacleId, bool bEnabled, FString* OutFailReason)
{
	using WSFSquadMarchInternal::Reject;
	if (OutFailReason)
	{
		OutFailReason->Reset();
	}
	if ((CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::CombatActive)
		|| bInFixedTick || bDispatchingSkill)
	{
		return Reject(OutFailReason, TEXT("只能在布阵或交战的逻辑步之间调整障碍"));
	}
	const auto* Existing = ObstacleField.FindObstacle(ObstacleId);
	if (!Existing)
	{
		return Reject(OutFailReason, TEXT("障碍句柄失效"));
	}
	if (Existing->bEnabled == bEnabled)
	{
		return true;
	}
	if (bEnabled && IsDeploymentObstacleOccupied(ObstacleId))
	{
		return Reject(OutFailReason, TEXT("有人通过，暂不能关闭"));
	}
	if (!GetObstacleFieldMutable().SetObstacleEnabled(BattleField, ObstacleId, bEnabled))
	{
		return Reject(OutFailReason, TEXT("障碍状态切换失败"));
	}
	// 既有弹丸不重置，下一步会按新障碍重新扫掠。与布阵共用路线和可见性刷新。
	UpdateOwnedMarches();
	RefreshVisibility();
	return true;
}

float FWSFBattleSimulation::ResolveMarchHeading(const FWSFSquadRuntime& Squad, FVector2f Goal,
	FWSFTacticalPathfinder25D& Pathfinder) const
{
	// 由锚点的实际路线确定进场方向。领袖的身体可能正在转身、出手或被推挤，不能用作阵型坐标系。
	FVector2f Start = Squad.AnchorPos2D;
	float Current = Squad.FacingRad;
	FWSFTacticalPathParams Params;
	Params.BodySpec = GetSquadMovementBody(Squad.SquadId, Params.TerrainCosts);
	if (Squad.TacticalGroup != INDEX_NONE)
	{
		const auto& Group = TacticalGroups[Squad.TacticalGroup];
		if (Group.Leader != INDEX_NONE && Units.bAlive[Group.Leader])
		{
			Start = Units.Pos2D[Group.Leader];
			Current = Group.Heading;
			Params.BodySpec = GetMovementBody(Group.Leader, Params.TerrainCosts);
			const auto* Owner = FindGroupMember(Squad.SquadId);
			if (Owner && Units.SquadIndex[Group.Leader] != Owner->Index && !Owner->Offset.IsNearlyZero())
			{
				// 侧翼命令指定军团中心，领袖终点由外层偏移反推。沿用编组朝向避免位置与朝向互相依赖。
				return Current;
			}
		}
	}
	// 原地重发、最后半个身位内的微调不触发整队掉头。
	const float Minimum = FMath::Max(1.0f, Params.BodySpec.Radius);
	if (Goal.ContainsNaN() || FVector2f::DistSquared(Goal, Start) <= FMath::Square(Minimum))
	{
		return Current;
	}

	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		// 开战本身不锁朝向。只有从当前接触面撤离时，才让后排保持在原侧，避免整队掉头穿插。
		// 在受令时判断一次，脱离射程后不再反向重排。近战直接查询圆盘，覆盖开战首步尚未索敌的单位。
		const auto Disengaging = [&](int32 Unit)
		{
			if (!Units.bAlive[Unit])
			{
				return false;
			}
			const auto Position = Units.Pos2D[Unit];
			const auto Leaving = [&](int32 Enemy)
			{
				return Units.bAlive[Enemy] && Units.FactionId[Enemy] != Units.FactionId[Unit]
					&& FVector2f::DotProduct(Goal - Start, Units.Pos2D[Enemy] - Position) <= 0.0f;
			};
			const int32 Index = Units.SquadIndex[Unit];
			const bool bRanged = Squads.IsValidIndex(Index) && UnitTrajectory(Unit) != EWSFProjectileTrajectory::None;
			const int32 Target = Units.LastTargetUnitIndex[Unit];
			if (bRanged && Target != INDEX_NONE && Leaving(Target)
				&& FVector2f::DistSquared(Position, Units.Pos2D[Target]) <= FMath::Square(GetAttackRangeAgainst(Unit, Target)))
			{
				return true;
			}
			bool bContact = false;
			const float Radius = Units.Radius[Unit] + (bRanged ? 0.0f : Units.AttackRange[Unit]);
			SpatialHash.ForEachOverlappingDisc(Position, Radius, Units.Pos2D, Units.Radius, Unit, [&](int32 Enemy)
			{
				if (!bContact && Leaving(Enemy))
				{
					bContact = ObstacleField.CanInteractLocally(BattleField, Position, Units.Pos2D[Enemy]);
				}
			});
			return bContact;
		};
		if (Squad.MemberUnitIndices.ContainsByPredicate(Disengaging))
		{
			return Current;
		}
		if (Squad.TacticalGroup != INDEX_NONE)
		{
			const auto& Group = TacticalGroups[Squad.TacticalGroup];
			if (Group.Leader != INDEX_NONE && Units.bAlive[Group.Leader])
			{
				if (Units.SquadIndex[Group.Leader] == INDEX_NONE && Disengaging(Group.Leader))
				{
					return Current;
				}
				for (const auto& Wing : Group.Members)
				{
					const auto& Other = Squads[Wing.Index];
					if (Other.SquadId != Squad.SquadId && Other.MemberUnitIndices.ContainsByPredicate(Disengaging))
					{
						return Current;
					}
				}
			}
		}
	}

	FWSFTacticalRoute25D Route;
	FVector2f From = Start;
	if (Pathfinder.PlanRoute(BattleField, ObstacleField, Start, Goal, Params, Route))
	{
		// 末点就是终点。跳过紧邻终点的零碎修正，保留过门、绕墙后最后一段有效行进方向。
		for (int32 I = Route.Waypoints.Num() - 2; I >= 0; --I)
		{
			if (FVector2f::DistSquared(Goal, Route.Waypoints[I]) > FMath::Square(Minimum))
			{
				From = Route.Waypoints[I];
				break;
			}
		}
	}
	const FVector2f Direction = Goal - From;
	return WSFFloatMath::Atan2Rad(Direction.Y, Direction.X);
}

bool FWSFBattleSimulation::PlanMarchArrival(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March,
	bool bAdjust, FString* OutFailReason, TOptional<float> Facing) const
{
	// 先旋转候选槽位再做整队净空校验。贴墙时若新朝向无法容纳，允许沿用原阵型朝向，
	// 但绝不在移动结束后临时旋转已验证的终点。试排失败时保留正在执行的军令和战局朝向。
	if (Facing.IsSet())
	{
		auto Candidate = Squad;
		Candidate.FacingRad = Facing.GetValue();
		const float Scale = bAdjust ? AdjustMarchGoal(Candidate, Goal) : 1.0f;
		return BuildSquadMarch(Candidate, Goal, March, true, OutFailReason, Scale);
	}
	const float Heading = ResolveMarchHeading(Squad, Goal, March.Pathfinder);
	if (Heading != Squad.FacingRad)
	{
		auto Candidate = Squad;
		Candidate.FacingRad = Heading;
		FVector2f Position = Goal;
		const float Scale = bAdjust ? AdjustMarchGoal(Candidate, Position) : 1.0f;
		if (BuildSquadMarch(Candidate, Position, March, true, nullptr, Scale))
		{
			return true;
		}
	}
	const float Scale = bAdjust ? AdjustMarchGoal(Squad, Goal) : 1.0f;
	return BuildSquadMarch(Squad, Goal, March, true, OutFailReason, Scale);
}

float FWSFBattleSimulation::AdjustMarchGoal(const FWSFSquadRuntime& Squad, FVector2f& Goal) const
{
	if (Goal.ContainsNaN() || !BattleField.IsValidCell(BattleField.WorldToCell(Goal)) || Squad.AliveCount <= 0 || Squad.LocalSlotOffsets.Num() < Squad.AliveCount
		|| (Squad.TacticalGroup != INDEX_NONE && TacticalGroups[Squad.TacticalGroup].Members.Num() > 1))
	{
		return 1.0f;
	}

	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
	float Sin, Cos;
	WSFFloatMath::SinCosRad(Squad.FacingRad, Sin, Cos);
	const bool bFree = ObstacleField.IsFree(BattleField, Goal, Body);
	TArray<FVector2f> Slots;
	Slots.Reserve(Squad.AliveCount);
	for (int32 I = 0; I < Squad.AliveCount; ++I)
	{
		Slots.Add(WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[I], Cos, Sin));
	}

	// 每个候选点先试原阵，再收紧间距。固定枚举方向打破等距平局，不能把合法点击吸到隔墙另一侧。
	static constexpr int32 Steps[][2] = {
		{0, 0}, {1, 0}, {0, 1}, {-1, 0}, {0, -1}, {1, 1}, {-1, 1}, {-1, -1}, {1, -1},
		{2, 0}, {0, 2}, {-2, 0}, {0, -2}
	};
	for (const auto& Step : Steps)
	{
		const FVector2f Candidate = Goal + FVector2f(Step[0], Step[1]) * BattleField.CellSize;
		if (!ObstacleField.IsFree(BattleField, Candidate, Body)
			|| (bFree && Candidate != Goal && !ObstacleField.IsCorridorClear(BattleField, Goal, Candidate, Body)))
		{
			continue;
		}
		for (float Scale : {1.0f, 0.85f, 0.7f, 0.55f})
		{
			if (Slots.ContainsByPredicate([&](FVector2f Offset)
				{ return !ObstacleField.IsFree(BattleField, Candidate + Offset * Scale, Body); }))
			{
				continue;
			}
			// 用等价放大的圆盘检查原槽位，保证临时缩阵仍保有真实体径。
			if (Scale < 1.0f && HasSlotOverlap(Slots, (Body.Radius + 0.1f) / Scale))
			{
				break;
			}
			Goal = Candidate;
			return Scale;
		}
	}
	return 1.0f;
}

bool FWSFBattleSimulation::RequestSquadMarch(FWSFSquadId Id, FVector2f Goal, FString* OutFailReason, bool bAllowAdjustment, TOptional<float> Facing)
{
	using WSFSquadMarchInternal::Reject;
	if (Facing.IsSet() && (!FMath::IsFinite(Facing.GetValue()) || FMath::Abs(Facing.GetValue()) > UE_PI))
	{
		return Reject(OutFailReason, TEXT("指定朝向须为正负半圈内的弧度"));
	}
	if (OutFailReason)
	{
		OutFailReason->Reset();
	}
	if (!CanChangeTactics())
	{
		return Reject(OutFailReason, TEXT("仅能在布阵或交战的逻辑步之间下达行军指令"));
	}
	auto* Squad = Squads.FindByPredicate([Id](const FWSFSquadRuntime& Item) { return Item.SquadId == Id; });
	if (!Squad)
	{
		return Reject(OutFailReason, TEXT("军团不存在或已失效"));
	}

	if (Squad->bIsRouting || (CurrentPhase == EWSFBattlePhase::CombatActive
		&& GetFactionMacroCommand(Squad->FactionId) == EWSFMacroCommandType::SoundRetreat))
	{
		return Reject(OutFailReason, TEXT("溃逃或全军撤退期间无法整队移动"));
	}

	if (Squad->TacticalGroup != INDEX_NONE)
	{
		const auto& Group = TacticalGroups[Squad->TacticalGroup];
		if (Group.Leader != INDEX_NONE && Units.bAlive[Group.Leader])
		{
			for (const auto& Member : Group.Members)
			{
				const auto Other = Squads[Member.Index].SquadId;
				if (Other != Id && GetSquadMarch(Other))
				{
					return Reject(OutFailReason, TEXT("同一领袖只能执行一个集结目标，请先取消其他军团的行军令"));
				}
			}
		}
	}

	// 先验证新目标，成功后才替换旧路线。重复改令复用同一支军团的流场与寻路器。
	RefreshDeploymentSlots(*Squad);
	PrepareMarchNavigation();
	auto* March = MarchOrders.FindByPredicate([Id](const FWSFSquadMarch& Item) { return Item.SquadId == Id; });
	const bool bNew = !March;
	if (bNew)
	{
		March = &MarchOrders.AddDefaulted_GetRef();
	}
	if (!PlanMarchArrival(*Squad, Goal, *March, bAllowAdjustment, OutFailReason, Facing))
	{
		if (bNew)
		{
			MarchOrders.Pop(EAllowShrinking::No);
		}
		return false;
	}
	March->bFixedFacing = Facing.IsSet();
	March->bStopOnContact = false;
	if (bAllowAdjustment && !Facing.IsSet() && CurrentPhase == EWSFBattlePhase::CombatActive
		&& Squad->TacticalGroup != INDEX_NONE && Squad->BehaviorProfile && Squad->BehaviorProfile->AvoidDistance > 0)
	{
		// 射程内再次点地表示主动转移。按整队对同一主敌的有效覆盖判断，避免两边零散目标合计后吞掉接战机会。
		March->bStopOnContact = TacticalGroups[Squad->TacticalGroup].Members.Num() == 1
			&& !Squad->BehaviorProfile->Tactics.IsEmpty()
			&& GetMarchFireTarget(*March, *Squad, true) == INDEX_NONE;
	}
	Squad->TargetAnchorPos2D = March->Goal;
	Squad->FacingRad = March->ArrivalHeading;
	return true;
}

bool FWSFBattleSimulation::RequestSquadsMarch(TConstArrayView<FWSFSquadId> Ids, FVector2f Goal, FString* OutFailReason, TOptional<float> Facing)
{
	using WSFSquadMarchInternal::Reject;
	if (Facing.IsSet() && (!FMath::IsFinite(Facing.GetValue()) || FMath::Abs(Facing.GetValue()) > UE_PI))
	{
		return Reject(OutFailReason, TEXT("指定朝向须为正负半圈内的弧度"));
	}
	if (Ids.Num() == 1)
	{
		return RequestSquadMarch(Ids[0], Goal, OutFailReason, true, Facing);
	}
	if (OutFailReason)
	{
		OutFailReason->Reset();
	}
	if (!CanChangeTactics() || Ids.IsEmpty() || Ids.Num() > Squads.Num())
	{
		return Reject(OutFailReason, TEXT("当前阶段或选中军团数量无效"));
	}
	const FVector2f Local = Goal - BattleField.Origin2D;
	if (Goal.ContainsNaN() || Local.X < 0.0f || Local.Y < 0.0f
		|| Local.X >= BattleField.GridWidth * BattleField.CellSize || Local.Y >= BattleField.GridHeight * BattleField.CellSize)
	{
		return Reject(OutFailReason, TEXT("集结位置位于场地外"));
	}

	// 同一领袖的侧翼已拥有固定的外层槽位，不能再为其中一支军团分配独立落点。
	// 先核对整个选择集，避免无效句柄、敌军、重复选择和撤退中的成员导致部分改令。
	struct FFootprint
	{
		int32 Index;
		float Heading = 0.0f;
		float Low[2] = {};
		float High[2] = {};
		FVector2f Destination = FVector2f::ZeroVector;
	};
	TArray<FFootprint, TInlineAllocator<8>> Rows;
	for (const auto Id : Ids)
	{
		const int32 Index = Squads.IndexOfByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
		if (Index == INDEX_NONE || Rows.ContainsByPredicate([Index](const auto& Row) { return Row.Index == Index; }))
		{
			return Reject(OutFailReason, TEXT("军团编号失效或重复"));
		}
		const auto& Squad = Squads[Index];
		if (!Rows.IsEmpty() && Squad.FactionId != Squads[Rows[0].Index].FactionId)
		{
			return Reject(OutFailReason, TEXT("联合行军只允许选择同阵营的军团"));
		}
		if (Squad.AliveCount <= 0 || Squad.bIsRouting || (CurrentPhase == EWSFBattlePhase::CombatActive
			&& GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::SoundRetreat))
		{
			return Reject(OutFailReason, TEXT("选中军团已离场、溃逃或正在撤退"));
		}
		if (Squad.TacticalGroup != INDEX_NONE)
		{
			const auto& Group = TacticalGroups[Squad.TacticalGroup];
			if (Group.Leader != INDEX_NONE && Units.bAlive[Group.Leader]
				&& (Group.Members.Num() > 1 || Units.SquadIndex[Group.Leader] != Index))
			{
				return Reject(OutFailReason, TEXT("共享或外置领袖的编组请单独下令"));
			}
		}
		Rows.Add({Index});
	}

	PrepareMarchNavigation();
	FVector2f Low = Squads[Rows[0].Index].AnchorPos2D;
	FVector2f High = Low;
	for (auto& Row : Rows)
	{
		auto& Squad = Squads[Row.Index];
		RefreshDeploymentSlots(Squad);
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			Low[Axis] = FMath::Min(Low[Axis], Squad.AnchorPos2D[Axis]);
			High[Axis] = FMath::Max(High[Axis], Squad.AnchorPos2D[Axis]);
		}
	}

	// 优先沿原来分布较宽的一轴排列，贴边或遇障碍时再试正交方向。等距按部署索引决胜，
	// 选择顺序不影响终点。各队在排列轴上的投影不相交，因此无需两两比较所有成员。
	const int32 Preferred = High.Y - Low.Y >= High.X - Low.X ? 1 : 0;
	for (const int32 Axis : {Preferred, 1 - Preferred})
	{
		Rows.Sort([&](const FFootprint& A, const FFootprint& B)
		{
			const float Left = Squads[A.Index].AnchorPos2D[Axis];
			const float Right = Squads[B.Index].AnchorPos2D[Axis];
			return Left == Right ? A.Index < B.Index : Left < Right;
		});
		// 先按到集结点的直线方向估计各队落点，再按各自进场路段的方向重新投影、紧排一次。
		// 自动朝向最多两轮，指定朝向只需一次投影。末轮朝向锁定到整批提交。
		FWSFTacticalPathfinder25D Planner;
		for (int32 Pass = 0; Pass < (Facing.IsSet() ? 1 : 2); ++Pass)
		{
			constexpr float Gap = 8.0f;
			float Width = -Gap;
			for (auto& Row : Rows)
			{
				const auto& Squad = Squads[Row.Index];
				const auto Delta = Goal - Squad.AnchorPos2D;
				Row.Heading = Facing.IsSet() ? Facing.GetValue() : Pass == 0 ? WSFFloatMath::Atan2Rad(Delta.Y, Delta.X)
					: ResolveMarchHeading(Squad, Row.Destination, Planner);
				FWSFNavTerrainCostProfile Costs;
				const float Radius = GetSquadMovementBody(Squad.SquadId, Costs).Radius;
				float Sin, Cos;
				WSFFloatMath::SinCosRad(Row.Heading, Sin, Cos);
				// 包含锚点和所有圆盘。楔阵、纵队等非对称阵型不能简单地以领袖为几何中心。
				Row.Low[0] = Row.Low[1] = Row.High[0] = Row.High[1] = 0.0f;
				for (const FVector2f Slot : Squad.LocalSlotOffsets)
				{
					const auto Offset = WSFBattleSimInternal::RotateVector2D(Slot, Cos, Sin);
					for (int32 D = 0; D < 2; ++D)
					{
						Row.Low[D] = FMath::Min(Row.Low[D], Offset[D] - Radius);
						Row.High[D] = FMath::Max(Row.High[D], Offset[D] + Radius);
					}
				}
				Width += Row.High[Axis] - Row.Low[Axis] + Gap;
			}
			float Cursor = Goal[Axis] - Width * 0.5f;
			for (auto& Row : Rows)
			{
				Row.Destination = Goal;
				Row.Destination[Axis] = Cursor - Row.Low[Axis];
				Row.Destination[1 - Axis] -= (Row.Low[1 - Axis] + Row.High[1 - Axis]) * 0.5f;
				Cursor += Row.High[Axis] - Row.Low[Axis] + Gap;
			}
		}

		// 候选军令拥有各自的路径缓存。只有全部通过与单队相同的落点校验才整体提交。
		// 暂时断路与落点非法分开处理，开门后仍可继续执行已受理的联合军令。
		TArray<FWSFSquadMarch> Pending;
		Pending.Reserve(Rows.Num());
		for (const auto& Row : Rows)
		{
			auto Candidate = Squads[Row.Index];
			Candidate.FacingRad = Row.Heading;
			if (!BuildSquadMarch(Candidate, Row.Destination, Pending.AddDefaulted_GetRef(), true))
			{
				Pending.Pop(EAllowShrinking::No);
				break;
			}
		}
		if (Pending.Num() != Rows.Num())
		{
			continue;
		}
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			auto& Squad = Squads[Rows[I].Index];
			auto* Order = MarchOrders.FindByPredicate([&](const auto& Item) { return Item.SquadId == Squad.SquadId; });
			if (!Order)
			{
				Order = &MarchOrders.AddDefaulted_GetRef();
			}
			*Order = MoveTemp(Pending[I]);
			Order->bJoint = true;
			Order->bFixedFacing = Facing.IsSet();
			Squad.TargetAnchorPos2D = Rows[I].Destination;
			Squad.FacingRad = Order->ArrivalHeading;
		}
		return true;
	}
	return Reject(OutFailReason, TEXT("目标附近无法容纳全部军团，请选择开阔区域"));
}

const FWSFSquadMarch* FWSFBattleSimulation::GetSquadMarch(FWSFSquadId Id) const
{
	return MarchOrders.FindByPredicate([Id](const FWSFSquadMarch& March) { return March.SquadId == Id; });
}

bool FWSFBattleSimulation::CancelSquadMarch(FWSFSquadId Id)
{
	const int32 Index = MarchOrders.IndexOfByPredicate([Id](const FWSFSquadMarch& Item) { return Item.SquadId == Id; });
	if (Index == INDEX_NONE || bInFixedTick || bDispatchingSkill)
	{
		return false;
	}
	const auto& March = MarchOrders[Index];
	auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
	Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
	for (const auto& Member : March.Members)
	{
		if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment && Units.bAlive[Member.UnitIndex])
		{
			Units.Vel2D[Member.UnitIndex] = FVector2f::ZeroVector;
			Units.AnimState[Member.UnitIndex] = Squad.bIsBracing ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
		}
	}
	MarchOrders.RemoveAt(Index, 1, EAllowShrinking::No);
	if (!bManagedByWorld && MarchOrders.IsEmpty())
	{
		// 自动步进也能推走未下令的军团。交还手动控制时，所有外部预览都要从最新位置重新规划。
		MarchSession = MakeShared<FWSFSquadMarch::FSession>();
	}
	return true;
}

void FWSFBattleSimulation::PrepareMarchNavigation()
{
	if (bDeploymentTerrainDirty)
	{
		// 高度场的可写入口允许直接修改格高或地表索引。批量编辑完成后再重建屏障和净空缓存。
		ObstacleField.RebuildFromField(BattleField, 0.0f);
		bDeploymentTerrainDirty = false;
	}
	if (EnvironmentSimulator.AreHazardCostsDirty())
	{
		EnvironmentSimulator.RefreshHazardCosts(BattleField);
	}

	RefreshNavigationCosts(false);
}

bool FWSFBattleSimulation::IsMarchRouteDirty(const FWSFSquadMarch& March) const
{
	return bDeploymentTerrainDirty || EnvironmentSimulator.AreHazardCostsDirty()
		|| March.GeometryRevision != ObstacleField.GetGeometryRevision()
		|| March.HazardCostRevision != EnvironmentSimulator.GetHazardCostRevision()
		|| March.PaletteRevision != PaletteRevision;
}

bool FWSFBattleSimulation::IsSquadMarchDirty(FWSFSquadId Id) const
{
	const auto* March = GetSquadMarch(Id);
	return !March || IsMarchRouteDirty(*March) || !IsMarchPaletteCurrent();
}

void FWSFBattleSimulation::UpdateMarchRoutes(TArrayView<FWSFSquadMarch> Marches)
{
#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasureMarch(TestProbe.MarchSeconds);
#endif
	PrepareMarchNavigation();
	TArray<FWSFSquadMarch*, TInlineAllocator<32>> Pending;
	for (auto& March : Marches)
	{
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		// 独立预览直到整批通过 StepDeploymentMarch 校验才写回军团。
		Squad.FacingRad = March.ArrivalHeading;
		Squad.TargetAnchorPos2D = March.Goal;
		if (March.PendingSlices > 0 || IsMarchRouteDirty(March) || March.DeploymentRevision != Squad.DeploymentRevision
			|| March.Members.Num() != Squad.AliveCount)
		{
			const float Scale = March.DeploymentRevision == Squad.DeploymentRevision ? March.SlotScale : 1.0f;
			// 改道会改变进场路段。联合军令沿用整组校验过的方向，普通军令也须先通过原目标净空检查。
			if (!March.bFixedFacing && !March.bJoint && CurrentPhase == EWSFBattlePhase::PreBattleDeployment && IsMarchRouteDirty(March))
			{
				auto Candidate = Squad;
				Candidate.FacingRad = ResolveMarchHeading(Squad, March.Goal, March.Pathfinder);
				if (Candidate.FacingRad != Squad.FacingRad && BuildSquadMarch(Candidate, March.Goal, March, true, nullptr, Scale))
				{
					Squad.FacingRad = March.ArrivalHeading;
					continue;
				}
			}
			Pending.Add(&March);
		}
	}

	// 完成朝向和槽位的串行提交后，军令各自拥有流场、路径和搜索缓冲。只读同一帧地形快照。
	const auto Rebuild = [&](int32 Index)
	{
		auto& March = *Pending[Index];
		const auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		const float Scale = March.DeploymentRevision == Squad.DeploymentRevision ? March.SlotScale : 1.0f;
		// 持续漫灌会每个环境步改变代价。大队战中行军先刷新集结流场并立即截断失效路段，
		// 将剩余的逐人加权寻路均摊在六个逻辑步内。持续变化也不重置轮次，尾排不会饿死。
		const bool bHazard = March.HazardCostRevision != EnvironmentSimulator.GetHazardCostRevision();
		if (CurrentPhase == EWSFBattlePhase::CombatActive && March.Members.Num() >= 32
			&& (bHazard || March.PendingSlices > 0)
			&& March.GeometryRevision == ObstacleField.GetGeometryRevision() && March.PaletteRevision == PaletteRevision
			&& March.DeploymentRevision == Squad.DeploymentRevision && March.Members.Num() == Squad.AliveCount)
		{
			FWSFTacticalPathParams Params;
			Params.BodySpec = GetSquadMovementBody(Squad.SquadId, Params.TerrainCosts);
			constexpr int32 Slices = 6;
			if (bHazard)
			{
				FWSFFlowFieldCostParams Costs;
				Costs.TerrainCosts = Params.TerrainCosts;
				Costs.MaxClimbHeightDelta = Params.BodySpec.MaxClimbHeightDelta;
				Costs.ObstacleField = &ObstacleField;
				Costs.ObstacleProbeRadius = Params.BodySpec.Radius;
				const FIntPoint Target = BattleField.WorldToCell(March.Goal);
				March.Directions.GenerateFlowField(BattleField, MakeArrayView(&Target, 1), Costs);
				March.HazardCostRevision = EnvironmentSimulator.GetHazardCostRevision();
				March.PendingSlices = Slices;
			}
			TArray<FWSFTacticalPathfinder25D::FRouteRequest, TInlineAllocator<32>> Routes;
			for (int32 I = 0; I < March.Members.Num(); ++I)
			{
				auto& M = March.Members[I];
				const auto Pos = Units.Pos2D[M.UnitIndex];
				const auto Goal = March.Goal + M.Offset;
				if (I % Slices == March.NextSlice)
				{
					Routes.Add({Pos, Goal, M.Route});
					M.Next = 0;
					M.StalledTicks = 0;
					M.YieldOffset = FVector2f::ZeroVector;
				}
				else if (bHazard && M.Route.IsSuccess())
				{
					FVector2f From = Pos;
					for (int32 J = M.Next; J < M.Route.Waypoints.Num(); ++J)
					{
						const auto To = M.Route.Waypoints[J];
						if (!ObstacleField.IsCorridorClear(BattleField, From, To, Params.BodySpec))
						{
							M.Route.Reset();
							M.Next = 0;
							break;
						}
						From = To;
					}
				}
			}
			March.Pathfinder.PlanRoutes(BattleField, ObstacleField, Params, Routes);
#if WITH_DEV_AUTOMATION_TESTS
			FPlatformAtomics::InterlockedAdd(&TestProbe.PathRebuilds, static_cast<int64>(Routes.Num()));
#endif
			--March.PendingSlices;
			March.NextSlice = (March.NextSlice + 1) % Slices;
			return;
		}
		BuildSquadMarch(Squad, March.Goal, March, false, nullptr, Scale);
	};
	bool bParallel = Pending.Num() > 1 && CurrentPhase == EWSFBattlePhase::CombatActive;
#if WITH_DEV_AUTOMATION_TESTS
	bParallel &= !TestProbe.bForceSerialFlow;
#endif
	if (bParallel) { ParallelFor(Pending.Num(), Rebuild); }
	else { for (int32 I = 0; I < Pending.Num(); ++I) { Rebuild(I); } }
}

void FWSFBattleSimulation::UpdateOwnedMarches()
{
	// 战前减员也影响没有军令的军团。交战中未受令的军团继续使用原有的士气、重心和编队更新。
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
	{
		for (auto& Squad : Squads)
		{
			RefreshDeploymentSlots(Squad);
		}
	}
	MarchOrders.RemoveAll([this](const FWSFSquadMarch& March)
	{
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		if (Squad.AliveCount <= 0 || Squad.bIsRouting)
		{
			return true;
		}
		RefreshDeploymentSlots(Squad);
		return false;
	});
	UpdateMarchRoutes(MarchOrders);
}

bool FWSFBattleSimulation::RefreshDeploymentMarches()
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill)
	{
		return false;
	}
	UpdateOwnedMarches();
	RefreshVisibility();
	return true;
}

bool FWSFBattleSimulation::IsMarchPaletteCurrent() const
{
	// 资产热改没有写入通知。只读查询核对各通行组的小型调色板，避免扫描整个战场。
	if (PaletteClimbScales.Num() != TerrainPalette.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < TerrainPalette.Num(); ++Index)
	{
		const UWSFTerrainProfile* Profile = TerrainPalette[Index];
		const float Scale = Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f;
		if (PaletteClimbScales[Index] != Scale)
		{
			return false;
		}
		for (const auto& Group : NavigationGroups)
		{
			const float Cost = Profile ? Profile->GetTraversalCostForMoveType(Group.MoveType) : 1.0f;
			if (!Group.PaletteCosts.IsValidIndex(Index) || Group.PaletteCosts[Index] != Cost)
			{
				return false;
			}
		}
	}
	return true;
}

bool FWSFBattleSimulation::PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March)
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill)
	{
		return false;
	}
	PrepareMarchNavigation();
	const auto* Squad = Squads.FindByPredicate([Id](const FWSFSquadRuntime& Item) { return Item.SquadId == Id; });
	return Squad && PlanMarchArrival(*Squad, Goal, March, false, nullptr);
}

bool FWSFBattleSimulation::PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March) const
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill
		|| bDeploymentTerrainDirty || EnvironmentSimulator.AreHazardCostsDirty() || !IsMarchPaletteCurrent())
	{
		return false;
	}
	const auto* Squad = Squads.FindByPredicate([Id](const FWSFSquadRuntime& Item) { return Item.SquadId == Id; });
	return Squad && PlanMarchArrival(*Squad, Goal, March, false, nullptr);
}

bool FWSFBattleSimulation::BuildSquadMarch(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March,
	bool bCheckGoal, FString* OutFailReason, float SlotScale) const
{
	using WSFSquadMarchInternal::Reject;
	if (Squad.AliveCount <= 0 || Squad.LocalSlotOffsets.Num() < Squad.AliveCount)
	{
		return Reject(OutFailReason, TEXT("军团已无可用的编制槽位"));
	}

	FWSFTacticalPathParams Params;
	Params.BodySpec = GetSquadMovementBody(Squad.SquadId, Params.TerrainCosts);
	float Sin, Cos;
	WSFFloatMath::SinCosRad(Squad.FacingRad, Sin, Cos);
	if (bCheckGoal)
	{
		if (Params.BodySpec.Radius > BattleField.CellSize * FWSFTacticalPathfinder25D::MaxSupportedRadiusInCells)
		{
			return Reject(OutFailReason, TEXT("单位半径超出当前格长允许的寻路范围"));
		}
		if (Goal.ContainsNaN() || !ObstacleField.IsFree(BattleField, Goal, Params.BodySpec))
		{
			return Reject(OutFailReason, TEXT("目标不在可站立区域"));
		}
		if (Squad.TacticalGroup != INDEX_NONE)
		{
			const auto& Group = TacticalGroups[Squad.TacticalGroup];
			const int32 Leader = Group.Leader;
			if (Leader != INDEX_NONE && Units.bAlive[Leader])
			{
				// 预览和发令都检查上层军团槽位。相同编组中骑兵和步兵仍使用各自的地形与体型契约。
				const int32 Source = Units.SquadIndex[Leader];
				const auto* Owner = FindGroupMember(Squad.SquadId);
				const FVector2f Anchor = Owner->Index == Source ? Goal
					: Goal - WSFBattleSimInternal::RotateVector2D(Owner->Offset, Cos, Sin);
				FWSFNavTerrainCostProfile LeaderCosts;
				if (!ObstacleField.IsFree(BattleField, Anchor, GetMovementBody(Leader, LeaderCosts)))
				{
					return Reject(OutFailReason, TEXT("领袖无法在目标阵型中站立"));
				}
				for (const auto& Item : Group.Members)
				{
					if (Item.Index == Owner->Index)
					{
						continue;
					}
					const auto& Wing = Squads[Item.Index];
					FWSFNavTerrainCostProfile WingCosts;
					const auto WingBody = GetSquadMovementBody(Wing.SquadId, WingCosts);
					const auto Outer = Item.Index == Source ? FVector2f::ZeroVector : Item.Offset;
					for (const auto& Inner : Wing.LocalSlotOffsets)
					{
						if (!ObstacleField.IsFree(BattleField, Anchor
							+ WSFBattleSimInternal::RotateVector2D(Outer + Inner, Cos, Sin), WingBody))
						{
							return Reject(OutFailReason, TEXT("目标附近无法容纳其他友军槽位"));
						}
					}
				}
			}
		}
		for (int32 I = 0; I < Squad.AliveCount; ++I)
		{
			const FVector2f Destination = Goal + WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[I], Cos, Sin) * SlotScale;
			if (!ObstacleField.IsFree(BattleField, Destination, Params.BodySpec))
			{
				return Reject(OutFailReason, TEXT("目标附近无法容纳全队"));
			}
		}
	}

	FWSFFlowFieldCostParams Costs;
	Costs.TerrainCosts = Params.TerrainCosts;
	Costs.MaxClimbHeightDelta = Params.BodySpec.MaxClimbHeightDelta;
	Costs.ObstacleField = &ObstacleField;
	Costs.ObstacleProbeRadius = Params.BodySpec.Radius;
	const FIntPoint Target = BattleField.WorldToCell(Goal);
	// 同格改令只改变连续槽位。几何、编制或代价版本变化后必须重建集结点流场。
	if (March.Session != MarchSession || March.SquadId != Squad.SquadId || IsMarchRouteDirty(March)
		|| March.DeploymentRevision != Squad.DeploymentRevision || BattleField.WorldToCell(March.Goal) != Target)
	{
		March.Directions.GenerateFlowField(BattleField, MakeArrayView(&Target, 1), Costs);
	}
	March.PendingSlices = March.NextSlice = 0;
	March.SlotScale = SlotScale;
	March.BestRemaining = MAX_flt;
	March.StaleFrames = March.ApproachFrames = 0;
	March.ApproachEnemy = INDEX_NONE;
	March.bReleaseToCombat = false;
	March.bMatchArrival = March.bMatchArrival || March.SquadId != Squad.SquadId
		|| March.DeploymentRevision != Squad.DeploymentRevision || March.ArrivalHeading != Squad.FacingRad;
	March.ArrivalHeading = Squad.FacingRad;
	if (bCheckGoal)
	{
		March.bJoint = false;
	}
	March.bPassing = false;
	March.SquadId = Squad.SquadId;
	March.Session = MarchSession;
	March.DeploymentRevision = Squad.DeploymentRevision;
	March.HazardCostRevision = EnvironmentSimulator.GetHazardCostRevision();
	March.PaletteRevision = PaletteRevision;
	March.Goal = Goal;
	March.GeometryRevision = ObstacleField.GetGeometryRevision();
	March.Pathfinder.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
	March.Members.SetNum(Squad.AliveCount, EAllowShrinking::No);
	TArray<FWSFTacticalPathfinder25D::FRouteRequest, TInlineAllocator<32>> Routes;
	Routes.Reserve(Squad.AliveCount);

	int32 Slot = 0;
	for (int32 Index : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Index])
		{
			continue;
		}
		auto& Member = March.Members[Slot];
		Member.UnitIndex = Index;
		Member.Position = Units.Pos2D[Index];
		// 名册顺序只决定快照下标。转向后的槽位属于对应成员，不能因改令回到旧编号。
		// 试排尚未提交的新编制时，旧槽号属于上一套阵型，先按名册生成候选路径。
		const bool bAssigned = Squad.TacticalGroup != INDEX_NONE
			&& Squad.DeploymentRevision == Squads[Units.SquadIndex[Index]].DeploymentRevision;
		const int32 Assigned = bAssigned ? Units.SlotIndexInSquad[Index] : Slot;
		Member.Offset = WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[Assigned], Cos, Sin) * SlotScale;
		++Slot;
		Member.Facing = FMath::RadiansToDegrees(Units.FacingRad[Index]);
		Member.bMoving = Member.bPushed = false;
		Member.ActualSpeed = 0;
		Member.StalledTicks = 0;
		Member.YieldOffset = FVector2f::ZeroVector;
		const FVector2f Destination = Goal + Member.Offset;
		Routes.Add({Member.Position, Destination, Member.Route});
	}
	March.Pathfinder.PlanRoutes(BattleField, ObstacleField, Params, Routes);
#if WITH_DEV_AUTOMATION_TESTS
	FPlatformAtomics::InterlockedAdd(&TestProbe.PathRebuilds, static_cast<int64>(Routes.Num()));
#endif
	for (auto& Member : March.Members)
	{
		Member.Next = Member.Position.Equals(Goal + Member.Offset, 0.1f) ? Member.Route.Waypoints.Num() : 0;
	}
	return true;
}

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
	Order.ApproachFrames = Enemy == INDEX_NONE ? 0 : Enemy == Order.ApproachEnemy ? Order.ApproachFrames + 1 : 1;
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

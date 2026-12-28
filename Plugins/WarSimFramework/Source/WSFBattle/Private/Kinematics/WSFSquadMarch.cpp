// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFSquadMarch.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFBattleSimulationInternal.h"

// 单队与多队军令共用到达预览和路线规划。整批校验完成后才替换已有军令。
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
				if (Facing.IsSet())
				{
					Row.Heading = Facing.GetValue();
				}
				else
				{
					// 首轮以目标方向估算占地。得到分队落点后，再用该落点的进场方向修正。
					Row.Heading = Pass == 0 ? WSFFloatMath::Atan2Rad(Delta.Y, Delta.X)
						: ResolveMarchHeading(Squad, Row.Destination, Planner);
				}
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
	March.NextSlice = 0;
	March.PendingSlices = 0;
	March.SlotScale = SlotScale;
	March.BestRemaining = MAX_flt;
	March.ApproachFrames = 0;
	March.StaleFrames = 0;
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

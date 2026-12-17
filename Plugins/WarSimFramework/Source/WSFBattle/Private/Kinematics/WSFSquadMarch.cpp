// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFSquadMarch.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFBattleSimulationInternal.h"

/**
 * @file WSFSquadMarch.cpp
 * @brief 布阵期定点行军。路径层提供下一路点，所有位移统一交给战局运动学求解。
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
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill)
	{
		return Reject(OutFailReason, TEXT("当前阶段不允许调整部署障碍"));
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
	return RefreshDeploymentMarches();
}

bool FWSFBattleSimulation::RequestSquadMarch(FWSFSquadId Id, FVector2f Goal, FString* OutFailReason)
{
	using WSFSquadMarchInternal::Reject;
	if (OutFailReason)
	{
		OutFailReason->Reset();
	}
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill)
	{
		return Reject(OutFailReason, TEXT("只能在布阵阶段的逻辑步之间下达行军指令"));
	}
	auto* Squad = Squads.FindByPredicate([Id](const FWSFSquadRuntime& Item) { return Item.SquadId == Id; });
	if (!Squad)
	{
		return Reject(OutFailReason, TEXT("军团不存在或已失效"));
	}

	// 先验证新目标，成功后才替换旧路线。重复改令复用同一支军团的流场与寻路器。
	PrepareMarchNavigation();
	auto* March = DeploymentMarches.FindByPredicate([Id](const FWSFSquadMarch& Item) { return Item.SquadId == Id; });
	const bool bNew = !March;
	if (bNew)
	{
		March = &DeploymentMarches.AddDefaulted_GetRef();
	}
	if (!BuildSquadMarch(*Squad, Goal, *March, true, OutFailReason))
	{
		if (bNew)
		{
			DeploymentMarches.Pop(EAllowShrinking::No);
		}
		return false;
	}
	Squad->TargetAnchorPos2D = Goal;
	return true;
}

const FWSFSquadMarch* FWSFBattleSimulation::GetSquadMarch(FWSFSquadId Id) const
{
	return DeploymentMarches.FindByPredicate([Id](const FWSFSquadMarch& March) { return March.SquadId == Id; });
}

bool FWSFBattleSimulation::CancelSquadMarch(FWSFSquadId Id)
{
	const int32 Index = DeploymentMarches.IndexOfByPredicate([Id](const FWSFSquadMarch& Item) { return Item.SquadId == Id; });
	if (Index == INDEX_NONE || bInFixedTick || bDispatchingSkill)
	{
		return false;
	}
	const auto& March = DeploymentMarches[Index];
	auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
	Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
	for (const auto& Member : March.Members)
	{
		if (Units.bAlive[Member.UnitIndex])
		{
			Units.Vel2D[Member.UnitIndex] = FVector2f::ZeroVector;
			Units.AnimState[Member.UnitIndex] = Squad.bIsBracing ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
		}
	}
	DeploymentMarches.RemoveAt(Index, 1, EAllowShrinking::No);
	if (!bManagedByWorld && DeploymentMarches.IsEmpty())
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
	return !March || IsMarchRouteDirty(*March);
}

void FWSFBattleSimulation::UpdateMarchRoutes(TArrayView<FWSFSquadMarch> Marches)
{
	PrepareMarchNavigation();
	for (auto& March : Marches)
	{
		const auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		if (IsMarchRouteDirty(March) || March.DeploymentRevision != Squad.DeploymentRevision
			|| March.Members.Num() != Squad.AliveCount)
		{
			BuildSquadMarch(Squad, March.Goal, March, false);
		}
	}
}

void FWSFBattleSimulation::UpdateOwnedMarches()
{
	// 战前技能也可能导致减员，撤销已全灭军团的命令，减少人数的军团再按存活顺序重排。
	DeploymentMarches.RemoveAll([this](const FWSFSquadMarch& March)
	{
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		if (Squad.AliveCount <= 0)
		{
			return true;
		}
		if (March.Members.Num() != Squad.AliveCount)
		{
			Squad.RebuildFormationSlots();
		}
		return false;
	});
	UpdateMarchRoutes(DeploymentMarches);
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

bool FWSFBattleSimulation::PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March) const
{
	const auto* Squad = Squads.FindByPredicate([Id](const FWSFSquadRuntime& Item) { return Item.SquadId == Id; });
	return CurrentPhase == EWSFBattlePhase::PreBattleDeployment && Squad && BuildSquadMarch(*Squad, Goal, March, true);
}

bool FWSFBattleSimulation::BuildSquadMarch(const FWSFSquadRuntime& Squad, FVector2f Goal, FWSFSquadMarch& March,
	bool bCheckGoal, FString* OutFailReason) const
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
		for (int32 I = 0; I < Squad.AliveCount; ++I)
		{
			const FVector2f Destination = Goal + WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[I], Cos, Sin);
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
	March.Directions.GenerateFlowField(BattleField, MakeArrayView(&Target, 1), Costs);
	March.SquadId = Squad.SquadId;
	March.Session = MarchSession;
	March.DeploymentRevision = Squad.DeploymentRevision;
	March.HazardCostRevision = EnvironmentSimulator.GetHazardCostRevision();
	March.PaletteRevision = PaletteRevision;
	March.Goal = Goal;
	March.GeometryRevision = ObstacleField.GetGeometryRevision();
	March.Pathfinder.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
	March.Members.SetNum(Squad.AliveCount, EAllowShrinking::No);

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
		Member.Offset = WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[Slot++], Cos, Sin);
		Member.Facing = FMath::RadiansToDegrees(Units.FacingRad[Index]);
		Member.bMoving = Member.bPushed = false;
		Member.ActualSpeed = 0;
		const FVector2f Destination = Goal + Member.Offset;
		March.Pathfinder.PlanRoute(BattleField, ObstacleField, Member.Position, Destination, Params, Member.Route);
		Member.Next = Member.Position.Equals(Destination, 0.1f) ? Member.Route.Waypoints.Num() : 0;
	}
	return true;
}

bool FWSFBattleSimulation::StepDeploymentMarch(TArrayView<FWSFSquadMarch> Marches, float FixedDt)
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill
		|| bManagedByWorld || !DeploymentMarches.IsEmpty() || Marches.IsEmpty()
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
	AdvanceDeploymentMarches(Marches, FixedDt);
	RefreshVisibility();
	return true;
}

void FWSFBattleSimulation::AdvanceDeploymentMarches(TArrayView<FWSFSquadMarch> Marches, float FixedDt)
{
	bMovedDuringDeployment = true;
	MarchScratch.Reset(Units.NumUnits);
	MarchScratch.AddZeroed(Units.NumUnits);
	for (auto& March : Marches)
	{
		FWSFTacticalPathParams Params;
		Params.BodySpec = GetSquadMovementBody(March.SquadId, Params.TerrainCosts);
		for (auto& Member : March.Members)
		{
			const FVector2f Position = Units.Pos2D[Member.UnitIndex];
			const FVector2f Destination = March.Goal + Member.Offset;
			// 脚下突然禁行时运动学会执行脱困步。重新进入可站立区域时只重算刚脱困的成员。
			if (Member.Route.Outcome == EWSFTacticalPathOutcome::InvalidEndpoints && Member.ActualSpeed > 0.0f
				&& ObstacleField.IsFree(BattleField, Position, Params.BodySpec)
				&& ObstacleField.IsFree(BattleField, Destination, Params.BodySpec))
			{
				March.Pathfinder.PlanRoute(BattleField, ObstacleField, Position, Destination, Params, Member.Route);
				Member.Next = 0;
			}
			if (!Member.Route.IsSuccess() || Position.Equals(Destination, 0.1f))
			{
				continue;
			}
			auto& Points = Member.Route.Waypoints;
			// 曾经到达的成员也可能被后排推离槽位。重新检查剩余折线，避免在拐角隔墙追逐旧路点。
			if (Member.IsArrived() || (Member.bPushed && !ObstacleField.IsCorridorClear(
				BattleField, Position, Points[Member.Next], Params.BodySpec)))
			{
				March.Pathfinder.PlanRoute(BattleField, ObstacleField, Position, Destination, Params, Member.Route);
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
				MarchScratch[Member.UnitIndex] = Aim - Position;
			}
		}
	}

	StepUnitMovementAndSC2Collision(FixedDt, MarchScratch);
	SpatialHash.RebuildWithRadii(Units.Pos2D, Units.Radius);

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
		}
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		Squad.TargetAnchorPos2D = March.Goal;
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

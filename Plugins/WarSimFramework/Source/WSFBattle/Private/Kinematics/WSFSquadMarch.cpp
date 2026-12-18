// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFSquadMarch.h"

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

bool FWSFBattleSimulation::RequestSquadMarch(FWSFSquadId Id, FVector2f Goal, FString* OutFailReason, bool bAllowAdjustment)
{
	using WSFSquadMarchInternal::Reject;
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
	const float SlotScale = bAllowAdjustment ? AdjustMarchGoal(*Squad, Goal) : 1.0f;
	auto* March = MarchOrders.FindByPredicate([Id](const FWSFSquadMarch& Item) { return Item.SquadId == Id; });
	const bool bNew = !March;
	if (bNew)
	{
		March = &MarchOrders.AddDefaulted_GetRef();
	}
	if (!BuildSquadMarch(*Squad, Goal, *March, true, OutFailReason, SlotScale))
	{
		if (bNew)
		{
			MarchOrders.Pop(EAllowShrinking::No);
		}
		return false;
	}
	Squad->TargetAnchorPos2D = Goal;
	return true;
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
	PrepareMarchNavigation();
	for (auto& March : Marches)
	{
		const auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		if (IsMarchRouteDirty(March) || March.DeploymentRevision != Squad.DeploymentRevision
			|| March.Members.Num() != Squad.AliveCount)
		{
			const float Scale = March.DeploymentRevision == Squad.DeploymentRevision ? March.SlotScale : 1.0f;
			BuildSquadMarch(Squad, March.Goal, March, false, nullptr, Scale);
		}
	}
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
	return Squad && BuildSquadMarch(*Squad, Goal, March, true);
}

bool FWSFBattleSimulation::PlanSquadMarch(FWSFSquadId Id, FVector2f Goal, FWSFSquadMarch& March) const
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill
		|| bDeploymentTerrainDirty || EnvironmentSimulator.AreHazardCostsDirty() || !IsMarchPaletteCurrent())
	{
		return false;
	}
	const auto* Squad = Squads.FindByPredicate([Id](const FWSFSquadRuntime& Item) { return Item.SquadId == Id; });
	return Squad && BuildSquadMarch(*Squad, Goal, March, true);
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
	March.SlotScale = SlotScale;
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
		Squad.TargetAnchorPos2D = March.Goal;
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

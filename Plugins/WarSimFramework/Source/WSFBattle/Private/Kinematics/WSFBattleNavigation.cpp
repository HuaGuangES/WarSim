// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Terrain/WSFSurfaceBlend.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Algo/Compare.h"
#include "Async/ParallelFor.h"

/** 按通行能力组织导航成本和双向流场。目标来自同一轮视野，生成期间各任务只写各自的方向。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

int32 FWSFBattleSimulation::RegisterNavigationGroup(FGameplayTag MoveType, float MaxClimb, float Radius)
{
	// 净空相切也允许通过。同一门洞可能只差极小的半径就会阻挡实体，因此分组不能近似合并。
	for (int32 Idx = 0; Idx < NavigationGroups.Num(); ++Idx)
	{
		const FNavigationGroup& Group = NavigationGroups[Idx];
		if (Group.MoveType == MoveType && Group.MaxClimb == MaxClimb && Group.Radius == Radius)
		{
			return Idx;
		}
	}
	const int32 Index = NavigationGroups.AddDefaulted();
	NavigationGroups[Index].MoveType = MoveType;
	NavigationGroups[Index].MaxClimb = MaxClimb;
	NavigationGroups[Index].Radius = Radius;
	RefreshNavigationCosts();
	return Index;
}

void FWSFBattleSimulation::RefreshNavigationCosts(bool bReserveFlowFields)
{
	// 地表在布阵阶段可热更新。逐次只比对原始槽位，某组的源代价改变时才刷新该组的混合表。
	// 每格索引及其配方在装配后不再变化，移动、流场与裁剪直接查询同一份结果。
	const int32 SourceSize = FMath::Min(256, TerrainPalette.Num());
	const int32 ExpectedSize = BattleField.SurfaceTableSize(SourceSize);
	bool bChanged = PaletteClimbScales.Num() != ExpectedSize;
	if (bChanged) { PaletteClimbScales.SetNumZeroed(SourceSize, EAllowShrinking::No); }
	for (int32 I = 0; I < SourceSize; ++I)
	{
		const UWSFTerrainProfile* Profile = TerrainPalette[I];
		const float Scale = Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f;
		bChanged |= Scale != PaletteClimbScales[I];
		PaletteClimbScales[I] = Scale;
	}
	TArray<float> Unused;
	if (bChanged)
	{
		WSFSurfaceBlend::ExtendNavigation(BattleField, Unused, PaletteClimbScales);
		PaletteClimbHash = FWSFNavTerrainCostProfile::ComputeClimbHash(PaletteClimbScales);
	}
	for (FNavigationGroup& Group : NavigationGroups)
	{
		if (bReserveFlowFields)
		{
			Group.ToRight.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
			Group.ToLeft.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
		}
		bool bCostChanged = Group.PaletteCosts.Num() != ExpectedSize;
		if (bCostChanged) { Group.PaletteCosts.SetNumZeroed(SourceSize, EAllowShrinking::No); }
		for (int32 I = 0; I < SourceSize; ++I)
		{
			// 保留非正代价的禁行语义，不能用其他兵种的正代价平均覆盖。
			const UWSFTerrainProfile* Profile = TerrainPalette[I];
			const float Cost = Profile ? Profile->GetTraversalCostForMoveType(Group.MoveType) : 1.0f;
			bCostChanged |= Cost != Group.PaletteCosts[I];
			Group.PaletteCosts[I] = Cost;
		}
		if (bCostChanged)
		{
			WSFSurfaceBlend::ExtendNavigation(BattleField, Group.PaletteCosts, Unused);
			bChanged = true;
		}
	}
	if (bChanged)
	{
		++PaletteRevision;
	}
	RefreshSurfaceProperties();
}

FWSFNavTerrainCostProfile FWSFBattleSimulation::GetNavigationCosts(int32 GroupIndex) const
{
	FWSFNavTerrainCostProfile Costs;
	Costs.PaletteTraversalCosts = NavigationGroups[GroupIndex].PaletteCosts;
	Costs.PaletteMaxClimbScales = PaletteClimbScales;
	Costs.PaletteClimbHash = PaletteClimbHash;
	Costs.ExternalCellCostPenalties = EnvironmentSimulator.GetCellHazardCosts();
	return Costs;
}

int32 FWSFBattleSimulation::MovementGroup(int32 UnitIdx) const
{
	const int32 SquadIdx = Units.SquadIndex[UnitIdx];
	const int32 HeroIdx = Units.HeroRuntimeIndex[UnitIdx];
	return Squads.IsValidIndex(SquadIdx) ? Squads[SquadIdx].NavigationGroup
		: (Heroes.IsValidIndex(HeroIdx) ? Heroes[HeroIdx].NavigationGroup : 0);
}

FWSFMovementBodySpec FWSFBattleSimulation::GetMovementBody(int32 UnitIdx, FWSFNavTerrainCostProfile& Costs) const
{
	if (!Units.SquadIndex.IsValidIndex(UnitIdx))
	{
		Costs = FWSFNavTerrainCostProfile();
		return FWSFMovementBodySpec();
	}
	const int32 GroupIdx = MovementGroup(UnitIdx);
	Costs = GetNavigationCosts(GroupIdx);
	FWSFMovementBodySpec Body;
	Body.Radius = Units.Radius[UnitIdx];
	Body.MaxClimbHeightDelta = NavigationGroups[GroupIdx].MaxClimb;
	Body.TerrainCostProfile = &Costs;
	return Body;
}

FWSFMovementBodySpec FWSFBattleSimulation::GetSquadMovementBody(
	FWSFSquadId Id,
	FWSFNavTerrainCostProfile& Costs) const
{
	// 未选中军团时沿用默认流场的零半径探针。尚未初始化的战局没有可引用的通行组。
	if (NavigationGroups.IsEmpty())
	{
		Costs = FWSFNavTerrainCostProfile();
		return FWSFMovementBodySpec();
	}
	int32 GroupIndex = 0;
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == Id)
		{
			GroupIndex = Squad.NavigationGroup;
			break;
		}
	}
	Costs = GetNavigationCosts(GroupIndex);
	FWSFMovementBodySpec Body;
	Body.Radius = NavigationGroups[GroupIndex].Radius;
	Body.MaxClimbHeightDelta = NavigationGroups[GroupIndex].MaxClimb;
	Body.TerrainCostProfile = &Costs;
	return Body;
}

const FWSFFlowField25D& FWSFBattleSimulation::GetSquadFlowField(FWSFSquadId Id) const
{
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == Id)
		{
			return NavigationGroups[Squad.NavigationGroup].Flow(Squad.FactionId == LeftFactionId);
		}
	}
	return GetLeftToRightFlowField();
}

void FWSFBattleSimulation::RebuildSideFlowFields()
{
#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasureFlow(TestProbe.FlowSeconds);
#endif
	if (!BattleField.IsValidGrid())
	{
		return;
	}

	RefreshNavigationCosts();
	EnvironmentSimulator.RefreshHazardCosts(BattleField);

	TArray<FIntPoint, TInlineAllocator<128>> RightSideGoals;
	TArray<FIntPoint, TInlineAllocator<128>> LeftSideGoals;

	// 正战中溃军的退路不能把全军流场牵向反方向。仅在同侧还有可见战团时过滤，
	// 避免从隐藏部队推断敌情。追击阶段和仅剩溃兵可见时恢复全部目标。
	bool bLeftLine = false, bRightLine = false;
	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		for (const auto& Squad : Squads)
		{
			if (Squad.AliveCount > 0 && Squad.bVisibleToEnemy && !Squad.bIsRouting)
			{
				(Squad.FactionId == RightFactionId ? bRightLine : bLeftLine) = true;
			}
		}
	}
	// 军团锚点和前线成员共同作为反向搜索的目标种子，各通行组再按自身净空筛选。
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.AliveCount <= 0 || !Squad.bVisibleToEnemy
			|| (Squad.bIsRouting && (Squad.FactionId == RightFactionId ? bRightLine : bLeftLine)))
		{
			continue;
		}

		TArray<FIntPoint, TInlineAllocator<128>>& TargetGoals = (Squad.FactionId == RightFactionId)
			? RightSideGoals
			: LeftSideGoals;

		const FIntPoint AnchorCell = BattleField.WorldToCell(Squad.AnchorPos2D);
		if (BattleField.IsValidCell(AnchorCell) && !IsCellBlockedForGround(AnchorCell.X, AnchorCell.Y))
		{
			TargetGoals.AddUnique(AnchorCell);
		}

		const int32 Stride = FMath::Max(1, Squad.MemberUnitIndices.Num() / 6);
		for (int32 MemberOrdinal = 0; MemberOrdinal < Squad.MemberUnitIndices.Num(); MemberOrdinal += Stride)
		{
			const int32 UnitIdx = Squad.MemberUnitIndices[MemberOrdinal];
			if (Units.bAlive[UnitIdx])
			{
				const FIntPoint UnitCell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
				if (BattleField.IsValidCell(UnitCell) && !IsCellBlockedForGround(UnitCell.X, UnitCell.Y))
				{
					TargetGoals.AddUnique(UnitCell);
				}
			}
		}
	}

	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (!Hero.bVisibleToEnemy || !Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
		{
			continue;
		}
		const FIntPoint HeroCell = BattleField.WorldToCell(Units.Pos2D[Hero.UnitSoAIndex]);
		if (BattleField.IsValidCell(HeroCell) && !IsCellBlockedForGround(HeroCell.X, HeroCell.Y))
		{
			if (Hero.FactionId == RightFactionId)
			{
				RightSideGoals.AddUnique(HeroCell);
			}
			else
			{
				LeftSideGoals.AddUnique(HeroCell);
			}
		}
	}

	// 两军目标共享，通行代价按能力分组。目标清空时也刷新，防止继承上一帧的方向。
	const uint64 Geometry = ObstacleField.GetGeometryRevision();
	const uint64 Hazard = EnvironmentSimulator.GetHazardCostRevision();
	struct FFlowUpdate { int32 GroupIndex; bool bRight; };
	TArray<FFlowUpdate, TInlineAllocator<16>> Pending;
	for (int32 Idx = 0; Idx < NavigationGroups.Num(); ++Idx)
	{
		const auto& Group = NavigationGroups[Idx];
		const bool bInvalidate = bFlowFieldsDirty || Group.GeometryRevision != Geometry
			|| Group.HazardRevision != Hazard || Group.PaletteRevision != PaletteRevision;
		auto NeedsRefresh = [&](const auto& Seeds, const auto& Goals)
		{
			return bInvalidate || Seeds.Num() != Goals.Num() || !Algo::Compare(Seeds, Goals);
		};
		const bool bRight = NeedsRefresh(Group.RightSeeds, RightSideGoals);
		const bool bLeft = NeedsRefresh(Group.LeftSeeds, LeftSideGoals);
		if (bRight)
		{
			Pending.Add({Idx, true});
		}
		if (bLeft)
		{
			Pending.Add({Idx, false});
		}
#if WITH_DEV_AUTOMATION_TESTS
		TestProbe.FlowPairs += bRight && bLeft;
		TestProbe.FlowDirections += int32(bRight) + int32(bLeft);
#endif
	}

	// 各通行组和方向独占堆、代价格和种子。一次派发所有失效方向，消除逐组等待。
	// 只读地形、障碍和通行代价视图，单侧搜索顺序不变。全部完成之后统一发布版本。
	auto Refresh = [&](int32 Index)
	{
		const FFlowUpdate Task = Pending[Index];
		auto& Group = NavigationGroups[Task.GroupIndex];
		FWSFFlowFieldCostParams Params;
		Params.TerrainCosts = GetNavigationCosts(Task.GroupIndex);
		Params.MaxClimbHeightDelta = Group.MaxClimb;
		Params.ObstacleProbeRadius = Group.Radius;
		Params.ObstacleField = &ObstacleField;
		auto& Flow = Task.bRight ? Group.ToRight : Group.ToLeft;
		auto& Seeds = Task.bRight ? Group.RightSeeds : Group.LeftSeeds;
		const auto& Goals = Task.bRight ? RightSideGoals : LeftSideGoals;
		Flow.GenerateFlowField(BattleField, Goals, Params);
		Seeds.Reset(Goals.Num());
		Seeds.Append(Goals);
	};
	bool bParallel = Pending.Num() > 1 && BattleField.GridWidth * BattleField.GridHeight >= 4096;
#if WITH_DEV_AUTOMATION_TESTS
	bParallel &= !TestProbe.bForceSerialFlow;
#endif
	if (bParallel)
	{
		ParallelFor(Pending.Num(), Refresh);
	}
	else
	{
		for (int32 Index = 0; Index < Pending.Num(); ++Index)
		{
			Refresh(Index);
		}
	}
	for (auto& Group : NavigationGroups)
	{
		Group.GeometryRevision = Geometry;
		Group.HazardRevision = Hazard;
		Group.PaletteRevision = PaletteRevision;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

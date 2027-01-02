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
#include "Misc/ScopeRWLock.h"

/** 按通行能力组织导航成本和双向流场。目标来自同一轮视野，生成期间各任务只写各自的方向。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleNavigation
{
	// 小图整图求解更简单。大图按单位与军团锚点合围，四周预留若干步的插值余量。
	static constexpr int32 LocalThreshold = 256 * 256;
}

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
		// 第零组通常只供调试。即使某个实体恰好匹配零半径探针，也可在实际建场时分配。
		if (bReserveFlowFields && &Group != &NavigationGroups[0]
			&& BattleField.GetNumCells() < WSFBattleNavigation::LocalThreshold)
		{
			Group.ToRight.Full.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
			Group.ToLeft.Full.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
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
	if (!NavigationGroups.IsValidIndex(GroupIndex)) { return Costs; }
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
	if (!NavigationGroups.IsValidIndex(GroupIdx)) { return Body; }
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
	if (!NavigationGroups.IsValidIndex(GroupIndex)) { return Body; }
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
			return CompleteSideFlow(Squad.NavigationGroup, Squad.FactionId == LeftFactionId);
		}
	}
	return GetLeftToRightFlowField();
}

FWSFFlowFieldCostParams FWSFBattleSimulation::GetSideFlowParams(const FNavigationGroup& Group) const
{
	// 与行军和单位移动使用的实时代价分开。首建、越界补全和调试只借用同一版建场快照。
	FWSFFlowFieldCostParams Params;
	Params.TerrainCosts.PaletteTraversalCosts = Group.SideFlowCosts;
	Params.TerrainCosts.PaletteMaxClimbScales = SideFlowClimbScales;
	Params.TerrainCosts.PaletteClimbHash = SideFlowClimbHash;
	Params.TerrainCosts.ExternalCellCostPenalties = SideFlowHazards;
	Params.MaxClimbHeightDelta = Group.MaxClimb;
	Params.ObstacleProbeRadius = Group.Radius;
	Params.ObstacleField = &ObstacleField;
	return Params;
}

const FWSFFlowField25D& FWSFBattleSimulation::CompleteSideFlow(int32 GroupIndex, bool bToRight) const
{
	static const FWSFFlowField25D Empty;
	if (!NavigationGroups.IsValidIndex(GroupIndex)) { return Empty; }
	FWriteScopeLock Guard(FullFlowLock);
	const auto& Group = NavigationGroups[GroupIndex];
	// 几何不复制。脏地形或新障碍需等下次建场，不能把新几何拼进旧代价。
	if (bTerrainGeometryDirty || Group.GeometryRevision != ObstacleField.GetGeometryRevision()) { return Empty; }
	const auto& Direction = Group.Flow(bToRight);
	if (Direction.bFullPending)
	{
		// 取得写锁后，先前借用局部块的采样均已结束。整图发布后同一版本不再替换。
		Direction.ReleaseLocal();
		Direction.Full.GenerateFlowField(BattleField, bToRight ? Group.RightSeeds : Group.LeftSeeds, GetSideFlowParams(Group));
		Direction.bFullPending = false;
	}
	return Direction.Full;
}

FVector2f FWSFBattleSimulation::SampleSideFlow(int32 GroupIndex, bool bToRight, FVector2f Position) const
{
	if (!NavigationGroups.IsValidIndex(GroupIndex)) { return FVector2f::ZeroVector; }
	const auto& Group = NavigationGroups[GroupIndex];
	if (bTerrainGeometryDirty || Group.GeometryRevision != ObstacleField.GetGeometryRevision()) { return FVector2f::ZeroVector; }
	if ((bToRight ? Group.RightSeeds : Group.LeftSeeds).IsEmpty()) { return FVector2f::ZeroVector; }
	{
		FReadScopeLock Guard(FullFlowLock);
		const auto& Direction = Group.Flow(bToRight);
		if (!Direction.bFullPending) { return Direction.Full.SampleFlowVector(BattleField, Position); }
		FVector2f Result;
		if (Direction.Coverage.Width() && Direction.Local.TrySample(BattleField, Position, Result)) { return Result; }
	}
	// 瞬移、击退和高速移动不依赖安全边距，越界时还原相同种子的完整解。
	return CompleteSideFlow(GroupIndex, bToRight).SampleFlowVector(BattleField, Position);
}

void FWSFBattleSimulation::RebuildSideFlowFields()
{
#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasureFlow(TestProbe.FlowSeconds);
#endif
	if (!BattleField.IsValidGrid() || NavigationGroups.IsEmpty())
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
	const FIntRect Map(0, 0, BattleField.GridWidth, BattleField.GridHeight);
	FIntRect Demand(Map.Max, Map.Min);
	if (BattleField.GetNumCells() >= WSFBattleNavigation::LocalThreshold)
	{
		auto Include = [&](FVector2f P)
		{
			const FIntPoint Cell = BattleField.WorldToCell(P);
			Demand.Min.X = FMath::Min(Demand.Min.X, Cell.X);
			Demand.Min.Y = FMath::Min(Demand.Min.Y, Cell.Y);
			Demand.Max.X = FMath::Max(Demand.Max.X, Cell.X + 1);
			Demand.Max.Y = FMath::Max(Demand.Max.Y, Cell.Y + 1);
		};
		for (const auto& Squad : Squads) { if (Squad.AliveCount) { Include(Squad.AnchorPos2D); } }
		for (int32 I = 0; I < Units.NumUnits; ++I) { if (Units.bAlive[I]) { Include(Units.Pos2D[I]); } }
	}
	Demand.InflateRect(1);
	Demand.Clip(Map);
	FIntRect Region = Demand;
	Region.InflateRect(4);
	Region.Clip(Map);
	bool bLocal = BattleField.GetNumCells() >= WSFBattleNavigation::LocalThreshold
		&& Demand.Width() > 0 && Demand.Height() > 0 && Region.Area() < BattleField.GetNumCells() / 2;
#if WITH_DEV_AUTOMATION_TESTS
	bLocal &= !TestProbe.bForceFullFlow;
#endif
	// 即使小图也可能延后生成默认调试场。所有方向共用同一轮输入，按各自版本更新。
	if (NavigationGroups[0].HazardRevision != Hazard)
	{
		const auto Hazards = EnvironmentSimulator.GetCellHazardCosts();
		SideFlowHazards.Reset(Hazards.Num());
		SideFlowHazards.Append(Hazards.GetData(), Hazards.Num());
	}
	if (NavigationGroups[0].PaletteRevision != PaletteRevision)
	{
		SideFlowClimbScales = PaletteClimbScales;
		SideFlowClimbHash = PaletteClimbHash;
	}
	// 默认组通常只有调试器使用。实体按半径和攀爬参数精确匹配到它时仍走普通路径。
	const bool bUsesDefault = Squads.ContainsByPredicate([](const auto& Squad)
	{
		return Squad.NavigationGroup == 0 && Squad.AliveCount > 0;
	}) || Heroes.ContainsByPredicate([this](const auto& Hero)
	{
		return Hero.NavigationGroup == 0 && Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex];
	});
	struct FFlowUpdate { int32 GroupIndex; bool bRight; bool bReuse; };
	TArray<FFlowUpdate, TInlineAllocator<16>> Pending;
	for (int32 Idx = 0; Idx < NavigationGroups.Num(); ++Idx)
	{
		auto& Group = NavigationGroups[Idx];
		if (Group.PaletteRevision != PaletteRevision) { Group.SideFlowCosts = Group.PaletteCosts; }
		const bool bInvalidate = bFlowFieldsDirty || Group.GeometryRevision != Geometry
			|| Group.HazardRevision != Hazard || Group.PaletteRevision != PaletteRevision;
		auto NeedsRefresh = [&](const auto& Seeds, const auto& Goals, const auto& Direction)
		{
			const FIntRect& Old = Direction.Coverage;
			const bool bMovedOutside = Old.Width() && (!bLocal || !Old.Contains(Demand.Min)
				|| !Old.Contains(Demand.Max - FIntPoint(1, 1)));
			return bInvalidate || bMovedOutside || Seeds.Num() != Goals.Num() || !Algo::Compare(Seeds, Goals);
		};
		const bool bRight = NeedsRefresh(Group.RightSeeds, RightSideGoals, Group.ToRight);
		const bool bLeft = NeedsRefresh(Group.LeftSeeds, LeftSideGoals, Group.ToLeft);
		if (Idx == 0 && !bUsesDefault)
		{
			// 不为无人使用的方向分配堆或代价图。F3 首次读取时用保留的种子直接解整图。
			auto Defer = [](auto& Direction, auto& Seeds, const auto& Goals)
			{
				Direction.Full = FWSFFlowField25D();
				Direction.ReleaseLocal();
				Direction.bFullPending = true;
				Seeds.Reset(Goals.Num());
				Seeds.Append(Goals);
			};
			if (bRight || Group.ToRight.Coverage.Width()) { Defer(Group.ToRight, Group.RightSeeds, RightSideGoals); }
			if (bLeft || Group.ToLeft.Coverage.Width()) { Defer(Group.ToLeft, Group.LeftSeeds, LeftSideGoals); }
			continue;
		}
		if (bRight)
		{
			Pending.Add({Idx, true, !bInvalidate && Group.ToRight.Coverage.Width() > 0});
		}
		if (bLeft)
		{
			Pending.Add({Idx, false, !bInvalidate && Group.ToLeft.Coverage.Width() > 0});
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
		const auto Params = GetSideFlowParams(Group);
		auto& Flow = Task.bRight ? Group.ToRight : Group.ToLeft;
		auto& Seeds = Task.bRight ? Group.RightSeeds : Group.LeftSeeds;
		const auto& Goals = Task.bRight ? RightSideGoals : LeftSideGoals;
		if (bLocal)
		{
			if (!Flow.bFullPending) { Flow.Full = FWSFFlowField25D(); }
			Flow.Local.Build(BattleField, Goals, Params, Region, Task.bReuse);
			Flow.Coverage = Region;
			Flow.bFullPending = true;
		}
		else
		{
			if (Flow.Coverage.Width()) { Flow.ReleaseLocal(); }
			Flow.Full.GenerateFlowField(BattleField, Goals, Params);
			Flow.bFullPending = false;
		}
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

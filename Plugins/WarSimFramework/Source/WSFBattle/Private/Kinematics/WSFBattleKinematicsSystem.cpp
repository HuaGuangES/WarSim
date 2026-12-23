// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Algo/Compare.h"
#include "Async/ParallelFor.h"
#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Navigation/WSFTacticalPathfinder25D.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleKinematicsInternal
{
	/**
	 * 单步转向只消耗一次角速度预算。由剩余夹角反推从本步开始逐步刹停时允许的最大角速度。
	 * 若还需 N 步，速度依次为 V、V-A·dt、…，总转角为 N·V·dt - N·(N-1)·A·dt²/2。
	 * 按三角数选择 N，最后一步恰好能停稳。途中换目标也只按加速度减速，不直接翻转速度符号。
	 */
	static void TurnTowards(FWSFUnitSoA& Units, int32 Index, float Target, float Dt)
	{
		auto& Facing = Units.FacingRad[Index];
		auto& Speed = Units.AngularVelocity[Index];
		const float Delta = WSFFloatMath::WrapAnglePi(Target - Facing);
		if (Speed == 0.0f && FMath::Abs(Delta) < 0.00001f)
		{
			return;
		}

		const float Step = Units.AngularAcceleration[Index] * Dt;
		const float Distance = FMath::Abs(Delta);
		const float Steps = FMath::Max(1.0f, FMath::CeilToFloat(0.5f * (FMath::Sqrt(1.0f + 8.0f * Distance / (Step * Dt)) - 1.0f)));
		const float Limit = Distance / (Steps * Dt) + (Steps - 1.0f) * Step * 0.5f;
		const float Desired = FMath::Min(Limit, Units.MaxAngularSpeed[Index]) * (Delta < 0.0f ? -1.0f : 1.0f);
		Speed = FMath::Clamp(Desired, Speed - Step, Speed + Step);
		Units.TurnDeltaRad[Index] = Speed * Dt;
		Facing = WSFFloatMath::WrapAnglePi(Facing + Units.TurnDeltaRad[Index]);
	}

	/**
	 * 地表突变后的单向脱困。每次运动求解在所有受困单位之间复用搜索缓冲，不把临时豁免写回共享导航组。
	 *
	 * 1. 只豁免脚下已重叠的禁行地形。洪水允许沿等深或较浅的水域寻找岸边，不允许下探深槽。
	 * 2. 用原始通行表验证完整圆盘能否落脚，墙体、岸坡和水工设施在搜索全程保持阻挡。
	 * 3. 每帧只走向下一个路点，抵达合法区域后自动恢复常规裁剪，禁止沿惯性越过出口。
	 */
	struct FTerrainEscapeSearch
	{
		FWSFTacticalPathfinder25D Pathfinder;
		TArray<float> TransitPenalties;

		FVector2f ComputeStep(
			const FWSFBattleField25D& Field,
			const FWSFObstacleField25D& Obstacles,
			const FWSFEnvironmentSimulator& Environment,
			const FWSFMovementBodySpec& Body,
			FVector2f Start,
			float StepBudget)
		{
			const FWSFNavTerrainCostProfile& Original = *Body.TerrainCostProfile;
			FWSFNavTerrainCostProfile Transit;
			Transit.PaletteMaxClimbScales = Original.PaletteMaxClimbScales;
			FWSFMovementBodySpec Probe = Body;
			Probe.TerrainCostProfile = &Transit;
			if (StepBudget <= 0.0f || !Obstacles.IsFree(Field, Start, Probe))
			{
				return FVector2f::ZeroVector;
			}

			const float HalfCell = 0.5f * Field.CellSize;
			auto OverlapsStart = [&](int32 X, int32 Y)
			{
				const FVector2f Offset = Field.CellToWorldCenter(X, Y) - Start;
				const float DX = FMath::Max(0.0f, FMath::Abs(Offset.X) - HalfCell);
				const float DY = FMath::Max(0.0f, FMath::Abs(Offset.Y) - HalfCell);
				return DX * DX + DY * DY < Body.Radius * Body.Radius;
			};

			const FIntPoint MinCell = Field.WorldToCell(Start - FVector2f(Body.Radius, Body.Radius));
			const FIntPoint MaxCell = Field.WorldToCell(Start + FVector2f(Body.Radius, Body.Radius));
			float MaxDepth = 0.0f;
			// 圆盘中心可能已上岸，水深与河床基准必须取自同一片仍在水下的足迹。
			float Bed = MAX_flt;
			for (int32 Y = FMath::Max(0, MinCell.Y); Y <= FMath::Min(Field.GridHeight - 1, MaxCell.Y); ++Y)
			{
				for (int32 X = FMath::Max(0, MinCell.X); X <= FMath::Min(Field.GridWidth - 1, MaxCell.X); ++X)
				{
					const int32 Idx = Field.GetCellIndex(X, Y);
					if (OverlapsStart(X, Y) && Environment.IsCellDeepLiquidWater(Idx))
					{
						MaxDepth = FMath::Max(MaxDepth, Environment.GetWaterDepth(Idx));
						Bed = FMath::Min(Bed, Field.GetCell(X, Y).BaseHeight);
					}
				}
			}

			// 守恒扩散在水平河床上会形成几厘米交替波纹，严格逐格比较会把局部低点误判为无路。
			// 仅在平床或上坡方向容忍小幅水面波动，不能向低洼深槽放宽，也不能给干地开启入口。
			const float Ripple = Environment.Toggles.bEnableHydrology && MaxDepth > 0.0f
				? FMath::Min(Body.Radius * 0.2f, Environment.DefaultDeepWaterThreshold * 0.1f) : 0.0f;
			// 地表索引可能被许多不相邻的格子复用。按格记录临时通行性，避免把整类禁行地表一并放开。
			FWSFNavTerrainCostProfile StaticCosts = Original;
			StaticCosts.ExternalCellCostPenalties = {};
			TransitPenalties.SetNumUninitialized(Field.GetNumCells(), EAllowShrinking::No);
			for (int32 Idx = 0; Idx < Field.GetNumCells(); ++Idx)
			{
				const bool bStaticAllowed = StaticCosts.IsCellPassable(Field, Idx)
					|| OverlapsStart(Idx % Field.GridWidth, Idx / Field.GridWidth);
				const bool bDynamicAllowed = !Original.ExternalCellCostPenalties.IsValidIndex(Idx)
					|| Original.ExternalCellCostPenalties[Idx] >= 0.0f
					|| (Environment.IsCellDeepLiquidWater(Idx)
						&& Environment.GetWaterDepth(Idx) <= MaxDepth
							+ (Field.GetCell(Idx % Field.GridWidth, Idx / Field.GridWidth).BaseHeight >= Bed ? Ripple : 0.0f));
				TransitPenalties[Idx] = bStaticAllowed && bDynamicAllowed && !Environment.GetCellElement(Idx).HasHydraulicStructure()
					? 0.0f : -1.0f;
			}
			Transit.ExternalCellCostPenalties = TransitPenalties;
			// 圆盘比半格大时，格心可能触及更深的侧邻水格，而圆盘沿格缝仍能直达岸边。
			// 优先检查短距离岸线，终点按原始净空验证，沿途仍受单向退出限制和实体屏障约束。
			if (MaxDepth > 0.0f && Body.Radius > HalfCell)
			{
				static constexpr int32 DX[] = {-1, 1, 0, 0, -1, 1, -1, 1};
				static constexpr int32 DY[] = {0, 0, -1, 1, -1, -1, 1, 1};
				for (int32 N = 1; N <= 3; ++N)
				{
					for (int32 Dir = 0; Dir < 8; ++Dir)
					{
						const FVector2f Delta = FVector2f(DX[Dir], DY[Dir]) * (N * Field.CellSize);
						const FVector2f Exit = Start + Delta;
						if (Obstacles.IsFree(Field, Exit, Body) && Obstacles.IsCorridorClear(Field, Start, Exit, Probe))
						{
							return Delta.GetClampedToMaxSize(StepBudget);
						}
					}
				}
			}
			FWSFEscapePlan25D Plan;
			if (Pathfinder.PlanEscapeToTargetField(Field, Obstacles, Obstacles, Start, Probe, {}, Plan, &Original)
				!= EWSFEscapeOutcome::EscapeRouteFound)
			{
				// 若格心图无法挂接，沿当前亚格偏移探测岸坡拐角。两段都必须有完整圆盘净空，
				// 并在第一段结束前重新规划，不能用直线切过坝角或绕开坡度限制。
				if (MaxDepth > 0.0f && Body.Radius > HalfCell)
				{
					for (int32 N = 1; N <= 6; ++N)
					{
						for (int32 Dir = 0; Dir < 4; ++Dir)
						{
							const float D = (Dir < 2 ? 1 : -1) * N * HalfCell;
							const FVector2f Delta = Dir % 2 ? FVector2f(0, D) : FVector2f(D, 0);
							const FVector2f Turn = Start + Delta;
							if (!Obstacles.IsCorridorClear(Field, Start, Turn, Probe)) { continue; }
							for (int32 Side : {-1, 1})
							{
								for (int32 Width = 1; Width <= 6; ++Width)
								{
									const float W = Width * Side * HalfCell;
									const auto Exit = Turn + (Dir % 2 ? FVector2f(W, 0) : FVector2f(0, W));
									if (Obstacles.IsFree(Field, Exit, Body) && Obstacles.IsCorridorClear(Field, Turn, Exit, Probe))
									{
										return Delta.GetClampedToMaxSize(StepBudget);
									}
								}
							}
						}
					}
				}
				return FVector2f::ZeroVector;
			}

			// 大圆盘在相邻格边来回切换时，最近的挂接格心可能在身后。
			// 对短路径跳过可直达的中间格心，沿完整扫掠验证过的出口前进。
			for (int32 J = FMath::Min(Plan.Route.Waypoints.Num(), 4) - 1; J >= 0; --J)
			{
				const auto Point = Plan.Route.Waypoints[J];
				if (J > 0 && !Obstacles.IsCorridorClear(Field, Start, Point, Probe)) { continue; }
				const FVector2f Delta = Point - Start;
				const float Distance = FMath::Sqrt(Delta.SizeSquared());
				if (Distance > KINDA_SMALL_NUMBER)
				{
					return Distance <= StepBudget ? Delta : Delta * (StepBudget / Distance);
				}
			}
			return FVector2f::ZeroVector;
		}
	};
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
	// 地表资产可在布阵期间热更新。只比较调色板与通行组，实际变化时才使各军团路线失效。
	bool bChanged = PaletteClimbScales.Num() != TerrainPalette.Num();
	PaletteClimbScales.SetNumZeroed(TerrainPalette.Num(), EAllowShrinking::No);
	for (int32 I = 0; I < TerrainPalette.Num(); ++I)
	{
		const UWSFTerrainProfile* Profile = TerrainPalette[I];
		const float Scale = Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f;
		bChanged |= Scale != PaletteClimbScales[I];
		PaletteClimbScales[I] = Scale;
	}
	for (FNavigationGroup& Group : NavigationGroups)
	{
		if (bReserveFlowFields)
		{
			Group.ToRight.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
			Group.ToLeft.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
		}
		Group.PaletteCosts.SetNumZeroed(TerrainPalette.Num(), EAllowShrinking::No);
		for (int32 I = 0; I < TerrainPalette.Num(); ++I)
		{
			// 保留非正代价的禁行语义，不能用其他兵种的正代价平均覆盖。
			const UWSFTerrainProfile* Profile = TerrainPalette[I];
			const float Cost = Profile ? Profile->GetTraversalCostForMoveType(Group.MoveType) : 1.0f;
			bChanged |= Cost != Group.PaletteCosts[I];
			Group.PaletteCosts[I] = Cost;
		}
	}
	if (bChanged)
	{
		++PaletteRevision;
	}
}

FWSFNavTerrainCostProfile FWSFBattleSimulation::GetNavigationCosts(int32 GroupIndex) const
{
	FWSFNavTerrainCostProfile Costs;
	Costs.PaletteTraversalCosts = NavigationGroups[GroupIndex].PaletteCosts;
	Costs.PaletteMaxClimbScales = PaletteClimbScales;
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

void FWSFBattleSimulation::StepSquadTacticsAndMorale(float FixedDt)
{
	const float RoutingThreshold = ActiveRuleConfig ? ActiveRuleConfig->RoutingMoraleThreshold : 15.0f;
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	const float FieldCenterY = (FieldMin.Y + FieldMax.Y) * 0.5f;

	// 先按在场成员重算军团重心与人数，再汇总阵营纵向中心，避免离场成员继续牵引队形。
	float LeftArmySumY = 0.0f;
	int32 LeftArmySquads = 0;
	float RightArmySumY = 0.0f;
	int32 RightArmySquads = 0;

	for (FWSFSquadRuntime& Squad : Squads)
	{
		FVector2f SumPos = FVector2f::ZeroVector;
		int32 LiveMembers = 0;

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[UnitIdx])
			{
				SumPos += Units.Pos2D[UnitIdx];
				++LiveMembers;
			}
		}

		Squad.AliveCount = LiveMembers;
		if (LiveMembers == 0)
		{
			Squad.bVisibleToEnemy = false;
			continue;
		}

		const FVector2f LiveCentroid = SumPos / static_cast<float>(LiveMembers);
		Squad.AnchorPos2D = FMath::Lerp(Squad.AnchorPos2D, LiveCentroid, FMath::Clamp(FixedDt * 6.0f, 0.0f, 1.0f));

		if (Squad.FactionId == LeftFactionId)
		{
			LeftArmySumY += Squad.AnchorPos2D.Y;
			++LeftArmySquads;
		}
		else
		{
			RightArmySumY += Squad.AnchorPos2D.Y;
			++RightArmySquads;
		}

		// 追击阶段强制败方溃逃，常规交战则按军团士气阈值判定。
		if (CurrentPhase == EWSFBattlePhase::Pursuit
			&& FinalResult.WinnerFactionId.IsValid() && Squad.FactionId != FinalResult.WinnerFactionId)
		{
			Squad.bIsRouting = true;
			Squad.bIsBracing = false;
		}
		else if (!Squad.bIsRouting && Squad.CurrentMorale <= RoutingThreshold)
		{
			Squad.bIsRouting = true;
			Squad.bIsBracing = false;
		}
		else if (Squad.bIsRouting && CurrentPhase == EWSFBattlePhase::CombatActive)
		{
			// 溃逃与重整使用不同阈值。士气回升后还要检查剩余人数，避免在临界值附近反复切换。
			// 自行重整只能恢复幸存编制所能支撑的士气。否则少量残兵到达己方边缘后，
			// 靠等待就能反复恢复到满编战力阈值，牵引整支敌军来回折返。
			// 只限制自然恢复，不扣除已有士气，也不封锁外部鼓舞和增援。
			const float RallyLimit = Squad.MaxMorale * FMath::Min(1.f, float(LiveMembers) / FMath::Max(1, Squad.InitialCount));
			Squad.CurrentMorale = FMath::Max(Squad.CurrentMorale, FMath::Min(RallyLimit, Squad.CurrentMorale + 1.2f * FixedDt));
			if (Squad.CurrentMorale >= (RoutingThreshold + 22.0f) && LiveMembers >= FMath::Max(3, Squad.InitialCount / 5))
			{
				Squad.bIsRouting = false;
			}
		}
		else if (!Squad.bIsRouting)
		{
			float SteadyRecoveryPerSec = Squad.bIsBracing ? 1.0f : 0.0f;

			// 附近每名在场友军主将都能帮助稳定士气。
			for (const FWSFHeroBattleRuntime& Hero : Heroes)
			{
				if (Hero.FactionId == Squad.FactionId
					&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
					&& Units.bAlive[Hero.UnitSoAIndex]
					&& FVector2f::DistSquared(Squad.AnchorPos2D, Units.Pos2D[Hero.UnitSoAIndex]) <= (1150.0f * 1150.0f))
				{
					SteadyRecoveryPerSec += 1.25f;
					break;
				}
			}

			if (SteadyRecoveryPerSec > 0.0f)
			{
				Squad.CurrentMorale = FMath::Min(Squad.MaxMorale, Squad.CurrentMorale + SteadyRecoveryPerSec * FixedDt);
			}
		}
	}

	const float LeftMeanY = (LeftArmySquads > 0) ? (LeftArmySumY / static_cast<float>(LeftArmySquads)) : FieldCenterY;
	const float RightMeanY = (RightArmySquads > 0) ? (RightArmySumY / static_cast<float>(RightArmySquads)) : FieldCenterY;

	// 基于本轮视野和军令更新目标锚点，单兵在后续步骤追随各自的槽位。
	for (int32 SquadIdx = 0; SquadIdx < Squads.Num(); ++SquadIdx)
	{
		FWSFSquadRuntime& Squad = Squads[SquadIdx];
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		const bool bIsLeft = (Squad.FactionId == LeftFactionId);
		const float FriendlyRetreatX = bIsLeft ? (FieldMin.X + 160.0f) : (FieldMax.X - 160.0f);

		// 溃兵朝己方所在的横轴边界撤出。
		if (Squad.bIsRouting)
		{
			Squad.bIsBracing = false;
			Squad.TargetEnemySquadIndex = INDEX_NONE;
			const FVector2f RetreatGoal(FriendlyRetreatX, Squad.AnchorPos2D.Y);
			const FVector2f FleeDir = (RetreatGoal - Squad.AnchorPos2D).GetSafeNormal();
			if (!FleeDir.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D + FleeDir * 240.0f;
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(FleeDir.Y, FleeDir.X), FixedDt, 5.0f);
			}
			continue;
		}

		// 军令受理时已按军团朝向校验全队终点。移动中允许单兵转身，但不让索敌旋转整套终点槽位。
		if (!MarchOrders.IsEmpty() && GetSquadMarch(Squad.SquadId))
		{
			Squad.bIsBracing = false;
			Squad.TargetEnemySquadIndex = INDEX_NONE;
			continue;
		}

		// 优先搜索可见的敌方军团，没有合适军团时再考虑独立武将。
		int32 BestEnemySquadIdx = INDEX_NONE;
		float BestDistSq = MAX_FLT;
		FVector2f EnemyGoalPos = FVector2f(bIsLeft ? (FieldMax.X - 300.0f) : (FieldMin.X + 300.0f), Squad.AnchorPos2D.Y);

		// 先服从上一轮整队目视结果。没有本队目视时仍允许按阵营情报行军，
		// 但不得把全局最近阵心当作已达射击线的证据。只读上次观察位置，不读取视野外敌人的新坐标。
		const auto* Commanded = Squad.TacticalGroup == INDEX_NONE ? nullptr
			: TacticalGroups[Squad.TacticalGroup].Members.FindByPredicate(
				[SquadIdx](const FTacticalSquad& Item) { return Item.Index == SquadIdx; });
		const auto* Sight = Commanded ? &Commanded->Tactic.Facts.Situation : nullptr;
		// 正常交战时，溃逃队伍只保留就近自卫机会。仍有可见的有组织敌军时，不能把它们留给别的军团。
		const bool bFront = Commanded && !Squad.BehaviorProfile->Tactics.IsEmpty() && CurrentPhase == EWSFBattlePhase::CombatActive;
		const bool bConfirmed = Sight && !(bFront && Squads.IsValidIndex(Sight->EnemySquad) && Squads[Sight->EnemySquad].bIsRouting)
			&& Units.bAlive.IsValidIndex(Sight->ObservedUnit) && Units.bAlive[Sight->ObservedUnit]
			&& (Sight->EnemySquad != INDEX_NONE ? Squads[Sight->EnemySquad].bVisibleToEnemy
				: Heroes[Units.HeroRuntimeIndex[Sight->ObservedUnit]].bVisibleToEnemy);
		if (bConfirmed)
		{
			BestEnemySquadIdx = Sight->EnemySquad;
			EnemyGoalPos = Sight->Position;
			BestDistSq = FVector2f::DistSquared(Squad.AnchorPos2D, EnemyGoalPos);
		}
		for (int32 OtherIdx = 0; !bConfirmed && OtherIdx < Squads.Num(); ++OtherIdx)
		{
			const FWSFSquadRuntime& Other = Squads[OtherIdx];
			if (Other.FactionId == Squad.FactionId || Other.AliveCount <= 0 || !Other.bVisibleToEnemy)
			{
				continue;
			}

			// 白昼浓雾限制远程方阵自身的观察距离，夜间仍允许友军和光源提供视野。
			const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, Other.AnchorPos2D);
			if (Squad.TrajectoryType != EWSFProjectileTrajectory::None && IsDayVisionLimited()
				&& DistSq > FMath::Square(GetDayVisionRadius()))
			{
				continue;
			}
			const bool bWasRouting = BestEnemySquadIdx != INDEX_NONE && Squads[BestEnemySquadIdx].bIsRouting;
			if (CurrentPhase == EWSFBattlePhase::CombatActive && BestEnemySquadIdx != INDEX_NONE && bWasRouting != Other.bIsRouting
				? bWasRouting : DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestEnemySquadIdx = OtherIdx;
				EnemyGoalPos = Other.AnchorPos2D;
			}
		}

		// 只有视野内没有敌方军团时才考虑独立武将，沿用相同的可见性快照。
		if (!bConfirmed && BestEnemySquadIdx == INDEX_NONE)
		{
			for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
			{
				if (EnemyHero.bVisibleToEnemy && EnemyHero.FactionId != Squad.FactionId
					&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
					&& Units.bAlive[EnemyHero.UnitSoAIndex])
				{
					const FVector2f HeroPos = Units.Pos2D[EnemyHero.UnitSoAIndex];
					const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, HeroPos);
					if (DistSq < BestDistSq)
					{
						BestDistSq = DistSq;
						EnemyGoalPos = HeroPos;
					}
				}
			}
		}

		Squad.TargetEnemySquadIndex = BestEnemySquadIdx;
		const float DistToEnemy = (BestDistSq < MAX_FLT) ? FMath::Sqrt(BestDistSq) : 0.0f;
		const FVector2f DirectToEnemy = (EnemyGoalPos - Squad.AnchorPos2D).GetSafeNormal();

		EWSFMacroCommandType ActiveCmd = bIsLeft ? LeftMacroCommand : RightMacroCommand;
		if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == Squad.FactionId)
		{
			ActiveCmd = EWSFMacroCommandType::AllOutCharge;
		}

		const FWSFFlowField25D& ActiveFlowField = NavigationGroups[Squad.NavigationGroup].Flow(bIsLeft);
		FVector2f FlowSteer = ActiveFlowField.IsValidForField(BattleField)
			? ActiveFlowField.SampleFlowVector(BattleField, Squad.AnchorPos2D)
			: FVector2f::ZeroVector;
		if (FlowSteer.IsNearlyZero())
		{
			FlowSteer = DirectToEnemy;
		}
		else if (!DirectToEnemy.IsNearlyZero() && DistToEnemy < 420.0f)
		{
			FlowSteer = (FlowSteer * 0.45f + DirectToEnemy * 0.55f).GetSafeNormal();
		}

		float RepresentativeSpeed = 300.0f;
		float RepresentativeRange = 120.0f;
		for (int32 MemberIdx : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[MemberIdx])
			{
				RepresentativeSpeed = Units.MoveSpeed[MemberIdx];
				RepresentativeRange = Units.AttackRange[MemberIdx];
				break;
			}
		}

		const bool bIsRangedSquad = (Squad.TrajectoryType != EWSFProjectileTrajectory::None);
		// 新策略不再用某一位存活者的单次换装替全队决定射击线。旧模式仍保留原军令停距。
		const bool bHasLine = Commanded && !Squad.BehaviorProfile->Tactics.IsEmpty() && !Commanded->bSuspended;
		const auto StopForFire = [&](float LegacyRatio)
		{
			return bHasLine ? bConfirmed && Sight->bFireLine && Sight->Ranged > 0 && Sight->Action == EWSFSquadAction::Engage
				: bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= RepresentativeRange * LegacyRatio;
		};

		switch (ActiveCmd)
		{
		case EWSFMacroCommandType::HoldAndBrace:
		{
			Squad.bIsBracing = true;
			// 架阵时保留原目标点，避免受推挤后新的成员重心带动整队漂移。
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 3.0f);
			}
			break;
		}

		case EWSFMacroCommandType::AdvanceAndEngage:
		{
			Squad.bIsBracing = false;
			if (StopForFire(0.85f))
			{
				// 保持射击线的位置，后排的推挤不应转化为新的推进命令。
				if (!DirectToEnemy.IsNearlyZero())
				{
					Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
						Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 4.5f);
				}
			}
			else if (!FlowSteer.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(FlowSteer.Y, FlowSteer.X), FixedDt, 4.0f);
			}
			break;
		}

		case EWSFMacroCommandType::AllOutCharge:
		{
			Squad.bIsBracing = false;
			if (StopForFire(0.65f))
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
			else if (!FlowSteer.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * 1.15f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(FlowSteer.Y, FlowSteer.X), FixedDt, 5.5f);
			}
			break;
		}

		case EWSFMacroCommandType::FlankManeuver:
		{
			Squad.bIsBracing = false;
			const float AlliedCenterY = bIsLeft ? LeftMeanY : RightMeanY;
			const float OffsetFromCenterY = Squad.AnchorPos2D.Y - AlliedCenterY;
			const bool bIsOuterWing = (FMath::Abs(OffsetFromCenterY) > 120.0f)
				|| ((SquadIdx & 1) == 0 && (bIsLeft ? LeftArmySquads : RightArmySquads) >= 2);

			FVector2f ManeuverDir = FlowSteer;
			if (bIsOuterWing && FMath::Abs(Squad.AnchorPos2D.X - EnemyGoalPos.X) > 420.0f)
			{
				const float FlankSign = (OffsetFromCenterY >= 0.0f) ? 1.0f : -1.0f;
				const float WingLaneY = FMath::Clamp(
					FieldCenterY + FlankSign * (WorldHeight * 0.36f), FieldMin.Y + 180.0f, FieldMax.Y - 180.0f);
				const FVector2f Waypoint(EnemyGoalPos.X, WingLaneY);
				ManeuverDir = ((Waypoint - Squad.AnchorPos2D).GetSafeNormal() * 0.65f + FlowSteer * 0.35f).GetSafeNormal();
			}

			if (StopForFire(0.80f))
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
			else if (!ManeuverDir.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += ManeuverDir * (RepresentativeSpeed * 1.08f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(ManeuverDir.Y, ManeuverDir.X), FixedDt, 4.5f);
			}
			break;
		}

		case EWSFMacroCommandType::HeroSoloAssault:
		{
			// 武将独自出击时，军团留在支援位置。
			Squad.bIsBracing = (!bIsRangedSquad && DistToEnemy > 260.0f);
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 3.5f);
			}
			break;
		}

		case EWSFMacroCommandType::SoundRetreat:
		{
			Squad.bIsBracing = false;
			const FVector2f RetreatTarget(FriendlyRetreatX, Squad.AnchorPos2D.Y);
			const FVector2f RetreatVec = RetreatTarget - Squad.AnchorPos2D;
			if (RetreatVec.SizeSquared() > 2500.0f)
			{
				const FVector2f RetreatDir = RetreatVec.GetSafeNormal();
				Squad.TargetAnchorPos2D += RetreatDir * (RepresentativeSpeed * 0.95f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(RetreatDir.Y, RetreatDir.X), FixedDt, 4.5f);
			}
			break;
		}
		}

		// 限制目标锚点与真实重心的距离，防止前排接战受阻时槽位仍在不断前移。
		const FVector2f AnchorLead = Squad.TargetAnchorPos2D - Squad.AnchorPos2D;
		constexpr float MaxAnchorLead = 260.0f;
		if (AnchorLead.SizeSquared() > (MaxAnchorLead * MaxAnchorLead))
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D + AnchorLead.GetSafeNormal() * MaxAnchorLead;
		}

		Squad.TargetAnchorPos2D.X = FMath::Clamp(Squad.TargetAnchorPos2D.X, FieldMin.X + 80.0f, FieldMax.X - 80.0f);
		Squad.TargetAnchorPos2D.Y = FMath::Clamp(Squad.TargetAnchorPos2D.Y, FieldMin.Y + 80.0f, FieldMax.Y - 80.0f);
	}
}

int32 FWSFBattleSimulation::CountSurroundingEnemies(int32 HeroUnitIndex)
{
	const FVector2f Origin = Units.Pos2D[HeroUnitIndex];
	const float SearchRadius = Units.Radius[HeroUnitIndex] + 95.0f;
	QueryNeighborScratch.Reset();
	SpatialHash.QueryRadius(Origin, SearchRadius, Units.Pos2D, QueryNeighborScratch, HeroUnitIndex);

	// 距离只负责粗筛。隔墙或跨越不可接触高差的单位不构成包围，也不能据此俘获武将。
	int32 Count = 0;
	for (int32 Other : QueryNeighborScratch)
	{
		if (Units.bAlive[Other] && Units.FactionId[Other] != Units.FactionId[HeroUnitIndex]
			&& ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other]))
		{
			++Count;
		}
	}
	return Count;
}

void FWSFBattleSimulation::StepUnitMovementAndSC2Collision(float FixedDt, TConstArrayView<FVector2f> MarchOffsets)
{
	FollowGroup = INDEX_NONE;
	if (Units.NumUnits <= 0)
	{
		return;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);

	// 仅布阵阶段停止战斗计时。战时定点行军只替换受令成员的期望移动，双方仍参与碰撞与攻击。
	const bool bDeployment = CurrentPhase == EWSFBattlePhase::PreBattleDeployment;

	TArray<FVector2f, TInlineAllocator<64>> SquadCosSin;
	TArray<FVector2f, TInlineAllocator<64>> SlotCenters;
	if (!bDeployment)
	{
		// 1. 交战时计算武将被围的减速。
		const float MinSurroundSpeedRatio = ActiveRuleConfig ? ActiveRuleConfig->SurroundMoveSpeedMinRatio : 0.35f;
		for (FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (!Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
			{
				Hero.SurroundingEnemyCount = 0;
				Hero.CurrentSurroundSpeedRatio = 1.0f;
				continue;
			}

			const int32 SurroundingEnemies = CountSurroundingEnemies(Hero.UnitSoAIndex);
			Hero.SurroundingEnemyCount = SurroundingEnemies;
			const float TargetSpeedRatio = (SurroundingEnemies >= Hero.SurroundPenaltyThreshold) ? MinSurroundSpeedRatio : 1.0f;
			Hero.CurrentSurroundSpeedRatio = FMath::FInterpTo(Hero.CurrentSurroundSpeedRatio, TargetSpeedRatio, FixedDt, 5.0f);
		}

		// 每个军团只计算一次朝向的正弦与余弦，同阵型成员复用旋转参数。
		SquadCosSin.SetNumUninitialized(Squads.Num());
		SlotCenters.SetNumZeroed(Squads.Num());
		for (int32 SqIdx = 0; SqIdx < Squads.Num(); ++SqIdx)
		{
			float SinVal = 0.0f;
			float CosVal = 1.0f;
			WSFFloatMath::SinCosRad(Squads[SqIdx].FacingRad, SinVal, CosVal);
			SquadCosSin[SqIdx] = FVector2f(CosVal, SinVal);
			// 独立军团的锚点跟随幸存者重心，阵型也必须使用同一原点。只剩后排时，
			// 旧槽位均值可能超过整个前导距离，令全军越推进越后退。保持成员间距和次序，
			// 每个减员军团只计算一次平移量。战术编组另有领袖和战斗锚点。
			const auto& Squad = Squads[SqIdx];
			if (Squad.TacticalGroup == INDEX_NONE && !Squad.bIsRouting && !Squad.LocalSlotOffsets.IsEmpty()
				&& Squad.AliveCount > 0 && Squad.AliveCount < Squad.MemberUnitIndices.Num())
			{
				FVector2f Sum = FVector2f::ZeroVector;
				int32 Count = 0;
				for (const int32 Member : Squad.MemberUnitIndices)
				{
					if (Units.bAlive[Member])
					{
						Sum += Squad.LocalSlotOffsets[FMath::Clamp(Units.SlotIndexInSquad[Member], 0, Squad.LocalSlotOffsets.Num() - 1)];
						++Count;
					}
				}
				if (Count) { SlotCenters[SqIdx] = Sum / float(Count); }
			}
		}
	}

	// 增援只追加单位索引。保留前一逻辑步的冲锋进度，接敌点则按本步的目标和位置重新分配。
	ChargeRuns.SetNum(Units.NumUnits);
	if (!bDeployment && !TacticalGroups.IsEmpty())
	{
		PrepareMeleeContacts();
	}

	// 先计算单位的期望移动方向，再叠加地表、坡度和包围修正。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		if (!bDeployment && Units.AttackCooldown[UnitIdx] > 0.0f)
		{
			UnitCountdowns[UnitIdx].Attack.Advance(Units.AttackCooldown[UnitIdx], FixedDt);
		}

		Units.TurnDeltaRad[UnitIdx] = 0.0f;
		auto& Run = ChargeRuns[UnitIdx];
		if (Run.Phase == FChargeRun::EPhase::Melee)
		{
			// 以实际撞上的敌人为准。须脱离近战范围并多留一个身位，才能重新开始助跑。
			const int32 Other = Run.Opponent;
			const float Separation = Units.Radius[Other] + 3.0f * Units.Radius[UnitIdx] + Units.AttackRange[UnitIdx];
			if (!Units.bAlive[Other] || FVector2f::DistSquared(Units.Pos2D[UnitIdx], Units.Pos2D[Other]) > FMath::Square(Separation))
			{
				Run = {};
			}
		}
		if (!bDeployment && Units.StaggerTimer[UnitIdx] > 0.0f)
		{
			if (Run.Phase != FChargeRun::EPhase::Melee)
			{
				Run = {};
			}
			if (IsTacticalUnit(UnitIdx))
			{
				auto& Execution = TacticalUnits[UnitIdx].Execution;
				Execution.bStaggered = true;
				Execution.Move = EWSFBehaviorMove::Hold;
			}
			// 先执行这一帧受击制动，再结算硬直时间。避免提前恢复移动或扣除布阵期间的时长。
			UnitCountdowns[UnitIdx].Stagger.Advance(Units.StaggerTimer[UnitIdx], FixedDt);
			Units.Vel2D[UnitIdx] *= WSFFloatMath::ExpDecayFactor(3.0f, FixedDt);
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Stagger;
			Units.AngularVelocity[UnitIdx] = 0.0f;
			continue;
		}

		const FVector2f CurPos = Units.Pos2D[UnitIdx];
		float DesiredFacing = Units.FacingRad[UnitIdx];
		const FWSFFactionId UnitFaction = Units.FactionId[UnitIdx];
		const bool bIsLeft = (UnitFaction == LeftFactionId);
		const EWSFMacroCommandType FactionCmd = bIsLeft ? LeftMacroCommand : RightMacroCommand;
		const bool bIsHeroUnit = (Units.bIsHero[UnitIdx] != 0);
		const int32 SqIdx = Units.SquadIndex[UnitIdx];

		FVector2f DesiredDir = FVector2f::ZeroVector;
		float DesiredSpeedRatio = 1.0f;
		bool bWantsBrace = false;
		bool bUnitRouting = false;
		bool bIsCavalry = false;
		FGameplayTag MoveTypeTag;

		const bool bMarch = bDeployment || IsCombatMarching(UnitIdx);
		if (bMarch)
		{
			DesiredDir = MarchOffsets[UnitIdx].GetSafeNormal();
			if (Squads.IsValidIndex(SqIdx))
			{
				MoveTypeTag = Squads[SqIdx].MovementTypeTag;
				bIsCavalry = WSFBattleSimInternal::IsCavalrySquad(Squads[SqIdx]);
			}
		}
		else if (bIsHeroUnit)
		{
			if (CurrentPhase == EWSFBattlePhase::Pursuit
				&& FinalResult.WinnerFactionId.IsValid() && UnitFaction != FinalResult.WinnerFactionId)
			{
				bUnitRouting = true;
				const float RetreatX = bIsLeft ? (FieldMin.X + 140.0f) : (FieldMax.X - 140.0f);
				DesiredDir = (FVector2f(RetreatX, CurPos.Y) - CurPos).GetSafeNormal();
			}
			else if (FactionCmd == EWSFMacroCommandType::HoldAndBrace)
			{
				bWantsBrace = true;
				DesiredSpeedRatio = 0.0f;
			}
			else if (FactionCmd == EWSFMacroCommandType::SoundRetreat)
			{
				DesiredDir = FVector2f(bIsLeft ? -1.0f : 1.0f, 0.0f);
			}
			else
			{
				// 武将从敌将与敌方前线中选择接近目标。
				FVector2f BestTargetPos = CurPos;
				float BestTargetDistSq = MAX_FLT;

				for (const FWSFHeroBattleRuntime& OtherHero : Heroes)
				{
					if (OtherHero.bVisibleToEnemy && OtherHero.FactionId != UnitFaction
						&& Units.bAlive.IsValidIndex(OtherHero.UnitSoAIndex)
						&& Units.bAlive[OtherHero.UnitSoAIndex])
					{
						const float DistSq = FVector2f::DistSquared(CurPos, Units.Pos2D[OtherHero.UnitSoAIndex]);
						if (DistSq < BestTargetDistSq)
						{
							BestTargetDistSq = DistSq;
							BestTargetPos = Units.Pos2D[OtherHero.UnitSoAIndex];
						}
					}
				}

				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId != UnitFaction && EnemySquad.AliveCount > 0 && EnemySquad.bVisibleToEnemy)
					{
						const float DistSq = FVector2f::DistSquared(CurPos, EnemySquad.AnchorPos2D);
						if (DistSq < BestTargetDistSq)
						{
							BestTargetDistSq = DistSq;
							BestTargetPos = EnemySquad.AnchorPos2D;
						}
					}
				}

				// 失去接触时沿本方进军方向搜索，仍服从主将随军纪律。
				if (BestTargetDistSq == MAX_FLT)
				{
					BestTargetPos.X = bIsLeft ? FieldMax.X - 80.0f : FieldMin.X + 80.0f;
					BestTargetDistSq = FVector2f::DistSquared(CurPos, BestTargetPos);
				}
				if (BestTargetDistSq > 0.0f)
				{
					// 除武将出击和全军冲锋外，以友军前锋位置限制武将独自深入的距离。
					bool bHoldWithVanguard = false;
					if (FactionCmd != EWSFMacroCommandType::HeroSoloAssault && FactionCmd != EWSFMacroCommandType::AllOutCharge
						&& !TacticalGroups.ContainsByPredicate([UnitIdx](const auto& Group) { return Group.Leader == UnitIdx; }))
					{
						float FriendlyVanguardX = bIsLeft ? -MAX_FLT : MAX_FLT;
						bool bHasFriendlyInfantryLine = false;
						for (const FWSFSquadRuntime& AlliedSq : Squads)
						{
							if (AlliedSq.FactionId == UnitFaction && AlliedSq.AliveCount > 0 && !AlliedSq.bIsRouting)
							{
								bHasFriendlyInfantryLine = true;
								FriendlyVanguardX = bIsLeft
									? FMath::Max(FriendlyVanguardX, AlliedSq.AnchorPos2D.X)
									: FMath::Min(FriendlyVanguardX, AlliedSq.AnchorPos2D.X);
							}
						}
						if (bHasFriendlyInfantryLine)
						{
							const float LeadMargin = 95.0f;
							if ((bIsLeft && CurPos.X > FriendlyVanguardX + LeadMargin && BestTargetPos.X > CurPos.X)
								|| (!bIsLeft && CurPos.X < FriendlyVanguardX - LeadMargin && BestTargetPos.X < CurPos.X))
							{
								bHoldWithVanguard = true;
							}
						}
					}

					const float StopDist = Units.AttackRange[UnitIdx] * 0.72f;
					if (!bHoldWithVanguard && BestTargetDistSq > (StopDist * StopDist))
					{
						const int32 HeroIdx = Units.HeroRuntimeIndex[UnitIdx];
						const int32 GroupIdx = Heroes.IsValidIndex(HeroIdx) ? Heroes[HeroIdx].NavigationGroup : 0;
						const FWSFFlowField25D& Flow = NavigationGroups[GroupIdx].Flow(bIsLeft);
						const FVector2f FlowVec = Flow.IsValidForField(BattleField)
							? Flow.SampleFlowVector(BattleField, CurPos)
							: FVector2f::ZeroVector;
						const FVector2f DirectVec = (BestTargetPos - CurPos).GetSafeNormal();
						DesiredDir = (!FlowVec.IsNearlyZero() && BestTargetDistSq > 160000.0f)
							? (FlowVec * 0.65f + DirectVec * 0.35f).GetSafeNormal()
							: DirectVec;

						if (FactionCmd == EWSFMacroCommandType::HeroSoloAssault || FactionCmd == EWSFMacroCommandType::AllOutCharge)
						{
							DesiredSpeedRatio = 1.18f;
						}
					}
				}
			}
		}
		else if (Squads.IsValidIndex(SqIdx))
		{
			const FWSFSquadRuntime& Squad = Squads[SqIdx];
			MoveTypeTag = Squad.MovementTypeTag;
			bIsCavalry = WSFBattleSimInternal::IsCavalrySquad(Squad);
			bUnitRouting = Squad.bIsRouting;
			bWantsBrace = Squad.bIsBracing && !Squad.bIsRouting;

			if (FactionCmd == EWSFMacroCommandType::SoundRetreat && CurrentPhase == EWSFBattlePhase::CombatActive)
			{
				// 鸣金后各自向己方边界撤离。继续追随原阵型会让大编制的后排永远停在撤离线外。
				DesiredDir = FVector2f(bIsLeft ? -1.0f : 1.0f, 0.0f);
				DesiredSpeedRatio = 0.95f;
			}
			else if (bUnitRouting)
			{
				const float RetreatX = bIsLeft ? (FieldMin.X + 120.0f) : (FieldMax.X - 120.0f);
				const FVector2f FleeVec = FVector2f(RetreatX, CurPos.Y) - CurPos;
				if (FleeVec.SizeSquared() > 900.0f)
				{
					DesiredDir = FleeVec.GetSafeNormal();
					DesiredSpeedRatio = 1.08f;
				}
			}
			else if (!IsTacticalUnit(UnitIdx) || TacticalUnits[UnitIdx].Intent.Move == EWSFBehaviorMove::Default)
			{
				const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, Squad.LocalSlotOffsets.Num() - 1);
				const FVector2f CosSin = SquadCosSin[SqIdx];
				const FVector2f WorldSlotPos = Squad.TargetAnchorPos2D
					+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx] - SlotCenters[SqIdx], CosSin.X, CosSin.Y);

				const FVector2f ToSlot = WorldSlotPos - CurPos;
				const float DistToSlotSq = ToSlot.SizeSquared();

				// 近战单位未架阵时检查身边的敌人，允许局部接战改变原有槽位方向。
				bool bEngagingLocalEnemy = false;
				if (!bWantsBrace && (!IsTacticalUnit(UnitIdx) || UnitCapabilities(UnitIdx).CanUseAll(EWSFCapability::Target))
					&& !Squad.bUnarmed && UnitTrajectory(UnitIdx) == EWSFProjectileTrajectory::None
					&& FactionCmd != EWSFMacroCommandType::SoundRetreat)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryRadius(CurPos, 240.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
					int32 ClosestEnemy = INDEX_NONE;
					float ClosestEnemyDistSq = MAX_FLT;
					for (int32 NeighborIdx : QueryNeighborScratch)
					{
						if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] != UnitFaction)
						{
							const int32 EnemySquad = Units.SquadIndex[NeighborIdx];
							if (Squads.IsValidIndex(EnemySquad) ? !Squads[EnemySquad].bVisibleToEnemy
								: !Heroes[Units.HeroRuntimeIndex[NeighborIdx]].bVisibleToEnemy)
							{
								continue;
							}
							const float EDistSq = FVector2f::DistSquared(CurPos, Units.Pos2D[NeighborIdx]);
							if (EDistSq < ClosestEnemyDistSq
								&& ObstacleField.CanInteractLocally(BattleField, CurPos, Units.Pos2D[NeighborIdx]))
							{
								ClosestEnemyDistSq = EDistSq;
								ClosestEnemy = NeighborIdx;
							}
						}
					}

					if (ClosestEnemy != INDEX_NONE)
					{
						bEngagingLocalEnemy = true;
						// 已形成速度的全军冲锋要冲至接触面，若按普通近战距离刹车，
						// 会在两个圆盘相碰前耗尽速度，无法触发冲击与驻定反制。
						const bool bCharging = bIsCavalry && FactionCmd == EWSFMacroCommandType::AllOutCharge
							&& Run.Phase == FChargeRun::EPhase::Charging
							&& Units.Vel2D[UnitIdx].SizeSquared() > FMath::Square(WSFBattleSimInternal::MinImpactSpeed);
						const float DesiredContact = Units.Radius[UnitIdx] + Units.Radius[ClosestEnemy]
							+ (bCharging ? 0.0f : Units.AttackRange[UnitIdx] * 0.85f);
						if (ClosestEnemyDistSq > (DesiredContact * DesiredContact))
						{
							DesiredDir = (Units.Pos2D[ClosestEnemy] - CurPos).GetSafeNormal();
						}
						else
						{
							DesiredDir = FVector2f::ZeroVector;
							DesiredFacing = WSFFloatMath::Atan2Rad(
								Units.Pos2D[ClosestEnemy].Y - CurPos.Y,
								Units.Pos2D[ClosestEnemy].X - CurPos.X);
						}
					}
				}

				if (!bEngagingLocalEnemy)
				{
					if (DistToSlotSq > 144.0f)
					{
						const float DistToSlot = FMath::Sqrt(DistToSlotSq);
						const FVector2f SlotDir = ToSlot / DistToSlot;
						const FWSFFlowField25D& Flow = NavigationGroups[Squad.NavigationGroup].Flow(bIsLeft);

						// 直达槽位或锚点受阻时，引入所属通行组的流场方向。
						if (DistToSlot > 260.0f && Flow.IsValidForField(BattleField) && FactionCmd != EWSFMacroCommandType::SoundRetreat)
						{
							const FVector2f FlowVec = Flow.SampleFlowVector(BattleField, CurPos);
							DesiredDir = FlowVec.IsNearlyZero() ? SlotDir : (SlotDir * 0.6f + FlowVec * 0.4f).GetSafeNormal();
						}
						else
						{
							DesiredDir = SlotDir;
						}

						DesiredSpeedRatio = FMath::Clamp(DistToSlot / 90.0f, 0.35f, 1.0f);
						if (FactionCmd == EWSFMacroCommandType::AllOutCharge
							|| (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == UnitFaction))
						{
							DesiredSpeedRatio *= 1.15f;
						}
					}
					else
					{
						DesiredDir = FVector2f::ZeroVector;
						DesiredSpeedRatio = 0.0f;
						DesiredFacing = Squad.FacingRad;
					}
				}
			}
		}

		if (IsTacticalUnit(UnitIdx))
		{
			if (bMarch)
			{
				DesiredSpeedRatio = TacticalUnits[UnitIdx].Pace;
			}
			else
			{
				ApplyTacticalMovement(UnitIdx, DesiredDir, DesiredSpeedRatio, bWantsBrace);
				if (!bWantsBrace && FactionCmd != EWSFMacroCommandType::HoldAndBrace)
				{
					ConstrainTacticalMovement(UnitIdx, DesiredDir, DesiredSpeedRatio);
				}
			}

			// 记录最终采用的主动动作。受挤后发生位移不等于主动行进，命中进攻规则也不代表已经出手。
			auto& Agent = TacticalUnits[UnitIdx];
			if (DesiredDir.IsNearlyZero() || DesiredSpeedRatio <= 0.0f || Units.MoveSpeed[UnitIdx] <= 0.0f)
			{
				Agent.Execution.Move = EWSFBehaviorMove::Hold;
			}
			else if (!bMarch)
			{
				Agent.Execution.Move = bUnitRouting || FactionCmd == EWSFMacroCommandType::SoundRetreat
					? EWSFBehaviorMove::Withdraw : Agent.bRegrouping ? EWSFBehaviorMove::Slot : Agent.Intent.Move;
			}
			if (Agent.Execution.Move == EWSFBehaviorMove::Charge && Run.Phase == FChargeRun::EPhase::Melee)
			{
				Agent.Execution.Move = EWSFBehaviorMove::Approach;
			}
			if (!bMarch && bWantsBrace)
			{
				Agent.Execution.Attack = IsUnitShielding(UnitIdx) ? EWSFBehaviorAttack::Shield : EWSFBehaviorAttack::Brace;
			}
		}

		else if (bMarch && bIsHeroUnit && TacticalUnits.IsValidIndex(UnitIdx))
		{
			DesiredSpeedRatio = TacticalUnits[UnitIdx].Pace;
		}

		// 硬直、断路、改令或失去授权都会打断助跑。已经接战的单位仍须先脱离，不能靠重复下令起冲。
		if (Run.Phase != FChargeRun::EPhase::Melee)
		{
			if (bMarch || bUnitRouting || bWantsBrace || FactionCmd == EWSFMacroCommandType::SoundRetreat
				|| DesiredDir.IsNearlyZero() || DesiredSpeedRatio <= 0.0f || !CanCharge(UnitIdx))
			{
				Run = {};
			}
			else if (Run.Phase == FChargeRun::EPhase::Ready)
			{
				Run.Phase = FChargeRun::EPhase::RunUp;
			}
		}

		// 沿期望移动方向采样地形与地表状态，合并武将受围时的减速。
		float EnvironmentSpeedMult = 1.0f;
		const FIntPoint CurCellCoord = BattleField.WorldToCell(CurPos);
		if (BattleField.IsValidCell(CurCellCoord))
		{
			const FWSFBattleCell& Cell = BattleField.GetCell(CurCellCoord);
			if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
			{
				const float TraversalCost = TerrainPalette[Cell.TerrainPaletteIndex]->GetTraversalCostForMoveType(MoveTypeTag, 1.0f);
				// 已被洪水或热更新地表包围的单位可自行退出，进入禁行区由最终几何裁剪拦截。
				if (TraversalCost > 0.0f)
				{
					EnvironmentSpeedMult *= 1.0f / TraversalCost;
				}
			}

			const FWSFCellElementState& CellElem = GetCellElement(CurCellCoord);
			if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog))
			{
				EnvironmentSpeedMult *= bIsCavalry ? 0.40f : 0.68f;
			}

			if (EnvironmentSimulator.HasLiquidWater(BattleField.GetCellIndex(CurCellCoord)))
			{
				EnvironmentSpeedMult *= bIsCavalry ? 0.48f : 0.65f;
			}
			else if (CellElem.bFrozenSurface)
			{
				EnvironmentSpeedMult *= 0.92f;
			}
		}

		if (!DesiredDir.IsNearlyZero())
		{
			const FVector2f SlopeGrad = BattleField.SampleSlopeGradient(CurPos);
			const float SlopeAlongMove = FVector2f::DotProduct(DesiredDir, SlopeGrad);
			if (SlopeAlongMove > 0.0f)
			{
				// 上坡时按高差降低移动速度。
				EnvironmentSpeedMult *= FMath::Clamp(1.0f - SlopeAlongMove * 0.85f, 0.45f, 1.0f);
			}
			else if (SlopeAlongMove < 0.0f)
			{
				// 下坡时对速度加成设置上限。
				EnvironmentSpeedMult *= FMath::Clamp(1.0f + (-SlopeAlongMove) * 0.65f, 1.0f, 1.20f);
			}
		}

		if (!bDeployment && bIsHeroUnit && Heroes.IsValidIndex(Units.HeroRuntimeIndex[UnitIdx]))
		{
			EnvironmentSpeedMult *= Heroes[Units.HeroRuntimeIndex[UnitIdx]].CurrentSurroundSpeedRatio;
		}

		const float FinalTargetSpeed = Units.MoveSpeed[UnitIdx] * DesiredSpeedRatio
			* FMath::Clamp(EnvironmentSpeedMult, 0.15f, 1.6f);
		const FVector2f TargetVel = DesiredDir * FinalTargetSpeed;
		Units.Vel2D[UnitIdx] = FMath::Lerp(Units.Vel2D[UnitIdx], TargetVel, FMath::Clamp(FixedDt * 10.0f, 0.0f, 1.0f));
		if (bMarch)
		{
			// 固定路点是本步位移上限。断路时立即停止主动移动，仍允许其他单位将其推开。
			const FVector2f Remaining = MarchOffsets[UnitIdx];
			if (Remaining.SizeSquared() <= Units.Vel2D[UnitIdx].SizeSquared() * FixedDt * FixedDt)
			{
				Units.Vel2D[UnitIdx] = Remaining / FixedDt;
			}
		}

		if (Units.Vel2D[UnitIdx].SizeSquared() > 400.0f)
		{
			DesiredFacing = WSFFloatMath::Atan2Rad(Units.Vel2D[UnitIdx].Y, Units.Vel2D[UnitIdx].X);

			if (bUnitRouting)
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Routing;
			}
			else if (!bMarch && Run.Phase != FChargeRun::EPhase::Melee
				&& (FactionCmd == EWSFMacroCommandType::AllOutCharge || DesiredSpeedRatio > 1.05f))
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Charge;
			}
			else
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::March;
			}
		}
		else if (Units.AttackCooldown[UnitIdx] <= Units.AttackInterval[UnitIdx] * 0.55f)
		{
			Units.AnimState[UnitIdx] = bWantsBrace ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
		}

		// 战斗只选择目标，不直接改写身体朝向。先决定行军或归位参考，再由有效的接敌意图覆盖。
		// 保留位移求解结果，允许边退边射。失去转向能力或硬直相当于锁定身体，不积攒恢复时的转速。
		const bool bTactical = IsTacticalUnit(UnitIdx);
		if ((bTactical || (Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bExplicitCapabilities))
			&& !UnitCapabilities(UnitIdx).CanUseAll(EWSFCapability::Turn))
		{
			Units.AngularVelocity[UnitIdx] = 0.0f;
			continue;
		}
		if (bTactical && !bUnitRouting)
		{
			const auto& Agent = TacticalUnits[UnitIdx];
			// 最后几厘米是归槽微调，不能因为横移或被同伴挤开而整个人转身。
			if (Units.Vel2D[UnitIdx].SizeSquared() <= 400.0f
				|| (!Agent.bCompressed && !Agent.Execution.bOrdered && DesiredDir.IsNearlyZero())
				|| (!Agent.bCompressed && !Agent.Execution.bStaggered && !bMarch && bWantsBrace))
			{
				DesiredFacing = Agent.SlotFacing;
			}
			if (!bMarch && Agent.Intent.bFaceTarget && Agent.Target != INDEX_NONE && Units.bAlive[Agent.Target])
			{
				const FVector2f Aim = Units.Pos2D[Agent.Target] - CurPos;
				if (!Aim.IsNearlyZero())
				{
					DesiredFacing = WSFFloatMath::Atan2Rad(Aim.Y, Aim.X);
				}
			}
		}
		else if (bMarch && Squads.IsValidIndex(SqIdx) && Units.Vel2D[UnitIdx].SizeSquared() <= 400.0f)
		{
			DesiredFacing = Squads[SqIdx].FacingRad;
		}

		// 结算阶段已复核距离、遮挡和行为许可。即使尚未进入攻击扇区，也朝该目标转身准备出手。
		const int32 Tracked = Units.LastTargetUnitIndex[UnitIdx];
		// 换主敌之后旧瞄准不得覆盖本次转向。已经贴身自卫或明确派援时不锁定主攻军团。
		if (!bDeployment && !bUnitRouting && Tracked != INDEX_NONE && Units.bAlive[Tracked] && CanUnitAttack(UnitIdx)
			&& (!bTactical || TacticalUnits[UnitIdx].AssignedEnemy == INDEX_NONE
				|| TacticalEnemyKey(Tracked) == TacticalUnits[UnitIdx].AssignedEnemy))
		{
			const FVector2f Aim = Units.Pos2D[Tracked] - CurPos;
			if (!Aim.IsNearlyZero())
			{
				DesiredFacing = WSFFloatMath::Atan2Rad(Aim.Y, Aim.X);
			}
		}
		WSFBattleKinematicsInternal::TurnTowards(Units, UnitIdx, DesiredFacing, FixedDt);
	}

	// 3. 先裁剪主动移动与击退，再建立碰撞候选。不能让尚未扫掠的临时坐标向墙后传递冲量。
	const auto ClipDisplacement = [this](int32 Index, FVector2f Start, FVector2f Delta, const FWSFMovementBodySpec& Body)
	{
		const FVector2f Allowed = ObstacleField.ClipMotion(BattleField, Start, Delta, Body);
		const FVector2f Blocked = Delta - Allowed;
		const float LenSq = Blocked.SizeSquared();
		if (LenSq > SMALL_NUMBER)
		{
			// 只剔除朝向阻挡面的速度，保留沿墙滑动分量。
			Units.Vel2D[Index] -= Blocked * (FMath::Max(0.0f, FVector2f::DotProduct(Units.Vel2D[Index], Blocked)) / LenSq);
		}
		return Start + Allowed;
	};

	BeforePushPositions.SetNumUninitialized(Units.NumUnits, EAllowShrinking::No);
	TArray<int32, TInlineAllocator<32>> Stranded;
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}
		FWSFNavTerrainCostProfile Costs;
		const FWSFMovementBodySpec Body = GetMovementBody(UnitIdx, Costs);
		const FVector2f Start = Units.PrevPos2D[UnitIdx];
		if (!ObstacleField.IsFree(BattleField, Start, Body))
		{
			Stranded.Add(UnitIdx);
			continue;
		}
		else
		{
			const FVector2f BeforeMove = Units.Pos2D[UnitIdx];
			Units.Pos2D[UnitIdx] = ClipDisplacement(
				UnitIdx, Start, BeforeMove - Start + Units.Vel2D[UnitIdx] * FixedDt, Body);

			// 只累计障碍裁剪后的主动行程。跑过一个自身直径才能产生冲击，击退和随后的推挤不计入。
			auto& Run = ChargeRuns[UnitIdx];
			if (Run.Phase == FChargeRun::EPhase::RunUp || Run.Phase == FChargeRun::EPhase::Charging)
			{
				const float Travel = (Units.Pos2D[UnitIdx] - BeforeMove).Size();
				if (Travel <= WSFBattleSimInternal::MinImpactSpeed * FixedDt)
				{
					Run = {};
				}
				else if (Run.Phase == FChargeRun::EPhase::RunUp)
				{
					Run.Distance += Travel;
					if (Run.Distance >= 2.0f * Units.Radius[UnitIdx])
					{
						Run.Phase = FChargeRun::EPhase::Charging;
					}
				}
			}
		}
		BeforePushPositions[UnitIdx] = Units.Pos2D[UnitIdx];
	}
	// 仅在有受困成员时分摊搜索。每批独占缓冲，只写本单位，全部完成后再按原顺序解算推挤。
	int32 Batches = FMath::Min(16, FMath::DivideAndRoundUp(Stranded.Num(), 16));
#if WITH_DEV_AUTOMATION_TESTS
	if (TestProbe.bForceSerialFlow && Batches > 0) { Batches = 1; }
#endif
	const auto Escape = [&](int32 Batch)
	{
		WSFBattleKinematicsInternal::FTerrainEscapeSearch EscapeSearch;
		for (int32 I = Batch; I < Stranded.Num(); I += Batches)
		{
			const int32 UnitIdx = Stranded[I];
			FWSFNavTerrainCostProfile Costs;
			const auto Body = GetMovementBody(UnitIdx, Costs);
			const FVector2f Start = Units.PrevPos2D[UnitIdx];
			// 地表突然禁行时只沿脱困路径迈出一步，不让原速度叠加到逃逸位移。
			const FVector2f Step = EscapeSearch.ComputeStep(BattleField, ObstacleField, EnvironmentSimulator,
				Body, Start, Units.MoveSpeed[UnitIdx] * FixedDt);
			Units.Pos2D[UnitIdx] = Start + Step;
			Units.Vel2D[UnitIdx] = Step / FixedDt;
			if (ChargeRuns[UnitIdx].Phase != FChargeRun::EPhase::Melee)
			{
				ChargeRuns[UnitIdx] = {};
			}
			BeforePushPositions[UnitIdx] = Units.Pos2D[UnitIdx];
		}
	};
	#if WITH_DEV_AUTOMATION_TESTS
	FDurationTimer EscapeTimer(TestProbe.EscapeSeconds);
#endif
	if (Batches == 1) { Escape(0); }
	else if (Batches > 1) { ParallelFor(Batches, Escape); }
#if WITH_DEV_AUTOMATION_TESTS
	EscapeTimer.Stop();
	FScopedDurationTimer MeasurePush(TestProbe.PushSeconds);
#endif
	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);

	// 4. 逐对处理圆盘推挤，按质量、冲锋动量和架盾状态分配冲量。
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;
	const float GlobalBracingScale = ActiveRuleConfig ? FMath::Max(0.25f, ActiveRuleConfig->GlobalBracingMassScale) : 1.0f;

	auto ComputeUnitEffectiveMass = [this, GlobalBracingScale](
		int32 Idx, bool& bOutBracing, float& OutEffectiveChargeMult) -> float
	{
		bOutBracing = false;
		OutEffectiveChargeMult = Units.ChargeBonusMult[Idx];
		float FormationMult = 1.0f;

		const int32 SqIdx = Units.SquadIndex[Idx];
		if (Squads.IsValidIndex(SqIdx))
		{
			const FWSFSquadRuntime& Squad = Squads[SqIdx];
			bOutBracing = IsUnitBracing(Idx);
			if (Squad.Formation == EWSFFormationType::CloseLine)
			{
				FormationMult = 1.2f;
			}
			else if (Squad.Formation == EWSFFormationType::LooseSkirmish)
			{
				FormationMult = 0.8f;
			}

			// 泥泞与地形阻力会削弱骑兵的冲锋动量。
			if (WSFBattleSimInternal::IsCavalrySquad(Squad))
			{
				const FIntPoint CellCoord = BattleField.WorldToCell(Units.Pos2D[Idx]);
				if (BattleField.IsValidCell(CellCoord))
				{
					const FWSFBattleCell& Cell = BattleField.GetCell(CellCoord);
					if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
					{
						OutEffectiveChargeMult *= TerrainPalette[Cell.TerrainPaletteIndex]->CavalryChargeMomentumMultiplier;
					}
					const FWSFCellElementState& CellElem = GetCellElement(CellCoord);
					if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog)
						|| EnvironmentSimulator.HasLiquidWater(BattleField.GetCellIndex(CellCoord)))
					{
						OutEffectiveChargeMult *= 0.45f;
					}
				}
			}
		}
		else if (Units.bIsHero[Idx] != 0)
		{
			const EWSFMacroCommandType Cmd = (Units.FactionId[Idx] == LeftFactionId) ? LeftMacroCommand : RightMacroCommand;
			bOutBracing = (Cmd == EWSFMacroCommandType::HoldAndBrace);
		}

		const float BracingMult = bOutBracing ? (Units.BracingMassMult[Idx] * GlobalBracingScale) : 1.0f;
		return Units.BaseMass[Idx] * BracingMult * FormationMult;
	};

	auto GrantRageToSide = [this](FWSFFactionId SideFaction, float RageDelta)
	{
		if (RageDelta <= 0.0f)
		{
			return;
		}
		for (FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == SideFaction
				&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
				&& Units.bAlive[Hero.UnitSoAIndex])
			{
				Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageDelta);
			}
		}
	};

	auto ApplyCollisionImpactDamage = [this, HeroFallenShock, &GrantRageToSide](
		int32 AttackerIdx, int32 VictimIdx, float RawDamage)
	{
		if (!Units.bAlive[VictimIdx] || RawDamage <= 0.0f)
		{
			return;
		}

		const float ArmorMit = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[VictimIdx]) * 1.8f);
		// 碰撞与普通攻击采用相同的生命值上限，避免反击或践踏从残血目标获得溢出怒气。
		const float FinalDmg = FMath::Min(Units.Health[VictimIdx], RawDamage * ArmorMit);
		Units.Health[VictimIdx] -= FinalDmg;
		Units.HitFlashTimer[VictimIdx] = 0.16f;

		GrantRageToSide(Units.FactionId[AttackerIdx], FinalDmg * 0.03f);
		GrantRageToSide(Units.FactionId[VictimIdx], FinalDmg * 0.035f);

		if (Units.Health[VictimIdx] <= 0.0f)
		{
			Units.Health[VictimIdx] = 0.0f;
			Units.bAlive[VictimIdx] = 0;
			Units.Vel2D[VictimIdx] = FVector2f::ZeroVector;
			Units.AnimState[VictimIdx] = EWSFUnitAnimState::Dead;
			Units.LastTargetUnitIndex[VictimIdx] = INDEX_NONE;

			const int32 AttackerSq = Units.SquadIndex[AttackerIdx];
			if (Squads.IsValidIndex(AttackerSq))
			{
				Squads[AttackerSq].KillCount += 1;
			}

			const int32 VictimSq = Units.SquadIndex[VictimIdx];
			if (Squads.IsValidIndex(VictimSq))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[VictimSq].InitialCount));
				Squads[VictimSq].AliveCount = FMath::Max(0, Squads[VictimSq].AliveCount - 1);
				Squads[VictimSq].CurrentMorale = FMath::Max(0.0f, Squads[VictimSq].CurrentMorale - 58.0f * InvInitialSize);
			}
			else if (Units.bIsHero[VictimIdx] != 0)
			{
				const FWSFFactionId FallenFaction = Units.FactionId[VictimIdx];
				for (FWSFSquadRuntime& AlliedSquad : Squads)
				{
					if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
					{
						AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
					}
				}
			}
		}
	};

	for (int32 Iter = 0; Iter < 2; ++Iter)
	{
		if (Iter > 0)
		{
			SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
		}

		for (int32 UnitI = 0; UnitI < Units.NumUnits; ++UnitI)
		{
			if (!Units.bAlive[UnitI])
			{
				continue;
			}

			const float RadiusI = Units.Radius[UnitI];
			// 按双方真实半径查询，不能假定后生成单位的半径不超过某个常量。

			QueryNeighborScratch.Reset();
#if WITH_DEV_AUTOMATION_TESTS
			const int32 OldCapacity = QueryNeighborScratch.Max();
#endif
			SpatialHash.QueryOverlappingDiscs(Units.Pos2D[UnitI], RadiusI, Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitI);
#if WITH_DEV_AUTOMATION_TESTS
			TestProbe.NeighborVisits += QueryNeighborScratch.Num();
			TestProbe.ScratchGrowth += QueryNeighborScratch.Max() > OldCapacity;
#endif

			for (int32 UnitJ : QueryNeighborScratch)
			{
				if (UnitJ <= UnitI || !Units.bAlive[UnitJ] || !Units.bAlive[UnitI])
				{
					continue;
				}

				const FVector2f PosI = Units.Pos2D[UnitI];
				const FVector2f PosJ = Units.Pos2D[UnitJ];
				const FVector2f Delta = PosJ - PosI;
				const float MinDist = RadiusI + Units.Radius[UnitJ];
				const float DistSq = Delta.SizeSquared();

				if (DistSq >= (MinDist * MinDist) || !ObstacleField.CanInteractLocally(BattleField, PosI, PosJ))
				{
					continue;
				}

				float Dist = 0.0f;
				FVector2f Normal(1.0f, 0.0f);
				if (DistSq > 1.0e-4f)
				{
					Dist = FMath::Sqrt(DistSq);
					Normal = Delta / Dist;
				}
				else
				{
					const float FallbackAngle = static_cast<float>((UnitI * 73 + UnitJ * 37) % 360) * (UE_PI / 180.0f);
					Normal = FVector2f(WSFFloatMath::CosRad(FallbackAngle), WSFFloatMath::SinRad(FallbackAngle));
				}

				const float Overlap = MinDist - Dist;

				bool bBracingI = false;
				bool bBracingJ = false;
				float ChargeMultI = 1.0f;
				float ChargeMultJ = 1.0f;
				const float EffMassI = ComputeUnitEffectiveMass(UnitI, bBracingI, ChargeMultI);
				const float EffMassJ = ComputeUnitEffectiveMass(UnitJ, bBracingJ, ChargeMultJ);

				if (Units.FactionId[UnitI] == Units.FactionId[UnitJ])
				{
					// 友军按架阵和移动状态分摊重叠距离，必要时沿行军方向的法线侧移。
					const bool bHeroI = (Units.bIsHero[UnitI] != 0);
					const bool bHeroJ = (Units.bIsHero[UnitJ] != 0);
					const bool bMovingI = bHeroI || (Units.Vel2D[UnitI].SizeSquared() > 2500.0f);
					const bool bMovingJ = bHeroJ || (Units.Vel2D[UnitJ].SizeSquared() > 2500.0f);

					float WeightI = 0.5f;
					float WeightJ = 0.5f;
					FVector2f LateralSlideJ = FVector2f::ZeroVector;
					FVector2f LateralSlideI = FVector2f::ZeroVector;

					// 已经接敌的友军在接触面上有自己的站位。后排绕行不能把正在交手的成员
					// 当作普通静止路人反复向两侧推开，双方仍按有效质量分摊真实重叠。
					const bool bFrontI = !bDeployment && Units.LastTargetUnitIndex[UnitI] != INDEX_NONE;
					const bool bFrontJ = !bDeployment && Units.LastTargetUnitIndex[UnitJ] != INDEX_NONE;
					if (bBracingI && !bBracingJ)
					{
						// 仅一方架阵时，架阵者只承担一成分离位移。
						WeightI = 0.10f;
						WeightJ = 0.90f;
					}
					else if (bBracingJ && !bBracingI)
					{
						WeightI = 0.90f;
						WeightJ = 0.10f;
					}
					else if (bMovingI && !bMovingJ && !bBracingJ && !bFrontJ)
					{
						// 未架阵的静止友军承担八成分离位移，并向行进路线外侧让行。
						WeightI = 0.20f;
						WeightJ = 0.80f;
						const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Normal : Units.Vel2D[UnitI].GetSafeNormal();
						FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
						if (FVector2f::DotProduct(Perp, Delta) < 0.0f)
						{
							Perp = -Perp;
						}
						LateralSlideJ = Perp * (Overlap * 0.35f);
					}
					else if (bMovingJ && !bMovingI && !bBracingI && !bFrontI)
					{
						WeightI = 0.80f;
						WeightJ = 0.20f;
						const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
						FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
						if (FVector2f::DotProduct(Perp, -Delta) < 0.0f)
						{
							Perp = -Perp;
						}
						LateralSlideI = Perp * (Overlap * 0.35f);
					}
					else
					{
						const float InvI = 1.0f / FMath::Max(1.0f, EffMassI);
						const float InvJ = 1.0f / FMath::Max(1.0f, EffMassJ);
						const float InvSum = InvI + InvJ;
						WeightI = InvI / InvSum;
						WeightJ = InvJ / InvSum;

						// 双方都在移动时，为武将或动量占优的友军保留侧向通道。
						const bool bIHeavyCharger = (bHeroI && !bHeroJ)
							|| (!bBracingJ
								&& EffMassI > EffMassJ * 1.35f && Units.Vel2D[UnitI].SizeSquared() > Units.Vel2D[UnitJ].SizeSquared() + 6400.0f);
						const bool bJHeavyCharger = (bHeroJ && !bHeroI)
							|| (!bBracingI
								&& EffMassJ > EffMassI * 1.35f && Units.Vel2D[UnitJ].SizeSquared() > Units.Vel2D[UnitI].SizeSquared() + 6400.0f);

						if (bIHeavyCharger && !bBracingJ)
						{
							WeightI = 0.15f;
							WeightJ = 0.85f;
							const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Normal : Units.Vel2D[UnitI].GetSafeNormal();
							FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
							if (FVector2f::DotProduct(Perp, Delta) < 0.0f)
							{
								Perp = -Perp;
							}
							LateralSlideJ = Perp * (Overlap * 0.45f);
						}
						else if (bJHeavyCharger && !bBracingI)
						{
							WeightI = 0.85f;
							WeightJ = 0.15f;
							const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
							FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
							if (FVector2f::DotProduct(Perp, -Delta) < 0.0f)
							{
								Perp = -Perp;
							}
							LateralSlideI = Perp * (Overlap * 0.45f);
						}
					}

					Units.Pos2D[UnitI] -= Normal * (Overlap * WeightI) - LateralSlideI;
					Units.Pos2D[UnitJ] += Normal * (Overlap * WeightJ) + LateralSlideJ;
				}
				else
				{
					// 敌对单位先解算接触面的分离位移，再根据架阵和冲锋状态处理速度变化。
					float EnemyYieldI = 0.5f;
					float EnemyYieldJ = 0.5f;
					if (bBracingI && !bBracingJ && EffMassI > EffMassJ * 1.25f)
					{
						// 单方架阵时，优先由未架阵一侧退让。
						EnemyYieldI = 0.05f;
						EnemyYieldJ = 0.95f;
					}
					else if (bBracingJ && !bBracingI && EffMassJ > EffMassI * 1.25f)
					{
						EnemyYieldI = 0.95f;
						EnemyYieldJ = 0.05f;
					}
					else
					{
						const float InvMassI = 1.0f / FMath::Max(1.0f, EffMassI);
						const float InvMassJ = 1.0f / FMath::Max(1.0f, EffMassJ);
						const float InvMassSum = InvMassI + InvMassJ;
						EnemyYieldI = InvMassI / InvMassSum;
						EnemyYieldJ = InvMassJ / InvMassSum;
					}

					Units.Pos2D[UnitI] -= Normal * (Overlap * EnemyYieldI);
					Units.Pos2D[UnitJ] += Normal * (Overlap * EnemyYieldJ);

					if (!bDeployment && Iter == 0)
					{
						// 先保存双方入射时的冲势，再统一转入近战。反制、质量不足或对手仍在硬直也会消耗本次冲锋。
						const bool bChargedI = ChargeRuns[UnitI].Phase == FChargeRun::EPhase::Charging;
						const bool bChargedJ = ChargeRuns[UnitJ].Phase == FChargeRun::EPhase::Charging;
						ChargeRuns[UnitI].Engage(UnitJ);
						ChargeRuns[UnitJ].Engage(UnitI);
						const float ClosingSpeed = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Normal);
						if (ClosingSpeed > WSFBattleSimInternal::MinImpactSpeed)
						{
							const float InwardSpeedI = FVector2f::DotProduct(Units.Vel2D[UnitI], Normal);
							const float InwardSpeedJ = FVector2f::DotProduct(Units.Vel2D[UnitJ], -Normal);

							const bool bIAttacker = (InwardSpeedI >= InwardSpeedJ);
							const int32 Attacker = bIAttacker ? UnitI : UnitJ;
							const int32 Defender = bIAttacker ? UnitJ : UnitI;
							const FVector2f AttackNormal = bIAttacker ? Normal : (-Normal);
							const float EffMassAttacker = bIAttacker ? EffMassI : EffMassJ;
							const float EffMassDefender = bIAttacker ? EffMassJ : EffMassI;
							const float AttackerChargeMult = bIAttacker ? ChargeMultI : ChargeMultJ;
							const bool bDefenderBracing = bIAttacker ? bBracingJ : bBracingI;

							bool bDefenderCountersAttacker = false;
							const int32 AttackerSq = Units.SquadIndex[Attacker];
							const int32 DefenderSq = Units.SquadIndex[Defender];
							if (Squads.IsValidIndex(DefenderSq) && Squads.IsValidIndex(AttackerSq))
							{
								const FGameplayTag& AttackerCat = Squads[AttackerSq].TroopCategoryTag;
								if (AttackerCat.IsValid())
								{
									bDefenderCountersAttacker = Squads[DefenderSq].CounterBonusTargets.HasTag(AttackerCat);
								}
							}

							// 驻定质量仍参与分离。主动反制必须在碰撞瞬间以身体正面接住来袭者。
							bool bFacingImpact = false;
							if (bDefenderBracing && Squads.IsValidIndex(DefenderSq))
							{
								FVector2f Facing;
								WSFFloatMath::SinCosRad(Units.FacingRad[Defender], Facing.Y, Facing.X);
								bFacingImpact = FVector2f::DotProduct(Facing, -AttackNormal) + 0.000001f
									>= Squads[DefenderSq].SoldierDefaults.FrontDefenseCos;
							}
							if (bFacingImpact && (EffMassDefender > EffMassAttacker * 1.25f || bDefenderCountersAttacker))
							{
								// 先判定架阵反制，避免同一次接触继续触发冲锋击退。
								const float InwardVel = FVector2f::DotProduct(Units.Vel2D[Attacker], AttackNormal);
								if (InwardVel > 0.0f)
								{
									Units.Vel2D[Attacker] -= AttackNormal * InwardVel;
								}

								if (Units.StaggerTimer[Attacker] <= 0.05f)
								{
									Units.StaggerTimer[Attacker] = 0.30f;
									const float CounterMult = bDefenderCountersAttacker ? 1.35f : 0.85f;
									const float SpeedFactor = FMath::Clamp(ClosingSpeed / 260.0f, 0.8f, 1.8f);
									ApplyCollisionImpactDamage(Defender, Attacker, Units.AttackDamage[Defender] * CounterMult * SpeedFactor);
								}
							}
							else if ((bIAttacker ? bChargedI : bChargedJ) && Units.StaggerTimer[Defender] <= 0.0f
								&& EffMassAttacker * AttackerChargeMult > EffMassDefender * 1.45f)
							{
								// 本次冲击只施加一次击退与践踏。硬直期间的其他接触仍按普通质量分离。
								const float ImpulseSpeed = FMath::Clamp(ClosingSpeed * 1.35f, 300.0f, 620.0f);
								Units.Pos2D[Defender] += AttackNormal * FMath::Min(28.0f, Overlap * 0.65f + 10.0f);
								Units.Vel2D[Defender] = AttackNormal * ImpulseSpeed;
								Units.Vel2D[Attacker] *= 0.86f;
								Units.StaggerTimer[Defender] = 0.55f;

								const float TrampleDamage = Units.AttackDamage[Attacker] * 0.85f * AttackerChargeMult;
								ApplyCollisionImpactDamage(Attacker, Defender, TrampleDamage);

								if (Squads.IsValidIndex(DefenderSq))
								{
									const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[DefenderSq].InitialCount));
									Squads[DefenderSq].CurrentMorale = FMath::Max(0.0f, Squads[DefenderSq].CurrentMorale - 16.0f * InvInitialSize);
									// 前排被冲退时同步修正未架阵军团的目标位置，避免下一步立即拉回。
									const float InvSquadSize = 1.0f / static_cast<float>(FMath::Max(1, Squads[DefenderSq].AliveCount));
									Squads[DefenderSq].TargetAnchorPos2D += AttackNormal * (95.0f * InvSquadSize * 6.0f);
								}
							}
							else
							{
								// 普通接触按双方退让权重削减相向动量。
								const float RelVelAlongNormal = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Normal);
								if (RelVelAlongNormal > 0.0f)
								{
									Units.Vel2D[UnitI] -= Normal * (RelVelAlongNormal * EnemyYieldI);
									Units.Vel2D[UnitJ] += Normal * (RelVelAlongNormal * EnemyYieldJ);
								}
							}
						}
					}
				}
			}
		}
	}

	// 5. 仅对本帧发生推挤的单位复核新增位移。以第一次扫掠终点为起点，避免切过墙角。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx] || Units.Pos2D[UnitIdx] == BeforePushPositions[UnitIdx])
		{
			continue;
		}
		FWSFNavTerrainCostProfile Costs;
		const FWSFMovementBodySpec Body = GetMovementBody(UnitIdx, Costs);
		const FVector2f Start = BeforePushPositions[UnitIdx];
		Units.Pos2D[UnitIdx] = ClipDisplacement(UnitIdx, Start, Units.Pos2D[UnitIdx] - Start, Body);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

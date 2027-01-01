// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Async/ParallelFor.h"
#include "Navigation/WSFTacticalPathfinder25D.h"

/** 运动管线协调单兵意图、主动扫掠、受困搜索和两轮推挤，保存首次扫掠终点以限制二次位移。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::StepUnitMovementAndSC2Collision(float FixedDt, TConstArrayView<FVector2f> MarchOffsets)
{
	FollowGroup = INDEX_NONE;
	if (Units.NumUnits <= 0)
	{
		return;
	}

	// 仅布阵阶段停止战斗计时。战时定点行军只替换受令成员的期望移动，双方仍参与碰撞与攻击。
	const bool bDeployment = CurrentPhase == EWSFBattlePhase::PreBattleDeployment;
	UpdateUnitVelocities(FixedDt, bDeployment, MarchOffsets);

	// 在全员完成扫掠和脱困之前，不能让尚未校验的坐标向墙后传递冲量。
	TArray<int32, TInlineAllocator<32>> Stranded;
	ClipActiveMovement(FixedDt, Stranded);
	EscapeStrandedUnits(FixedDt, Stranded);

#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasurePush(TestProbe.PushSeconds);
#endif
	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	ResolveUnitContacts(bDeployment);
	ClipPushedMovement();
}

FVector2f FWSFBattleSimulation::ClipDisplacement(int32 Index, FVector2f Start, FVector2f Delta,
	const FWSFMovementBodySpec& Body)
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
}

void FWSFBattleSimulation::ClipActiveMovement(float FixedDt, TArray<int32, TInlineAllocator<32>>& Stranded)
{
	BeforePushPositions.SetNumUninitialized(Units.NumUnits, EAllowShrinking::No);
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
		BeforePushPositions[UnitIdx] = Units.Pos2D[UnitIdx];
	}
}

void FWSFBattleSimulation::ClipPushedMovement()
{
	// 仅对本帧发生推挤的单位复核新增位移。以第一次扫掠终点为起点，避免切过墙角。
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

namespace WSFBattleKinematicsInternal
{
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
			Transit.PaletteClimbHash = Original.PaletteClimbHash;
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

void FWSFBattleSimulation::EscapeStrandedUnits(float FixedDt, TConstArrayView<int32> Stranded)
{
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
#endif
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Misc/AutomationTest.h"
#include "Navigation/WSFFlowField25D.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationBattle.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * T10 独立计算负载。各次测量分开释放临时工作区，避免把流场、水文和植被的峰值内存叠加。
 * 输出数组按真实分配容量计数，不把几个可见数组的大小当作整个求解器或运行进程的开销。
 */
namespace WSFTerrainScale
{
	inline double ElapsedMs(double Begin)
	{
		return (FPlatformTime::Seconds() - Begin) * 1000.;
	}

	/** 最近秩分位数。零样本只可能来自未提供计时的图形后端。 */
	inline double Percentile(const TArray<double>& Sorted, int32 Percent)
	{
		return Sorted.IsEmpty() ? -1. : Sorted[(Sorted.Num() * Percent - 1) / 100];
	}

	/** 连续缓坡，所有档位均为一米一格，保证同一支部队可以横穿整幅地图。 */
	inline float Height(int32 X, int32 Y)
	{
		return float(2 * FMath::Abs(X % 64 - 32) + FMath::Abs(Y % 64 - 32));
	}

	inline bool MeasureField(FAutomationTestBase& Test, int32 Side, UWSFBattleFieldAsset& Asset)
	{
		auto& Field = Asset.Field;
		const double Start = FPlatformTime::Seconds();
		Field.Initialize(Side, Side, 100.f, FVector2f(-50.f * Side, -50.f * Side));
		if (!Test.TestTrue(TEXT("大图格数有效"), Field.GetNumCells() == Side * Side)) { return false; }
		for (int32 Y = 0; Y < Side; ++Y)
		{
			for (int32 X = 0; X < Side; ++X) { Field.GetCellMutable(X, Y).BaseHeight = Height(X, Y); }
		}
		const double FieldMs = ElapsedMs(Start);
		Asset.Palette.Add(NewObject<UWSFTerrainProfile>(&Asset));

		// 射线从一侧格心上方穿越高度场，在另一侧落入地面以下。此项只统计逻辑 DDA，和网格碰撞分开。
		const double TraceStart = FPlatformTime::Seconds();
		int32 Hits = 0;
		for (int32 Row = 0; Row < 256; ++Row)
		{
			const int32 Y = Row * Side / 256;
			float Fraction = 0.f;
			FIntPoint Cell;
			if (Field.RaycastHeightField25D(FVector3f(Field.CellToWorldCenter(0, Y), 512.f),
				FVector3f(Field.CellToWorldCenter(Side - 1, Y), -128.f), 0.f, Fraction, Cell)
				&& Fraction > 0.f && Fraction < 1.f && Field.IsValidCell(Cell)) { ++Hits; }
		}
		const double TraceMs = ElapsedMs(TraceStart);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Field|cells=%d bytes=%llu buildMs=%.5f rays=%d traceMs=%.5f"),
			Side, Field.GetNumCells(), uint64(Field.Cells.GetAllocatedSize()), FieldMs, Hits, TraceMs));
		return Test.TestTrue(TEXT("跨图射线全部命中有效格"), Hits == 256);
	}

	inline bool MeasureFlow(FAutomationTestBase& Test, const FWSFBattleField25D& Field)
	{
		const int32 N = Field.GridWidth;
		FWSFFlowField25D Flow;
		const FIntPoint Right[] = { FIntPoint(N - 1, N / 2) };
		const FIntPoint Left[] = { FIntPoint(0, N / 2) };
		const double Start = FPlatformTime::Seconds();
		Flow.GenerateFlowField(Field, Right, {});
		const double Cold = ElapsedMs(Start);
		if (!Test.TestTrue(TEXT("首次建场可通达另一边"), Flow.IsValidForField(Field) && Flow.IsCellReachable(Left[0].X, Left[0].Y)))
		{
			return false;
		}
		const double Reuse = FPlatformTime::Seconds();
		Flow.GenerateFlowField(Field, Left, {});
		const double Hot = ElapsedMs(Reuse);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Flow|coldMs=%.5f reuseMs=%.5f outputBytes=%llu"), N, Cold, Hot,
			uint64(Flow.IntegrationCost.GetAllocatedSize() + Flow.FlowVectors.GetAllocatedSize())));
		return Test.TestTrue(TEXT("换目标复用工作区可通达原终点"), Flow.IsValidForField(Field)
			&& Flow.IsCellReachable(Right[0].X, Right[0].Y) && Flow.GetCellIntegrationCost(0, N / 2) == 0.f);
	}

	inline bool MeasureWater(FAutomationTestBase& Test, const FWSFBattleField25D& Field)
	{
		const int32 N = Field.GridWidth;
		TArray<float> Depth;
		TArray<FWSFCellElementState> Elements;
		Depth.SetNumZeroed(Field.GetNumCells());
		Elements.SetNum(Field.GetNumCells());
		for (int32 Y = N * 3 / 8; Y < N * 5 / 8; ++Y)
		{
			for (int32 X = N * 3 / 8; X < N * 5 / 8; ++X) { Depth[Y * N + X] = 80.f; }
		}
		const double Original = 80. * (N / 4) * (N / 4);
		FWSFHydrologySolver Solver;
		FWSFHydrologyStepConfig Config;
		const FWSFBattleEnvironmentState Env;
		Solver.ReserveBuffers(Field.GetNumCells());
		TArray<double> Samples;
		for (int32 Pass = 0; Pass < 6; ++Pass)
		{
			bool bVisual = false, bTopology = false;
			const double Start = FPlatformTime::Seconds();
			Solver.StepHydrology(Field, Depth, Elements, Env, Config, bVisual, bTopology);
			if (Pass > 0) { Samples.Add(ElapsedMs(Start)); }
		}
		Samples.Sort();
		double Remain = 0.;
		int32 Wet = 0;
		for (float Cm : Depth)
		{
			Remain += Cm;
			Wet += int32(Cm > KINDA_SMALL_NUMBER);
		}
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Hydro|wet=%d substeps=%d medianMs=%.5f maxMs=%.5f bytes=%llu"), N,
			Wet, Config.FloodSubSteps, Percentile(Samples, 50), Samples.Last(),
			uint64(Depth.GetAllocatedSize() + Elements.GetAllocatedSize() + Solver.GetScratchWaterDeltaBuffer().GetAllocatedSize())));
		return Test.TestTrue(TEXT("水体离开初始方形区域且总水量守恒"), Wet > (N / 4) * (N / 4)
			&& FMath::Abs(Remain - Original) < Original * 1.e-5);
	}

	inline bool MeasureVegetation(FAutomationTestBase& Test, UWSFBattleFieldAsset& Asset)
	{
		const int32 N = Asset.Field.GridWidth;
		auto& Data = Asset.Vegetation;
		Data.Library = WSFVegetation::CreateDefaultLibrary(&Asset);
		Data.Seed = 6106;
		if (!Test.TestTrue(TEXT("有三类可用的默认植被"), Data.Library && Data.Library->Types.Num() == 3)) { return false; }
		// 使用相同摄像机测试三类植被。跨图固定为 16 个树干阻挡，避开中央战线和双方出生点。
		UWSFVegetationType* Type = nullptr;
		uint64 MaskBytes = 0;
		for (const auto& Entry : Data.Library->Types)
		{
			auto& Layer = Data.Layers.AddDefaulted_GetRef();
			Layer.TypeId = Entry->Id;
			if (Entry->Kind == EWSFVegetationKind::Solid)
			{
				Entry->DensityPerCell = 1.f;
				Layer.Density.Init(0, N * N);
				for (int32 Y = N / 8; Y < N; Y += N / 4)
				{
					for (int32 X : {N / 16, 3 * N / 16, 13 * N / 16, 15 * N / 16})
					{
						Layer.Density[Y * N + X] = 255;
					}
				}
			}
			else
			{
				const bool bGrass = Entry->Kind == EWSFVegetationKind::Decorative;
				if (bGrass) { Type = Entry.Get(); }
				Entry->DensityPerCell = bGrass ? .0625f : .03125f;
				Layer.Density.Init(bGrass ? 128 : 64, N * N);
			}
			MaskBytes += Layer.Density.GetAllocatedSize();
		}
		if (!Test.TestNotNull(TEXT("默认库含纯表现植被"), Type)) { return false; }
		// 单独测草层的规则计算。三层总实例与真实组件的创建、刷新在视口阶段另计。
		TArray<FWSFVegetationInstance> All, Tile;
		const double Start = FPlatformTime::Seconds();
		const bool bAll = WSFVegetation::Generate(Asset, *Type, FIntRect(0, 0, N, N), All);
		const double FullMs = ElapsedMs(Start);
		const FIntRect Rect(N / 2, N / 2, N / 2 + 64, N / 2 + 64);
		const double Local = FPlatformTime::Seconds();
		const bool bTile = WSFVegetation::Generate(Asset, *Type, Rect, Tile);
		const double TileMs = ElapsedMs(Local);
		TSet<uint64> Expected;
		for (const auto& Instance : All)
		{
			if (Rect.Contains(Instance.Cell)) { Expected.Add(Instance.StableId); }
		}
		bool bMatches = Expected.Num() == Tile.Num();
		for (const auto& Instance : Tile) { bMatches &= Expected.Remove(Instance.StableId) == 1; }
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Plants|maskBytes=%llu grass=%d fullMs=%.5f tileCount=%d tileMs=%.5f grassBytes=%llu"),
			N, MaskBytes, All.Num(), FullMs, Tile.Num(), TileMs, uint64(All.GetAllocatedSize())));
		return Test.TestTrue(TEXT("植被整图与单块生成稳定标识一致"), bAll && bTile && bMatches && !Tile.IsEmpty() && Expected.IsEmpty());
	}

	/** 两军各五支百人队，使用单一通行能力，避免换图时改变流场组数。 */
	inline bool StartSession(FAutomationTestBase& Test, UWSFBattleWorldSubsystem& Session, const UWSFBattleFieldAsset& Asset,
		const FWSFBattleField25D& Runtime, uint64& Revision, TMap<uint64, FWSFObstacleId>& Handles)
	{
		FWSFBattleInitContext Init;
		Init.LeftSideFactionId = FWSFFactionId(1);
		Init.RightSideFactionId = FWSFFactionId(2);
		Init.Environment.FixedTimeOfDayNormalized = .5f;
		Init.TerrainPalette = Asset.Palette;
		Init.RandomSeed = 6106;
		const FName Name(TEXT("Unit"));
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 I = 0; I < 5; ++I)
			{
				Init.ParticipatingSquads.Add({ FWSFSquadId(1 + I + Side * 5), FWSFFactionId(1 + Side), Name, 100,
					FVector2f(Side ? 640.f : -640.f, (I - 2) * 1600.f), Side ? 180.f : 0.f });
			}
		}
		FWSFTroopTableRow Troop;
		Troop.MaxHealth = 10000;
		FWSFVegetationBake Bake;
		FString Error;
		if (Session.IsBattleActive() || !Bake.Bake(Asset, Error)
			|| !Session.StartNewBattleSession(Init, Runtime, {{Name, Troop}}, {}, nullptr, [&](FWSFBattleSimulation& Sim)
			{
				return Bake.Deploy(Sim, Handles, Error);
			}))
		{
			if (!Error.IsEmpty()) { Test.AddError(Error); }
			return false;
		}
		Revision = Session.GetSessionRevision();
		if (!Test.TestEqual(TEXT("实体树干已部署"), Handles.Num(), 16) || !Session.BeginCombatPhase()) { return false; }
		Session.SetBattlePaused(true);
		auto& Sim = Session.GetSimulation();
		return Sim.GetUnits().NumUnits == 1000 && Sim.GetBattleField().GridWidth == Asset.Field.GridWidth
			&& Sim.IssueMacroCommand(Init.LeftSideFactionId, EWSFMacroCommandType::AdvanceAndEngage)
			&& Sim.IssueMacroCommand(Init.RightSideFactionId, EWSFMacroCommandType::AdvanceAndEngage);
	}
}

#endif

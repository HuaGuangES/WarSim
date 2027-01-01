// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFObstacleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Navigation/WSFFlowField25D.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSurfaceKeysTest, "WarSim.M1.Spatial.SurfaceKeys",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSurfaceKeysTest::RunTest(const FString&)
{
	auto Fingerprint = [](const FWSFBattleField25D& Field)
	{
		FWSFChecksum Checksum;
		Field.AppendChecksum(Checksum);
		return Checksum.Finalize();
	};

	// 用贯穿战场的高地带区分主编号 1 与混合索引 256。若截断到八位，会误读编号 0。
	FWSFBattleField25D Field;
	Field.Initialize(5, 3);
	for (int32 Y = 0; Y < 3; ++Y)
	{
		auto& Cell = Field.GetCellMutable(2, Y);
		Cell.BaseHeight = 40.f;
		Cell.TerrainPaletteIndex = 1;
	}
	const int32 Plain = Field.GetCellIndex(1, 1);
	const int32 Mixed = Field.GetCellIndex(2, 1);
	const uint64 Original = Fingerprint(Field);
	auto& Center = Field.Cells[Mixed];
	TestTrue(TEXT("旧图未绘格沿用主编号，纯地表不需要索引表"),
		Center.VisualBase() == 1 && Field.SurfaceKey(Mixed) == 1 && !Field.SurfaceRecipe(Mixed));
	Center.BaseSurfaceIndex = 0;
	Center.SurfaceMode = 1;
	TestTrue(TEXT("固定底层只影响显示，派生配方前的纯地表战局指纹不变"),
		Center.VisualBase() == 0 && Fingerprint(Field) == Original);

	FWSFSurfaceRecipe Recipe;
	Recipe.Count = 2;
	Recipe.Slots[0] = 1;
	Recipe.Slots[1] = 0;
	Recipe.Weights[0] = 155;
	Recipe.Weights[1] = 100;
	Field.SurfaceRecipes.Add(Recipe);
	Field.SurfaceKeys.Init(0, Field.Cells.Num());
	for (int32 Y = 0; Y < 3; ++Y) { Field.SurfaceKeys[Field.GetCellIndex(2, Y)] = 256; }
	TestTrue(TEXT("索引覆盖混合带，原始表仍按主编号查询"),
		Field.SurfaceRecipe(Mixed) == &Field.SurfaceRecipes[0] && !Field.SurfaceRecipe(Plain)
		&& Field.SurfaceKeyForTable(Mixed, 2) == 1 && Field.SurfaceKeyForTable(Mixed, 257) == 256);
	const uint64 Compiled = Fingerprint(Field);
	auto Copy = Field;
	Copy.Cells[Plain].TerrainPaletteIndex = 1;
	TestTrue(TEXT("混合图中纯格的运行期改号不受原索引缓存影响"),
		Copy.SurfaceKey(Plain) == 1 && Copy.SurfaceKeyForTable(Plain, 257) == 1);
	Copy = Field;
	Copy.SurfaceRecipes[0].Weights[0]--;
	Copy.SurfaceRecipes[0].Weights[1]++;
	TestTrue(TEXT("主编号相同而配方不同也会改变战局指纹"), Compiled != Original && Compiled != Fingerprint(Copy));
	Copy = Field;
	Copy.SurfaceKeys[Mixed] = 1;
	TestTrue(TEXT("映射变化进入指纹，局内副本不回写源场地"), Compiled != Fingerprint(Copy) && Field.SurfaceKey(Mixed) == 256);

	TArray<float> Traversal, Climb;
	Traversal.Init(1.f, Field.SurfaceTableSize(2));
	Climb.Init(1.f, Field.SurfaceTableSize(2));
	Traversal[1] = 2.f;
	Traversal[256] = 3.f;
	Climb[256] = .5f;
	FWSFFlowFieldCostParams Params;
	auto& Costs = Params.TerrainCosts;
	Params.MaxClimbHeightDelta = 50.f;
	Costs.PaletteTraversalCosts = Traversal;
	Costs.PaletteMaxClimbScales = Climb;
	bool bPassable = false;
	TestTrue(TEXT("混合地表的通行与判坡共用配方索引"),
		Costs.EvaluateCellCost(Field, Mixed, bPassable) == 3.f && bPassable
		&& !Costs.CanTraverseSlopeBetweenCells(Field, 1, 1, 2, 1, 50.f));
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field, 0.f);
	FWSFMovementBodySpec Body;
	Body.Radius = 10.f;
	Body.MaxClimbHeightDelta = 50.f;
	Body.TerrainCostProfile = &Costs;
	const FVector2f Start = Field.CellToWorldCenter(1, 1);
	const FVector2f End = Field.CellToWorldCenter(2, 1);
	TestFalse(TEXT("实体扫掠不能穿过混合抓地力造成的陡坡"), Obstacles.IsCorridorClear(Field, Start, End, Body));

	FWSFFlowField25D Flow;
	const FIntPoint Goals[] = {FIntPoint(4, 1)};
	Flow.GenerateFlowField(Field, Goals, Params);
	TestTrue(TEXT("积分场不能穿越整条混合高地"), Flow.GetCellIntegrationCost(0, 1) == FWSFFlowField25D::UnreachableCost);
	// 在接缝两侧注入正交方向，检验流场的独立抓地力快照和采样路径，不依赖积分传播的可达标记。
	Flow.IntegrationCost[Plain] = Flow.IntegrationCost[Mixed] = 1.f;
	Flow.FlowVectors[Plain] = FVector2f(1.f, 0.f);
	Flow.FlowVectors[Mixed] = FVector2f(0.f, 1.f);
	Climb[256] = 1.f;
	TestTrue(TEXT("跨边采样不混入超出本次建场爬坡极限的邻格方向"),
		Flow.SampleFlowVector(Field, FVector2f(190.f, 150.f)).Equals(FVector2f(1.f, 0.f), .0001f));

	Traversal[256] = 0.f;
	TestFalse(TEXT("禁止进入时圆盘净空也按混合索引判断"), Obstacles.IsFree(Field, End, Body));
	// 旧调用者只传入前两个表项。混合格使用主地表的 2 倍代价和可通过的坡度。
	Costs.PaletteTraversalCosts = TConstArrayView<float>(Traversal.GetData(), 2);
	Costs.PaletteMaxClimbScales = TConstArrayView<float>(Climb.GetData(), 2);
	Flow.GenerateFlowField(Field, Goals, Params);
	TestTrue(TEXT("原始调色板与混合地面兼容"),
		Costs.EvaluateCellCost(Field, Mixed, bPassable) == 2.f && bPassable
		&& Costs.CanTraverseSlopeBetweenCells(Field, 1, 1, 2, 1, 50.f)
		&& Obstacles.IsCorridorClear(Field, Start, End, Body)
		&& Flow.GetCellIntegrationCost(0, 1) < FWSFFlowField25D::UnreachableCost);
	TArray<uint8> Impassable;
	Impassable.Init(0, 257);
	Impassable[256] = 1;
	Obstacles.RebuildFromField(Field, 0.f, Impassable);
	Body.TerrainCostProfile = nullptr;
	Body.MaxClimbHeightDelta = -1.f;
	TestFalse(TEXT("全局静态禁行边支持扩展编号"), Obstacles.IsCorridorClear(Field, Start, End, Body));

	Copy.Initialize(5, 3);
	Field.Reset();
	TestTrue(TEXT("复用和重置场地均清除运行期配方"),
		Copy.SurfaceRecipes.IsEmpty() && Copy.SurfaceKeys.IsEmpty()
		&& Field.SurfaceKeys.IsEmpty() && Field.SurfaceRecipes.IsEmpty());
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

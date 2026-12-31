// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFObstacleField25D.h"
#include "Navigation/WSFFlowField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFFlowNeighborTests
{
	// 开关限定在同一模块的自动化构建中，返回此次生成是否实际走了掩码路径。
	bool BuildForComparison(FWSFFlowField25D& Flow, const FWSFBattleField25D& Field,
		TConstArrayView<FIntPoint> Goals, const FWSFFlowFieldCostParams& Params, bool bDirect, int32& OutVerifiedCorridors);

	static bool CompareStepMasks(FAutomationTestBase& Test)
	{
		// 奇数格验证字节工作区尾部，不同原点、抓地力及上下坡代价同时考查有向步进与侧翼。
		constexpr int32 Width = 81, Height = 65;
		FWSFBattleField25D Field;
		Field.Initialize(Width, Height, 100.f, FVector2f(-3240.25f, -1870.5f));
		const float Terrain[] = {1.f, 0.8f, 0.f};
		const float Climb[] = {1.f, 0.25f, 0.f};
		TArray<float> Penalties;
		Penalties.SetNumZeroed(Field.GetNumCells());
		FWSFFlowFieldCostParams Params;
		Params.MaxClimbHeightDelta = 12.f;
		Params.TerrainCosts.PaletteTraversalCosts = Terrain;
		Params.TerrainCosts.PaletteMaxClimbScales = Climb;
		Params.TerrainCosts.ExternalCellCostPenalties = Penalties;
		Params.TerrainCosts.DownhillSlopePenaltyScale = 1.75f;
		FWSFFlowField25D Actual, Reference;
		Reference.ReserveForGrid(Width, Height);
		const FIntPoint Goals[] = {FIntPoint(Width - 4, 15), FIntPoint(Width - 4, Height - 5), FIntPoint(-1, 0)};
		int32 Verified = 0;
		auto Compare = [&](const TCHAR* Label, TConstArrayView<FIntPoint> Targets, bool bExpectMasks)
		{
			int32 DirectCount = 0;
			const bool bDirectUsedMasks = BuildForComparison(Reference, Field, Targets, Params, true, DirectCount);
			const bool bActualUsedMasks = BuildForComparison(Actual, Field, Targets, Params, false, Verified);
			const SIZE_T Count = Field.GetNumCells();
			return Test.TestTrue(Label, !bDirectUsedMasks && DirectCount == 0 && bActualUsedMasks == bExpectMasks && Verified >= 0
				&& Reference.IsValidForField(Field) && Actual.IsValidForField(Field)
				&& FMemory::Memcmp(Actual.IntegrationCost.GetData(), Reference.IntegrationCost.GetData(), Count * sizeof(float)) == 0
				&& FMemory::Memcmp(Actual.FlowVectors.GetData(), Reference.FlowVectors.GetData(), Count * sizeof(FVector2f)) == 0);
		};
		if (!Compare(TEXT("无障碍平地沿用直接判定"), Goals, false)) { return false; }
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				auto& Cell = Field.GetCellMutable(X, Y);
				Cell.BaseHeight = float(2 * FMath::Abs(X % 32 - 16) + 3 * FMath::Abs(Y % 16 - 8));
				Cell.TerrainPaletteIndex = X == 46 && Y != 29 ? 2 : (X + Y) % 7 == 0 ? 1 : 0;
				if ((X * 3 + Y) % 23 == 0) { Penalties[Field.GetCellIndex(X, Y)] = 1.25f; }
			}
		}
		if (!Compare(TEXT("单格坡面无形状，积分与方向逐字节一致"), Goals, true)) { return false; }
		FWSFObstacleField25D Obstacles;
		Obstacles.RebuildFromField(Field, 0.f);
		const auto Wall = Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field, Field.CellToWorldCenter(57, 20), FVector2f(500.f, 3.f), 0.37f));
		Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Field.CellToWorldCenter(51, 48), 27.f));
		Params.ObstacleField = &Obstacles;
		for (float Radius : {0.f, 18.f, 50.f, 61.f})
		{
			Params.ObstacleProbeRadius = Radius;
			if (!Compare(TEXT("薄墙和圆柱，跨半格半径切换后逐字节一致"), Goals, true)) { return false; }
			Test.TestTrue(TEXT("点与小圆盘实际核验了省略的走廊，半格及更大体型保留精测"), (Verified > 0) == (Radius < 50.f));
		}
		Params.RequiredClearanceCells = 2;
		if (!Compare(TEXT("切换多格足迹后沿用直接判定"), Goals, false)) { return false; }
		Params.RequiredClearanceCells = 1;
		Params.ObstacleProbeRadius = 18.f;
		Obstacles.SetObstacleEnabled(Field, Wall, false);
		for (int32 Y = 0; Y < Height; ++Y) { Penalties[Field.GetCellIndex(69, Y)] = -1.f; }
		if (!Compare(TEXT("切回单格并隔断远端区域，不复用旧足迹或旧步进"), Goals, true)) { return false; }
		Test.TestFalse(TEXT("隔断后远端不可达"), Actual.IsCellReachable(50, 15));
		const FIntPoint Blocked[] = {FIntPoint(69, 12), FIntPoint(69, 23)};
		if (!Compare(TEXT("无可用种子时不建掩码"), Blocked, false)) { return false; }
		Test.TestFalse(TEXT("种子禁行后不保留上次目标"), Actual.IsCellReachable(Goals[0].X, Goals[0].Y));

		// 从地图角落反向传播，场内同时有地表禁行、外部禁行、陡坡和独立的绝对屏障。
		// 调色板 1 仅在障碍场登记硬边，步进允许通过，转向仍须执行屏障判定。
		Field.Initialize(Width, Height, 100.f, FVector2f::ZeroVector);
		const uint8 HardPalette[] = {0, 1, 0};
		const FIntPoint Corner[] = {FIntPoint(Width - 1, Height - 1)};
		for (int32 Y = 0; Y < Height; ++Y)
		{
			for (int32 X = 0; X < Width; ++X)
			{
				auto& Cell = Field.GetCellMutable(X, Y);
				Cell.BaseHeight = X == 43 && Y >= 10 ? 180.f : 0.f;
				Cell.TerrainPaletteIndex = X == 14 && Y >= 18 ? 2 : X == 56 && Y < 49 ? 1 : 0;
				Penalties[Field.GetCellIndex(X, Y)] = X == 65 && Y < 47 ? -1.f : 0.f;
			}
		}
		Obstacles.Reset();
		Obstacles.RebuildFromField(Field, 0.f, HardPalette);
		const FVector2f Gap = Field.CellToWorldCenter(30, 30);
		Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Gap + FVector2f(0, 50), 32.f));
		if (!Compare(TEXT("仅一个树干时保留全表精测"), Corner, true)) { return false; }
		Test.TestEqual(TEXT("单个障碍未按局部桶省略走廊"), Verified, 0);
		Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Gap - FVector2f(0, 50), 32.f));
		const FVector2f Left = Field.CellToWorldCenter(29, 30), Right = Field.CellToWorldCenter(31, 30);
		for (float Radius : {18.f, 18.25f})
		{
			FWSFMovementBodySpec Body;
			Body.Radius = Radius;
			Body.MaxClimbHeightDelta = Params.MaxClimbHeightDelta;
			Body.TerrainCostProfile = &Params.TerrainCosts;
			Test.TestEqual(TEXT("双树干窄缝相切可过，增大四分之一厘米即受阻"),
				Obstacles.IsCorridorClear(Field, Left, Right, Body), Radius == 18.f);
			Params.ObstacleProbeRadius = Radius;
			if (!Compare(TEXT("地图边界、窄缝相切、地表禁行及陡坡逐字节一致"), Corner, true)) { return false; }
			Test.TestTrue(TEXT("混合屏障地图仍有可省略且已逐条精测的走廊"), Verified > 0);
		}
		// 原点附近相邻可表示浮点数间距可达 32 cm。中心与端点须按实际舍入结果分桶。
		Field.Origin2D = FVector2f(268435456.f, -268435456.f);
		Obstacles.Reset();
		Obstacles.RebuildFromField(Field, 0.f, HardPalette);
		Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Field.CellToWorldCenter(21, 32), 30.f));
		Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Field.CellToWorldCenter(67, 20), 25.f));
		for (float Radius : {0.f, 18.f, 49.99f})
		{
			Params.ObstacleProbeRadius = Radius;
			if (!Compare(TEXT("大原点舍入、边界和临近半格体型逐字节一致"), Corner, true)) { return false; }
		}
		Field.Initialize(17, 13, 100.f, FVector2f::ZeroVector);
		Field.GetCellMutable(3, 4).BaseHeight = 6.f;
		Params = FWSFFlowFieldCostParams();
		const FIntPoint SmallGoal[] = {FIntPoint(13, 9)};
		return Compare(TEXT("复用大图缓冲时小图仍沿用直接判定"), SmallGoal, false);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFFlowNeighborTest, "WarSim.M1.Spatial.FlowNeighbors",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFFlowNeighborTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(21, 15, 100.f, FVector2f(-1000, -700));
	FWSFObstacleField25D Sparse, Dense;
	Sparse.RebuildFromField(Field);
	Dense.RebuildFromField(Field);
	// 悬空大箱覆盖所有桶，强制对照组每条边做精确判定，但不影响地面通行。
	Dense.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
		Field, FVector2f::ZeroVector, FVector2f(1500, 1500), 0, 800, 900));
	const auto Gate = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f(0, 50), FVector2f(300, 4));
	const auto A = Sparse.AddObstacle(Field, Gate);
	const auto B = Dense.AddObstacle(Field, Gate);
	FWSFFlowField25D Actual, Expected;
	const FIntPoint Goals[] = { FIntPoint(10, 13) };
	FWSFMovementBodySpec Body;
	Body.Radius = 12;
	Body.BodyHeight = 180;
	const FVector2f Start(50, -50), End(50, 150);
	for (int32 Round = 0; Round < 3; ++Round)
	{
		const bool bClosed = Round != 1;
		if (Round)
		{
			Sparse.SetObstacleEnabled(Field, A, bClosed);
			Dense.SetObstacleEnabled(Field, B, bClosed);
		}
		TestEqual(TEXT("开关薄墙后走廊即时更新"), Sparse.IsCorridorClear(Field, Start, End, Body), !bClosed);
		TestFalse(TEXT("预放形状仍需实测"), Sparse.IsCorridorClear(Field, Start, End, Body, &Gate));
		for (float Radius : {0.f, 18.f, 50.f, 61.f})
		{
			FWSFFlowFieldCostParams Params;
			Params.ObstacleProbeRadius = Radius;
			Params.ObstacleField = &Sparse;
			Actual.GenerateFlowField(Field, Goals, Params);
			Params.ObstacleField = &Dense;
			Expected.GenerateFlowField(Field, Goals, Params);
			TestTrue(TEXT("各格积分及方向与全桶对照精确一致"),
				Actual.IntegrationCost == Expected.IntegrationCost && Actual.FlowVectors == Expected.FlowVectors);
		}
	}
	return WSFFlowNeighborTests::CompareStepMasks(*this);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

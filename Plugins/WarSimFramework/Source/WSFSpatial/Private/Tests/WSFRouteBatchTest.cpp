// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFRouteBatchTest, "WarSim.M1.Spatial.RouteBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFRouteBatchTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(16, 16, 100.f, FVector2f::ZeroVector);
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field);
	FWSFTacticalPathParams Params;
	TArray<float> Costs;
	Costs.Init(0.f, Field.GetNumCells());
	Params.TerrainCosts.ExternalCellCostPenalties = Costs;
	FWSFTacticalRouteBatch25D Batch;
	FWSFTacticalPathfinder25D Single;
	FWSFTacticalRoute25D Actual, Expected;
	const FVector2f Start(150, 850);
	TestFalse(TEXT("未开始批次时拒绝请求"), Batch.Plan(Start, Start, Actual));
	// 同一块代价内存原地改写，先绕开禁行区域，再封路，最后切换半径并重新放行。
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		for (int32 Y = 0; Y < 16; ++Y)
		{
			Costs[Y * 16 + 8] = Pass == 2 ? 0.f : (Pass == 1 || (Y > 4 && Y < 11)) ? -1.f : 0.f;
		}
		Params.BodySpec.Radius = Pass == 2 ? 45.f : 15.f;
		Batch.Begin(Field, Obstacles, Params);
		for (int32 I = 0; I < 12; ++I)
		{
			const FVector2f Goal(1450, 250 + I * 100);
			const bool bFound = Single.PlanRoute(Field, Obstacles, Start, Goal, Params, Expected);
			TestEqual(TEXT("整列禁行时无法穿过"), bFound, Pass != 1);
			TestEqual(TEXT("逐条与在线批量的可达性一致"), Batch.Plan(Start, Goal, Actual), bFound);
			TestTrue(TEXT("路径、代价和搜索顺序保持一致"), Actual.Waypoints == Expected.Waypoints
				&& Actual.Outcome == Expected.Outcome && Actual.TotalCost == Expected.TotalCost
				&& Actual.ExpandedNodes == Expected.ExpandedNodes);
		}
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
#endif

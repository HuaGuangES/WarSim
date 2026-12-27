// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFObstacleField25D.h"
#include "Navigation/WSFFlowField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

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
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

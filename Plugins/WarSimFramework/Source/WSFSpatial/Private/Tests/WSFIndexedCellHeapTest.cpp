// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Navigation/WSFFlowField25D.h"
#include "Navigation/WSFIndexedCellHeap.h"
#include "Navigation/WSFTacticalPathfinder25D.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFIndexedCellHeapTest, "WarSim.M1.Spatial.IndexedCellHeap",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFIndexedCellHeapTest::RunTest(const FString&)
{
	TArray<int32> Cells;
	TArray<int32> Slots;
	float Scores[] = {6, 6, 6, 6, 3, 14};
	const float Heuristics[] = {4, 2, 2, 2, 8, 9};

	// 两次搜索复用同一组数组。故意逆序入堆，并把原本最远的格子降为最优，覆盖上移、下移及末格出堆。
	auto CheckOrder = [&](auto& Heap, TConstArrayView<int32> Expected)
	{
		for (int32 Cell = Expected.Num() - 1; Cell >= 0; --Cell)
		{
			TestTrue(TEXT("新搜索不继承上次的关闭标记"), Heap.IsUnvisited(Cell));
			Heap.PushOrDecrease(Cell);
		}
		Scores[5] = 1;
		Heap.PushOrDecrease(5);
		TestEqual(TEXT("降权复用原有槽位"), Cells.Num(), Expected.Num());
		for (int32 Cell : Expected)
		{
			if (!TestFalse(TEXT("预期格尚未全部弹出"), Heap.IsEmpty()))
			{
				return;
			}
			TestEqual(TEXT("查看堆顶不改变顺序"), Heap.PeekMin(), Cell);
			TestEqual(TEXT("按分数和同值规则出堆"), Heap.PopMin(), Cell);
			TestTrue(TEXT("出堆立即关闭"), Heap.IsClosed(Cell));
			for (int32 Slot = 0; Slot < Cells.Num(); ++Slot)
			{
				TestEqual(TEXT("反向索引指向当前位置"), Slots[Cells[Slot]], Slot);
			}
		}
		TestTrue(TEXT("每格只弹出一次"), Heap.IsEmpty());
	};

	{
		const int32 Expected[] = {5, 4, 0, 1, 2, 3};
		WSFNavigation::FFlowCellHeap Flow(Cells, Slots, UE_ARRAY_COUNT(Scores), {Scores});
		CheckOrder(Flow, Expected);
	}
	{
		Scores[5] = 14;
		const int32 Expected[] = {5, 4, 1, 2, 3, 0};
		WSFNavigation::FTacticalCellHeap Tactical(Cells, Slots, UE_ARRAY_COUNT(Scores), {Scores, Heuristics});
		CheckOrder(Tactical, Expected);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationTieTest, "WarSim.M1.Spatial.NavigationTies",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFNavigationTieTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(9, 9, 100.f, FVector2f::ZeroVector);
	const FIntPoint Goals[] = {FIntPoint(1, 4), FIntPoint(7, 4)};
	const FIntPoint Reversed[] = {Goals[1], Goals[0]};
	FWSFFlowField25D Flow;
	Flow.GenerateFlowField(Field, Goals, {});
	const auto Costs = Flow.IntegrationCost;
	const auto Vectors = Flow.FlowVectors;
	Flow.GenerateFlowField(Field, Reversed, {});
	TestTrue(TEXT("等距目标逆序植入后积分与方向逐格一致"),
		Costs.Num() == Field.GetNumCells() && Costs == Flow.IntegrationCost && Vectors == Flow.FlowVectors);

	// 圆心在格心，四个正交邻居都被覆盖，四个对角格同距可用。最小格号对应 (3, 3)。
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field);
	const FVector2f Center = Field.CellToWorldCenter(4, 4);
	const auto Disc = FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Center, 110.f);
	FWSFTacticalPathfinder25D Finder;
	FWSFMovementBodySpec Body;
	Body.Radius = 15.f;
	FWSFEscapePlan25D Escape;
	const auto Outcome = Finder.PlanEscapeFromShape(Field, Obstacles, Disc, Center, Body, {}, Escape);
	TestTrue(TEXT("四个等距出口按最小格号裁决"),
		Outcome == EWSFEscapeOutcome::EscapeRouteFound && Escape.Route.Goal2D == Field.CellToWorldCenter(3, 3));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

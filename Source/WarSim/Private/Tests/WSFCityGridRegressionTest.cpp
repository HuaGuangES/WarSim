// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Grid/WSFCityGrid2D.h"

namespace WSFCityGridRegression
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFCityPreviewBoundsTest,
	"WarSim.M1.SpatialRegression.CityPreviewBounds",
	WSFCityGridRegression::Flags)

bool FWSFCityPreviewBoundsTest::RunTest(const FString& Parameters)
{
	FWSFCityGrid2D Grid;
	Grid.Initialize(8, 8);
	const FIntPoint Size(1, 1);
	TestTrue(TEXT("左边界放置建筑"), Grid.PlaceBuilding(1, FIntPoint(0, 3), Size));
	TestTrue(TEXT("右下角放置建筑"), Grid.PlaceBuilding(2, FIntPoint(7, 7), Size));

	TArray<int32> Hits = { 99 };
	Grid.QueryUniqueBuildingsAroundFootprint(FIntPoint(-5, 3), Size, 0, 1, false, Hits);
	TestTrue(TEXT("左侧无交集时清空输出且不误报首列"), Hits.IsEmpty());
	Grid.QueryUniqueBuildingsAroundFootprint(FIntPoint(10, 11), Size, 0, 1, true, Hits);
	TestTrue(TEXT("右下方无交集时不误报角点"), Hits.IsEmpty());
	Grid.QueryUniqueBuildingsAroundFootprint(FIntPoint(-2, 3), FIntPoint(1, 2), 1, 1, false, Hits);
	TestTrue(TEXT("旋转后的预览恰好与首列正交相邻"), Hits.Num() == 1 && Hits[0] == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFCityGridOverflowTest,
	"WarSim.M1.SpatialRegression.CityGridOverflow",
	WSFCityGridRegression::Flags)

bool FWSFCityGridOverflowTest::RunTest(const FString& Parameters)
{
	FWSFCityGrid2D Grid;
	Grid.Initialize(8, 8);
	TestFalse(TEXT("旋转后占地终点超出整数范围时拒绝落位"),
		Grid.PlaceBuilding(1, FIntPoint(3, 1), FIntPoint(1, MAX_int32), -1));
	TestFalse(TEXT("极大锚点不能绕过边界检查"), Grid.CanPlaceBuilding(FIntPoint(0, MAX_int32), FIntPoint(1, 2)));
	TestTrue(TEXT("失败不产生占地记录"), Grid.PlacedBuildings.IsEmpty());
	if (!TestTrue(TEXT("合法落位成功"), Grid.PlaceBuilding(2, FIntPoint(2, 2), FIntPoint(2, 1))))
	{
		return false;
	}

	TArray<int32> Hits;
	Grid.QueryUniqueBuildingsAroundFootprint(FIntPoint(6, 6), FIntPoint(1, 1), 0, MAX_int32, true, Hits);
	TestTrue(TEXT("极大半径覆盖全图"), Hits.Num() == 1 && Hits[0] == 2);
	Grid.QueryUniqueBuildingsAroundFootprint(FIntPoint(MIN_int32, 2), FIntPoint(1, 1), 0, MAX_int32, true, Hits);
	TestTrue(TEXT("极小锚点外扩后仍在地图之外"), Hits.IsEmpty());

	// 网格不完整时不允许修改占地清单。恢复网格后，即使占地尺寸异常也应清理仍属于该建筑的格子。
	Grid.GridWidth = MAX_int32;
	TestFalse(TEXT("尺寸与底层格数不符时拒绝拆除"), Grid.RemoveBuilding(2));
	TestTrue(TEXT("拒绝拆除后保留占地清单"), Grid.FindPlacedBuilding(2) != nullptr);
	Grid.GridWidth = 8;
	Grid.PlacedBuildings[0].BaseSize.X = MAX_int32;
	TestTrue(TEXT("异常记录仍可拆除"), Grid.RemoveBuilding(2));
	TestEqual(TEXT("拆除后已释放占地"), Grid.GetBuildingAtCell(3, 2), INDEX_NONE);
	Grid.Initialize(65536, 65536);
	TestTrue(TEXT("总格数超过索引上限时重置为空棋盘"), !Grid.IsValidGrid() && Grid.Cells.IsEmpty());
	Grid.GridWidth = Grid.GridHeight = 65536;
	TestFalse(TEXT("外部反序列化尺寸乘积不可回绕为零"), Grid.IsValidGrid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFCityNeighborOrderTest,
	"WarSim.M1.SpatialRegression.CityNeighborOrder",
	WSFCityGridRegression::Flags)

bool FWSFCityNeighborOrderTest::RunTest(const FString& Parameters)
{
	FWSFCityGrid2D Grid;
	Grid.Initialize(24, 4);
	TArray<int32> Expected;
	// 每栋建筑跨越两行。第二行将再次遇到所有建筑，覆盖从线性查重切换到哈希判重前后的重复项。
	for (int32 X = 0; X < Grid.GridWidth; ++X)
	{
		const int32 Id = 100 - X;
		TestTrue(TEXT("按编号降序放置建筑"), Grid.PlaceBuilding(Id, FIntPoint(X, 0), FIntPoint(1, 2)));
		if (Id != 90)
		{
			Expected.Add(Id);
		}
	}
	TArray<int32> Hits;
	Grid.QueryUniqueBuildingsAroundFootprint(FIntPoint(12, 3), FIntPoint(1, 1), 0, 12, true, Hits, 90);
	TestTrue(TEXT("跨行去重保留首次扫描顺序，并排除被忽略建筑"), Hits == Expected);
	return true;
}

#endif

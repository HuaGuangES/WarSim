// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFObstacleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include <limits>

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFObstacleBatchTest, "WarSim.M1.Spatial.ObstacleBatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFObstacleBatchTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(25, 17);
	// 形状显示修订号与导航几何修订号分开，纯地形起伏不会误报为整图障碍变化。
	{
		FWSFObstacleField25D Probe;
		Probe.RebuildFromField(Field);
		const uint64 Initial = Probe.GetShapeRevision();
		auto Shape = FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Field.CellToWorldCenter(5, 5), 24.f);
		Shape.GroundHeightCm = 140.f;
		const auto Id = Probe.AddObstacle(Field, Shape);
		const uint64 Added = Probe.GetShapeRevision();
		Field.GetCellMutable(18, 9).BaseHeight = 64.f;
		Probe.RebuildFromField(Field);
		TestTrue(TEXT("远端坡度变化保留形状显示缓存"), Added != Initial && Probe.GetShapeRevision() == Added);
		Field.GetCellMutable(5, 5).BaseHeight = 30.f;
		Probe.RebuildFromField(Field);
		TestTrue(TEXT("贴地障碍实际升降使显示缓存失效"), Probe.GetShapeRevision() != Added);
		Shape.bHasOwnVisual = true;
		Probe.UpdateObstacle(Field, Id, Shape);
		const uint64 OwnVisual = Probe.GetShapeRevision();
		Field.GetCellMutable(5, 5).BaseHeight = 0.f;
		Field.GetCellMutable(18, 9).BaseHeight = 0.f;
		Probe.RebuildFromField(Field);
		TestTrue(TEXT("自带模型的升降不影响地面路障着色"), Probe.GetShapeRevision() == OwnVisual);
		Probe.Reset();
		TestTrue(TEXT("重置使旧障碍缓存失效"), Probe.GetShapeRevision() != OwnVisual);
	}
	FWSFObstacleField25D Batch, Single;
	Batch.RebuildFromField(Field);
	Single.RebuildFromField(Field);
	auto Hash = [](const FWSFObstacleField25D& Obstacles)
	{
		FWSFChecksum Sum;
		Obstacles.AppendChecksum(Sum);
		return Sum.Finalize();
	};
	auto Check = [this, &Hash, &Batch, &Single](const TCHAR* Message)
	{
		return TestTrue(Message, Hash(Batch) == Hash(Single)
			&& Batch.GetClearanceGeometryHash() == Single.GetClearanceGeometryHash()
			&& Batch.GetGeometryRevision() == Single.GetGeometryRevision());
	};

	TArray<FWSFObstacleShape25D> Shapes;
	for (int32 I = 0; I < 8; ++I)
	{
		const FVector2f XY = Field.CellToWorldCenter(4 + I, 5);
		auto& Shape = Shapes.Add_GetRef(I & 1
			? FWSFObstacleShape25D::MakeGroundRelativeBox(Field, XY, {15.f, 25.f}, .6f)
			: FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, XY, 15.f));
		Shape.bEnabled = I != 5;
		if (I == 2) { Shape.GroundHeightCm = 180.f; }
	}

	TArray<FWSFObstacleId> Handles;
	TArray<FWSFObstacleId> Reference;
	for (const auto& Shape : Shapes) { Reference.Add(Single.AddObstacle(Field, Shape)); }
	if (!TestTrue(TEXT("批量分配保留全部句柄"), Batch.AddObstacles(Field, Shapes, Handles)
		&& Handles == Reference)) { return false; }
	Check(TEXT("首次批量添加与逐个添加一致"));
	const TArray<FWSFObstacleId> Removed{ Handles[6], Handles[1], Handles[6], {} };
	for (const auto Id : Removed) { Single.RemoveObstacle(Field, Id); }
	TestEqual(TEXT("重复或失效句柄不重复释放"), Batch.RemoveObstacles(Field, Removed), 2);
	Check(TEXT("保序批量释放不改变世代与指纹"));

	auto Invalid = Shapes;
	Invalid.Last().TopZ = std::numeric_limits<float>::infinity();
	TestTrue(TEXT("最后一项无效也不写入前面的形状"), !Batch.AddObstacles(Field, Invalid, Handles) && Handles.IsEmpty());
	TestFalse(TEXT("网格未初始化时拒绝批量添加"), Batch.AddObstacles({}, Shapes, Handles));
	TestTrue(TEXT("空批次无副作用"), Batch.AddObstacles(Field, {}, Handles) && Handles.IsEmpty());
	Check(TEXT("失败后障碍、版本、缓存与指纹都未改变"));
	Reference.Reset();
	for (const auto& Shape : Shapes) { Reference.Add(Single.AddObstacle(Field, Shape)); }
	if (!TestTrue(TEXT("复用空闲槽位与逐个插入一致"), Batch.AddObstacles(Field, Shapes, Handles)
		&& Handles == Reference)) { return false; }
	Check(TEXT("复用槽位后批量与逐个添加一致"));

	Field.GetCellMutable(6, 5).BaseHeight = 35.f;
	Field.GetCellMutable(7, 5).BaseHeight = 35.f;
	Batch.RebuildFromField(Field);
	Single.RebuildFromField(Field);
	const auto* Anchor = Batch.FindObstacle(Handles[2]);
	const auto* Fixed = Batch.FindObstacle(Handles[3]);
	TestTrue(TEXT("跟随地表的形状同步升高，固定形状保留原始高度"), Anchor && Fixed
		&& Anchor->BottomZ == 35.f && Anchor->TopZ == 215.f && Fixed->BottomZ == 0.f);
	Check(TEXT("重建后两条路径的缓存仍然一致"));

	// 128² 目标场上旧箱体恰好占满 8388608 条桶引用，再加一个小柱就必须拒绝整批。
	FWSFBattleField25D Small, Large;
	Small.Initialize(4, 4);
	Large.Initialize(128, 128);
	FWSFObstacleField25D Resized;
	Shapes.Init(FWSFObstacleShape25D::MakeGroundRelativeBox(Small, {6400.f, 6400.f}, {6500.f, 6500.f}), 512);
	if (!TestTrue(TEXT("小场可以容纳旧箱体"), Resized.AddObstacles(Small, Shapes, Handles)
		&& Handles.Num() == Shapes.Num())) { return false; }
	const auto First = Handles[0];
	const auto OldHash = Hash(Resized);
	const auto OldClearance = Resized.GetClearanceGeometryHash();
	Shapes.Reset();
	Shapes.Add(FWSFObstacleShape25D::MakeGroundRelativeCircle(Large, {50.f, 50.f}, 10.f));
	TestTrue(TEXT("目标场须重算存量覆盖，容量不足时原场不变"), !Resized.AddObstacles(Large, Shapes, Handles)
		&& Handles.IsEmpty() && Resized.IsSynchronizedWithField(Small) && Resized.FindObstacle(First)
		&& Hash(Resized) == OldHash && Resized.GetClearanceGeometryHash() == OldClearance);
	Large.Origin2D = {30000.f, 30000.f};
	Shapes[0].Center2D = Large.CellToWorldCenter(0, 0);
	TestTrue(TEXT("旧形状移到场外后不占桶容量"), Resized.AddObstacles(Large, Shapes, Handles)
		&& Resized.IsSynchronizedWithField(Large) && Resized.FindObstacle(First));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFObstacleBulkReleaseTest, "WarSim.M1.Spatial.ObstacleBulkRelease",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFObstacleBulkReleaseTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(4, 4);
	const auto Shape = FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, {50.f, 50.f}, 10.f);
	for (const int32 Count : {1024, 8192, 65536})
	{
		FWSFObstacleField25D Obstacles;
		TArray<FWSFObstacleShape25D> Shapes;
		Shapes.Init(Shape, Count);
		TArray<FWSFObstacleId> Handles;
		if (!TestTrue(TEXT("建立批量破障样本"), Obstacles.AddObstacles(Field, Shapes, Handles)
			&& Handles.Num() == Count)) { return false; }
		// 首槽已被替换，尾槽被重复点名。其余按实际破障的槽位升序提交。
		Obstacles.RemoveObstacle(Field, Handles[0]);
		const auto Replacement = Obstacles.AddObstacle(Field, Shape);
		const auto Revision = Obstacles.GetGeometryRevision();
		const auto Last = Handles.Last();
		Handles.Add(Last);
		Handles.AddDefaulted();
		TestTrue(TEXT("批量移除跳过旧世代、重复和无效句柄"), Obstacles.RemoveObstacles(Field, Handles) == Count - 1
			&& Obstacles.GetNumObstacles() == 1 && Obstacles.FindObstacle(Replacement) && !Obstacles.FindObstacle(Last)
			&& Obstacles.GetGeometryRevision() == Revision + Count - 1);
		TestEqual(TEXT("重复提交不再回收"), Obstacles.RemoveObstacles(Field, Handles), 0);
		Shapes.Pop(EAllowShrinking::No);
		TArray<FWSFObstacleId> Reused;
		if (!TestTrue(TEXT("空闲槽位全部复用"), Obstacles.AddObstacles(Field, Shapes, Reused)
			&& Reused.Num() == Count - 1)) { return false; }
		for (int32 I = 0; I < Reused.Num(); ++I)
		{
			if (Reused[I].Value != I + 1 || Reused[I].Generation != Handles[I + 1].Generation + 1)
			{
				AddError(FString::Printf(TEXT("批量回收后的第 %d 个复用句柄槽位或世代错误"), I));
				return false;
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFObstacleGroundQueryTest, "WarSim.M1.Spatial.ObstacleGroundQuery",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFObstacleGroundQueryTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(9, 9);
	for (auto& Cell : Field.Cells) { Cell.BaseHeight = 500.f; }
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field);
	FWSFObstacleShape25D Shape;
	Shape.Center2D = Field.CellToWorldCenter(4, 4);
	Shape.GroundHeightCm = 250.f;
	Shape.bHasOwnVisual = true;
	FWSFTacticalPathfinder25D Finder;
	FWSFMovementBodySpec Body;
	Body.Radius = 15.f;
	FWSFEscapePlan25D Plan;
	TestFalse(TEXT("圆盘预检直接接受尚未贴地的输入"), Obstacles.IsFree(Field, Shape.Center2D, Body, &Shape));
	TestFalse(TEXT("走廊两端可用但中段经过贴地形状"), Obstacles.IsCorridorClear(Field,
		Field.CellToWorldCenter(2, 4), Field.CellToWorldCenter(6, 4), Body, &Shape));
	const auto Outcome = Finder.PlanEscapeFromShape(Field, Obstacles, Shape, Shape.Center2D, Body, {}, Plan);
	Obstacles.AddObstacle(Field, Shape);
	TestTrue(TEXT("直接规划也使用贴地后的实际高度"), Outcome == EWSFEscapeOutcome::EscapeRouteFound
		&& Obstacles.IsFree(Field, Plan.Route.Goal2D, Body) && !Obstacles.IsFree(Field, Shape.Center2D, Body));
	const uint8 Mask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement);
	auto CheckVisual = [&](bool bOther)
	{
		TestTrue(TEXT("过滤独立外观只影响表现，保留同格其他阻挡"),
			Obstacles.IsCellCenterBlockedByShapes(Field, 4, 4, 0.f, 0.f, 180.f, Mask)
			&& Obstacles.IsCellCenterBlockedByShapes(Field, 4, 4, 0.f, 0.f, 180.f, Mask, true) == bOther);
	};
	CheckVisual(false);
	// 不同步网格尺寸时查询回退有序遍历，过滤条件也须相同。
	Obstacles.RebuildFromField({});
	CheckVisual(false);
	Shape.bHasOwnVisual = false;
	Obstacles.AddObstacle(Field, Shape);
	CheckVisual(true);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT
#endif

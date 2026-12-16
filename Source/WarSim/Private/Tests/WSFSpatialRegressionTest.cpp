// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFObstacleField25D.h"
#include "Navigation/WSFFlowField25D.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "WSFGridDimensions.h"

namespace WSFSpatialRegression
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFGridDimensionsRegressionTest,
	"WarSim.M1.SpatialRegression.GridDimensions",
	WSFSpatialRegression::Flags)

bool FWSFGridDimensionsRegressionTest::RunTest(const FString& Parameters)
{
	// 临界值只验证算术，不实际申请数十亿个格子。最后一种尺寸的原始格数合法，但外扩前缀和会溢出。
	TestEqual(TEXT("线性索引允许的最大格数"), WSFGridDimensions::CheckedCellCount(MAX_int32, 1), MAX_int32);
	TestEqual(TEXT("负负相乘也不能产生有效网格"), WSFGridDimensions::CheckedCellCount(-2, -3), 0);
	TestEqual(TEXT("前缀和预留边界也必须可索引"), WSFGridDimensions::CheckedBattleCellCount(46340, 46340), 0);

	FWSFSpatialHash2D Hash;
	Hash.Initialize(FVector2f::ZeroVector, 100.0f, 2, 2);
	const TArray<FVector2f> Points = { FVector2f(50.0f, 50.0f), FVector2f(150.0f, 150.0f) };
	const TArray<float> Radii = { 30.0f, 120.0f };
	Hash.RebuildWithRadii(Points, Radii);
	TestEqual(TEXT("初始巨型层包含一个圆盘"), Hash.GetLargeTierAgentCount(), 1);
	// 65536 的平方在 32 位下会回绕为零，旧逻辑可能把空桶数组判为已初始化。
	Hash.Initialize(FVector2f::ZeroVector, 100.0f, 65536, 65536);
	TestFalse(TEXT("溢出后哈希无效"), Hash.IsInitialized());
	TestEqual(TEXT("不保留旧单位数"), Hash.GetIndexedAgentCount(), 0);
	TestEqual(TEXT("不保留旧巨型层"), Hash.GetLargeTierAgentCount(), 0);
	Hash.Initialize(FVector2f::ZeroVector, 100.0f, 2, 2);
	Hash.RebuildWithRadii(Points, Radii);
	TArray<int32> Hits;
	Hash.QueryOverlappingDiscs(Points[0], Radii[0], Points, Radii, Hits);
	TestEqual(TEXT("重新初始化后两层查询恢复"), Hits.Num(), 2);

	FWSFBattleField25D Field;
	Field.Initialize(65536, 65536);
	TestFalse(TEXT("战场拒绝溢出尺寸"), Field.IsValidGrid());
	Field.Initialize(1, 1);
	Field.GridWidth = MAX_int32;
	Field.GridHeight = MAX_int32;
	TestFalse(TEXT("读档尺寸回绕为一格时仍拒绝"), Field.IsValidGrid());
	FWSFFlowField25D Flow;
	FWSFTacticalPathfinder25D Pathfinder;
	Flow.ReserveForGrid(MAX_int32, 2);
	Pathfinder.ReserveForGrid(MAX_int32, 2);
	Field.Initialize(2, 2);
	const TArray<FIntPoint> Goals = { FIntPoint(1, 1) };
	Flow.GenerateFlowField(Field, Goals, {});
	TestTrue(TEXT("非法预分配不妨碍后续有效流场生成"), Flow.IsCellReachable(0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFClearanceCacheRegressionTest,
	"WarSim.M1.SpatialRegression.ClearanceCache",
	WSFSpatialRegression::Flags)

bool FWSFClearanceCacheRegressionTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(7, 3);
	const FVector2f Start = Field.CellToWorldCenter(0, 1);
	const FVector2f Goal = Field.CellToWorldCenter(6, 1);
	const FVector2f Center = Field.CellToWorldCenter(3, 1);
	const auto FullWall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Center, FVector2f(15.0f, 150.0f));
	const auto ShortWall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Center, FVector2f(15.0f, 30.0f));

	// 两个障碍场具有相同尺寸和版本号，直线均被挡住，迫使查询进入净空缓存。
	FWSFObstacleField25D Closed;
	FWSFObstacleField25D Open;
	Closed.RebuildFromField(Field);
	Open.RebuildFromField(Field);
	Closed.AddObstacle(Field, FullWall);
	Open.AddObstacle(Field, ShortWall);
	TestEqual(TEXT("两个场景的局部版本相同"), Closed.GetGeometryRevision(), Open.GetGeometryRevision());

	FWSFTacticalPathParams Params;
	Params.BodySpec.Radius = 10.0f;
	FWSFTacticalPathfinder25D Pathfinder;
	FWSFTacticalPathfinder25D Fresh;
	FWSFTacticalRoute25D Route;
	FWSFTacticalRoute25D Reference;
	TestTrue(TEXT("独立寻路器能绕过短墙"), Fresh.PlanRoute(Field, Open, Start, Goal, Params, Reference));
	TestFalse(TEXT("整列封锁时无路"), Pathfinder.PlanRoute(Field, Closed, Start, Goal, Params, Route));
	TestTrue(TEXT("同版本换场后能绕过短墙"), Pathfinder.PlanRoute(Field, Open, Start, Goal, Params, Route));
	TestTrue(TEXT("冷热缓存路径完全一致"), Route.Waypoints == Reference.Waypoints && Route.TotalCost == Reference.TotalCost);

	// 同一地址和版本号也可能属于不同内容。先缓存封路结果，再原地重建。
	Pathfinder.Reset();
	Pathfinder.PlanRoute(Field, Closed, Start, Goal, Params, Route);
	Closed.Reset();
	Closed.RebuildFromField(Field);
	const FWSFObstacleId WallId = Closed.AddObstacle(Field, ShortWall);
	TestTrue(TEXT("原地重建后旧净空失效"), Pathfinder.PlanRoute(Field, Closed, Start, Goal, Params, Route));

	// 从同一快照复制后分别修改，两份状态的版本仍相同，但几何内容已经分叉。
	FWSFObstacleField25D Copy = Closed;
	Closed.UpdateObstacle(Field, WallId, FullWall);
	const auto NarrowWall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Center, FVector2f(15.0f, 90.0f));
	Copy.UpdateObstacle(Field, WallId, NarrowWall);
	TestFalse(TEXT("修改原场后封路"), Pathfinder.PlanRoute(Field, Closed, Start, Goal, Params, Route));
	Params.BodySpec.Radius = 10.001f;
	TestFalse(TEXT("半径稍大时两个侧道都被占用"), Pathfinder.PlanRoute(Field, Copy, Start, Goal, Params, Route));
	Params.BodySpec.Radius = 10.0f;
	TestTrue(TEXT("副本的相切侧道可通行"), Pathfinder.PlanRoute(Field, Copy, Start, Goal, Params, Route));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFFlowSteeringRegressionTest,
	"WarSim.M1.SpatialRegression.FlowSteering",
	WSFSpatialRegression::Flags)

bool FWSFFlowSteeringRegressionTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(2, 2);
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field);
	FWSFFlowFieldCostParams Params;
	Params.ObstacleField = &Obstacles;
	FWSFFlowField25D Flow;
	FIntPoint Goal(1, 1);
	const FVector2f Start = Field.CellToWorldCenter(0, 0);
	const FVector2f Diagonal(0.70710678f, 0.70710678f);
	Flow.GenerateFlowField(Field, TConstArrayView<FIntPoint>(&Goal, 1), Params);
	TestTrue(TEXT("开阔地保留对角方向"), Flow.GetCellFlowVector(0, 0).Equals(Diagonal, 0.001f));

	// 两条正交路线代价相同，中心差分恰好指向四格交点的障碍。
	Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, FVector2f(100.0f, 100.0f), 20.0f));
	Flow.GenerateFlowField(Field, TConstArrayView<FIntPoint>(&Goal, 1), Params);
	TestEqual(TEXT("对角受阻时需两次正交移动"), Flow.GetCellIntegrationCost(0, 0), 2.0f);
	TestTrue(TEXT("同分时选定首个合法正交方向"), Flow.SampleFlowVector(Field, Start).Equals(FVector2f(1.0f, 0.0f), 0.001f));

	// 三列平地的合成梯度斜率约为 0.414，细障碍只与合成方向相交，八邻域的边均合法。
	Field.Initialize(3, 2);
	Goal = FIntPoint(2, 1);
	Obstacles.Reset();
	Obstacles.RebuildFromField(Field);
	Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, FVector2f(100.0f, 70.71f), 5.0f));
	Flow.GenerateFlowField(Field, TConstArrayView<FIntPoint>(&Goal, 1), Params);
	const FVector2f Direction = Flow.SampleFlowVector(Field, Start);
	FWSFMovementBodySpec Probe;
	Probe.Radius = Params.ObstacleProbeRadius;
	TestTrue(TEXT("合成方向遇阻后仍有合法引导"), Direction.X > 0.0f
		&& Obstacles.IsCorridorClear(Field, Start, Start + Direction * Field.CellSize, Probe));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFInteractionPrefixRegressionTest,
	"WarSim.M1.SpatialRegression.InteractionPrefix",
	WSFSpatialRegression::Flags)

bool FWSFInteractionPrefixRegressionTest::RunTest(const FString& Parameters)
{
	// 查询矩形完全处于内格，外边界屏障不能掩盖前缀和漏记的通道。
	FWSFBattleField25D Field;
	Field.Initialize(5, 5);
	const FVector2f A = Field.CellToWorldCenter(1, 2);
	const FVector2f B = Field.CellToWorldCenter(3, 2);
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field);
	for (const auto Layer : { EWSFObstacleCollisionLayer::Vision, EWSFObstacleCollisionLayer::Projectile })
	{
		const uint8 Mask = WSFToObstacleMask(Layer);
		const auto Shape = FWSFObstacleShape25D::MakeGroundRelativeCircle(
			Field, Field.CellToWorldCenter(2, 2), 20.0f, 0.0f, 300.0f, Mask);
		const FWSFObstacleId Id = Obstacles.AddObstacle(Field, Shape);
		TestFalse(TEXT("对应通道应受阻"), Obstacles.CanInteractLocally(Field, A, B, 180.0f, Mask));
		TestTrue(TEXT("其他通道仍应放行"), Obstacles.CanInteractLocally(Field, A, B));
		Obstacles.RemoveObstacle(Field, Id);
		TestTrue(TEXT("移除后恢复通行"), Obstacles.CanInteractLocally(Field, A, B, 180.0f, Mask));
	}

	// 默认不登记低于 25cm 的坡边，查询上限只有 10cm 时仍要检查真实高差。
	Field.GetCellMutable(2, 2).BaseHeight = 20.0f;
	Obstacles.RebuildFromField(Field);
	TestFalse(TEXT("严格高差上限不被空前缀绕过"),
		Obstacles.CanInteractLocally(Field, A, B, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement), 10.0f));
	return true;
}

#endif

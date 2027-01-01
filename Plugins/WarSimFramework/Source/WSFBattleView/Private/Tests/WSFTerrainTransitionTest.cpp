// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFTerrainTransitionTests
{
	static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	static FWSFTerrainView Down(float PixelsPerCm)
	{
		return FWSFTerrainView::Orthographic(FVector(0., 0., -1.), 1.f / PixelsPerCm);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainTransitionTest, "WarSim.M2.BattleView.TerrainLOD.Transition",
	WSFTerrainTransitionTests::Flags)

bool FWSFTerrainTransitionTest::RunTest(const FString&)
{
	using namespace WSFTerrainTransitionTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();

	// 首尾半格合并后共 64 个区间。L2 跳过第 16 列的山脊，仍保留第 17 列。
	// L3 连第 17 列也跳过。两个档的误差分别为 100 和 110 cm，按原始误差直接渐变会在
	// 从 L1 切入 L2 的同一帧把第 17 列压到 L3 的 0 cm，导致紧邻山脊的地表突然跳低 20 cm。
	FWSFBattleField25D Source;
	Source.Initialize(63, 63, 100.f, FVector2f::ZeroVector);
	for (int32 Y = 0; Y < Source.GridHeight; ++Y)
	{
		Source.GetCellMutable(16, Y).BaseHeight = 110.f;
		Source.GetCellMutable(17, Y).BaseHeight = 20.f;
	}
	const FVector2f Ridge = Source.CellToWorldCenter(16, 16);
	const FVector2f Shoulder = Source.CellToWorldCenter(17, 16);
	FWSFBattleInitContext Init;
	Init.Environment.FixedTimeOfDayNormalized = .5f;
	Init.LeftSideFactionId = FWSFFactionId(1);
	Init.RightSideFactionId = FWSFFactionId(2);
	Init.ParticipatingSquads.Add({ FWSFSquadId(1), Init.LeftSideFactionId, TEXT("Infantry"), 1, Ridge, 0.f });
	Init.ParticipatingSquads.Add({ FWSFSquadId(2), Init.RightSideFactionId, TEXT("Infantry"), 1,
		Source.CellToWorldCenter(46, 16), 180.f });
	TMap<FName, FWSFTroopTableRow> Troops;
	Troops.Add(TEXT("Infantry"), FWSFTroopTableRow{});
	if (!TestTrue(TEXT("两军部署，观察者站在山脊格心"), Battle && Battle->StartNewBattleSession(Init, Source, Troops, {})))
	{
		return false;
	}
	const auto& Field = Battle->GetSimulation().GetBattleField();
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Crowd = World->SpawnActor<AWSFBattleCrowdRendererActor>();
	const FVector Eye(3150., 3150., 10000.);
	Terrain->SetTerrainLayers({});
	Terrain->UpdatePreviewView(Field, {}, Eye, Down(.045f));
	Terrain->DispatchBeginPlay();
	Crowd->DispatchBeginPlay();
	Crowd->BindDisplayGround(Terrain);
	const auto Initial = Terrain->GetTerrainRenderStats();

	auto CheckFoot = [&]()
	{
		Crowd->Tick(.01f);
		FTransform Body;
		if (!TestTrue(TEXT("左军有步兵实例"), Crowd->LeftInfantryISM && Crowd->LeftInfantryISM->GetInstanceTransform(0, Body)))
		{
			return false;
		}
		const FVector P = Body.GetLocation();
		const double FootZ = P.Z - 50. * Body.GetScale3D().Z;
		return TestTrue(TEXT("镜头过渡时步兵根部跟随可见三角面，逻辑高度保持不变"),
			FVector2f(P.X, P.Y).Equals(Ridge, .01f)
			&& FMath::IsNearlyEqual(FootZ, double(Terrain->SampleDisplayGround(Field, Ridge)), .01)
			&& Field.SampleGroundHeight(Ridge) == 110.f);
	};
	auto Move = [&](float Scale, uint8 ExpectedLevel)
	{
		// 临时世界没有玩家视口。沿用传入的正交参数，通过战斗地形正常刷新入口发布变化。
		Terrain->UpdatePreviewView(Field, {}, Eye, Down(Scale));
		Terrain->Tick(.25f);
		const auto Levels = Terrain->GetDisplayLODLevels();
		return TestTrue(TEXT("镜头按预期落在指定档位"), Levels.Num() == 1 && Levels[0] == ExpectedLevel) && CheckFoot();
	};

	if (!TestTrue(TEXT("近侧端点保留山脊"), Terrain->SampleDisplayGround(Field, Ridge) == 110.f) || !CheckFoot())
	{
		return false;
	}
	if (!Move(.028f, 1)) { return false; }
	const float High = Terrain->SampleDisplayGround(Field, Ridge);
	if (!Move(.025f, 1)) { return false; }
	const float Low = Terrain->SampleDisplayGround(Field, Ridge);
	if (!Move(.0171f, 1)) { return false; }
	const float Before = Terrain->SampleDisplayGround(Field, Shoulder);
	const float Merged = Terrain->SampleDisplayGround(Field, Ridge);
	if (!Move(.0169f, 2)) { return false; }
	TestTrue(TEXT("远侧端点为相邻两个格心高度的均值，肩部仍保留 20 cm"),
		FMath::IsNearlyEqual(Terrain->SampleDisplayGround(Field, Ridge), 10.f, .01f)
		&& FMath::IsNearlyEqual(Terrain->SampleDisplayGround(Field, Shoulder), 20.f, .01f));
	if (Initial.bGPU)
	{
		TestTrue(TEXT("同一档内有连续过渡，切换时没有提前折向下一档"),
			110.f > High && High > Low && Low > 10.f && FMath::IsNearlyEqual(Merged, 10.f, .01f)
			&& FMath::IsNearlyEqual(Before, 20.f, .01f));
		const auto& Final = Terrain->GetTerrainRenderStats();
		TestTrue(TEXT("纯镜头更新仅切换拓扑和过渡参数，不重传高度或重建场景代理"),
			Final.MorphChanges > Initial.MorphChanges && Final.TopologyChanges == Initial.TopologyChanges + 1
			&& Final.HeightBytes == Initial.HeightBytes && Final.ProxyRebuilds == Initial.ProxyRebuilds);
	}
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainOffscreenTest, "WarSim.M2.BattleView.TerrainLOD.Offscreen",
	WSFTerrainTransitionTests::Flags)

bool FWSFTerrainOffscreenTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(320, 11, 100.f, FVector2f::ZeroVector);
	const auto View = FWSFTerrainView::Orthographic(FVector(0., 0., -1.), 5.f, FIntPoint(320, 240));
	auto Pan = [&](double X) { Terrain->UpdatePreviewView(Field, {}, FVector(X, 550., 4000.), View); };
	Pan(3200.);
	Terrain->PreviewField(Field, {});
	auto Levels = [&]() { return Terrain->GetDisplayLODLevels(); };
	if (!TestTrue(TEXT("单行五块按视野从近到远保留精度"), Levels().Num() == 5 && Levels()[0] == 0
		&& Levels()[4] == 4)) { return false; }
	const auto Initial = Terrain->GetTerrainRenderStats();
	// 两步均小于半块。第 0 块刚刚离开缓冲范围，第 2 块进入预测视野。
	Pan(6000.);
	Pan(8700.);
	const auto Moving = Terrain->GetTerrainRenderStats();
	TestTrue(TEXT("移动时保留刚出屏的块并预取前方，镜头本身不上传纹理或光追顶点"),
		Moving.Deferred > 0 && Moving.Predicted > 0 && Levels()[0] == 0 && Levels()[2] == 0
		&& Moving.HeightBytes == Initial.HeightBytes && Moving.AttributeBytes == Initial.AttributeBytes
		&& Moving.RayUpdates == Initial.RayUpdates);

	// 修改最后一块所有档位都会经过的格心，仍在视野之外时就必须可以贴地。
	Field.GetCellMutable(279, 7).BaseHeight = 35.f;
	const FIntRect Dirty(279, 7, 280, 8);
	Terrain->PreviewField(Field, {}, &Dirty);
	const auto Edited = Terrain->GetTerrainRenderStats();
	const auto Point = Field.CellToWorldCenter(279, 7);
	TestTrue(TEXT("视野外形变立即生效，至多提交一个格心"),
		Terrain->SampleDisplayGround(Field, Point) == 35.f
		&& Edited.HeightBytes == Moving.HeightBytes + (Edited.bGPU ? sizeof(float) : 0));
	Pan(27950.);
	const auto Landed = Terrain->GetTerrainRenderStats();
	TestTrue(TEXT("瞬移丢弃旧预测并恢复近景，无须再传形变数据"),
		!Landed.Deferred && !Landed.Predicted && Levels()[4] == 0 && Levels()[0] == 4
		&& Landed.HeightBytes == Edited.HeightBytes && Landed.RayUpdates == Edited.RayUpdates
		&& Terrain->SampleDisplayGround(Field, Point) == 35.f);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainUploadLifecycleTest, "WarSim.M2.BattleView.TerrainLOD.UploadLifecycle",
	WSFTerrainTransitionTests::Flags)

bool FWSFTerrainUploadLifecycleTest::RunTest(const FString&)
{
	using namespace WSFTerrainTransitionTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(77, 11, 100.f, FVector2f(-900.f, 250.f));
	Terrain->SetTerrainLayers({});
	Terrain->UpdatePreviewView(Field, {}, FVector(2500., 750., 1500.), Down(.25f));
	Terrain->PreviewField(Field, {});
	const auto Initial = Terrain->GetTerrainRenderStats();

	// 位于两块共有边上的格心会使双方重算法线与顶点，但高度缓存中仍只占一个浮点数。
	const FIntRect Dirty(63, 4, 64, 5);
	const FVector2f Point = Field.CellToWorldCenter(63, 4);
	Field.GetCellMutable(63, 4).BaseHeight = 30.f;
	Terrain->PreviewField(Field, {}, &Dirty);
	const auto Updated = Terrain->GetTerrainRenderStats();
	TestTrue(TEXT("共同格心的局部形变改变地面，不触发换档"),
		Terrain->SampleDisplayGround(Field, Point) == 30.f && Updated.TopologyChanges == Initial.TopologyChanges);
	const uint64 WholeBytes = uint64(Field.GetNumCells()) * sizeof(float);
	if (Initial.bGPU)
	{
		TestTrue(TEXT("首帧上传全图，接缝上一个格心只上传一次，两个代理均原地更新"),
			Initial.HeightBytes == WholeBytes && Updated.HeightBytes == Initial.HeightBytes + sizeof(float)
			&& (Updated.RayUpdates == Initial.RayUpdates || Updated.RayUpdates == Initial.RayUpdates + 2)
			&& Updated.ProxyRebuilds == Initial.ProxyRebuilds);
	}

	// 连续切换新旧图，不在中间等待渲染线程。旧图显示保留原始残差，新图能独立重建高度缓存。
	FWSFTerrainLayers Legacy;
	Legacy.DetailWidth = Legacy.DetailHeight = 1;
	Legacy.DetailLimitCm = 9.f;
	Legacy.DetailCm = { 9.f };
	Terrain->SetTerrainLayers(Legacy);
	Terrain->PreviewField(Field, {});
	const auto WithDetail = Terrain->GetTerrainRenderStats();
	TestTrue(TEXT("同一渲染路径兼容旧图残差，不改写逻辑格心"),
		WithDetail.bGPU == Initial.bGPU && WithDetail.ProxyRebuilds == Initial.ProxyRebuilds
		&& Terrain->SampleDisplayGround(Field, Point) == 39.f && Field.SampleGroundHeight(Point) == 30.f);
	Field.GetCellMutable(63, 4).BaseHeight = 17.f;
	Terrain->SetTerrainLayers({});
	Terrain->PreviewField(Field, {});
	const auto& Restored = Terrain->GetTerrainRenderStats();
	TestTrue(TEXT("新图恢复当前格心，不复用旧图的视觉残差或先前高度"),
		Restored.bGPU == Initial.bGPU && Terrain->SampleDisplayGround(Field, Point) == 17.f
		&& (!Initial.bGPU || Restored.HeightBytes == WithDetail.HeightBytes + WholeBytes));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBattleUploadTest, "WarSim.M2.BattleView.TerrainLOD.BattleUpload",
	WSFTerrainTransitionTests::Flags)

bool FWSFTerrainBattleUploadTest::RunTest(const FString&)
{
	using namespace WSFTerrainTransitionTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleField25D Source;
	Source.Initialize(193, 9, 100.f, FVector2f::ZeroVector);
	if (!TestTrue(TEXT("创建平地战局"), Battle && Battle->StartNewBattleSession({}, Source, {}, {}))) { return false; }
	auto& Sim = Battle->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	const FVector Eye(9600., 450., 1500.);
	Terrain->SetTerrainLayers({});
	Terrain->UpdatePreviewView(Field, {}, Eye, Down(.25f));
	Terrain->DispatchBeginPlay();
	const auto Initial = Terrain->GetTerrainRenderStats();
	const auto* Collision = Terrain->GetGroundMeshComponent();
	const int32 FlatFaces = Collision->GetMesh()->TriangleCount();
	const FVector2f A = Field.CellToWorldCenter(8, 4);
	const FVector2f B = Field.CellToWorldCenter(180, 4);
	const int32 Pool = Field.GetCellIndex(82, 4);
	auto CheckUpload = [&](int32 TotalCells)
	{
		const auto& Stats = Terrain->GetTerrainRenderStats();
		return !Initial.bGPU || (Stats.bGPU && Stats.ProxyRebuilds == Initial.ProxyRebuilds
			&& Stats.HeightBytes == Initial.HeightBytes + uint64(TotalCells) * sizeof(float));
	};

	// 两个突起分别落在鞍点细分阈值的两侧，确保确实走过碰撞拓扑保持和重建两个分支。
	Sim.DeformTerrainCircle(A, 90.f, 30.f);
	Terrain->Tick(.25f);
	TestTrue(TEXT("30 cm 形变不改变碰撞拓扑，只上传一个格心"),
		Collision->GetMesh()->TriangleCount() == FlatFaces && Terrain->SampleDisplayGround(Field, A) == 30.f && CheckUpload(1));
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 10.f);
	Sim.DeformTerrainCircle(B, 90.f, 50.f);
	Terrain->Tick(.25f);
	TestTrue(TEXT("50 cm 形变重建碰撞拓扑，仍只新增一个格心上传，临近水网正常显示"),
		Collision->GetMesh()->TriangleCount() > FlatFaces && Terrain->SampleDisplayGround(Field, B) == 50.f
		&& Terrain->SampleDisplayGround(Field, A) == 30.f && Terrain->GetWaterMeshComponent()->IsVisible() && CheckUpload(2));

	Terrain->UpdatePreviewView(Field, {}, Eye, Down(.005f));
	Terrain->Tick(.25f);
	auto Levels = [&]() { return Terrain->GetDisplayLODLevels(); };
	if (!TestTrue(TEXT("远景保护湿格所在分块，镜头不重传高度"), Levels().Num() >= 3 && Levels()[1] <= 1 && CheckUpload(2)))
	{
		return false;
	}
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 0.f);
	Sim.DeformTerrainCircle(A, 90.f, -30.f);
	Sim.DeformTerrainCircle(B, 90.f, -50.f);
	Terrain->Tick(.25f);
	TestTrue(TEXT("相距 172 格的两处形变分开提交，最后一格退水时解除岸线保护"),
		Collision->GetMesh()->TriangleCount() == FlatFaces && !Terrain->GetWaterMeshComponent()->IsVisible()
		&& Levels()[1] == 4 && Terrain->SampleDisplayGround(Field, A) == 0.f
		&& Terrain->SampleDisplayGround(Field, B) == 0.f && CheckUpload(4));
	return !HasAnyErrors();
}

#endif

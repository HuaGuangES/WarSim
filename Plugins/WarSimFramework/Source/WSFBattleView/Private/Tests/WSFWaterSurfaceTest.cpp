// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/ScopeExit.h"
#include "RHI.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFWaterBlockComponent.h"
#include "Terrain/WSFWaterGPU.h"
#include "Terrain/WSFWaterSource.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "WSFBattleWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterSurfaceTest, "WarSim.M2.BattleView.WaterSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterSurfaceTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Water = Terrain->GetWaterSurfaceComponent();
	auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	FWSFBattleField25D Field;
	Field.Initialize(256, 129, 200.f, FVector2f(-6000.f, 2400.f));
	TArray<float> Depth;
	Depth.Init(1.f, Field.GetNumCells());
	if (!TestTrue(TEXT("薄水不建网"), Water->Update(Field, Depth, Material) && !Water->GetBlockCount())) { return false; }

	// 第 31 格的格心同时位于四块交点。河床不同但自由水面平齐，不得由水深差制造流速。
	const int32 Pool = Field.GetCellIndex(31, 31);
	Field.Cells[Pool].BaseHeight = 30.f;
	Depth[Pool] = 32.f;
	for (const int32 I : { Pool - 1, Pool + 1, Pool - 256, Pool + 256 }) { Depth[I] = 62.f; }
	const FIntRect PoolRect(30, 30, 33, 33);
	Water->Update(Field, Depth, Material, &PoolRect);
	const auto* Block = Water->GetDisplayBlock({1, 1});
	if (!TestTrue(TEXT("只给邻水面片分配几何"), Water->GetBlockCount() == 4 && Block
		&& Water->GetTriangleCount() > 0 && Water->GetTriangleCount() < 100)) { return false; }
	TestTrue(TEXT("不进行水面光追、碰撞或投影"), !Block->GetEnableRaytracing()
		&& Block->GetCollisionEnabled() == ECollisionEnabled::NoCollision && !Block->CastShadow);
	const auto* Mesh = Block->GetMesh();
	const auto XY = Field.CellToWorldCenter(31, 31);
	TestTrue(TEXT("按原点和格距对齐格心"), Mesh->GetVertex(0) == FVector3d(XY.X, XY.Y, 62.));
	const auto Color = [&]() { return Mesh->Attributes()->PrimaryColors()->GetElement(0); };
	const auto Still = Color();
	TestTrue(TEXT("静水流向编码中性，浅水保留水深和岸线锚点"),
		Still.X == 128.f / 255.f && Still.Y == Still.X && Still.Z == 32.f / 230.f
		&& FMath::IsNearlyEqual(Still.W, .19f));
	// 另一块相距很远的积水不可让原池被迫重采样。此处故意不传更新矩形，覆盖地图的常规 5Hz 刷新。
	const int32 Far = Field.GetCellIndex(190, 112);
	const uint64 Before = Water->GetSampledBlockCount();
	Depth[Far] = 15.f;
	Water->Update(Field, Depth, Material);
	TestTrue(TEXT("全域提交只采样新增积水块"), Water->GetBlockCount() == 5
		&& Water->GetSampledBlockCount() == Before + 1);
	Water->Update(Field, Depth, Material);
	TestEqual(TEXT("重复提交跳过所有静水块"), Water->GetSampledBlockCount(), Before + 1);
	Field.Cells[Far].BaseHeight += .001f;
	Water->Update(Field, Depth, Material);
	TestEqual(TEXT("不量化河床高程，不触及远处水块"), Water->GetSampledBlockCount(), Before + 2);
	Depth[Far] = 0.f;
	Water->Update(Field, Depth, Material);
	Depth[Pool + 1] = 26.f;
	const FIntRect Right(32, 31, 33, 32);
	Water->Update(Field, Depth, Material, &Right);
	const auto* Opposite = Water->GetDisplayBlock({0, 0});
	if (!TestNotNull(TEXT("对角共边块仍然存在"), Opposite)) { return false; }
	TestTrue(TEXT("局部水头变化向右出流，四块交点同步"), Color().X > Still.X && Color().Y == Still.Y
		&& Color() == Opposite->GetMesh()->Attributes()->PrimaryColors()->GetElement(33 * 33 - 1));
	TestEqual(TEXT("共边水头更新精确覆盖四块"), Water->GetSampledBlockCount(), Before + 6);

	TArray<uint8> Ice;
	Ice.Init(0, Field.GetNumCells());
	Ice[Pool] = 1;
	Water->Update(Field, Depth, Material, nullptr, Ice);
	TestEqual(TEXT("快照水深不变时也能结冰"), Water->SampleIceHeight(XY, 30.f), 62.f);
	Ice[Pool] = 0;
	Water->Update(Field, Depth, Material, nullptr, Ice);
	TestEqual(TEXT("快照融冰撤下冰面"), Water->SampleIceHeight(XY, 30.f), 30.f);

	FWSFEnvironmentSimulator Environment;
	Environment.EnsureSized(Field.GetNumCells());
	Environment.SetWaterDepth(Pool, 19.f);
	Environment.GetCellElementMutable(Pool).bFrozenSurface = true;
	Water->UpdateEnvironment(Field, Environment, Material);
	TestEqual(TEXT("直接读取运行中环境的冰面"), Water->SampleIceHeight(XY, 30.f), 49.f);
	const uint64 FrozenSamples = Water->GetSampledBlockCount();
	Environment.GetCellElementMutable(Pool).RemainingTicks = 12;
	Water->UpdateEnvironment(Field, Environment, Material);
	TestEqual(TEXT("无关元素计时不触发水面采样"), Water->GetSampledBlockCount(), FrozenSamples);
	Environment.GetCellElementMutable(Pool).bFrozenSurface = false;
	Water->UpdateEnvironment(Field, Environment, Material);
	TestEqual(TEXT("环境融冰后恢复普通水面"), Water->SampleIceHeight(XY, 30.f), 30.f);
	Depth.Init(0.f, Field.GetNumCells());
	Water->Update(Field, Depth, Material, &PoolRect);
	TestTrue(TEXT("干区无残留绘制"), Water->GetBlockCount() == 0 && Water->GetTriangleCount() == 0);

	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestTrue(TEXT("启用战局水面"), Battle && Battle->StartNewBattleSession({}, Field, {}, {}))) { return false; }
	auto& Sim = Battle->GetSimulation();
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 45.f);
	Terrain->SetWaterAppearance(Material);
	Terrain->DispatchBeginPlay();
	TestTrue(TEXT("战局不会附带全图水网"), Water->GetBlockCount() == 4
		&& Terrain->GetWaterMeshComponent()->GetMesh()->TriangleCount() == 0);
	const uint64 Synced = Terrain->GetSyncedTerrainVertices();
	Terrain->Tick(.5f);
	TestEqual(TEXT("材质波纹不重算静水顶点"), Terrain->GetSyncedTerrainVertices(), Synced);
	Sim.GetCellElementMutable(31, 31).bFrozenSurface = true;
	Terrain->Tick(.5f);
	TestTrue(TEXT("冰面使用独立着色并提供水面支撑"), Water->GetDisplayBlock({1, 1})
		&& Water->GetDisplayBlock({1, 1})->GetMaterial(1) && Water->SampleIceHeight(XY, 30.f) == 75.f);
	Sim.GetCellElementMutable(31, 31).bFrozenSurface = false;
	Terrain->Tick(.5f);
	TestEqual(TEXT("融冰后恢复涉水落脚"), Water->SampleIceHeight(XY, 30.f), 30.f);
	Terrain->SetWaterAppearance(nullptr);
	Terrain->Tick(.5f);
	TestTrue(TEXT("清空材质恢复旧图水网"), !Water->GetBlockCount()
		&& Terrain->GetWaterMeshComponent()->GetMesh()->TriangleCount() == Terrain->GetGroundMeshComponent()->GetMesh()->TriangleCount());
	Terrain->SetWaterAppearance(Material);
	Terrain->Tick(.5f);
	TestTrue(TEXT("可再次切换并卸下旧水网"), Water->GetBlockCount() && !Terrain->GetWaterMeshComponent()->GetMesh()->TriangleCount());
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 0.f);
	Terrain->Tick(.5f);
	TestEqual(TEXT("战局最后一格退水清掉分块"), Water->GetBlockCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterShorelineTest, "WarSim.M2.BattleView.WaterGPUTopology",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterShorelineTest::RunTest(const FString&)
{
	using namespace WSFWaterSurface;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Surface = World->SpawnActor<AWSFDynamicBattleTerrainActor>()->GetWaterSurfaceComponent();
	auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	FWSFBattleField25D Field;
	Field.Initialize(65, 64, 200.f, FVector2f(-400.f, 250.f));
	const int32 Corner = Field.GetCellIndex(31, 31);
	Field.Cells[Corner].BaseHeight = 80.f;
	FWSFEnvironmentSimulator Env;
	Env.EnsureSized(Field.GetNumCells());
	Env.SetWaterDepth(Corner - 1, 40.f);
	// 默认材质不声明水面契约。先用完整 CPU 路径生成参照，再把同一批数据交给 GPU 的拓扑提交入口。
	if (!TestTrue(TEXT("旧材质保留 CPU 水网"), !UseGPU(Material) && Surface->UpdateEnvironment(Field, Env, Material)
		&& !Surface->WaterMap && Surface->GetTriangleCount() > 0)) { return false; }
	// 强制进入兼容代理。烟幕在分块西北角，冰在东南角，两者之间没有共享顶点。
	{
		TArray<double> Thickness;
		Thickness.Init(0.0, Field.GetNumCells());
		Thickness[Corner - 1] = 2.4;
		Env.SetWaterDepth(0, 15.f);
		Env.GetCellElementMutable(0).SmokeOverlayTicks = 5;
		Env.GetCellElementMutable(Corner - 1).bFrozenSurface = true;
		const FSource Mixed{ Field, Env.GetWaterDepthCells(), {}, Env.GetElementCells(), nullptr, &Env, false, Thickness, true };
		if (!Surface->Submit(Mixed, Material, {}, true)) { return false; }
		const auto* Block = Surface->Blocks.Find(FIntPoint::ZeroValue);
		TestTrue(TEXT("带烟幕的兼容块保留远端冰色"), Block && !Block->Layout.IsEmpty() && (Block->Layout.Last() & TintBit));
		Env.GetCellElementMutable(0).SmokeOverlayTicks = 0;
		Env.GetCellElementMutable(Corner - 1).bFrozenSurface = false;
		Env.SetWaterDepth(0, 0.f);
		Surface->UpdateEnvironment(Field, Env, Material);
	}
	if (!GIsRHIInitialized || GUsingNullRHI || GMaxRHIFeatureLevel < ERHIFeatureLevel::SM5 || !FApp::CanEverRender())
	{
		// 实际显示入口在无图形设备时已经选择兼容路径，后面的测试会直接进入私有 GPU 提交函数。
		AddInfo(TEXT("已核对 CPU 回退，当前环境不创建 GPU 岸线资源。"));
		return true;
	}
	const int32 Triangles = Surface->GetTriangleCount();
	const TBitArray<> Dirty(true, (Field.GridWidth / Side + 1) * (Field.GridHeight / Side + 1));
	auto Submit = [&](float Now, float Seconds)
	{
		const FSource Source{ Field, Env.GetWaterDepthCells(), {}, Env.GetElementCells(), nullptr, &Env };
		return Surface->SubmitGPU(Source, Material, Dirty, Now, Seconds);
	};
	auto Read = [&](FIntPoint Key)
	{
		const auto* Block = Cast<UWSFWaterBlockComponent>(Surface->GetDisplayBlock(Key));
		return Block ? Block->GetWaterFrame() : FSnapshot{};
	};
	if (!TestTrue(TEXT("新旧路径首次绘制相同数量的稀疏三角面"), Submit(1.f, 0.f)
		&& Surface->GetTriangleCount() == Triangles && Surface->WaterMap && !Read({1, 1}))) { return false; }
	TestTrue(TEXT("角点页由跨块湿面共享，单条岸线只需两页"), GetMapStats(Surface->WaterMap).Pages == 2
		&& GetMapStats(Surface->WaterMap).Endpoints == 2);
	Env.SetWaterDepth(Corner, 60.f);
	Submit(1.2f, .2f);
	const auto East = Read({1, 1});
	const auto West = Read({0, 1});
	TestEqual(TEXT("漫滩跨越四个页角，细分点不额外分配页"), GetMapStats(Surface->WaterMap).Pages, 4);
	if (!TestTrue(TEXT("跨块漫滩共用一张历史图且不附带逐点 CPU 顶点流"), East && West && East->Map == West->Map
		&& East->Map == Surface->WaterMap && East->Positions.IsEmpty() && East->Normals.IsEmpty() && East->Colors.IsEmpty()
		&& East->PreviousZ.IsEmpty() && East->PreviousNormals.IsEmpty() && East->PreviousColors.IsEmpty()))
	{
		return false;
	}
	TestTrue(TEXT("共边格心、格内鞍点和高低两端完整"), East->Grid->GridXY.Contains(FVector2f(31.f, 31.f))
		&& West->Grid->GridXY.Contains(FVector2f(31.f, 31.f)) && East->Grid->GridXY.Contains(FVector2f(31.5f, 31.5f))
		&& East->Bounds.Min.Z <= -64. && East->Bounds.Max.Z >= 140.);
	Env.SetWaterDepth(Corner, 27.f);
	Submit(1.3f, .2f);
	const uint64 Samples = Surface->GetSampledBlockCount();
	TestTrue(TEXT("稳定湿区只传共享水深，不更换分块快照"), Read({1, 1}) == East && Read({0, 1}) == West);
	Submit(1.35f, .2f);
	TestTrue(TEXT("相同输入不重新启动过渡"), Surface->GetSampledBlockCount() == Samples
		&& FMath::IsNearlyEqual(Surface->BlendEndSeconds, 1.5f));
	Submit(1.35f, 0.f);
	TestTrue(TEXT("零秒同水位仍清除时钟"), Surface->BlendEndSeconds == 0.f && Read({1, 1}) == East);
	const int64 BeforeIce = GetMapStats(Surface->WaterMap).SharedBytes;
	TArray<double> Ice;
	Ice.Init(0.0, Field.GetNumCells());
	Ice[Corner] = 2.4;
	Env.GetCellElementMutable(Corner).bFrozenSurface = true;
	const FSource Winter{ Field, Env.GetWaterDepthCells(), {}, Env.GetElementCells(), nullptr, &Env, true, Ice, true };
	const FVector2f XY = Field.CellToWorldCenter(31, 31);
	TestTrue(TEXT("四块共边结冰复用原有拓扑及冰面落脚高度"),
		Surface->SubmitGPU(Winter, Material, Dirty, 1.36f, 0.f) && Read({1, 1}) == East && Read({0, 1}) == West
		&& Surface->SampleIceHeight(XY, 80.f) == 107.f
		&& GetMapStats(Surface->WaterMap).SharedBytes == BeforeIce + Field.GetNumCells());
	Env.GetCellElementMutable(Corner).bFrozenSurface = false;
	Ice[Corner] = 0.0;
	TestTrue(TEXT("四块共边破冰后回到液态，不重建水网"),
		Surface->SubmitGPU(Winter, Material, Dirty, 1.37f, 0.f) && Read({1, 1}) == East
		&& Surface->SampleIceHeight(XY, 80.f) == 80.f && GetMapStats(Surface->WaterMap).SharedBytes == BeforeIce);

	Field.Cells[Corner].BaseHeight = 0.f;
	Submit(1.5f, .2f);
	const auto Flat = Read({1, 1});
	TestTrue(TEXT("地床变平后更新细分，继续使用同一图"), Flat && Flat->Grid != East->Grid
		&& Flat->Map == East->Map && !Flat->Grid->GridXY.Contains(FVector2f(31.5f, 31.5f)));
	Env.SetWaterDepth(Corner, 0.f);
	Env.SetWaterDepth(Corner - 1, 0.f);
	Submit(1.7f, .2f);
	TestTrue(TEXT("退水保留旧岸"), Surface->HasPendingShoreline() && Read({1, 1}));
	Env.SetWaterDepth(0, 35.f);
	Env.SetWaterDepth(Field.GetNumCells() - 1, 25.f);
	Submit(1.8f, .2f);
	TestTrue(TEXT("提前改目标不删除仍在过渡的岸线"), Surface->HasPendingShoreline() && Read({1, 1}));
	Submit(2.1f, 0.f);
	const auto First = Read({0, 0});
	const auto Last = Read({2, 2});
	TestTrue(TEXT("过渡结束回收中间干块，首尾保留地图半格"), !Surface->HasPendingShoreline() && !Read({1, 1})
		&& First && Last && First->Grid->GridXY.Contains(FVector2f(-.5f, -.5f))
		&& Last->Grid->GridXY.Contains(FVector2f(64.5f, 63.5f)));
	Env.GetCellElementMutable(0).bFrozenSurface = true;
	TestFalse(TEXT("冻结不提交纯液态代理"), Submit(2.2f, .2f));
	Surface->UpdateEnvironment(Field, Env, Material);
	TestTrue(TEXT("回退释放共享图，冰面可落脚"), !Surface->WaterMap
		&& Surface->SampleIceHeight(Field.CellToWorldCenter(0, 0), 0.f) == 35.f);
	Env.GetCellElementMutable(0).bFrozenSurface = false;
	Env.GetCellElementMutable(0).SmokeOverlayTicks = 5;
	TestFalse(TEXT("水上烟幕保持多材质路径"), Submit(2.4f, 0.f));
	Env.GetCellElementMutable(0).SmokeOverlayTicks = 0;
	TestTrue(TEXT("烟幕消退后可重建共享水面"), Submit(2.6f, 0.f) && Surface->WaterMap && Surface->WaterMap != East->Map);
	Env.SetWaterDepth(0, 0.f);
	Env.SetWaterDepth(Field.GetNumCells() - 1, 0.f);
	TestTrue(TEXT("整图退水保留有过渡的旧岸页"), Submit(2.8f, .2f) && Surface->HasPendingShoreline()
		&& Surface->WaterMap && Surface->GetBlockCount() > 0);
	TestTrue(TEXT("旧岸收尾释放两张输入图和端点池，全干重复提交不分配"), Submit(3.1f, 0.f)
		&& !Surface->WaterMap && !Surface->GetBlockCount() && Submit(3.2f, .2f) && !Surface->WaterMap && Surface->bDryGPU);
	Env.SetWaterDepth(0, 35.f);
	if (!TestTrue(TEXT("全干后恢复有效水面"), Submit(3.4f, .2f) && Surface->WaterMap && !Surface->bDryGPU)) { return false; }
	TestEqual(TEXT("全干后单个湿角只重新申请一页"), GetMapStats(Surface->WaterMap).Pages, 1);
	// 直接对照提交时钟的浮点加法，十进制字面值 3.6f 比相加结果低一个浮点间隔。
	TestEqual(TEXT("恢复时从当前时刻启动完整过渡"), Surface->BlendEndSeconds, 3.4f + .2f);
	Surface->ResetSurface();
	const FSource City{ Field, Env.GetWaterDepthCells(), {}, {} };
	TestTrue(TEXT("城建快照不申请历史端点"), Surface->Update(Field, City.Depth, Material)
		&& Surface->SubmitGPU(City, Material, Dirty, 4.f, 0.f)
		&& GetMapStats(Surface->WaterMap).Endpoints == 1 && GetMapStats(Surface->WaterMap).Pages == 1);
	Surface->ResetSurface();
	TestTrue(TEXT("撤下显示释放组件持有的拓扑和场地图"), !Surface->WaterMap
		&& !Surface->GetBlockCount() && !Surface->GetTriangleCount());
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSoilTintTest, "WarSim.M2.BattleView.SoilTint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSoilTintTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Ground = Terrain->GetTerrainSurfaceComponent();
	FWSFBattleField25D Field;
	Field.Initialize(128, 8, 200.f);
	Ground->PreviewField(Field, {});
	auto Color = [&](float X)
	{
		float Z;
		FVector4f Tint;
		FVector3f Normal;
		Ground->InspectDisplayPoint(Field, FVector2f(X + .5f, 2.5f), Z, Tint, Normal);
		return Tint;
	};
	const auto Dry = Color(63);
	const auto Other = Color(64);
	FWSFWaterState State;
	State.Config.bEnabled = true;
	State.GridWidth = Field.GridWidth;
	State.GridHeight = Field.GridHeight;
	State.CellSize = Field.CellSize;
	State.Origin2D = Field.Origin2D;
	State.SoilMm.Init(0.f, Field.GetNumCells());
	State.RetainedMm.Init(0.f, Field.GetNumCells());
	const int32 Cell = Field.GetCellIndex(63, 2);
	State.SoilMm[Cell] = State.Config.SoilCapacityMm;
	const auto Revision = Ground->GetDisplayGroundRevision();
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("饱和土壤只让局部变暗，不移动地表"), Color(63).X < Dry.X && Color(64) == Other
		&& Ground->GetDisplayGroundRevision() == Revision);
	const FVector4f Wet = Color(63);
	State.Muddy.Init(0, Field.GetNumCells());
	State.Muddy[Cell] = 1;
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("土壤含水量相同，泥泞滞回位单独改变色相与材质响应"), Color(63).W < Wet.W
		&& Color(63).Y < Wet.Y && Color(64) == Other && Wet.W < Dry.W);
	State.Muddy[Cell] = 0;
	State.SoilMm[Cell] = 0.f;
	State.RetainedMm[Cell + 1] = State.Config.RetentionMm;
	Ground->UpdateSoilMoisture(Field, State);
	TestTrue(TEXT("局部干燥恢复原色，截留水可跨块更新"), Color(63) == Dry && Color(64).X < Other.X);
	Ground->UpdateSoilMoisture(Field, nullptr);
	TestTrue(TEXT("撤下水文后不残留湿色"), Color(64) == Other);
	return true;
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "Terrain/WSFVegetationView.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFVegetationViewTest, "WarSim.M2.Scenario.VegetationView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFVegetationViewTest::RunTest(const FString&)
{
#if WITH_EDITOR
	// 使用独立的真实编辑器世界，避免修改用户打开的关卡或借用 PIE 会话。
	UWorld::InitializationValues Settings;
	Settings.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Settings);
#else
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
#endif
	if (!World) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Ground = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	if (!TestNotNull(TEXT("创建地面"), Ground)) { return false; }
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Ground);
	Asset->Field.Initialize(130, 8, 100.f, FVector2f(-6500.f, -400.f));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	auto Refresh = [&](const FIntRect* Dirty = nullptr)
	{
		return WSFVegetationView::Refresh(*Ground, *Asset, Dirty);
	};
	TestTrue(TEXT("裸地不分配植被组件"), Refresh() == 0 && !Ground->FindComponentByClass<UWSFVegetationRenderer>());
	auto& Data = Asset->Vegetation;
	Data.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	auto* Type = Data.Library->Find(TEXT("Tree"));
	Type->DensityPerCell = 1;
	Type->MaxSlopeDegrees = 90;
	auto& Layer = Data.Layers.AddDefaulted_GetRef();
	Layer.TypeId = Type->Id;
	Layer.Density.SetNumZeroed(130 * 8);
	Layer.Density[Asset->Field.GetCellIndex(2, 3)] = 255;
	Layer.Density[Asset->Field.GetCellIndex(115, 3)] = 255;
	Asset->Layers.DetailCm = { 12.f };
	Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = 1;
	Asset->Layers.DetailLimitCm = 7.f;
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	Type->AllowedSurfaces = {1};
	Asset->Layers.MaskWidth = Asset->Layers.MaskHeight = 1;
	Asset->Layers.Weights0 = {FColor(0, 255, 0, 0)};
	TestEqual(TEXT("外部写入权重后直接刷新，两个格子均允许种树"), Refresh(), 2);
	Asset->Layers.Weights0[0] = FColor(0, 0, 0, 0);
	TestEqual(TEXT("去掉权重后两个格子均恢复底色，树木消失"), Refresh(), 0);
	Type->AllowedSurfaces.Reset();
	Asset->Layers.Weights0.Reset();
	Asset->Layers.MaskWidth = Asset->Layers.MaskHeight = 0;
	if (!TestEqual(TEXT("两个不相邻的满密度树格"), Refresh(), 2)) { return false; }
	auto* View = Ground->FindComponentByClass<UWSFVegetationRenderer>();
	if (!TestTrue(TEXT("每个非空分块一个实例组件"), View && View->GetBlockCount() == 2)) { return false; }
	TInlineComponentArray<UInstancedStaticMeshComponent*> Meshes(Ground);
	UInstancedStaticMeshComponent* Left = nullptr;
	UInstancedStaticMeshComponent* Right = nullptr;
	for (auto* Mesh : Meshes)
	{
		FTransform T;
		if (Mesh->GetInstanceTransform(0, T))
		{
			TestTrue(TEXT("模型接地并遵守高频限幅"), FMath::IsNearlyEqual(T.GetLocation().Z, 7., .01));
			(T.GetLocation().X < 0 ? Left : Right) = Mesh;
		}
	}
	if (!TestTrue(TEXT("地形拥有瞬时实例，模型不参与物理阻挡"), IsValid(Left) && IsValid(Right)
		&& Left->GetStaticMesh() && Left->GetStaticMesh() == Right->GetStaticMesh() && Left->HasAnyFlags(RF_Transient)
		&& !Left->IsCollisionEnabled() && !Left->CanEverAffectNavigation() && !Left->bSelectable)) { return false; }
	FTransform Original;
	Right->GetInstanceTransform(0, Original);
	// 同时改写网格两端，但只提交左侧。另一侧直到下一次完整提交前都应保留原变换。
	for (auto& Cell : Asset->Field.Cells) { Cell.BaseHeight = 35.f; }
	const FIntRect Dirty(1, 2, 4, 5);
	Refresh(&Dirty);
	FTransform Updated;
	Left->GetInstanceTransform(0, Updated);
	TestTrue(TEXT("目标块随雕刻抬升"), FMath::IsNearlyEqual(Updated.GetLocation().Z, 42., .01));
	Right->GetInstanceTransform(0, Updated);
	TestTrue(TEXT("无关块的模型和变换未动"), Original.Equals(Updated));
	Refresh();
	Right->GetInstanceTransform(0, Updated);
	TestTrue(TEXT("完整刷新后两侧统一按显示地形贴地"), FMath::IsNearlyEqual(Updated.GetLocation().Z, 42., .01)
		&& Updated.GetRotation().Equals(Original.GetRotation()) && Updated.GetScale3D().Equals(Original.GetScale3D()));
	Layer.Density[Asset->Field.GetCellIndex(2, 3)] = 0;
	TestTrue(TEXT("擦空一块只清这一块"), Refresh(&Dirty) == 1 && View->GetBlockCount() == 1 && IsValid(Right));
	Data.Layers.Reset();
	TestTrue(TEXT("移除最后一层释放所有批次"), Refresh() == 0 && View->GetBlockCount() == 0);
	TInlineComponentArray<UInstancedStaticMeshComponent*> Remaining(Ground);
	TestEqual(TEXT("地面没有遗留的实例组件"), Remaining.Num(), 0);

	// 整图 64 块、默认库 3 个类型，下分到单块的平均显示预算不足 4096。
	// 玩法实体即使只密集分布在一块中，预览也必须完整呈现每一处阻挡。
	Asset->Field.Initialize(512, 512, 100.f, FVector2f(-25600.f, -25600.f));
	auto& Trees = Data.Layers.AddDefaulted_GetRef();
	Trees.TypeId = Type->Id;
	Trees.Density.SetNumZeroed(Asset->Field.GetNumCells());
	for (int32 Y = 0; Y < 64; ++Y)
	{
		for (int32 X = 0; X < 64; ++X) { Trees.Density[Asset->Field.GetCellIndex(X, Y)] = 255; }
	}
	TestTrue(TEXT("大图中集中在一块的实体全部可见"), Refresh() == 4096 && View->GetBlockCount() == 1);
	Trees.Density[Asset->Field.GetCellIndex(2, 3)] = 0;
	TestTrue(TEXT("局部擦除一格只删除对应实体"), Refresh(&Dirty) == 4095 && View->GetBlockCount() == 1);
	// 一块恰好可放 4096 × 16 株，下一块多一格就会超过整图上限。
	const int32 Local = Asset->Field.GetCellIndex(2, 3);
	const int32 Far = Asset->Field.GetCellIndex(130, 3);
	Type->DensityPerCell = 16.f;
	Trees.Density[Local] = 255;
	TestTrue(TEXT("恰好满额不截断"), Refresh() == 65536 && !View->HasClippedTrees());
	Trees.Density[Far] = 255;
	const FIntRect FarDirty(130, 3, 131, 4);
	TestTrue(TEXT("远端增添超量实体时明确提示截断"), Refresh(&FarDirty) == 65536 && View->HasClippedTrees());
	Trees.Density[Local] = 0;
	TestTrue(TEXT("释放名额后补入原先截断的远端实体"),
		Refresh(&Dirty) == 65536 && View->GetBlockCount() == 2 && !View->HasClippedTrees());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFVegetationDisplayGroundTest, "WarSim.M2.Scenario.VegetationDisplayGround",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFVegetationDisplayGroundTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!World) { return false; }
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* Placed = World->SpawnActor<AWSFTerrainActor>();
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Placed);
	auto& Field = Asset->Field;
	Field.Initialize(129, 9, 100.f, FVector2f(-6450.f, -450.f));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	auto& Data = Asset->Vegetation;
	Data.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	auto* Type = Data.Library->Find(TEXT("Tree"));
	Type->DensityPerCell = 1.f;
	Type->MaxSlopeDegrees = 90.f;
	auto& Layer = Data.Layers.AddDefaulted_GetRef();
	Layer.TypeId = Type->Id;
	Layer.Density.SetNumZeroed(Field.GetNumCells());
	// 株位跨越分块接缝和仅有一格的尾块。棋盘高程让同一个位置在不同档位有不同的可见高度。
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			Field.GetCellMutable(X, Y).BaseHeight = ((X + Y) & 1) ? 24.f : 0.f;
		}
	}
	for (const int32 X : { 62, 63, 64, 65, 127, 128 }) { Layer.Density[Field.GetCellIndex(X, 4)] = 255; }
	World->ViewLocationsRenderedLastFrame = { FVector(0., 0., 500.) };
	Placed->SetFieldAsset(Asset);
	Placed->DispatchBeginPlay();
	auto* Ground = Placed->GetTerrainSurfaceComponent();
	auto* Plants = Placed->FindComponentByClass<UWSFVegetationRenderer>();
	if (!TestTrue(TEXT("地表与六棵树都直接注册在关卡 Actor 上"),
		Ground && Ground->GetOwner() == Placed && Plants && Plants->GetInstanceCount() == 6)) { return false; }
	TInlineComponentArray<UInstancedStaticMeshComponent*> Meshes(Placed);
	if (!TestEqual(TEXT("初始三个实例块"), Meshes.Num(), 3)) { return false; }
	auto Verify = [&]()
	{
		int32 Count = 0;
		for (auto* Block : Meshes)
		{
			if (!IsValid(Block)) { return false; }
			for (int32 Index = 0; Index < Block->GetInstanceCount(); ++Index)
			{
				FTransform Instance;
				if (!Block->GetInstanceTransform(Index, Instance)) { return false; }
				const FVector P = Instance.GetLocation();
				if (FMath::Abs(P.Z - Ground->SampleDisplayGround(Field, FVector2f(P.X, P.Y))) > .02) { return false; }
				++Count;
			}
		}
		return Count == 6;
	};
	TestTrue(TEXT("首次提交实例贴合实际三角面"), Verify());
	const uint32 Initial = Ground->GetDisplayGroundRevision();
	Ground->UpdatePreviewView(Field, {}, FVector(0., 0., 1000000.));
	TestTrue(TEXT("相机远离触发换档，未重新提交植被也能贴地"),
		Initial != Ground->GetDisplayGroundRevision() && Verify());
	Ground->UpdatePreviewView(Field, {}, FVector(0., 0., 500.));
	TestTrue(TEXT("移回近景，仍复用同一批实例"), Verify());
	for (int32 X = 61; X <= 66; ++X) { Field.GetCellMutable(X, 4).BaseHeight += 30.f; }
	const FIntRect Dirty(61, 4, 67, 5);
	Ground->PreviewField(Field, {}, &Dirty);
	TestTrue(TEXT("跨接缝修改高度，邻块根部同步更新"), Verify());

	// 动态战场使用独立宿主。关卡实体继续存活，但原有地形分块与所有植被必须同时退场。
	Placed->SetBattleActive(true);
	TestTrue(TEXT("战时释放地表、植被管理器及全部分块和实例"),
		!Placed->GetTerrainSurfaceComponent() && !Placed->FindComponentByClass<UWSFVegetationRenderer>()
		&& !Placed->FindComponentByClass<UMeshComponent>() && !IsValid(Plants) && !IsValid(Ground));
	Placed->SetBattleActive(false);
	Ground = Placed->GetTerrainSurfaceComponent();
	Plants = Placed->FindComponentByClass<UWSFVegetationRenderer>();
	Placed->GetComponents(Meshes);
	TestTrue(TEXT("解除接管后只生成一批新的贴地实例"), Ground && Plants && Plants->GetInstanceCount() == 6
		&& Meshes.Num() == 3 && Verify());
	Placed->SetFieldAsset(nullptr);
	TestTrue(TEXT("移除场地数据后同样清理地表及植被"), !Placed->GetTerrainSurfaceComponent()
		&& !Placed->FindComponentByClass<UWSFVegetationRenderer>() && !Placed->FindComponentByClass<UMeshComponent>());
	return true;
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "PrimitiveSceneProxy.h"
#include "RenderingThread.h"
#include "SceneView.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainGameViewTest, "WarSim.M2.Editor.TerrainGameView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainGameViewTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("视口显隐回归仅在无人值守关卡编辑器运行"));
		return true;
	}
	auto& Modes = GLevelEditorModeTools();
	auto* Client = GCurrentLevelEditingViewportClient;
	auto* World = Modes.GetWorld();
	const auto ModeId = UWSFTerrainEdMode::ModeId;
	if (!TestTrue(TEXT("空关卡与编辑视口就绪"), GEditor && !GEditor->PlayWorld && Client && Client->Viewport
		&& World && Client->GetWorld() == World && Modes.GetToolkitHost().IsValid() && !Modes.IsModeActive(ModeId)
		&& !TActorIterator<AWSFTerrainActor>(World) && !TActorIterator<AWSFDynamicBattleTerrainActor>(World))) { return false; }

	// 只用一个地形分块和一棵必定生成的实体树，分别覆盖自定义网格与 UE 实例网格的可见性判断。
	auto* Source = NewObject<UWSFBattleFieldAsset>();
	if (!WSFTerrainEditor::InitializeFlatField(*Source, {8, 8, 100.f})) { return false; }
	Source->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Source);
	Source->Vegetation.Library->Find(TEXT("Tree"))->DensityPerCell = 1.f;
	auto& Layer = Source->Vegetation.Layers.AddDefaulted_GetRef();
	Layer.TypeId = TEXT("Tree");
	Layer.Density.SetNumZeroed(64);
	Layer.Density[27] = 255;

	const bool bDirty = World->GetPackage()->IsDirty();
	const bool bGameView = Client->IsInGameView();
	auto* Placed = World->SpawnActor<AWSFTerrainActor>();
	ON_SCOPE_EXIT
	{
		if (Modes.IsModeActive(ModeId)) { Modes.DeactivateMode(ModeId); }
		Modes.Tick(Client, 0.f);
		Client->SetGameView(bGameView);
		if (IsValid(Placed)) { World->EditorDestroyActor(Placed, false); }
		World->GetPackage()->SetDirtyFlag(bDirty);
	};
	if (!TestTrue(TEXT("创建关卡内地形副本"), Placed && Placed->AdoptFieldTemplate(*Source))) { return false; }
	Placed->RefreshTerrain();
	auto* Surface = Placed->GetTerrainSurfaceComponent();
	auto* Chunk = Surface ? Surface->GetDisplayChunk(0) : nullptr;
	auto* Trees = Placed->FindComponentByClass<UInstancedStaticMeshComponent>();
	if (!TestTrue(TEXT("地面和树木都直接挂在正式地形上"), Chunk && Chunk->GetOwner() == Placed && Trees
		&& Trees->GetInstanceCount() == 1 && !TActorIterator<AWSFDynamicBattleTerrainActor>(World))) { return false; }
	if (Client->Viewport->GetSizeXY() == FIntPoint::ZeroValue) { Client->Viewport->SetInitialSize(FIntPoint(1280, 720)); }

	// 调用 G 对应的关卡视口切换函数，并用该视口的真实视图查询渲染线程。
	// 单查组件 IsVisible 会漏掉场景代理按 EditorOnly、Game 和大纲隐藏状态做的过滤。
	auto CheckView = [&](const TCHAR* Label, bool bGame, bool bExpected)
	{
		Client->SetGameView(bGame);
		World->SendAllEndOfFrameUpdates();
		FSceneViewFamilyContext Family(FSceneViewFamily::ConstructionValues(Client->Viewport, Client->GetScene(), Client->EngineShowFlags));
		const FSceneView* View = Client->CalcSceneView(&Family);
		if (!TestTrue(TEXT("切换视图不重建地面或植被"), View && !!Family.EngineShowFlags.Game == bGame
			&& IsValid(Surface) && Placed->GetTerrainSurfaceComponent() == Surface && IsValid(Chunk)
			&& Surface->GetDisplayChunk(0) == Chunk && IsValid(Trees))) { return; }
		bool bGroundShown = false;
		bool bTreesShown = false;
		ENQUEUE_RENDER_COMMAND(WSFCheckTerrainGameView)(
			[View, GroundProxy = Chunk->GetSceneProxy(), PlantProxy = Trees->GetSceneProxy(),
				&bGroundShown, &bTreesShown](FRHICommandListImmediate&)
		{
			bGroundShown = GroundProxy && GroundProxy->IsShown(View);
			bTreesShown = PlantProxy && PlantProxy->IsShown(View);
		});
		// 等待查询完成再释放视图和结果，下一次切换可能重建场景代理。
		FlushRenderingCommands();
		TestEqual(FString(Label) + TEXT(" · 地面"), bGroundShown, bExpected);
		TestEqual(FString(Label) + TEXT(" · 树木"), bTreesShown, bExpected);
	};
	CheckView(TEXT("普通选择视图"), false, true);
	CheckView(TEXT("G 游戏视图"), true, true);
	Placed->SetActorHiddenInGame(true);
	CheckView(TEXT("尊重游戏内隐藏"), true, false);
	Placed->SetActorHiddenInGame(false);
	CheckView(TEXT("取消游戏内隐藏"), true, true);
	Placed->SetIsTemporarilyHiddenInEditor(true);
	CheckView(TEXT("大纲隐藏"), false, false);
	Placed->SetIsTemporarilyHiddenInEditor(false);
	CheckView(TEXT("大纲恢复"), false, true);
	Modes.ActivateMode(ModeId);
	auto* Mode = Cast<UWSFTerrainEdMode>(Modes.GetActiveScriptableMode(ModeId));
	if (!TestTrue(TEXT("编辑模式借用关卡地面"), Mode && Mode->IsReady())) { return false; }
	CheckView(TEXT("编辑地形时进入 G 游戏视图"), true, true);
	CheckView(TEXT("退出 G 游戏视图"), false, true);
	return true;
}

#endif

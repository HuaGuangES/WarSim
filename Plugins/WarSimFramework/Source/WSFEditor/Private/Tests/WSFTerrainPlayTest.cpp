// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Components/MeshComponent.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Tests/AutomationEditorCommon.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainPlayTest, "WarSim.M2.Editor.TerrainPlay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainPlayTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("仅在无人值守编辑器中启动 PIE，保留交互会话。"));
		return true;
	}
	UWorld* World = GLevelEditorModeTools().GetWorld();
	if (!TestTrue(TEXT("空关卡可用于两次独立 PIE"), GEditor && !GEditor->PlayWorld && World
		&& !TActorIterator<AWSFTerrainActor>(World) && !TActorIterator<AWSFDynamicBattleTerrainActor>(World)))
	{
		return false;
	}

	// 小图只产生一块可见网格。若复制了编辑器派生组件，即使新组件覆盖弱引用，计数也能发现残留。
	auto HasSingleSurface = [](AWSFTerrainActor* Terrain)
	{
		auto* Surface = Terrain ? Terrain->GetTerrainSurfaceComponent() : nullptr;
		return IsValid(Surface) && Surface->IsRegistered() && Surface->GetOwner() == Terrain
			&& TInlineComponentArray<UWSFTerrainSurfaceComponent*>(Terrain).Num() == 1
			&& TInlineComponentArray<UMeshComponent*>(Terrain).Num() == 1
			&& Surface->GetDisplayChunk(0) && Surface->GetDisplayChunk(0)->IsRegistered()
			&& Surface->GetDisplayChunk(0)->GetOwner() == Terrain;
	};
	auto* Source = NewObject<UWSFBattleFieldAsset>();
	if (!WSFTerrainEditor::InitializeFlatField(*Source, {8, 8, 100.f})) { return false; }
	const bool bWasDirty = World->GetPackage()->IsDirty();
	const TWeakObjectPtr<AWSFTerrainActor> Placed = World->SpawnActor<AWSFTerrainActor>();
	if (!Placed.IsValid()) { return false; }
	Placed->AdoptFieldTemplate(*Source);
	Placed->RefreshTerrain();
	TestTrue(TEXT("编辑器只挂一份显示组件"), HasSingleSurface(Placed.Get()));

	// 跨帧只保留弱引用，防止测试本身把 PIE 世界留在内存。每次结束后检查上一次显示对象确实失效。
	for (int32 Run = 0; Run < 2; ++Run)
	{
		auto Played = MakeShared<TWeakObjectPtr<UWSFTerrainSurfaceComponent>>();
		ADD_LATENT_AUTOMATION_COMMAND(FStartPIECommand(false));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Placed, Played, HasSingleSurface, Start = 0.]() mutable
		{
			if (Start == 0.) { Start = FPlatformTime::Seconds(); }
			UWorld* Play = GEditor->PlayWorld;
			if ((!Play || !Play->HasBegunPlay()) && FPlatformTime::Seconds() - Start < 45.) { return false; }
			if (!TestTrue(TEXT("PIE 世界已开始游戏"), Play && Play->HasBegunPlay())) { return true; }
			bool bAmbiguous = false;
			auto* Instance = AWSFTerrainActor::FindInLevel(Play->PersistentLevel, bAmbiguous);
			if (TestTrue(TEXT("PIE 在自己的世界重新建网，未复制编辑器组件或生成战时地面"),
				Placed.IsValid() && !bAmbiguous && HasSingleSurface(Instance) && Instance->OwnsField()
				&& Instance->FieldAsset != Placed->FieldAsset && Instance->GetTerrainSurfaceComponent()->GetWorld() == Play
				&& Instance->GetTerrainSurfaceComponent() != Placed->GetTerrainSurfaceComponent()
				&& !TActorIterator<AWSFDynamicBattleTerrainActor>(Play)))
			{
				*Played = Instance->GetTerrainSurfaceComponent();
			}
			return true;
		}));
		ADD_LATENT_AUTOMATION_COMMAND(FEndPlayMapCommand());
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Placed, Played, HasSingleSurface, Start = 0.]() mutable
		{
			if (Start == 0.) { Start = FPlatformTime::Seconds(); }
			if (GEditor->PlayWorld && FPlatformTime::Seconds() - Start < 45.) { return false; }
			TestTrue(TEXT("PIE 退出后仅保留编辑器地面"), !GEditor->PlayWorld && !Played->IsValid() && HasSingleSurface(Placed.Get()));
			return true;
		}));
	}
	ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([Placed, bWasDirty]()
	{
		if (Placed.IsValid())
		{
			auto* LevelWorld = Placed->GetWorld();
			LevelWorld->EditorDestroyActor(Placed.Get(), false);
			LevelWorld->GetPackage()->SetDirtyFlag(bWasDirty);
		}
		return true;
	}));
	return true;
}

#endif

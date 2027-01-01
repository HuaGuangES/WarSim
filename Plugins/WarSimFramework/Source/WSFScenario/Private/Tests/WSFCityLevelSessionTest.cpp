// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFCityBattle.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/GarbageCollection.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"
#include "WSFBattleWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityLevelSessionTest, "WarSim.M2.Scenario.CityLevelSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityLevelSessionTest::RunTest(const FString&)
{
	// 只在 Saved 创建唯一临时地图。关卡包直接保存地形、预摆墙和装饰，旧预设刻意给出无效场地。
	const FString Name = TEXT("/Temp/WSFCity_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString File = FPackageName::LongPackageNameToFilename(Name, FPackageName::GetMapPackageExtension());
	if (!TestTrue(TEXT("临时关卡路径安全且未占用"), FPaths::IsUnderDirectory(File, FPaths::ProjectSavedDir())
		&& !FPaths::FileExists(File))) { return false; }
	auto* Package = CreatePackage(*Name);
	UWorld::InitializationValues Values;
	Values.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	auto* Source = UWorld::CreateWorld(EWorldType::Editor, false, FPackageName::GetShortFName(Package->GetFName()),
		Package, true, ERHIFeatureLevel::Num, &Values);
	if (!TestNotNull(TEXT("创建临时城市世界"), Source)) { return false; }
	TArray<TWeakObjectPtr<UWorld>> InstanceWorlds;
	ON_SCOPE_EXIT
	{
		// 编辑器内独立创建的 Game 世界没有 PIE 包标志。UE 的 LevelStreamingGCHelper 在该情形下
		// 跳过流出关卡清理，实例会继承地图的 Standalone 标志并锁住临时文件。只释放本测试
		// 实际载入的临时世界，PIE 和正式游戏继续使用引擎自己的回收路径。
		for (const auto& Instance : InstanceWorlds)
		{
			if (auto* Loaded = Instance.Get(true))
			{
				Loaded->ClearFlags(RF_Standalone);
				ResetLoaders(Loaded->GetOutermost());
			}
		}
		Source->DestroyWorld(false);
		Source->ClearFlags(RF_Public | RF_Standalone);
		Package->SetDirtyFlag(false);
		ResetLoaders(Package);
		// 与编辑器切图保持相同保留标志。只检查实例是否真正可回收，不修改全局 GC 策略。
		CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
		for (const auto& Instance : InstanceWorlds)
		{
			TestFalse(TEXT("临时流送世界已被回收，下次切图不会残留"), Instance.IsValid());
		}
		if (FPaths::FileExists(File)) { TestTrue(TEXT("清理临时城市地图"), IFileManager::Get().Delete(*File)); }
	};
	auto* Terrain = Source->SpawnActor<AWSFTerrainActor>();
	auto* Base = NewObject<UWSFBattleFieldAsset>(Terrain);
	Base->Field.Initialize(48, 32, 100.f, FVector2f(-2400.f, -1600.f));
	for (auto& Cell : Base->Field.Cells) { Cell.BaseHeight = 77.f; }
	Base->Palette.Add(NewObject<UWSFTerrainProfile>(Base));
	Terrain->FieldAsset = Base;
	auto* Barrier = Source->SpawnActor<AWSFScenarioBarrier>();
	const FVector WallCenter(650., 50., 0.);
	Barrier->SetActorLocation(WallCenter);
	Barrier->HalfLength = 350.f;
	Barrier->FenceMesh = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	auto& Gate = Barrier->Gates.AddDefaulted_GetRef();
	Gate.Key = TEXT("Entry");
	Gate.Width = 100.f;
	Gate.bClosed = true;
	auto* Decoration = Source->SpawnActor<AActor>();
	Decoration->Tags.Add(TEXT("CityDecoration"));
	Source->SetFlags(RF_Public | RF_Standalone);
	FSavePackageArgs Save;
	Save.TopLevelFlags = RF_Public | RF_Standalone;
	Save.SaveFlags = SAVE_NoError;
	if (!TestTrue(TEXT("地形和摆放随地图保存"), Terrain->OwnsField() && Barrier->FenceMesh
		&& UPackage::SavePackage(Package, Source, *File, Save))) { return false; }

	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("创建战略世界"), World)) { return false; }
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	const auto Ticket = FWorldDelegates::LevelAddedToWorld.AddLambda([&](ULevel* Level, UWorld* Host)
	{
		// 关卡的 GetWorld() 是战略宿主，真正的实例世界是其 Outer。只登记经本次游戏世界
		// 接收且包名属于本次随机临时地图的独立副本，绝不操作借用关卡或编辑器里的源地图。
		if (!Level || Host != World || Host->WorldType != EWorldType::Game) { return; }
		auto* Loaded = Cast<UWorld>(Level->GetOuter());
		if (!IsValid(Loaded) || Loaded == Host || Loaded == Source || Loaded->PersistentLevel != Level
			|| Loaded->IsRooted() || Loaded->GetOutermost()->HasAnyPackageFlags(PKG_PlayInEditor)
			|| !Loaded->GetOutermost()->GetName().StartsWith(Name + TEXT("_LevelInstance_"))) { return; }
		InstanceWorlds.AddUnique(Loaded);
	});
	auto* Entry = World->SpawnActor<AWSFCampaignScenario>();
	ON_SCOPE_EXIT
	{
		FWorldDelegates::LevelAddedToWorld.Remove(Ticket);
		if (IsValid(Entry))
		{
			Entry->CancelEncounter();
			Entry->LeaveCity();
		}
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* Controller = World->SpawnActor<APlayerController>();
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestTrue(TEXT("创建战略入口和控制器"), Entry && Controller && Battle)) { return false; }
	Controller->Possess(Entry);
	auto* Background = World->SpawnActor<AActor>();
	Background->Tags.Add(TEXT("WSF.ScenarioGround"));
	Background->SetActorHiddenInGame(false);
	Background->SetActorEnableCollision(true);
	const FWSFSettlementId Home(1), Away(2);
	auto& Settings = Entry->Settings;
	Settings.Player = FWSFFactionId(1);
	TStrongObjectPtr<UWSFBattleScenarioAsset> Rules(NewObject<UWSFBattleScenarioAsset>());
	Rules->FieldAsset = NewObject<UWSFBattleFieldAsset>(Rules.Get());
	TStrongObjectPtr<UDataTable> Troops(NewObject<UDataTable>());
	Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
	Troops->AddRow(TEXT("Unit"), FWSFTroopTableRow());
	Settings.EncounterTroops = Troops.Get();
	for (const auto Id : { Home, Away })
	{
		auto& Site = Settings.Settlements.AddDefaulted_GetRef();
		Site.Node.NodeId = Id.ToGraphNodeId();
		Site.Node.OwnerGroupId = Id.Value;
		Site.Node.MapPos2D = FVector2f(Id == Home ? 0.f : 800.f, 0.f);
		if (Id == Home)
		{
			Site.CityMap = Source;
			Site.CityPreset = Rules.Get();
		}
		auto& Army = Settings.Armies.AddDefaulted_GetRef();
		Army.Id = FWSFArmyId(Id.Value);
		Army.Faction = FWSFFactionId(Id.Value);
		Army.Station = Id;
		Army.TroopRow = TEXT("Unit");
		Army.Soldiers = 1;
		Army.Speed = 1000.f;
		Army.Grain = 5;
		if (Id == Away) { Army.Destination = Home; }
	}
	auto& Road = Settings.Roads.AddDefaulted_GetRef();
	Road.EdgeId = 1;
	Road.NodeA = Away.ToGraphNodeId();
	Road.NodeB = Home.ToGraphNodeId();
	if (!TestTrue(TEXT("开局从地图提取地基，尚未实例化城市"), Entry->LoadOpening()
		&& !Entry->CityLevel.GetLevel() && World->GetStreamingLevels().IsEmpty()
		&& Entry->GetSimulation().FindCity(Home)->Ground.Levels[0] == 77.f)) { return false; }
	const auto& Grid = Entry->GetSimulation().FindCity(Home)->Grid;
	TestTrue(TEXT("预摆墙只阻止实际重叠的建设格"), Grid.GetCell(4, 1).TerrainMask == static_cast<uint8>(EWSFGridTerrainMask::Blocked)
		&& Grid.GetCell(3, 1).TerrainMask == static_cast<uint8>(EWSFGridTerrainMask::Buildable));

	auto HasPlacement = [](ULevel* Level)
	{
		bool bDecorated = false, bWall = false;
		if (!Level || !Level->bIsVisible) { return false; }
		for (AActor* Actor : Level->Actors)
		{
			if (!IsValid(Actor)) { continue; }
			bDecorated |= Actor->ActorHasTag(TEXT("CityDecoration"));
			if (auto* Wall = Cast<AWSFScenarioBarrier>(Actor))
			{
				auto* Fences = Wall->FindComponentByClass<UInstancedStaticMeshComponent>();
				bWall = Fences && Fences->GetInstanceCount() > 0;
			}
		}
		return bDecorated && bWall;
	};
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("城建加载预摆模型和墙段，仅在临时副本上叠加进度"), Entry->EnterCity(Home)
		&& Background->IsHidden() && !Background->GetActorEnableCollision()
		&& Entry->CitySurface.IsValid() && Entry->CitySurface->HasAnyFlags(RF_Transient)
		&& Entry->CitySurface->FieldAsset != Base && Entry->CitySurface->FieldAsset->Field.GridWidth == 48
		&& HasPlacement(Entry->CityLevel.GetLevel()) && Entry->GetSimulation().Save(Bytes))) { return false; }
	const TWeakObjectPtr<ULevel> First(Entry->CityLevel.GetLevel());
	Entry->LeaveCity();
	TestTrue(TEXT("退城移除流送实例并归还原地面"), !Entry->CityLevel.GetLevel() && World->GetStreamingLevels().IsEmpty()
		&& (!First.IsValid() || (!First->bIsVisible && !World->GetLevels().Contains(First.Get())))
		&& !Background->IsHidden() && Background->GetActorEnableCollision());
	Settings.Settlements[0].CityPreset.Reset();
	if (!TestTrue(TEXT("只有关卡也能重载原存档并触发同城遭遇"), Entry->RestoreCampaign(Bytes)
		&& Entry->StepCampaign() && Entry->GetSimulation().HasEncounter())) { return false; }
	Entry->ConfirmEncounter();
	if (!TestTrue(TEXT("同城战重新载入同一地图，关闭的门和两侧墙段都成为障碍"), Entry->OwnedBattle() == Battle
		&& Background->IsHidden() && !Background->GetActorEnableCollision()
		&& HasPlacement(Entry->BattleLevel.GetLevel()) && Entry->BattleLevel.GetLevel() != First.Get()
		&& Battle->GetSimulation().GetBattleField().GetCell(0, 0).BaseHeight == 77.f
		&& Battle->GetSimulation().GetObstacleField().GetNumObstacles() == 3)) { return false; }
	const TWeakObjectPtr<ULevel> Second(Entry->BattleLevel.GetLevel());
	const auto& Sim = Battle->GetSimulation();
	FWSFNavTerrainCostProfile Costs;
	const auto Body = Sim.GetMovementBody(0, Costs);
	TestTrue(TEXT("流式关卡的预摆门扇使用真实偏移"), !Sim.GetObstacleField().IsFree(Sim.GetBattleField(), {650, 50}, Body)
		&& Sim.GetObstacleField().IsFree(Sim.GetBattleField(), {0, 0}, Body));
	TestFalse(TEXT("带模型的门扇仍阻挡通行，但不让动态地面重复抬高"),
		Sim.GetObstacleField().IsCellCenterBlockedByShapes(Sim.GetBattleField(), 30, 16, 0.f, 0.f, 180.f,
			WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement), /*bSkipOwnVisual=*/true));
	Entry->CancelEncounter();
	TestEqual(TEXT("进城和同城战各产生一个独立流送世界"), InstanceWorlds.Num(), 2);
	TestTrue(TEXT("取消归还战场关卡，源图和待处理遭遇不变"), !Entry->BattleLevel.GetLevel()
		&& !Background->IsHidden() && Background->GetActorEnableCollision()
		&& World->GetStreamingLevels().IsEmpty() && (!Second.IsValid() || (!Second->bIsVisible && !World->GetLevels().Contains(Second.Get())))
		&& Entry->GetSimulation().HasEncounter()
		&& !Battle->IsBattleActive() && Terrain->FieldAsset == Base && !Package->IsDirty());
	Barrier->SetActorLocation(FVector(-600., 0., 0.));
	TestFalse(TEXT("构筑物位置变化后拒绝恢复旧占地布局"), Entry->RestoreCampaign(Bytes));
	Barrier->SetActorLocation(WallCenter);
	Source->SpawnActor<AWSFTerrainActor>();
	Settings.Settlements[0].CityPreset = Rules.Get();
	TestFalse(TEXT("地图出现歧义时拒绝读档，不回退预设"), Entry->RestoreCampaign(Bytes));
	return true;
}

#endif

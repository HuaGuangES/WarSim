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
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFWaterBoundaryActor.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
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
	// 故意先摆出口。配置只在城市源关卡中，流送重开仍按编号排列，不可重复追加实例中的边界。
	Base->WaterCycle.bEnabled = true;
	Base->WaterMaterial = UMaterial::GetDefaultMaterial(MD_Surface);
	auto& Pond = Base->WaterRegions.AddDefaulted_GetRef();
	Pond.First = FIntPoint(1, 7);
	Pond.Last = FIntPoint(4, 9);
	Pond.Depth = 4.f;
	auto* Outlet = Source->SpawnActor<AWSFWaterBoundaryActor>();
	auto* Inlet = Source->SpawnActor<AWSFWaterBoundaryActor>();
	if (!TestTrue(TEXT("创建河口标记"), Inlet && Outlet)) { return false; }
	Outlet->BoundaryId = 2;
	Outlet->bOutlet = true;
	Outlet->WaterLevelCm = 77.f;
	Outlet->SetActorLocation(FVector(2400, 0, 77));
	Inlet->BoundaryId = 1;
	Inlet->WaterLevelCm = 78.f;
	Inlet->SetActorLocation(FVector(-2400, 0, 77));
	Base->Palette.Add(NewObject<UWSFTerrainProfile>(Base));
	Terrain->FieldAsset = Base;
	// 特意在保存前生成显示分块。城市重新流入另一世界时，包里只能带出场地数据。
	Terrain->RefreshTerrain();
	if (!TestTrue(TEXT("保存时源地图已有静态地表和分块"),
		Terrain->GetTerrainSurfaceComponent() && Terrain->FindComponentByClass<UMeshComponent>())) { return false; }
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
	const auto& Ports = Entry->GetSimulation().FindCity(Home)->Ground.Water.State.Config.Boundaries;
	if (!TestTrue(TEXT("正负边界都投影到实际河口，按编号固定排列"),
		Ports.Num() == 2 && !Ports[0].bOutlet && Ports[0].First == FIntPoint(0, 15) && Ports[0].Last == FIntPoint(0, 16)
		&& Ports[1].bOutlet && Ports[1].First == FIntPoint(47, 15) && Ports[1].Last == FIntPoint(47, 16))) { return false; }
	TestTrue(TEXT("预摆墙只阻止实际重叠的建设格"), Grid.GetCell(4, 1).TerrainMask == static_cast<uint8>(EWSFGridTerrainMask::Blocked)
		&& Grid.GetCell(3, 1).TerrainMask == static_cast<uint8>(EWSFGridTerrainMask::Buildable));

	auto HasPlacement = [](ULevel* Level)
	{
		bool bDecorated = false, bWall = false;
		if (!Level || !Level->bIsVisible) { return false; }
		bool bAmbiguous = false;
		const auto* SourceActor = AWSFTerrainActor::FindInLevel(Level, bAmbiguous);
		if (!SourceActor || !SourceActor->OwnsField() || SourceActor->FindComponentByClass<UWSFTerrainSurfaceComponent>()
			|| SourceActor->FindComponentByClass<UMeshComponent>()) { return false; }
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
	// 临时世界不主动开始游戏，只启动城市宿主。确认它没有借用或释放编辑器世界的地面。
	Entry->CitySurface->DispatchBeginPlay();
	TestTrue(TEXT("启动后补传开局水面，仅显示战略水情，不启动第二套求解器"),
		Entry->RefreshCityWater() && Entry->VisibleWaterPhase == 0 && !Entry->CitySurface->GetMapEnvironment()
		&& Entry->CitySurface->GetWaterSurface() && Entry->CitySurface->GetWaterSurface()->GetTriangleCount() > 0);
	const TWeakObjectPtr<UWSFTerrainSurfaceComponent> CityDisplay(Entry->CitySurface->GetTerrainSurfaceComponent());
	TestTrue(TEXT("城建和源图各自管理显示组件"), CityDisplay.IsValid()
		&& CityDisplay->GetOwner() == Entry->CitySurface.Get() && CityDisplay->GetWorld() == World
		&& Terrain->GetTerrainSurfaceComponent() && Terrain->GetTerrainSurfaceComponent()->GetWorld() == Source);
	const TWeakObjectPtr<ULevel> First(Entry->CityLevel.GetLevel());
	Entry->LeaveCity();
	TestTrue(TEXT("退城移除流送实例并归还原地面"), !Entry->CityLevel.GetLevel() && World->GetStreamingLevels().IsEmpty()
		&& (!First.IsValid() || (!First->bIsVisible && !World->GetLevels().Contains(First.Get())))
		&& !CityDisplay.IsValid() && Terrain->GetTerrainSurfaceComponent()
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
	const auto& Water = Sim.GetEnvironmentSimulator();
	TestTrue(TEXT("加载流送战场沿用战略来水及同一对河口"),
		Water.GetWaterCycleConfig().Boundaries.Num() == 2 && Water.GetWaterBudget().InflowM3 > 0.
		&& Water.GetWaterBudget().InflowM3 == Entry->GetSimulation().FindCity(Home)->Ground.Water.State.Budget.InflowM3);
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
	Inlet->SetActorLocation(FVector(-2400, 100, 77));
	TestFalse(TEXT("河口截面改变后拒绝套用旧水情"), Entry->RestoreCampaign(Bytes));
	Inlet->SetActorLocation(FVector(-2400, 0, 77));
	Barrier->SetActorLocation(FVector(-600., 0., 0.));
	TestFalse(TEXT("构筑物位置变化后拒绝恢复旧占地布局"), Entry->RestoreCampaign(Bytes));
	Barrier->SetActorLocation(WallCenter);
	Source->SpawnActor<AWSFTerrainActor>();
	Settings.Settlements[0].CityPreset = Rules.Get();
	TestFalse(TEXT("地图出现歧义时拒绝读档，不回退预设"), Entry->RestoreCampaign(Bytes));
	return true;
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetSelection.h"
#include "Battle/WSFScenarioAssets.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Subsystems/PlacementSubsystem.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainActorFactory.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UObjectHash.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainPlacementTest, "WarSim.M2.Editor.TerrainPlacement",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainPlacementTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("放置和地图重载仅在无人值守关卡编辑器中运行"));
		return true;
	}
	if (!TestTrue(TEXT("编辑器可独立放置场地"), GEditor && !GEditor->PlayWorld && !GEditor->IsTransactionActive()))
	{
		return false;
	}

	// 单独的地图、场地包和撤销栈。地图换名重载，防止命中尚未回收的原始关卡或渲染器。
	const FString Base = TEXT("/Temp/WSFPlacement_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString FieldName = Base + TEXT("_Field");
	const FString MapName = Base + TEXT("_Map");
	const FString ReadName = MapName + TEXT("_Reload");
	const FString FieldFile = FPackageName::LongPackageNameToFilename(FieldName, FPackageName::GetAssetPackageExtension());
	const FString MapFile = FPackageName::LongPackageNameToFilename(ReadName, FPackageName::GetMapPackageExtension());
	if (!TestTrue(TEXT("临时场地和地图均在工程 Saved 下且未被占用"), FPaths::IsUnderDirectory(FieldFile, FPaths::ProjectSavedDir())
		&& FPaths::IsUnderDirectory(MapFile, FPaths::ProjectSavedDir()) && !FPaths::FileExists(FieldFile)
		&& !FPaths::FileExists(MapFile))) { return false; }

	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> History(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	auto* FieldPackage = CreatePackage(*FieldName);
	auto* Field = NewObject<UWSFBattleFieldAsset>(FieldPackage, FPackageName::GetShortFName(FieldPackage->GetFName()),
		RF_Public | RF_Standalone | RF_Transactional);
	auto* MapPackage = CreatePackage(*MapName);
	UWorld::InitializationValues Settings;
	Settings.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	auto* World = UWorld::CreateWorld(EWorldType::Editor, false, FPackageName::GetShortFName(MapPackage->GetFName()),
		MapPackage, true, ERHIFeatureLevel::Num, &Settings);
	UPackage* Reload = nullptr;
	UWorld* Copy = nullptr;
	ON_SCOPE_EXIT
	{
		if (Copy && Copy->IsInitialized()) { Copy->DestroyWorld(false); }
		if (Reload)
		{
			ResetLoaders(Reload);
			Reload->SetDirtyFlag(false);
		}
		if (World) { World->DestroyWorld(false); }
		MapPackage->SetDirtyFlag(false);
		Field->ClearFlags(RF_Public | RF_Standalone);
		FieldPackage->SetDirtyFlag(false);
		ResetLoaders(FieldPackage);
		for (const auto& File : { MapFile, FieldFile })
		{
			if (FPaths::FileExists(File)) { TestTrue(TEXT("回收临时放置文件"), IFileManager::Get().Delete(*File)); }
		}
	};

	FSavePackageArgs Save;
	Save.TopLevelFlags = RF_Public | RF_Standalone;
	Save.SaveFlags = SAVE_NoError;
	if (!TestTrue(TEXT("创建独立编辑世界并保存场地"), World && WSFTerrainEditor::InitializeFlatField(*Field, {17, 9, 125.f})
		&& UPackage::SavePackage(FieldPackage, Field, *FieldFile, Save))) { return false; }

	const FAssetData Data(Field);
	auto* Placement = GEditor->GetEditorSubsystem<UPlacementSubsystem>();
	auto* Factory = Cast<UWSFTerrainActorFactory>(FActorFactoryAssetProxy::GetFactoryForAsset(Data, true));
	if (!TestTrue(TEXT("传统视口和放置子系统均能自动匹配场地工厂"), Factory && Placement
		&& Cast<UWSFTerrainActorFactory>(Placement->FindAssetFactoryFromAssetData(Data).GetObject()))) { return false; }

	auto* PanelActor = WSFTerrainEditor::PlaceTerrainActor(*World, *Field);
	if (!TestTrue(TEXT("面板在当前关卡放置可保存的地形实例"), PanelActor && PanelActor->GetLevel() == World->GetCurrentLevel()
		&& !PanelActor->HasAnyFlags(RF_Transient) && PanelActor->OwnsField() && PanelActor->FieldAsset != Field
		&& PanelActor->FieldAsset->GetPackage() == MapPackage)) { return false; }
	if (!TestTrue(TEXT("面板放置可撤销且重复放置不会新建事务"), PanelActor->HasAnyFlags(RF_Transactional)
		&& !WSFTerrainEditor::PlaceTerrainActor(*World, *Field)
		&& Buffer->GetQueueLength() == 1)) { return false; }
	if (!TestTrue(TEXT("撤销放置保留场地资产"), Buffer->Undo() && !World->PersistentLevel->Actors.Contains(PanelActor)
		&& IsValid(Field) && Field->Field.IsValidGrid())) { return false; }

	// 不传工厂覆盖项，走视口拖放使用的原生匹配和放置流程。预览留到保存时，以检查它确实不入包。
	FAssetPlacementInfo Drop;
	Drop.AssetToPlace = Data;
	Drop.PreferredLevel = World->PersistentLevel;
	Drop.FinalizedTransform = FTransform(FRotator(20., 80., 15.), FVector(30., 40., 50.), FVector(2.));
	FPlacementOptions Options;
	Options.bIsCreatingPreviewElements = true;
	if (!TestEqual(TEXT("悬停生成一个临时实例"), Placement->PlaceAsset(Drop, Options).Num(), 1)) { return false; }
	Options.bIsCreatingPreviewElements = false;
	if (!TestEqual(TEXT("松手生成一个正式实例"), Placement->PlaceAsset(Drop, Options).Num(), 1)) { return false; }
	TestTrue(TEXT("重复拖放同一资产不会叠放第二块地形"), Placement->PlaceAsset(Drop, Options).IsEmpty());
	auto* Other = NewObject<UWSFBattleFieldAsset>();
	TestTrue(TEXT("更换模板也不能在同一关卡叠放第二块地形"), WSFTerrainEditor::InitializeFlatField(*Other)
		&& !WSFTerrainEditor::PlaceTerrainActor(*World, *Other));
	AWSFTerrainActor* Placed = nullptr;
	AWSFTerrainActor* Preview = nullptr;
	for (AActor* Actor : World->PersistentLevel->Actors)
	{
		if (auto* Terrain = Cast<AWSFTerrainActor>(Actor))
		{
			if (Terrain->HasAnyFlags(RF_Transient)) { Preview = Terrain; }
			else { Placed = Terrain; }
		}
	}
	if (!TestTrue(TEXT("大纲只列出可选的正式实例，位置与高度场坐标一致"), Preview && !Preview->IsListedInSceneOutliner()
		&& Placed && Placed->IsListedInSceneOutliner() && Placed->IsSelectable()
		&& Placed->GetActorLabel().Contains(Field->GetName())
		&& Placed->GetActorTransform().Equals(FTransform::Identity) && !Factory->GetAssetFromActorInstance(Placed)
		&& Placed->OwnsField() && Placed->FieldAsset != Field && !Placed->FieldAsset->IsAsset()
		&& Placed->FieldAsset->Palette.IsValidIndex(0) && IsValid(Placed->FieldAsset->Palette[0])
		&& Placed->FieldAsset->Palette[0] != Field->Palette[0] && Placed->FieldAsset->Palette[0]->IsIn(Placed)))
	{
		return false;
	}
	// 让关卡副本与模板产生可观测差异，重载后同时验证格值、子对象归属及模板未被回写。
	Placed->FieldAsset->Field.GetCellMutable(3, 2).BaseHeight = 131.f;
	// 固定生成一棵实体树，同时检查植被配置入包、实例几何仅驻留于当前世界。
	auto& Plants = Placed->FieldAsset->Vegetation;
	Plants.Library = WSFVegetation::CreateDefaultLibrary(Placed->FieldAsset);
	Plants.Library->Find(TEXT("Tree"))->DensityPerCell = 1.f;
	auto& Layer = Plants.Layers.AddDefaulted_GetRef();
	Layer.TypeId = TEXT("Tree");
	Layer.Density.SetNumZeroed(17 * 9);
	Layer.Density.Last() = 255;
	Placed->FieldAsset->MarkPackageDirty();
	TestTrue(TEXT("修改关卡副本不触及原模板"), Field->Field.GetCell(3, 2).BaseHeight == 0.f
		&& !FieldPackage->IsDirty() && MapPackage->IsDirty());
	Placed->RefreshTerrain();
	auto* Ground = Placed->GetTerrainSurfaceComponent();
	auto IsDerived = [Placed](const UActorComponent* Component)
	{
		return IsValid(Component) && Component->IsRegistered() && Component->GetOwner() == Placed
			&& Component->HasAllFlags(RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
	};
	if (!TestTrue(TEXT("分块与植被均挂在正式地形上，禁止随图保存、复制或导出"), IsDerived(Ground)
		&& IsDerived(Ground->GetDisplayChunk(0)) && IsDerived(Placed->FindComponentByClass<UWSFVegetationRenderer>())
		&& IsDerived(Placed->FindComponentByClass<UInstancedStaticMeshComponent>()))) { return false; }
	TestFalse(TEXT("保存之前不存在独立的战斗地形 Actor"), World->PersistentLevel->Actors.ContainsByPredicate(
		[](AActor* Actor) { return Actor && Actor->IsA<AWSFDynamicBattleTerrainActor>(); }));

	World->SetFlags(RF_Public | RF_Standalone);
	if (!TestTrue(TEXT("写入独立地图包"), UPackage::SavePackage(MapPackage, World, *MapFile, Save))) { return false; }
	Reload = LoadPackage(nullptr, *ReadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
	Copy = Reload ? UWorld::FindWorldInPackage(Reload) : nullptr;
	if (!TestTrue(TEXT("从磁盘加载另一份地图"), Copy && Copy != World && Copy->PersistentLevel)) { return false; }
	AWSFTerrainActor* Restored = nullptr;
	int32 Instances = 0;
	for (AActor* Actor : Copy->PersistentLevel->Actors)
	{
		if (auto* Terrain = Cast<AWSFTerrainActor>(Actor))
		{
			++Instances;
			Restored = Terrain;
		}
		TestFalse(TEXT("地图包不含临时渲染器"), Actor && Actor->IsA<AWSFDynamicBattleTerrainActor>());
	}
	if (!TestTrue(TEXT("只恢复单个实例及其关卡内数据"), Instances == 1 && Restored && Restored != Placed
		&& Restored->OwnsField() && Restored->FieldAsset->GetPackage() == Reload && !Restored->GetTerrainSurfaceComponent()
		&& Restored->FieldAsset != Field && Restored->FieldAsset != Placed->FieldAsset
		&& Restored->FieldAsset->Field.IsValidGrid() && Restored->FieldAsset->Field.GridWidth == 17 && Restored->FieldAsset->Field.GridHeight == 9
		&& Restored->FieldAsset->Field.GetCell(3, 2).BaseHeight == 131.f
		&& Restored->FieldAsset->Palette.Num() == Field->Palette.Num()
		&& IsValid(Restored->FieldAsset->Palette[0]) && Restored->FieldAsset->Palette[0]->IsIn(Restored)
		&& Field->Field.GetCell(3, 2).BaseHeight == 0.f && !FieldPackage->IsDirty())) { return false; }
	// 在注册组件前枚举整个 Outer 树。只检查弱指针不足以发现已被写入包、但尚未注册的网格。
	TArray<UObject*> LoadedObjects;
	GetObjectsWithOuter(Restored, LoadedObjects);
	TestFalse(TEXT("地图包中没有地表组件、植被渲染器、分块或植被实例"), LoadedObjects.ContainsByPredicate(
		[](const UObject* Object)
		{
			return Object->IsA<UWSFTerrainSurfaceComponent>() || Object->IsA<UWSFVegetationRenderer>() || Object->IsA<UMeshComponent>();
		}));
	Copy->WorldType = EWorldType::Editor;
	if (!Copy->IsInitialized()) { Copy->InitWorld(Settings); }
	Copy->UpdateWorldComponents(true, false);
	Restored->RefreshTerrain();
	auto* Rebuilt = Restored->GetTerrainSurfaceComponent();
	const auto* Trees = Restored->FindComponentByClass<UInstancedStaticMeshComponent>();
	TestTrue(TEXT("重开关卡后按关卡内数据重新生成地面和植被"), IsValid(Rebuilt) && Rebuilt != Ground
		&& Rebuilt->GetOwner() == Restored && Rebuilt->GetWorld() == Copy && Rebuilt->GetDisplayChunk(0)
		&& Trees && Trees->GetInstanceCount() == 1 && Restored->GetComponentsBoundingBox(true).GetSize().X > 0.
		&& Restored->GetActorTransform().Equals(FTransform::Identity));
	return true;
}

#endif

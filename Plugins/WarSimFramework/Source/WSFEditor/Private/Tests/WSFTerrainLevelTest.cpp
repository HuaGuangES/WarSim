// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EditorModeManager.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "LevelUtils.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainLevel.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetationRepair.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainLevelTest, "WarSim.M2.Editor.TerrainLevel.Migration",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainLevelTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("关卡切换和迁移只在无人值守编辑器验证"));
		return true;
	}
	FString Error;
	auto* Level = CurrentTerrainLevel();
	if (!Level || FindLevelTerrain(Level, Error) || !Error.IsEmpty() || FLevelUtils::IsLevelLocked(Level))
	{
		AddError(TEXT("需要独立的空白可编辑关卡"));
		return false;
	}

	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> History(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	auto* World = Level->OwningWorld.Get();
	const bool bDirty = Level->GetPackage()->IsDirty();
	auto& Manager = GLevelEditorModeTools();
	const auto Id = UWSFTerrainEdMode::ModeId;
	if (Manager.IsModeActive(Id) || !GCurrentLevelEditingViewportClient) { return false; }
	Manager.ActivateMode(Id);
	TArray<TWeakObjectPtr<AWSFTerrainActor>> Created;
	ON_SCOPE_EXIT
	{
		World->SetCurrentLevel(Level);
		Manager.DeactivateMode(Id);
		Manager.Tick(GCurrentLevelEditingViewportClient, 0.f);
		for (auto& Item : Created)
		{
			if (Item.IsValid()) { World->EditorDestroyActor(Item.Get(), false); }
		}
		Level->GetPackage()->SetDirtyFlag(bDirty);
	};

	auto Request = MakeShared<FJsonObject>();
	FJsonObject Result;
	auto Call = [&](const TCHAR* Op, const FString& Version = FString())
	{
		Request->SetStringField(TEXT("op"), Op);
		Request->RemoveField(TEXT("revision"));
		if (!Version.IsEmpty()) { Request->SetStringField(TEXT("revision"), Version); }
		Result.Values.Reset();
		return DispatchTerrainRequest(Request, Result, Error);
	};
	if (!TestTrue(TEXT("空关卡可查且不会创建目标"), Call(TEXT("describe"))
		&& Result.GetStringField(TEXT("state")) == TEXT("empty"))) { return false; }
	const FString Empty = Result.GetStringField(TEXT("revision"));
	TestFalse(TEXT("禁止无版本创建"), Call(TEXT("create")));

	// 两个没有地形的关卡也必须有不同版本。只切换当前关卡指针，测试不向临时子关卡放置对象。
	auto* Other = NewObject<ULevel>(World, NAME_None, RF_Transient);
	Other->OwningWorld = World;
	World->SetCurrentLevel(Other);
	TestTrue(TEXT("切换到空子关卡作废旧请求"), Call(TEXT("describe"))
		&& Result.GetStringField(TEXT("revision")) != Empty && !Call(TEXT("create"), Empty)
		&& Error.Contains(TEXT("关卡或地形")));
	World->SetCurrentLevel(Level);

	// 创建只有内存对象的具名模板，沿真实相对路径读取，不向宿主 Content 写入文件。
	const FString TemplateName = TEXT("WSFTemplate_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	FString PackageName;
	if (!FPackageName::TryConvertFilenameToLongPackageName(FPaths::ProjectContentDir() / TemplateName, PackageName)
		|| FPackageName::DoesPackageExist(PackageName) || FindPackage(nullptr, *PackageName)) { return false; }
	auto* Package = CreatePackage(*PackageName);
	TStrongObjectPtr<UWSFBattleFieldAsset> Source(NewObject<UWSFBattleFieldAsset>(Package, FName(*TemplateName), RF_Public));
	ON_SCOPE_EXIT
	{
		Source->ClearFlags(RF_Public);
		Package->SetDirtyFlag(false);
	};
	if (!InitializeFlatField(*Source, { 9, 7, 100.f })) { return false; }
	Package->SetDirtyFlag(false);
	auto* Terrain = World->SpawnActor<AWSFTerrainActor>();
	Created.Add(Terrain);
	if (!TestNotNull(TEXT("创建空 Actor"), Terrain)) { return false; }
	if (!TestTrue(TEXT("空 Actor 可查询"), Call(TEXT("describe"))
		&& Result.GetStringField(TEXT("state")) == TEXT("uninitialized"))) { return false; }
	const FString Blank = Result.GetStringField(TEXT("revision"));
	Request->SetStringField(TEXT("template"), TemplateName);
	TestTrue(TEXT("模板导入复用空 Actor 且不改模板"), Call(TEXT("from_template"), Blank)
		&& Terrain->OwnsField() && Terrain->FieldAsset->Field.GridWidth == 9 && !Package->IsDirty());
	Request->RemoveField(TEXT("template"));
	TestTrue(TEXT("撤销初始化恢复空 Actor"), Buffer->Undo() && !Terrain->FieldAsset);

	Terrain->SetFieldAsset(Source.Get());
	if (!TestTrue(TEXT("读取旧关卡不自动改源数据"), Call(TEXT("describe"))
		&& Result.GetStringField(TEXT("state")) == TEXT("legacy") && !Terrain->OwnsField())) { return false; }
	const FString Legacy = Result.GetStringField(TEXT("revision"));
	TestFalse(TEXT("不能保存旧引用或从桥接层修改模板"), Call(TEXT("save"), Legacy));
	TestFalse(TEXT("不能覆盖已绑定的旧地形"), Call(TEXT("create"), Legacy));
	FLevelUtils::ToggleLevelLock(Level);
	const bool bLockedWrite = Call(TEXT("migrate"), Legacy);
	FLevelUtils::ToggleLevelLock(Level);
	TestFalse(TEXT("锁定关卡拒绝迁移"), bLockedWrite);
	Terrain->SetIsTemporarilyHiddenInEditor(true);
	TestFalse(TEXT("隐藏地形时不从服务改动旧引用"), Call(TEXT("migrate"), Legacy));
	Terrain->SetIsTemporarilyHiddenInEditor(false);
	if (!TestTrue(TEXT("显式迁移地形连同本地配置"), Call(TEXT("migrate"), Legacy) && Terrain->OwnsField()
		&& Terrain->FieldAsset->Palette[0]->IsIn(Terrain) && Terrain->FieldAsset->Palette[0] != Source->Palette[0]))
	{
		AddError(Error);
		return false;
	}
	const FString Owned = Result.GetStringField(TEXT("revision"));
	TestTrue(TEXT("迁移前版本作废"), Owned != Legacy && !Call(TEXT("validate"), Legacy));
	TestTrue(TEXT("撤销迁移恢复原引用"), Buffer->Undo() && Terrain->FieldAsset == Source.Get());
	TestTrue(TEXT("重做后恢复关卡内数据"), Buffer->Redo() && Terrain->OwnsField());
	Request->SetNumberField(TEXT("width"), 15);
	TestTrue(TEXT("修改关卡尺寸不影响源模板"), Call(TEXT("resize"), Owned)
		&& Terrain->FieldAsset->Field.GridWidth == 15 && Source->Field.GridWidth == 9);
	Request->RemoveField(TEXT("width"));
	// 旧地形若引用了已经失效的植被层，手工迁移应保留所有原始密度，随后仅在副本上修复。
	auto& Missing = Source->Vegetation.Layers.AddDefaulted_GetRef();
	Missing.TypeId = TEXT("Missing");
	Missing.Density.Init(7, Source->Field.Cells.Num());
	Terrain->SetFieldAsset(Source.Get());
	if (!TestTrue(TEXT("旧图能查到迁移版本及植被警告"), Call(TEXT("describe"))
		&& Result.GetStringField(TEXT("state")) == TEXT("legacy") && Result.HasField(TEXT("vegetationWarning")))) { return false; }
	const FString Damaged = Result.GetStringField(TEXT("revision"));
	Missing.Density[0] = 8;
	TestTrue(TEXT("失效植被层的密度仍参与版本"), !Call(TEXT("migrate"), Damaged) && Terrain->FieldAsset == Source.Get());
	Missing.Density[0] = 7;
	if (!TestTrue(TEXT("MCP 迁移保留旧密度和警告"), Call(TEXT("migrate"), Damaged) && Terrain->OwnsField()
		&& Result.HasField(TEXT("vegetationWarning")) && Terrain->FieldAsset->Vegetation.Layers.Num() == 1
		&& Terrain->FieldAsset->Vegetation.Layers[0].Density == Missing.Density)) { return false; }
	const FString Migrated = Result.GetStringField(TEXT("revision"));
	TestTrue(TEXT("未修复前 MCP 不能保存关卡"), !Call(TEXT("save"), Migrated) && Error.Contains(TEXT("植被")));
	if (!TestTrue(TEXT("撤销保留原始失效层"), Buffer->Undo() && Terrain->FieldAsset == Source.Get()
		&& Missing.Density[0] == 7)) { return false; }
	TestTrue(TEXT("迁移后可单独修复缺失植被，不修改源密度"), !Source->ValidateField(Error)
		&& MigrateLevelTerrain(*Terrain, Error) && Terrain->OwnsField()
		&& Terrain->FieldAsset->Vegetation.Layers[0].Density == Missing.Density
		&& RepairMissingPlant(*Terrain->FieldAsset, Missing.TypeId, NAME_None, Error)
		&& Terrain->FieldAsset->ValidateField(Error) && Source->Vegetation.Layers.Num() == 1);
	Created.Add(World->SpawnActor<AWSFTerrainActor>());
	TestTrue(TEXT("多个地形时停止读写，不挑第一个"), !Call(TEXT("describe")) && Error.Contains(TEXT("多个"))
		&& !CanEditLevelTerrain(Terrain, Error));
	return true;
}

#endif

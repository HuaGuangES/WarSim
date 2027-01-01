// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AssetDefinitionRegistry.h"
#include "Assets/WSFAssetDefinitions.h"
#include "Battle/WSFBattleScenario.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Scenario/WSFFieldAuthoring.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "Validation/WSFAssetValidation.h"

/**
 * @file WSFFieldAuthoringTest.cpp
 * @brief 从空白资产和独立世界验证制作工具。用例不引用范例地图、关卡名称或宿主表行。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorFieldBrushTest, "WarSim.M2.Editor.FieldBrush",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorFieldBrushTest::RunTest(const FString& Parameters)
{
	using namespace WSFFieldAuthoring;
	auto* Registry = UAssetDefinitionRegistry::Get();
	TestNotNull(TEXT("内容浏览器注册战术场地"), Cast<UAssetDefinition_WSFBattleField>(
		Registry->GetAssetDefinitionForClass(UWSFBattleFieldAsset::StaticClass())));
	TestNotNull(TEXT("内容浏览器注册战术剧本"), Cast<UAssetDefinition_WSFBattleScenario>(
		Registry->GetAssetDefinitionForClass(UWSFBattleScenarioAsset::StaticClass())));

	// 地形面板将自定义尺寸交给工厂。确认工厂完成初始化后无需再次创建或覆盖地表。
	auto* Factory = NewObject<UWSFBattleFieldFactory>();
	Factory->InitialSize = {7, 5, 120.f};
	auto* Created = CastChecked<UWSFBattleFieldAsset>(Factory->FactoryCreateNew(
		UWSFBattleFieldAsset::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	TestTrue(TEXT("工厂使用指定尺寸并支持撤销"), Created->HasAnyFlags(RF_Transactional)
		&& Created->Field.GridWidth == 7 && Created->Field.GridHeight == 5 && Created->Field.CellSize == 120.f
		&& Created->Palette.Num() == 3 && Created->Field.CellToWorldCenter(3, 2).IsNearlyZero());
	// 旧资产可能没有任何地表，仍要覆盖手工从零配置的边界。
	auto* Asset = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transient | RF_Transactional);
	FBrush Brush;
	FString Error;
	TestFalse(TEXT("缺少地表时禁止创建"), Brush.Apply(*Asset, EEdit::Initialize, Error));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>());
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>());
	Brush.Dimensions = FIntPoint(7, 5);
	Brush.CellSize = 120;
	Brush.NearHeight = -20;
	if (!TestTrue(TEXT("创建平地"), Brush.Apply(*Asset, EEdit::Initialize, Error)))
	{
		return false;
	}
	const auto& Field = Asset->Field;
	TestTrue(TEXT("奇数宽高的正中格心位于世界原点"), Field.CellToWorldCenter(3, 2).IsNearlyZero());
	Brush.Select(FIntPoint(5, 3), false);
	Brush.Select(FIntPoint(1, 1), true);
	TestTrue(TEXT("反向扩选包含两端格心"), Brush.First == FIntPoint(1, 1) && Brush.Extent == FIntPoint(5, 3));
	// 底色仍是第一种地表，格心已有其他地表绘制。坡面工具必须保留视觉和派生结果。
	Asset->Layers.MaskWidth = 7;
	Asset->Layers.MaskHeight = 5;
	Asset->Layers.Weights0.Init(FColor(0, 0, 0, 0), 35);
	Asset->Layers.Weights0[Field.GetCellIndex(5, 3)] = FColor(0, 190, 0, 0);
	Asset->Layers.BakeSurface(Asset->Field, Field.GetCellIndex(5, 3));
	Brush.FarHeight = 180;
	TestTrue(TEXT("沿 X 轴烘焙坡面"), Brush.Apply(*Asset, EEdit::SlopeX, Error));
	TestEqual(TEXT("坡面中点"), Field.GetCell(3, 2).BaseHeight, 80.0f);
	TestEqual(TEXT("坡面末格"), Field.GetCell(5, 3).BaseHeight, 180.0f);
	TestTrue(TEXT("铺坡不改固定底色、已有权重或推导结果"), Field.GetCell(5, 3).VisualBase() == 0
		&& Field.GetCell(5, 3).TerrainPaletteIndex == 1
		&& Asset->Layers.Weights0[Field.GetCellIndex(5, 3)] == FColor(0, 190, 0, 0));
	TestEqual(TEXT("选区外高度不变"), Field.GetCell(6, 3).BaseHeight, -20.0f);
	TestEqual(TEXT("选区外地表不变"), Field.GetCell(0, 2).TerrainPaletteIndex, uint8(0));
	Brush.FarHeight = -60;
	TestTrue(TEXT("沿 Y 轴烘焙降坡"), Brush.Apply(*Asset, EEdit::SlopeY, Error));
	TestEqual(TEXT("降坡中点"), Field.GetCell(4, 2).BaseHeight, -40.0f);

	Brush.Extent = FIntPoint(1, 1);
	TestFalse(TEXT("一格不能覆盖两个不同高度"), Brush.Apply(*Asset, EEdit::SlopeX, Error));
	Brush.Extent.X = MAX_int32;
	TestFalse(TEXT("拒绝越界选区"), Brush.Apply(*Asset, EEdit::SlopeX, Error));
	Brush.CellSize = 0.5f;
	TestFalse(TEXT("拒绝会被运行时抬升的格长"), Brush.Apply(*Asset, EEdit::Initialize, Error));
	Brush.CellSize = MAX_flt;
	TestFalse(TEXT("拒绝世界范围溢出的格长"), Brush.Apply(*Asset, EEdit::Initialize, Error));
	Brush.CellSize = 120;
	Brush.Dimensions.X = MAX_int32;
	TestFalse(TEXT("拒绝溢出尺寸"), Brush.Apply(*Asset, EEdit::Initialize, Error));
	Brush.Dimensions = FIntPoint(7, 5);
	const auto FirstProfile = Asset->Palette[0];
	Asset->Palette[0] = nullptr;
	TestFalse(TEXT("首项缺失时拒绝创建初始地表"), Brush.Apply(*Asset, EEdit::Initialize, Error));
	Asset->Palette[0] = FirstProfile;
	TestEqual(TEXT("失败操作保留原场地"), Field.GetCell(4, 2).BaseHeight, -40.0f);
	TestTrue(TEXT("制作后运行时校验通过"), Asset->ValidateField(Error));
	Asset->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	Asset->Vegetation.Seed = 17;
	auto* Library = Asset->Vegetation.Library.Get();
	auto& Grass = Asset->Vegetation.Layers.AddDefaulted_GetRef();
	Grass.TypeId = TEXT("Grass");
	Grass.Density.Init(180, Field.Cells.Num());
	Asset->Layers.RenderScale = 4;
	Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = 1;
	Asset->Layers.DetailCm.Add(1.f);
	const FString Warning = RebuildWarning(*Asset).ToString();
	TestTrue(TEXT("重建前说明清除内容及保留绘制的入口"), Warning.Contains(TEXT("植被密度图"))
		&& Warning.Contains(TEXT("地表绘制")) && Warning.Contains(TEXT("旧版高度细节"))
		&& Warning.Contains(TEXT("调整尺寸")));
	TestTrue(TEXT("重建平地清除附加数据并保留植被库与种子"),
		FBrush().Apply(*Asset, EEdit::Initialize, Error) && !Asset->Layers.HasImages()
		&& Asset->Layers.RenderScale == FWSFTerrainLayers().RenderScale && Asset->Vegetation.Layers.IsEmpty()
		&& Asset->Vegetation.Library == Library && Asset->Vegetation.Seed == 17);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEditorScenarioCheckTest, "WarSim.M2.Editor.ScenarioCheck",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFEditorScenarioCheckTest::RunTest(const FString& Parameters)
{
	using namespace WSFAssetValidation;
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	auto* Preset = CastChecked<UWSFBattleScenarioAsset>(NewObject<UWSFBattleScenarioFactory>()->FactoryCreateNew(
		UWSFBattleScenarioAsset::StaticClass(), GetTransientPackage(), NAME_None, RF_Transient, nullptr, GWarn));
	TestTrue(TEXT("剧本可撤销且两类资产均进入原生校验"), Preset->HasAnyFlags(RF_Transactional)
		&& Supports(Preset) && Supports(Asset));
	UObject* Sources[] = { Asset, Preset };
	TestEqual(TEXT("空场地和空剧本各自定位错误"), Check(MakeArrayView(Sources)).NumErrors, 2);

	Asset->Palette.Add(NewObject<UWSFTerrainProfile>());
	Asset->Field.Initialize(16, 12, 100, FVector2f(-800, -600));
	Preset->FieldAsset = Asset;
	Preset->TroopTable = NewObject<UDataTable>();
	Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
	Preset->TroopTable->AddRow(TEXT("TestUnit"), FWSFTroopTableRow());
	Preset->TroopChoices.Add(TEXT("TestUnit"));
	Preset->bAllowFallbackVisuals = true;
	TestEqual(TEXT("剧本引用有效的公开场地"), Check(MakeArrayView(Sources)).NumErrors, 0);
	Asset->Field.Cells[15].TerrainPaletteIndex = 1;
	const auto Invalid = Check(MakeArrayView(Sources));
	TestTrue(TEXT("错误标明越界格坐标且未修改原资产"), Invalid.NumErrors == 2
		&& Invalid.Issues[0].Message.Contains(TEXT("(15, 0)")) && Asset->Field.Cells[15].TerrainPaletteIndex == 1);
	Asset->Field.Cells[15].TerrainPaletteIndex = 0;

	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("独立测试世界"), World))
	{
		return false;
	}
	// 纯地形预检后会删除测试 Actor，保持与正式游戏世界相同的销毁上下文。
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	const auto MissingEntry = CheckScenario(*World);
	TestTrue(TEXT("缺少场景入口时定位到当前世界"), MissingEntry.NumErrors == 1 && MissingEntry.Issues[0].bInWorld);
	auto* Standalone = World->SpawnActor<AWSFTerrainActor>();
	if (!TestNotNull(TEXT("纯地图无需战术入口"), Standalone)) { return false; }
	TestEqual(TEXT("空地形提示初始化"), CheckLevelTerrain(*World).NumErrors, 1);
	Standalone->FieldAsset = Asset;
	const auto Legacy = CheckLevelTerrain(*World);
	TestTrue(TEXT("旧引用只提示迁移且定位到关卡 Actor"), !Legacy.NumErrors && Legacy.Issues.Num() == 1
		&& Legacy.Issues[0].bInWorld && Legacy.Issues[0].Source.ResolveObject() == Standalone);
	TestTrue(TEXT("只有地形的城市关卡可独立预检"), Standalone->AdoptFieldTemplate(*Asset)
		&& CheckLevelTerrain(*World).Issues.IsEmpty());
	World->DestroyActor(Standalone);
	auto* Entry = World->SpawnActor<AWSFBattleScenario>();
	auto* Start = World->SpawnActor<AWSFSquadSpawner>();
	if (!Entry || !Start)
	{
		return false;
	}
	Entry->Preset = Preset;
	Start->TroopRow = TEXT("TestUnit");
	TestEqual(TEXT("可独立预检军团和场地"), CheckScenario(*World).NumErrors, 0);
	TestFalse(TEXT("预检不启动真实战局"), Entry->IsReady());
	Preset->FieldAsset = nullptr;
	TestEqual(TEXT("独立剧本可以只提供战术规则和名单"), Check(MakeArrayView(Sources)).NumErrors, 0);
	TestEqual(TEXT("没有地形的关卡不能通过战术预检"), CheckScenario(*World).NumErrors, 1);
	auto* Terrain = World->SpawnActor<AWSFTerrainActor>();
	auto* Embedded = Terrain ? Terrain->AdoptFieldTemplate(*Asset) : nullptr;
	if (!TestNotNull(TEXT("模板导入到关卡"), Embedded)) { return false; }
	TestTrue(TEXT("关卡预检采用内嵌地形，不向独立剧本回写引用"),
		CheckScenario(*World).NumErrors == 0 && !Preset->FieldAsset);
	Preset->FieldAsset = Asset;
	Embedded->Field.Cells[0].TerrainPaletteIndex = 1;
	TestTrue(TEXT("备用模板不能遮蔽实际地图错误"), Check(MakeArrayView(Sources)).NumErrors == 0
		&& CheckScenario(*World).NumErrors == 1 && CheckLevelTerrain(*World).NumErrors == 1);
	Embedded->Field.Cells[0].TerrainPaletteIndex = 0;
	Asset->Field.Cells[0].TerrainPaletteIndex = 1;
	TestEqual(TEXT("备用模板损坏不影响已放置关卡的预检"), CheckScenario(*World).NumErrors, 0);
	Asset->Field.Cells[0].TerrainPaletteIndex = 0;
	Start->InitialTarget = TEXT("Missing");
	TestEqual(TEXT("找不到目标时与运行时一样拒绝"), CheckScenario(*World).NumErrors, 1);
	Start->InitialTarget = NAME_None;
	World->SpawnActor<AWSFBattleScenario>();
	TestEqual(TEXT("重复场景入口不可运行"), CheckScenario(*World).NumErrors, 1);
	return true;
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationRepair.h"
#include "Terrain/WSFVegetationView.h"

namespace WSFTerrainInspection
{
	TPair<int32, float> SampleSurface(const UWSFBattleFieldAsset& Asset, FVector2f Position, int32 SelectedSlot);
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainCursorSurfaceTest, "WarSim.M2.Editor.TerrainPanel.CursorSurface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainCursorSurfaceTest::RunTest(const FString& Parameters)
{
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	if (!WSFTerrainEditor::InitializeFlatField(*Asset, {2, 2, 100.f})) { return false; }
	auto& Field = Asset->Field;
	auto& Layers = Asset->Layers;
	auto Read = [&](float X, float Y, int32 Layer = INDEX_NONE)
	{
		return WSFTerrainInspection::SampleSurface(*Asset, Field.Origin2D + FVector2f(X, Y), Layer);
	};

	// 左下格内只有左下角像素涂满。格心读数保留底色，笔尖则能拾取这块小于一格的细节。
	Layers.MaskWidth = Layers.MaskHeight = 4;
	Layers.Weights0.SetNumZeroed(16);
	Layers.Weights0[0].G = 255;
	const auto Pixel = Read(25.f, 25.f);
	TestTrue(TEXT("吸管能拾取格心以外的细小图层"), Layers.SurfaceAt(Field, 0).Slots[0] == 0
		&& Pixel.Key == 1 && Pixel.Value == 1.f);
	TestTrue(TEXT("悬停按连续坐标取样，不提前量化成字节"), Read(37.5f, 25.f, 1).Value == .75f
		&& Read(50.f, 50.f, 1).Value == .25f && Read(50.f, 50.f).Key == 0);

	Layers.LayerSlots = { 1, 2, 0, 0, 1, 0, 0, 0 };
	Layers.Weights0[0] = FColor(120, 200, 0, 0);
	Layers.Weights1.SetNumZeroed(16);
	Layers.Weights1[0].R = 120;
	const auto Mixed = Read(25.f, 25.f);
	TestTrue(TEXT("跨图同槽合计超过最大单通道，超额按总量归一"), Mixed.Key == 1
		&& FMath::IsNearlyEqual(Mixed.Value, 240.f / 440.f, 1.e-6f) && Read(25.f, 25.f, 0).Value == 0.f);
	Layers.Weights1.Reset();
	Layers.Weights0[0] = FColor(80, 80, 30, 0);
	const auto Base = Read(25.f, 25.f);
	TestTrue(TEXT("剩余底色与同槽显式权重共同参与吸管选择"), Base.Key == 0
		&& FMath::IsNearlyEqual(Base.Value, 95.f / 255.f, 1.e-6f));

	Layers = {};
	Field.GetCellMutable(0, 0).SetVisualBase(1);
	const auto Edge = Read(100.f, 25.f);
	TestTrue(TEXT("无权重图时仍插值相邻底色，同权选小编号，首尾半格不越界"), Edge.Key == 0
		&& Edge.Value == .5f && Read(0.f, 0.f).Value == 1.f && Read(199.f, 199.f).Key == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainPanelBudgetTest, "WarSim.M2.Editor.TerrainPanel.ResizeBudget",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainPanelBudgetTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	if (!InitializeFlatField(*Asset, {192, 128, 100.f})) { return false; }
	Asset->Layers.MaskWidth = 768;
	Asset->Layers.MaskHeight = 512;
	Asset->Layers.Weights0.SetNumZeroed(768 * 512);
	FString Error, Summary;
	TestTrue(TEXT("基础格数允许但附加图超限时，报告目标像素数"),
		!CheckResize(*Asset, {1100, 1100, 100.f}, Error, &Summary) && Error.Contains(TEXT("4400")));
	TestTrue(TEXT("像素预算边界可用且显示估算"),
		CheckResize(*Asset, {1024, 1024, 100.f}, Error, &Summary) && Summary.Contains(TEXT("4096")));
	Asset->Layers = {};
	Asset->Vegetation.Layers.SetNum(64);
	TestTrue(TEXT("对话框预检密度容量，无需先创建 64 张大图"),
		!CheckResize(*Asset, {1100, 1100, 100.f}, Error) && Error.Contains(TEXT("64 MiB")));
	TestTrue(TEXT("预算预检不改变原始尺寸或分配密度"),
		Asset->Field.GridWidth == 192 && Asset->Vegetation.Layers[0].Density.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainLayerLockTest, "WarSim.M2.Editor.TerrainPanel.LayerLock",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainLayerLockTest::RunTest(const FString& Parameters)
{
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	if (!WSFTerrainEditor::InitializeFlatField(*Asset, {3, 3, 100.f})) { return false; }
	WSFTerrainBrush::FSettings Brush;
	Brush.Tool = WSFTerrainBrush::ETool::Paint;
	Brush.PaletteIndex = 2;
	Brush.Strength = 1.f;
	Brush.Radius = 75.f;
	Brush.LockedSurfaces.Add(1);
	auto& Field = Asset->Field;
	Field.GetCellMutable(1, 1).TerrainPaletteIndex = 1;
	Asset->Layers.MaskWidth = Asset->Layers.MaskHeight = 3;
	Asset->Layers.Weights0.Init(FColor(0, 0, 0, 0), 9);
	Asset->Layers.Weights0[4].G = 200;
	FIntRect Dirty;
	auto Stamp = [&]()
	{
		return WSFTerrainBrush::Apply(*Asset, Brush, Field.CellToWorldCenter(1, 1), false, 0.f, Dirty);
	};
	TestTrue(TEXT("跨层混色不能降低锁定通道权重"), !Stamp() && Asset->Layers.Weights0[4].G == 200);
	Asset->Layers.Weights0[4].G = 0;
	TestTrue(TEXT("透明底层同样受锁保护"), !Stamp() && Asset->Layers.Weights0[4].B == 0);
	Brush.LockedSurfaces.Reset();
	TestTrue(TEXT("解锁后可写入"), Stamp() && Field.GetCell(1, 1).TerrainPaletteIndex == 2);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainPanelRepairTest, "WarSim.M2.Editor.TerrainPanel.Repair",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainPanelRepairTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	// 这组操作需要真正的撤销栈，不能占用交互式会话中的历史。
	if (!FApp::IsUnattended() || !GEditor || IsRunningCommandlet()) { return true; }
	auto* Asset = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transactional);
	if (!InitializeFlatField(*Asset, {2, 2, 100.f})) { return false; }
	FString Error;
	auto* Palette = NewObject<UWSFTerrainPalette>();
	InitializeDefaultPalette(*Palette);
	const TArray<FName> Ids{Palette->Entries[0].Id, Palette->Entries[2].Id, Palette->Entries[1].Id};
	auto Args = MakeShared<FJsonObject>();
	Args->SetStringField(TEXT("palette"), Palette->GetPathName());
	Asset->Field.GetCellMutable(0, 0).TerrainPaletteIndex = 1;
	if (!TestTrue(TEXT("首次绑定按面板确认的顺序提交"),
		ExecuteTerrainCommand(*Asset, TEXT("apply_palette"), Args, Error, nullptr, &Ids)))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("保持格号并交换对应的配置"), Asset->Field.GetCell(0, 0).TerrainPaletteIndex == 1
		&& Asset->Palette[1] == Palette->Entries[2].Profile);
	TestFalse(TEXT("已绑定的库禁止重新指定编号顺序"),
		ExecuteTerrainCommand(*Asset, TEXT("apply_palette"), Args, Error, nullptr, &Ids));
	TestTrue(TEXT("一次撤销恢复私有调色板"), GEditor->UndoTransaction() && !Asset->PaletteLibrary && Asset->PaletteIds.IsEmpty());

	auto& Plants = Asset->Vegetation;
	Plants.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	for (FName Id : {FName(TEXT("OldA")), FName(TEXT("OldB")), FName(TEXT("Grass"))})
	{
		auto& Layer = Plants.Layers.AddDefaulted_GetRef();
		Layer.TypeId = Id;
		Layer.Density.Init(uint8(Plants.Layers.Num()), 4);
	}
	TestTrue(TEXT("有多层缺失时仍可逐个修复"), !Asset->ValidateField(Error)
		&& RepairMissingPlant(*Asset, TEXT("OldA"), TEXT("Tree"), Error) && Plants.Layers[0].Density[3] == 1);
	TestFalse(TEXT("禁止覆盖其他已绘制层"), RepairMissingPlant(*Asset, TEXT("OldB"), TEXT("Grass"), Error));
	TestTrue(TEXT("删除最后一个失效层后恢复有效，其他层保持不变"),
		RepairMissingPlant(*Asset, TEXT("OldB"), NAME_None, Error) && Asset->ValidateField(Error)
		&& Plants.Layers.Num() == 2 && Plants.Layers[1].Density[0] == 3);
	TestTrue(TEXT("一次撤销恢复失效层和对应密度"), GEditor->UndoTransaction() && Plants.Layers.Num() == 3
		&& Plants.Layers[1].TypeId == TEXT("OldB") && Plants.Layers[1].Density[0] == 2);
	TestTrue(TEXT("再次撤销恢复改绑前的类型"), GEditor->UndoTransaction() && Plants.Layers[0].TypeId == TEXT("OldA"));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainSoloPreviewTest, "WarSim.M2.Editor.TerrainPanel.SoloPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainSoloPreviewTest::RunTest(const FString& Parameters)
{
	UWorld::InitializationValues Settings;
	Settings.CreateNavigation(false).CreateAISystem(false).CreateFXSystem(false).ShouldSimulatePhysics(false);
	UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, NAME_None, nullptr, true, ERHIFeatureLevel::Num, &Settings);
	if (!World) { return false; }
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Ground = World->SpawnActor<AWSFTerrainActor>();
	if (!Ground) { return false; }
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Ground);
	if (!WSFTerrainEditor::InitializeFlatField(*Asset, {2, 2, 100.f})) { return false; }
	auto& Plants = Asset->Vegetation;
	Plants.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	// 两层均使用实体，避免本机显示密度设置影响数量。第一层 1 株，第二层 2 株。
	for (FName Id : {FName(TEXT("Tree")), FName(TEXT("Shrub"))})
	{
		auto* Type = Plants.Library->Find(Id);
		Type->Kind = EWSFVegetationKind::Solid;
		Type->DensityPerCell = 1.f;
		auto& Layer = Plants.Layers.AddDefaulted_GetRef();
		Layer.TypeId = Id;
		Layer.Density.SetNumZeroed(4);
		Layer.Density[0] = 255;
		if (Id == TEXT("Shrub")) { Layer.Density[1] = 255; }
	}
	Ground->SetFieldAsset(Asset);
	TestEqual(TEXT("两种类型共 3 株"), WSFVegetationView::Refresh(*Ground, *Asset), 3);
	TestEqual(TEXT("独显乔木移除其他批次"), WSFVegetationView::RefreshType(*Ground, *Asset, TEXT("Tree")), 1);
	TestEqual(TEXT("切换类型完整更新"), WSFVegetationView::RefreshType(*Ground, *Asset, TEXT("Shrub")), 2);
	TestTrue(TEXT("恢复全图且密度未变"), WSFVegetationView::Refresh(*Ground, *Asset) == 3
		&& Plants.Layers.Num() == 2 && Plants.Layers[1].Density[1] == 255);
	return true;
}

#endif

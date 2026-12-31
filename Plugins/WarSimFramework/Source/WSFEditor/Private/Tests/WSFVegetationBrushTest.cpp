// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainBrush.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFTerrainStrokeChange.h"
#include "Terrain/WSFVegetation.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFVegetationBrushTest, "WarSim.M2.Editor.TerrainBrush.Vegetation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFVegetationBrushTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	using WSFTerrainEditor::FStrokeChange;
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	WSFTerrainEditor::InitializeFlatField(*Asset, {35, 19, 100.f});
	auto& Field = Asset->Field;
	auto& Data = Asset->Vegetation;
	FSettings Brush;
	Brush.Tool = ETool::Vegetation;
	Brush.VegetationId = TEXT("Tree");
	Brush.Radius = 90.f;
	Brush.Strength = .5f;
	Brush.VegetationDensity = .5f;
	FIntRect Cells, Pixels;
	FStrokeChange Initial(*Asset);
	const FVector2f Corner = Field.CellToWorldCenter(34, 18);
	auto Stamp = [&](FStrokeChange* Change) { return Apply(*Asset, Brush, Corner, false, 0.f, Cells, &Pixels, Change); };
	TestTrue(TEXT("未配置库时拒绝写入"), !Stamp(&Initial) && Data.Layers.IsEmpty());
	Data.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	Brush.bErase = true;
	TestTrue(TEXT("空白擦除不产生图层"), !Stamp(&Initial) && Data.Layers.IsEmpty());
	Brush.bErase = false;
	Brush.bSmooth = true;
	TestTrue(TEXT("空白平滑不产生图层"), !Stamp(&Initial) && Data.Layers.IsEmpty());
	Brush.bSmooth = false;
	if (!TestTrue(TEXT("非零原点上的角落喷刷，密度上限与强度独立"), Stamp(&Initial)
		&& Data.Layers.Num() == 1 && Data.Layers[0].Density.Num() == Field.Cells.Num()
		&& Data.Layers[0].Density.Last() == 64 && Cells == FIntRect(34, 18, 35, 19) && Pixels.IsEmpty())) { return false; }
	TestTrue(TEXT("重复盖章向半密度靠近，不备份整张空层"), Stamp(&Initial) && Data.Layers[0].Density.Last() == 96
		&& Initial.NumSavedDensities() == 0 && Initial.NumSavedCells() == 0 && Initial.NumSavedPixels() == 0);
	for (int32 Repeat = 0; Repeat < 2; ++Repeat)
	{
		Initial.Revert(Asset);
		TestTrue(TEXT("首笔撤销移除新增的空层存储"), Data.Layers.IsEmpty());
		Initial.Apply(Asset);
		if (!TestTrue(TEXT("首笔重做恢复整笔结果"), Data.Layers.Num() == 1 && Data.Layers[0].TypeId == Brush.VegetationId
			&& Data.Layers[0].Density.Last() == 96)) { return false; }
	}
	Brush.VegetationDensity = .1f;
	TestTrue(TEXT("低密度画笔不会削弱现有高密度"), !Stamp(nullptr) && Data.Layers[0].Density.Last() == 96);
	Brush.VegetationDensity = 1.f;
	Brush.bErase = true;
	FStrokeChange Reduction(*Asset);
	TestTrue(TEXT("已有层的两次重叠擦除只备份末尾 3 × 3 格"), Stamp(&Reduction) && Stamp(&Reduction)
		&& Data.Layers[0].Density.Last() == 24 && Reduction.NumSavedDensities() == 9);
	Brush.VegetationId = TEXT("Grass");
	Brush.bErase = false;
	TestTrue(TEXT("一笔不能中途换类型并错误覆盖撤销记录"), !Stamp(&Reduction) && Data.Layers.Num() == 1);
	TestTrue(TEXT("不同笔画可叠加不同植被类型"), Stamp(nullptr) && Data.Layers.Num() == 2);
	Reduction.Revert(Asset);
	if (!TestTrue(TEXT("局部撤销不影响另一层"), Data.Layers.Num() == 2 && Data.Layers[0].Density.Last() == 96
		&& Data.Layers[1].Density.Last() == 128)) { return false; }
	Reduction.Apply(Asset);
	TestTrue(TEXT("局部重做及原逻辑地表保持"), Data.Layers[0].Density.Last() == 24 && Data.Layers[1].Density.Last() == 128
		&& Field.Cells.Last().BaseHeight == 0.f && Field.Cells.Last().TerrainPaletteIndex == 0 && !Asset->Layers.HasImages());
	FString Error;
	TestTrue(TEXT("喷刷后的植被数据通过场地校验"), Asset->ValidateField(Error));

	Brush.VegetationId = TEXT("Missing");
	TestFalse(TEXT("未注册类型不创建密度图"), Stamp(nullptr));
	Brush.VegetationId = TEXT("Tree");
	Brush.VegetationDensity = std::numeric_limits<float>::quiet_NaN();
	TestFalse(TEXT("非有限密度不写入"), Stamp(nullptr));
	Brush.VegetationDensity = 1.f;
	Data.Layers[0].Density.Pop();
	TestFalse(TEXT("拒绝长度损坏的密度图"), Stamp(nullptr));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFVegetationSmoothTest, "WarSim.M2.Editor.TerrainBrush.VegetationSmooth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFVegetationSmoothTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	WSFTerrainEditor::InitializeFlatField(*Asset, {9, 7, 100.f});
	Asset->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	auto& Field = Asset->Field;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	FSettings Brush;
	Brush.Tool = ETool::Vegetation;
	Brush.VegetationId = TEXT("Shrub");
	Brush.Strength = 1.f;
	Brush.Falloff = 0.f;
	Brush.Radius = 90.f;
	FIntRect Dirty;
	auto Stamp = [&]() { return Apply(*Asset, Brush, Center, false, 0.f, Dirty); };
	if (!TestTrue(TEXT("创建单格灌木"), Stamp() && !Asset->Vegetation.Layers.IsEmpty())) { return false; }
	auto& Density = Asset->Vegetation.Layers[0].Density;
	const int32 I = Field.GetCellIndex(4, 3);
	Brush.bErase = true;
	Brush.bSmooth = true;
	Brush.Radius = 600.f;
	TestTrue(TEXT("Shift 优先于 Alt，原单点均匀扩散"), Stamp() && Density[I] == 64
		&& Density[I - 9] == 32 && Density[I + 9] == 32 && Density[I - 1] == 32 && Density[I + 1] == 32
		&& Density[I - 10] == 16 && Density[I + 10] == 16 && Dirty == FIntRect(3, 2, 6, 5));
	Density.Init(90, Field.Cells.Num());
	TestFalse(TEXT("平滑不会在逻辑格边缘补出零值"), Stamp());
	Brush.bErase = false;
	Brush.bSmooth = false;
	Brush.Radius = 400.f;
	Brush.Falloff = 1.f;
	Density.Init(0, Field.Cells.Num());
	TestTrue(TEXT("圆心与半径中点按衰减喷刷"), Stamp() && Density[I] == 255 && Density[I + 2] == 128 && Density[I + 4] == 0);
	return true;
}

#endif

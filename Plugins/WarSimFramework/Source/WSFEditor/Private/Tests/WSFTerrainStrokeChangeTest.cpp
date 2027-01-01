// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainStrokeChange.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainStrokeChangeTest, "WarSim.M2.Editor.TerrainStrokeChange",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainStrokeChangeTest::RunTest(const FString& Parameters)
{
	using WSFTerrainEditor::FStrokeChange;
	auto* Asset = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transactional);
	WSFTerrainEditor::InitializeFlatField(*Asset, {35, 19, 100.f});
	auto& Field = Asset->Field;
	auto& Layers = Asset->Layers;
	// 用宽高均非块长整数倍的场地覆盖末行、末列，重叠拖动必须保留最初值。
	FStrokeChange Stroke(*Asset);
	Stroke.Capture(*Asset, FIntRect(33, 17, 35, 19));
	auto& Corner = Field.GetCellMutable(34, 18);
	Corner.BaseHeight = 20.f;
	const int32 FirstCount = Stroke.NumSavedCells();
	Stroke.Capture(*Asset, FIntRect(34, 18, 35, 19));
	TestTrue(TEXT("同块重复命中只保存右上角的 3 × 3 格"), FirstCount == 9 && Stroke.NumSavedCells() == FirstCount);
	Corner.BaseHeight = 30.f;
	Stroke.Capture(*Asset, FIntRect(0, 0, 2, 1));
	Field.Cells[0].TerrainPaletteIndex = 1;
	Stroke.Revert(Asset);
	TestTrue(TEXT("相隔的两块同时恢复笔前状态"), Corner.BaseHeight == 0.f && Field.Cells[0].TerrainPaletteIndex == 0);
	Stroke.Apply(Asset);
	TestTrue(TEXT("重做恢复最后一章"), Corner.BaseHeight == 30.f && Field.Cells[0].TerrainPaletteIndex == 1);

	// 模拟在已有一组权重时新增第二组。已存在的图只有像素块进入撤销栈，
	// 新增的图反复撤销和重做时转移所有权，不能丢失另一组的尺寸或数据。
	Layers.MaskWidth = 70;
	Layers.MaskHeight = 38;
	Layers.Weights0.SetNumZeroed(70 * 38);
	const FIntRect Pixels(67, 35, 70, 38);
	FStrokeChange Paint(*Asset);
	Paint.Capture(*Asset, FIntRect(), Pixels);
	Layers.Weights0.Last().R = 42;
	Layers.Weights1.SetNumZeroed(70 * 38);
	Layers.Weights1.Last().B = 17;
	Paint.Capture(*Asset, FIntRect(), Pixels);
	Layers.Weights0.Last().R = 77;
	TestTrue(TEXT("只备份先前存在的权重块"), Paint.NumSavedCells() == 0 && Paint.NumSavedPixels() == 36);
	for (int32 Repeat = 0; Repeat < 2; ++Repeat)
	{
		Paint.Revert(Asset);
		TestTrue(TEXT("撤销只移除新增组"), Layers.Weights1.IsEmpty() && Layers.Weights0.Last().R == 0
			&& Layers.MaskWidth == 70 && Layers.MaskHeight == 38);
		Paint.Apply(Asset);
		TestTrue(TEXT("重做两组权重"), Layers.Weights0.Last().R == 77
			&& Layers.Weights1.Num() == 70 * 38 && Layers.Weights1.Last().B == 17);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainStrokeSnapshotTest, "WarSim.M2.Editor.TerrainStrokeSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainStrokeSnapshotTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet() || !GEditor || GUndo)
	{
		AddInfo(TEXT("撤销快照对照仅在没有其他活动事务的无人值守编辑器运行"));
		return true;
	}

	// 与随分支山谷示例的逻辑格、细节图和权重图尺寸一致，使用内存数据避免图片解码和视口干扰。
	auto* Asset = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transactional);
	WSFTerrainEditor::InitializeFlatField(*Asset, {192, 128, 100.f});
	auto& Layers = Asset->Layers;
	Layers.DetailWidth = Layers.MaskWidth = 768;
	Layers.DetailHeight = Layers.MaskHeight = 512;
	Layers.DetailCm.Init(2.f, 768 * 512);
	Layers.Weights0.Init(FColor(120, 135, 0, 0), 768 * 512);

	// 每次新建事务以免引擎跳过同对象的重复 Modify。计时仅覆盖按下时保存旧值，
	// 排除共同的事务开启和关闭、实际盖章、预览网格刷新。耗时只记录，不作为通过门槛。
	TArray<double> WholeMs, SculptMs, PaintMs;
	int32 SavedCells = 0;
	int32 SavedPixels = 0, PaintedCells = 0;
	for (int32 Sample = 0; Sample < 5; ++Sample)
	{
		FScopedTransaction Transaction(FText::FromString(TEXT("地形落笔快照对照")));
		if (!TestTrue(TEXT("全量事务可用"), Transaction.IsOutstanding() && GUndo)) { return false; }
		const double Start = FPlatformTime::Seconds();
		const bool bRecorded = Asset->Modify(false);
		WholeMs.Add((FPlatformTime::Seconds() - Start) * 1000.);
		Transaction.Cancel();
		if (!TestTrue(TEXT("旧路径实际记录了资产"), bRecorded)) { return false; }

		const double BeforeSculpt = FPlatformTime::Seconds();
		auto Sculpt = MakeUnique<WSFTerrainEditor::FStrokeChange>(*Asset);
		Sculpt->Capture(*Asset, FIntRect(92, 60, 100, 68));
		SculptMs.Add((FPlatformTime::Seconds() - BeforeSculpt) * 1000.);
		SavedCells = Sculpt->NumSavedCells();
		const double BeforePaint = FPlatformTime::Seconds();
		auto Paint = MakeUnique<WSFTerrainEditor::FStrokeChange>(*Asset);
		Paint->Capture(*Asset, FIntRect(92, 60, 100, 68), FIntRect(368, 240, 400, 272));
		PaintMs.Add((FPlatformTime::Seconds() - BeforePaint) * 1000.);
		SavedPixels = Paint->NumSavedPixels();
		PaintedCells = Paint->NumSavedCells();
	}
	WholeMs.Sort();
	SculptMs.Sort();
	PaintMs.Sort();
	AddInfo(FString::Printf(TEXT("地形落笔快照 5 次中位数 | Modify %.4f ms（%d 格、细节及权重各 %d 像素）")
		TEXT(" | 雕刻 %.4f ms（%d 格） | 涂绘 %.4f ms（%d 像素、%d 格）"),
		WholeMs[2], Asset->Field.Cells.Num(), Layers.DetailCm.Num(), SculptMs[2], SavedCells, PaintMs[2], SavedPixels, PaintedCells));
	TestTrue(TEXT("默认半径四格只快照局部数据"), SavedCells == 1024 && PaintedCells == 1024 && SavedPixels == 1024);
	return true;
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainBrush.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainStrokeChange.h"
#include <limits>

/** 以内存场地校验单次盖章。工具状态、撤销和场地选择属于关卡编辑模式。 */
namespace WSFTerrainBrushTests
{
	static UWSFBattleFieldAsset* MakeField()
	{
		auto* Asset = NewObject<UWSFBattleFieldAsset>();
		Asset->Palette.Add(NewObject<UWSFTerrainProfile>());
		Asset->Palette.Add(NewObject<UWSFTerrainProfile>());
		Asset->Field.Initialize(9, 7, 120.f, FVector2f(-1600.f, 440.f));
		return Asset;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushHeightTest, "WarSim.M2.Editor.TerrainBrush.Height",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushHeightTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	Field.GetCellMutable(4, 3).TerrainPaletteIndex = 1;
	FSettings Brush;
	Brush.Radius = 300.f;
	Brush.Falloff = 1.f;
	FIntRect Dirty;
	TestTrue(TEXT("偏移原点上的圆形雕刻"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	TestTrue(TEXT("脏区右上界不包含在内"), Dirty == FIntRect(2, 1, 7, 6));
	TestEqual(TEXT("默认强度抬升四分之一格"), Field.GetCell(4, 3).BaseHeight, 30.f);
	TestTrue(TEXT("受力由中心向边缘递减"), Field.GetCell(5, 3).BaseHeight > Field.GetCell(6, 3).BaseHeight
		&& Field.GetCell(6, 3).BaseHeight > 0.f);
	TestEqual(TEXT("包围盒角落在圆外"), Field.GetCell(2, 1).BaseHeight, 0.f);
	TestTrue(TEXT("反向雕刻"), Apply(*Asset, Brush, Center, true, 0.f, Dirty));
	TestEqual(TEXT("中心回到原高"), Field.GetCell(4, 3).BaseHeight, 0.f);

	Brush.Tool = ETool::Flatten;
	Brush.Strength = 1.f;
	Brush.Falloff = 0.f;
	Brush.Radius = 150.f;
	TestTrue(TEXT("平整沿用落笔高度"), Apply(*Asset, Brush, Center, true, -25.f, Dirty));
	TestEqual(TEXT("硬边邻格直接达到目标"), Field.GetCell(4, 2).BaseHeight, -25.f);
	TestEqual(TEXT("修改高度保留地表"), Field.GetCell(4, 3).TerrainPaletteIndex, uint8(1));
	TestFalse(TEXT("重复平整没有额外修改"), Apply(*Asset, Brush, Center, false, -25.f, Dirty));
	TestTrue(TEXT("无变化时清除上次脏区"), Dirty == FIntRect());
	TestTrue(TEXT("笔刷允许部分越过边界"), Apply(*Asset, Brush, Field.CellToWorldCenter(0, 0), false, 20.f, Dirty));
	TestTrue(TEXT("边界裁剪"), Dirty == FIntRect(0, 0, 2, 2));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushNormalTest, "WarSim.M2.Editor.TerrainBrush.Normal",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushNormalTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	FSettings Brush;
	Brush.Radius = 300.f;
	Brush.Falloff = 0.f;
	FIntRect Dirty;

	// 双轴斜面每格高差为 +80、-90 cm，向上单位法线的 Z 分量为 120/170。
	// 沿法线偏移 30 cm 时，原 XY 处的高度应增加 42.5 cm，整笔内的切平面保持平行。
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			Field.GetCellMutable(X, Y).BaseHeight = 80.f * (X - 4) - 90.f * (Y - 3);
		}
	}
	TestTrue(TEXT("沿斜坡法线雕刻"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	TestEqual(TEXT("中心沿法线抬升四分之一格"), Field.GetCell(4, 3).BaseHeight, 42.5f);
	TestEqual(TEXT("同一笔读取相同的原始斜率"), Field.GetCell(5, 3).BaseHeight, 122.5f);
	TestEqual(TEXT("斜坡圆外格心保持原值"), Field.GetCell(7, 3).BaseHeight, 240.f);
	TestTrue(TEXT("反向沿法线下沉"), Apply(*Asset, Brush, Center, true, 0.f, Dirty));
	TestEqual(TEXT("斜率未变处反向等距复原"), Field.GetCell(4, 3).BaseHeight, 0.f);

	Field.Initialize(3, 1, 120.f);
	Field.GetCellMutable(1, 0).BaseHeight = 50000.f;
	TestTrue(TEXT("单行孤峰仍可雕刻"), Apply(*Asset, Brush, Field.CellToWorldCenter(1, 0), false, 0.f, Dirty));
	TestEqual(TEXT("孤峰不会放大自身高度差"), Field.GetCell(1, 0).BaseHeight, 50030.f);
	TestEqual(TEXT("场地边缘不外推陡坡"), Field.GetCell(0, 0).BaseHeight, 30.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushSmoothTest, "WarSim.M2.Editor.TerrainBrush.Smooth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushSmoothTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	Field.GetCellMutable(4, 3).BaseHeight = 160.f;
	FSettings Brush;
	Brush.Tool = ETool::Smooth;
	Brush.Radius = 300.f;
	Brush.Strength = 1.f;
	Brush.Falloff = 0.f;
	FIntRect Dirty;
	TestTrue(TEXT("消除孤立尖峰"), Apply(*Asset, Brush, Field.CellToWorldCenter(4, 3), false, 0.f, Dirty));
	TestTrue(TEXT("只刷新真正改变的九格"), Dirty == FIntRect(3, 2, 6, 5));
	TestEqual(TEXT("中心权重四分之一"), Field.GetCell(4, 3).BaseHeight, 40.f);
	TestEqual(TEXT("先处理的邻格"), Field.GetCell(3, 3).BaseHeight, 20.f);
	TestEqual(TEXT("后处理的邻格仍读取原始高度"), Field.GetCell(5, 3).BaseHeight, 20.f);
	TestEqual(TEXT("斜向邻格"), Field.GetCell(5, 4).BaseHeight, 10.f);
	TestEqual(TEXT("单章不会二次扩散"), Field.GetCell(6, 3).BaseHeight, 0.f);

	for (auto& Cell : Field.Cells)
	{
		Cell.BaseHeight = -120.f;
	}
	TestFalse(TEXT("边界平地不向零高程收缩"), Apply(*Asset, Brush, Field.Origin2D, false, 0.f, Dirty));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushPaintTest, "WarSim.M2.Editor.TerrainBrush.Paint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushPaintTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	Field.GetCellMutable(4, 3).BaseHeight = -81.f;
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.Radius = 480.f;
	Brush.Strength = 0.25f;
	Brush.Falloff = 1.f;
	Brush.PaletteIndex = 1;
	FIntRect Dirty;
	TestTrue(TEXT("轻刷时主地表仍为底色"), Apply(*Asset, Brush, Center, false, 0.f, Dirty)
		&& Field.GetCell(4, 3).TerrainPaletteIndex == 0);
	TestTrue(TEXT("连续轻刷累积超过底色后切换主地表"), Apply(*Asset, Brush, Center, false, 0.f, Dirty)
		&& Apply(*Asset, Brush, Center, false, 0.f, Dirty) && Field.GetCell(4, 3).TerrainPaletteIndex == 1);
	TestEqual(TEXT("保留原有高程"), Field.GetCell(4, 3).BaseHeight, -81.f);
	TestEqual(TEXT("弱涂绘保留外圈"), Field.GetCell(6, 3).TerrainPaletteIndex, uint8(0));
	Brush.Strength = 1.f;
	TestTrue(TEXT("强涂绘覆盖衰减带"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	TestEqual(TEXT("外圈地表写入"), Field.GetCell(6, 3).TerrainPaletteIndex, uint8(1));

	Brush.Strength = 0.1f;
	Brush.Radius = Field.CellSize;
	TestTrue(TEXT("小笔刷在角点仍能涂绘"), Apply(*Asset, Brush, Field.Origin2D, false, 0.f, Dirty));
	TestTrue(TEXT("只修改左下角一格"), Dirty == FIntRect(0, 0, 1, 1));
	FString Error;
	TestTrue(TEXT("操作后通过运行时校验"), Asset->ValidateField(Error));
	Brush.PaletteIndex = 2;
	TestFalse(TEXT("拒绝越界地表编号"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	Asset->Palette.Add(nullptr);
	TestFalse(TEXT("拒绝空地表配置"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	TestEqual(TEXT("无效涂绘保留原地表"), Field.GetCell(4, 3).TerrainPaletteIndex, uint8(1));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushLivePaletteTest, "WarSim.M2.Editor.TerrainBrush.LivePalette",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushLivePaletteTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto* Library = NewObject<UWSFTerrainPalette>(Asset);
	auto& Entries = Library->Entries;
	Entries.SetNum(2);
	Entries[0].Id = TEXT("Base");
	Entries[1].Id = TEXT("Layer");
	Entries[0].Profile = Asset->Palette[0];
	Entries[1].Profile = Asset->Palette[1];
	FString Error;
	if (!TestTrue(TEXT("绑定共享地表库"), Asset->ApplyPalette(Library, Error))) { return false; }

	// 库内同一标识换了配置，旧配置被删除后场地快照只剩空指针，实际库仍可正常解析。
	Entries[1].Profile = NewObject<UWSFTerrainProfile>(Library);
	Asset->Palette[1] = nullptr;
	WSFTerrainEditor::FStrokeChange Stroke(*Asset);
	TestTrue(TEXT("落笔预检使用现行共享配置"), Asset->ValidateField(Error) && CanPaintSurface(*Asset, 1, &Stroke));
	Entries.Swap(0, 1);
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 1;
	Brush.Radius = 30.f;
	Brush.Strength = 1.f;
	FIntRect Dirty;
	auto Stamp = [&](int32 X)
	{
		return Apply(*Asset, Brush, Asset->Field.CellToWorldCenter(X, 3), false, 0.f, Dirty, nullptr, &Stroke);
	};
	TestTrue(TEXT("重排后仍按稳定标识涂绘，保留原快照"), Stamp(4) && Stamp(5) && !Asset->Palette[1]
		&& Asset->Field.GetCell(4, 3).TerrainPaletteIndex == 1 && Asset->ValidateField(Error));
	Asset->Palette[1] = Entries[0].Profile;
	Entries[0].Profile = nullptr;
	TestTrue(TEXT("快照有效也不能掩盖现行配置缺失"), !CanPaintSurface(*Asset, 1, &Stroke)
		&& !Stamp(6) && Dirty.IsEmpty() && Asset->Field.GetCell(6, 3).TerrainPaletteIndex == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushWeightsTest, "WarSim.M2.Editor.TerrainBrush.Weights",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushWeightsTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	auto& L = Asset->Layers;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 1;
	Brush.Strength = .25f;
	Brush.Falloff = 1.f;
	Brush.Radius = 4.f * Field.CellSize;
	FIntRect Cells, Pixels;
	auto Stamp = [&]() { return Apply(*Asset, Brush, Center, false, 0.f, Cells, &Pixels); };
	if (!TestTrue(TEXT("无图时按场地尺寸创建需要的一组"), Stamp() && L.MaskWidth == 9
		&& L.MaskHeight == 7 && L.Weights0.Num() == 63 && L.Weights1.IsEmpty())) { return false; }
	const int32 I = Field.GetCellIndex(4, 3);
	TestTrue(TEXT("中心和半径中点按强度及平滑衰减混入，边界不变"),
		L.Weights0[I].G == 64 && L.Weights0[I + 2].G == 32 && L.Weights0[I + 4].G == 0);
	TestTrue(TEXT("再次涂绘逐渐加深，林地尚未超过原始底层"), Stamp()
		&& L.Weights0[I].G == 112 && Field.Cells[I].TerrainPaletteIndex == 0);

	// 独立分辨率、非方形像素和重新映射的第二组 Alpha。第一组两层的原始总量超过 1。
	L.MaskWidth = 27;
	L.LayerSlots = {0, 0, 2, 3, 4, 5, 6, 1};
	L.Weights0.Init(FColor(180, 180, 0, 0), 27 * 7);
	Brush.Radius = Field.CellSize;
	Brush.Strength = .5f;
	Brush.Falloff = 0.f;
	const int32 J = 3 * 27 + 13;
	// 每像素 40 × 120 cm。120 cm 半径内为中心及左右各两个像素，正好压线的像素不参与。
	if (!TestTrue(TEXT("原分辨率下覆盖五个横向像素，横跨三格"), Stamp() && Pixels == FIntRect(11, 3, 16, 4)
		&& Cells == FIntRect(3, 3, 6, 4) && L.Weights1.Num() == 27 * 7)) { return false; }
	TestTrue(TEXT("等比例混入第二组 A，保留旧层比例和圆外数据"),
		L.Weights1[J] == FColor(0, 0, 0, 128) && L.Weights0[J].R + L.Weights0[J].G == 127
		&& FMath::Abs(int32(L.Weights0[J].R) - L.Weights0[J].G) == 1
		&& L.Weights0[J + 3] == FColor(180, 180, 0, 0) && L.Weights1[J + 3] == FColor(0, 0, 0, 0));
	Brush.Strength = 1.f;
	TestTrue(TEXT("满强度清除其他权重，饱和后不重复提交"), Stamp() && L.Weights1[J].A == 255
		&& L.Weights0[J] == FColor(0, 0, 0, 0) && !Stamp() && Pixels == FIntRect() && Cells == FIntRect());
	FString Error;
	TestTrue(TEXT("混合后地表配置有效"), Asset->ValidateField(Error));
	L.LayerSlots[7] = 0;
	L.BakeSurfaces(Field, FIntRect(0, 0, Field.GridWidth, Field.GridHeight));
	TestTrue(TEXT("新地表自动接入未使用通道，保留旧图和非零通道的映射"), Stamp()
		&& PaintChannel(*Asset, 1) != INDEX_NONE && L.Slot(0) == 0 && L.Slot(1) == 0 && L.Slot(7) == 0
		&& L.Weights0[J + 3] == FColor(180, 180, 0, 0) && L.Weights1[J].A == 0
		&& Field.GetCell(4, 3).TerrainPaletteIndex == 1 && Asset->ValidateField(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainAutoChannelTest, "WarSim.M2.Editor.TerrainBrush.AutoChannel",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainAutoChannelTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	using WSFTerrainEditor::FStrokeChange;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	while (Asset->Palette.Num() < 10) { Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset)); }
	auto& Field = Asset->Field;
	auto& Layers = Asset->Layers;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	const auto& Cell = Field.GetCell(4, 3);
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 9;
	Brush.Radius = 20.f;
	Brush.Strength = 1.f;
	FIntRect Cells, Pixels;
	auto Stamp = [&](FStrokeChange* Undo = nullptr)
	{
		return Apply(*Asset, Brush, Center, false, 0.f, Cells, &Pixels, Undo);
	};

	TestTrue(TEXT("新图未分配通道仍可选择第十种地表"), PaintChannel(*Asset, 9) == INDEX_NONE
		&& CanPaintSurface(*Asset, 9) && !CanPaintSurface(*Asset, 10));
	Brush.bErase = true;
	TestFalse(TEXT("未绑定地表无法擦除"), Stamp());
	Brush.bErase = false;
	Brush.bSmooth = true;
	TestFalse(TEXT("未绑定地表无法平滑"), Stamp());
	Brush.bSmooth = false;
	Brush.LockedSurfaces.Add(0);
	FStrokeChange Locked(*Asset);
	TestTrue(TEXT("底色锁定时空刷不分配映射、图像或撤销块"), !Stamp(&Locked) && !Stamp(&Locked)
		&& Layers.LayerSlots.IsEmpty() && !Layers.HasImages() && Locked.NumSavedCells() == 0);
	Brush.LockedSurfaces.Reset();
	FStrokeChange Initial(*Asset);
	if (!TestTrue(TEXT("初次落色自动选择空通道并同步主地表"), Stamp(&Initial)
		&& Layers.LayerSlots.Num() == 8 && PaintChannel(*Asset, 9) != INDEX_NONE
		&& Cell.TerrainPaletteIndex == 9 && Cell.VisualBase() == 0)) { return false; }
	const auto Assigned = Layers.LayerSlots;
	Initial.Revert(Asset);
	TestTrue(TEXT("首次撤销恢复默认空映射和空图"), Layers.LayerSlots.IsEmpty() && !Layers.HasImages()
		&& Layers.MaskWidth == 0 && Layers.MaskHeight == 0 && Cell.TerrainPaletteIndex == 0);
	Initial.Apply(Asset);
	TestTrue(TEXT("首次重做恢复原通道分配"), Layers.LayerSlots == Assigned && Cell.TerrainPaletteIndex == 9);
	Initial.Revert(Asset);

	// 末像素偏离格心。两个同编号通道也有独立数据，不可因为主地表未使用它们就擅自覆盖。
	Layers.MaskWidth = Field.GridWidth * 3;
	Layers.MaskHeight = Field.GridHeight;
	Layers.LayerSlots = {1, 0, 2, 3, 1, 5, 6, 7};
	Layers.Weights0.SetNumZeroed(Layers.MaskWidth * Layers.MaskHeight);
	Layers.Weights1.SetNumZeroed(Layers.MaskWidth * Layers.MaskHeight);
	Layers.Weights0.Last() = FColor(1, 1, 1, 1);
	Layers.Weights1.Last() = FColor(1, 1, 1, 1);
	const auto OriginalSlots = Layers.LayerSlots;
	FStrokeChange Full(*Asset);
	TestTrue(TEXT("八通道均有值时拒绝新层，已有层仍可画"), !CanPaintSurface(*Asset, 9, &Full)
		&& CanPaintSurface(*Asset, 1) && !Stamp(&Full) && Cells.IsEmpty() && Pixels.IsEmpty()
		&& Layers.LayerSlots == OriginalSlots && Full.NumSavedPixels() == 0);

	Layers.Weights1.Last().B = 0;
	const auto Before = Layers.Weights1;
	FStrokeChange Reused(*Asset);
	const int32 Middle = 3 * Layers.MaskWidth + 13;
	if (!TestTrue(TEXT("擦空后复用唯一空通道并保留其他层"), CanPaintSurface(*Asset, 9, &Reused)
		&& Stamp(&Reused) && PaintChannel(*Asset, 9) == 6 && Layers.Weights1[Middle].B == 255
		&& Layers.Weights1.Last() == Before.Last() && Cell.TerrainPaletteIndex == 9)) { return false; }
	for (int32 Pass = 0; Pass < 2; ++Pass)
	{
		Reused.Revert(Asset);
		TestTrue(TEXT("局部撤销同时恢复显式映射与原像素"), Layers.LayerSlots == OriginalSlots
			&& Layers.Weights1 == Before && Cell.TerrainPaletteIndex == 0);
		Reused.Apply(Asset);
		TestTrue(TEXT("局部重做同时恢复分配、像素和主地表"), PaintChannel(*Asset, 9) == 6
			&& Layers.Weights1[Middle].B == 255 && Cell.TerrainPaletteIndex == 9);
	}
	FString Error;
	TestTrue(TEXT("重映射后的场地有效"), Asset->ValidateField(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainWeightModifiersTest, "WarSim.M2.Editor.TerrainBrush.WeightModifiers",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainWeightModifiersTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	auto& L = Asset->Layers;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 1;
	Brush.Falloff = 0.f;
	Brush.Strength = 1.f;
	Brush.Radius = 2.f * Field.CellSize;
	FIntRect Cells, Pixels;
	auto Stamp = [&]() { return Apply(*Asset, Brush, Center, false, 0.f, Cells, &Pixels); };
	Brush.bErase = true;
	TestTrue(TEXT("空场地擦除不分配权重图"), !Stamp() && !L.HasImages());
	Brush.bSmooth = true;
	TestTrue(TEXT("空场地平滑不分配权重图"), !Stamp() && !L.HasImages());

	// 两组各有一个不透明材质。平滑后每个像素仍应刚好覆盖底色，不能引入第三种材质。
	L.MaskWidth = Field.GridWidth;
	L.MaskHeight = Field.GridHeight;
	L.LayerSlots = {0, 2, 3, 4, 5, 6, 7, 1};
	L.Weights0.Init(FColor(255, 0, 0, 0), Field.Cells.Num());
	L.Weights1.SetNumZeroed(Field.Cells.Num());
	const int32 I = Field.GetCellIndex(4, 3);
	L.Weights0[I].R = 0;
	L.Weights1[I].A = 255;
	if (!TestTrue(TEXT("Shift 优先于 Alt 并处理重映射通道"), Stamp() && L.Weights1[I].A == 64
		&& Pixels == FIntRect(3, 2, 6, 5) && Cells == Pixels)) { return false; }
	TestTrue(TEXT("平滑读取盖章之前的三行，四个方向对称"), L.Weights1[I - 1].A == 32
		&& L.Weights1[I + 1].A == 32 && L.Weights1[I - 9].A == 32 && L.Weights1[I + 9].A == 32
		&& L.Weights1[I + 10].A == 16 && L.Weights1[I - 10].A == 16);
	for (int32 K = 0; K < Field.Cells.Num(); ++K)
	{
		if (!TestTrue(TEXT("两层之间不露底，平滑后的主导层为零号地表"), L.Weights0[K].R + L.Weights1[K].A == 255
			&& Field.Cells[K].TerrainPaletteIndex == 0)) { return false; }
	}

	Brush.bSmooth = false;
	Brush.Strength = .5f;
	Brush.Radius = Field.CellSize;
	TestTrue(TEXT("擦除只减所选通道并还给底色"), Stamp() && L.Weights1[I].A == 32 && L.Weights0[I].R == 191);
	for (int32 N = 0; N < 6; ++N) { Stamp(); }
	TestTrue(TEXT("重复轻擦能擦净，空白处不提交"), L.Weights1[I].A == 0 && !Stamp() && Cells.IsEmpty() && Pixels.IsEmpty());
	Brush.bSmooth = true;
	L.Weights0.Init(FColor(125, 0, 0, 0), Field.Cells.Num());
	L.Weights1.Init(FColor(0, 0, 0, 90), Field.Cells.Num());
	Brush.Radius = Field.CellSize * 12;
	TestFalse(TEXT("平坦密度在整幅图及边缘不变"), Stamp());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainRepeatedSlotsTest, "WarSim.M2.Editor.TerrainBrush.RepeatedSlots",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainRepeatedSlotsTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	const auto& Field = Asset->Field;
	auto& L = Asset->Layers;
	L.MaskWidth = Field.GridWidth;
	L.MaskHeight = Field.GridHeight;
	L.LayerSlots = {1, 0, 0, 0, 0, 1, 0, 0};
	L.Weights1.SetNumZeroed(Field.Cells.Num());
	const int32 I = Field.GetCellIndex(4, 3);
	L.Weights1[I].G = 255;
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 1;
	Brush.Radius = 2.f * Field.CellSize;
	Brush.Falloff = 0.f;
	Brush.Strength = 1.f;
	FIntRect Dirty;
	auto Stamp = [&](WSFTerrainEditor::FStrokeChange* Change = nullptr)
	{
		return Apply(*Asset, Brush, Field.CellToWorldCenter(4, 3), false, 0.f, Dirty, nullptr, Change);
	};
	Brush.bSmooth = true;
	if (!TestTrue(TEXT("只导入后组时仍可平滑，前组保持未分配"), Stamp() && L.Weights0.IsEmpty()
		&& L.Weights1[I].G == 64 && L.Weights1[I + 1].G == 32)) { return false; }
	Brush.bSmooth = false;
	Brush.bErase = true;
	TestTrue(TEXT("只擦除后组不创建前组"), Stamp() && L.Weights0.IsEmpty() && L.Weights1[I].G == 0);
	L.Weights0.SetNumZeroed(Field.Cells.Num());
	L.Weights0[I] = FColor(80, 30, 0, 0);
	L.Weights1[I] = FColor(20, 110, 0, 0);
	WSFTerrainEditor::FStrokeChange Change(*Asset);
	TestTrue(TEXT("同时擦除两个同编号通道，保留其余权重并恢复底层地表"), Stamp(&Change)
		&& L.Weights0[I] == FColor(0, 30, 0, 0) && L.Weights1[I] == FColor(20, 0, 0, 0)
		&& Field.Cells[I].TerrainPaletteIndex == 0);
	Change.Revert(Asset);
	TestTrue(TEXT("撤销恢复各通道原始值"), L.Weights0[I].R == 80 && L.Weights1[I].G == 110);
	Brush.LockedSurfaces.Add(1);
	TestFalse(TEXT("锁层后两个通道都不可擦除"), Stamp());
	Brush.PaletteIndex = 0;
	Brush.Radius = .6f * Field.CellSize;
	L.Weights0[I] = FColor(160, 200, 0, 0);
	L.Weights1[I] = FColor(0, 0, 0, 0);
	TestFalse(TEXT("超量图擦除相邻层不能改变受保护通道的归一化占比"), Stamp());
	TestTrue(TEXT("跳过后保持原始通道"), L.Weights0[I] == FColor(160, 200, 0, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushSurfaceTest, "WarSim.M2.Editor.TerrainBrush.Surface",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushSurfaceTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	const int32 Index = Field.GetCellIndex(4, 3);
	const auto& Cell = Field.Cells[Index];
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 1;
	Brush.Radius = Field.CellSize * 1.25f;
	Brush.Strength = .1f;
	Brush.Falloff = 0.f;
	FIntRect Dirty;
	bool bChanged = false;
	auto Stamp = [&](WSFTerrainEditor::FStrokeChange* Undo = nullptr)
	{
		return Apply(*Asset, Brush, Center, false, 0.f, Dirty, nullptr, Undo, &bChanged);
	};
	WSFTerrainEditor::FStrokeChange Change(*Asset);
	if (!TestTrue(TEXT("首次轻刷同步记录底色与混合，植被无需刷新"), Stamp(&Change) && !bChanged
		&& Cell.TerrainPaletteIndex == 0 && Cell.VisualBase() == 0
		&& Asset->Layers.SurfaceAt(Field, Index).Count == 2)) { return false; }
	TestTrue(TEXT("未落笔的矩形四角保留纯底色"), Dirty == FIntRect(3, 2, 6, 5)
		&& Asset->Layers.SurfaceAt(Field, Field.GetCellIndex(3, 2)).Count == 1
		&& Asset->Layers.SurfaceAt(Field, Field.GetCellIndex(5, 4)).Count == 1);
	Brush.Strength = .6f;
	TestTrue(TEXT("加深后主地表改变，触发植被刷新但不污染底层"), Stamp(&Change) && bChanged
		&& Cell.TerrainPaletteIndex == 1 && Cell.VisualBase() == 0 && Asset->Layers.SurfaceAt(Field, Index).Count == 2);
	Change.Revert(Asset);
	TestTrue(TEXT("撤销连续笔画同步移除权重和混合"), Cell.TerrainPaletteIndex == 0
		&& Asset->Layers.Weights0.IsEmpty() && Asset->Layers.SurfaceAt(Field, Index).Count == 1);
	Change.Apply(Asset);
	TestTrue(TEXT("重做还原固定底层"), Cell.TerrainPaletteIndex == 1 && Cell.VisualBase() == 0);

	Brush.Strength = 1.f;
	TestTrue(TEXT("完全涂满后不再混合，保留原始底色"), Stamp() && !bChanged && Cell.VisualBase() == 0
		&& Cell.TerrainPaletteIndex == 1 && Asset->Layers.SurfaceAt(Field, Index).Count == 1);
	Brush.bErase = true;
	TestTrue(TEXT("擦除后玩法恢复原底色，重复擦除不提交"), Stamp() && bChanged && Cell.TerrainPaletteIndex == 0
		&& Asset->Layers.SurfaceAt(Field, Index).Slots[0] == 0 && !Stamp());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushFootprintTest, "WarSim.M2.Editor.TerrainBrush.SamplingFootprint",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushFootprintTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	const FVector2f Center = Field.CellToWorldCenter(4, 3);
	auto& Layers = Asset->Layers;
	Layers.MaskWidth = 3;
	Layers.MaskHeight = Field.GridHeight;
	Layers.Weights0.SetNumZeroed(3 * Field.GridHeight);
	FSettings Brush;
	Brush.Tool = ETool::Paint;
	Brush.PaletteIndex = 1;
	Brush.Radius = 20.f;
	Brush.Strength = 1.f;
	FIntRect Cells, Pixels;
	WSFTerrainEditor::FStrokeChange Undo(*Asset);
	if (!TestTrue(TEXT("粗图一个像素影响五个格心，左右各含一格低权重尾部"),
		Apply(*Asset, Brush, Center, false, 0.f, Cells, &Pixels, &Undo) && Pixels == FIntRect(1, 3, 2, 4)
		&& Cells == FIntRect(2, 3, 7, 4))) { return false; }
	for (int32 X = 0; X < Field.GridWidth; ++X)
	{
		const auto& Cell = Field.GetCell(X, 3);
		const auto Recipe = Layers.SurfaceAt(Field, Field.GetCellIndex(X, 3));
		TestTrue(TEXT("采样足迹内的格心含新地表，中心三格切换主导地表"),
			(Recipe.Count == 2 || Recipe.Slots[0] == 1) == (X >= 2 && X <= 6)
			&& Cell.TerrainPaletteIndex == uint8(X >= 3 && X <= 5) && Recipe.Slots[0] == Cell.TerrainPaletteIndex);
	}
	Undo.Revert(Asset);
	TestTrue(TEXT("低权重尾部也能撤销"), Layers.SurfaceAt(Field, Field.GetCellIndex(2, 3)).Count == 1
		&& Layers.SurfaceAt(Field, Field.GetCellIndex(6, 3)).Count == 1 && Field.GetCell(4, 3).TerrainPaletteIndex == 0);

	// 每格三个横向像素，只有中间那个会被格心采样。变更相邻像素不应隐式转换原来的玩法地表。
	Layers.MaskWidth = 27;
	Layers.Weights0.SetNumZeroed(27 * Field.GridHeight);
	TestTrue(TEXT("高分辨率非格心笔画只改外观"), Apply(*Asset, Brush, Center + FVector2f(40.f, 0.f), false, 0.f, Cells, &Pixels)
		&& Pixels == FIntRect(14, 3, 15, 4) && Field.GetCell(4, 3).TerrainPaletteIndex == 0);
	TestTrue(TEXT("命中格心后只更新该格"), Apply(*Asset, Brush, Center, false, 0.f, Cells, &Pixels)
		&& Field.GetCell(4, 3).TerrainPaletteIndex == 1 && Field.GetCell(3, 3).TerrainPaletteIndex == 0
		&& Field.GetCell(5, 3).TerrainPaletteIndex == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushInvalidTest, "WarSim.M2.Editor.TerrainBrush.InvalidInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainBrushInvalidTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainBrush;
	auto* Asset = WSFTerrainBrushTests::MakeField();
	auto& Field = Asset->Field;
	const FVector2f Center = Field.CellToWorldCenter(0, 0);
	const float Invalid = std::numeric_limits<float>::quiet_NaN();
	FSettings Brush;
	FIntRect Dirty(0, 0, 1, 1);
	TestFalse(TEXT("超远坐标不回绕"), Apply(*Asset, Brush, FVector2f(MAX_flt, Center.Y), false, 0.f, Dirty));
	Brush.Radius = (MaxRadiusCells + 1) * Field.CellSize;
	TestFalse(TEXT("限制单章大小"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	Brush.Radius = 240.f;
	Brush.Strength = 0.f;
	TestFalse(TEXT("零强度不修改"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	Brush.Strength = 1.f;
	Brush.Falloff = Invalid;
	TestFalse(TEXT("拒绝无效衰减"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	Brush.Tool = ETool::Flatten;
	Brush.Falloff = 0.f;
	TestFalse(TEXT("拒绝无效采样高度"), Apply(*Asset, Brush, Center, false, Invalid, Dirty));
	TestEqual(TEXT("输入失败无写入"), Field.GetCell(0, 0).BaseHeight, 0.f);

	// 第一格可改，第二格抬升后超出单精度范围，整次操作必须放弃。
	Field.Initialize(2, 1, 1.e35f);
	Field.GetCellMutable(1, 0).BaseHeight = MAX_flt;
	Brush.Tool = ETool::Sculpt;
	Brush.Radius = 2.e35f;
	TestFalse(TEXT("高度溢出整章失败"), Apply(*Asset, Brush, Field.CellToWorldCenter(0, 0), false, 0.f, Dirty));
	TestEqual(TEXT("前面已计算的格子没有部分提交"), Field.GetCell(0, 0).BaseHeight, 0.f);
	TestTrue(TEXT("失败不留脏区"), Dirty == FIntRect());
	return true;
}

#endif

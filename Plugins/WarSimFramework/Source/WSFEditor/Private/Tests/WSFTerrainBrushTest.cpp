// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainBrush.h"
#include "Terrain/WSFTerrainProfile.h"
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
	TestTrue(TEXT("弱涂绘覆盖中心"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	TestEqual(TEXT("中心地表写入"), Field.GetCell(4, 3).TerrainPaletteIndex, uint8(1));
	TestEqual(TEXT("保留原有高程"), Field.GetCell(4, 3).BaseHeight, -81.f);
	TestEqual(TEXT("弱涂绘保留外圈"), Field.GetCell(6, 3).TerrainPaletteIndex, uint8(0));
	TestFalse(TEXT("重复弱涂绘不扩散"), Apply(*Asset, Brush, Center, false, 0.f, Dirty));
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

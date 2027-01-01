// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainImage.h"
#include "Terrain/WSFTerrainIO.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/StrongObjectPtr.h"

/** 用真实灰度及 RGBA 文件往返，使用不对称的尺寸、极值和空 Alpha 抓错色、翻转和量化问题。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainIOTest, "WarSim.M2.Editor.TerrainField.Images",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainIOTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TerrainIO") / FGuid::NewGuid().ToString());
	if (!IFileManager::Get().MakeDirectory(*Dir, true)) { return false; }
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };

	FString Error;
	TStrongObjectPtr<UWSFBattleFieldAsset> Source(NewObject<UWSFBattleFieldAsset>());
	TStrongObjectPtr<UWSFBattleFieldAsset> Target(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Source, {3, 2, 150}) || !InitializeFlatField(*Target, {3, 2, 150})) { return false; }
	for (int32 Index = 0; Index < 6; ++Index)
	{
		Source->Field.Cells[Index].BaseHeight = -100 + 151 * Index;
		Source->Field.Cells[Index].TerrainPaletteIndex = uint8(Index % 3);
	}
	auto& Layers = Source->Layers;
	Layers.MaskWidth = 3;
	Layers.MaskHeight = 2;
	Layers.LayerSlots = {2, 1, 0, 2, 0, 1, 0, 1};
	for (int32 I = 0; I < 6; ++I)
	{
		Layers.Weights0.Emplace(I + 40, 7, 18, I);
		Layers.Weights1.Emplace(12, I, 0, 33 - I);
	}
	auto Options = MakeShared<FJsonObject>();
	Options->SetStringField(TEXT("allowedRoot"), Dir);
	Options->SetStringField(TEXT("manifest"), Dir / TEXT("field.json"));
	auto Require = [&](bool bOk)
	{
		if (!bOk) { AddError(Error); }
		return bOk;
	};
	if (!Require(ExportTerrain(*Source, Options, Error))) { return false; }
	TestFalse(TEXT("默认拒绝覆盖已导出的同名图像"), ExportTerrain(*Source, Options, Error));
	Options->SetBoolField(TEXT("overwrite"), true);
	if (!Require(ExportTerrain(*Source, Options, Error)) || !Require(ImportTerrain(*Target, Options, Error))) { return false; }
	for (int32 I = 0; I < 6; ++I)
	{
		TestTrue(TEXT("16 位高程往返误差在半个量化步长内"),
			FMath::IsNearlyEqual(Target->Field.Cells[I].BaseHeight, Source->Field.Cells[I].BaseHeight, .006f));
		TestEqual(TEXT("逻辑地表逐格保留"), Target->Field.Cells[I].TerrainPaletteIndex, Source->Field.Cells[I].TerrainPaletteIndex);
	}
	TestTrue(TEXT("完整保留两组 RGBA 编号和像素值"), Target->Layers.LayerSlots == Layers.LayerSlots
		&& Target->Layers.Weights0 == Layers.Weights0 && Target->Layers.Weights1 == Layers.Weights1);

	if (!FFileHelper::SaveStringToFile(TEXT("{\"mask0\":\"field_mask0.png\",\"bake\":true}"),
		*(Dir / TEXT("select.json")))) { return false; }
	Options->SetStringField(TEXT("only"), TEXT("weights"));
	Options->SetStringField(TEXT("manifest"), Dir / TEXT("select.json"));
	if (!Require(ImportTerrain(*Target, Options, Error))) { return false; }
	TestTrue(TEXT("只重导权重默认联动，底色占主要比例时保留原地表"),
		Target->Field.Cells[0].SurfaceMode == 1 && Target->Field.Cells[0].TerrainPaletteIndex == 0);
	Options->SetStringField(TEXT("manifest"), Dir / TEXT("field.json"));
	Options->SetBoolField(TEXT("bake"), true);
	Target->Field.Cells[0].BaseHeight = -500;
	if (!Require(ImportTerrain(*Target, Options, Error))) { return false; }
	TestEqual(TEXT("只重导 Mask 不影响已雕刻的格子"), Target->Field.Cells[0].BaseHeight, -500.f);
	TestEqual(TEXT("重复导入不会把透明底色换成最大单通道地表"), Target->Field.Cells[0].TerrainPaletteIndex, uint8(0));

	auto Single = MakeShared<FJsonObject>();
	Single->SetStringField(TEXT("mask"), Dir / TEXT("alpha.png"));
	Single->SetNumberField(TEXT("channel"), 7);
	if (!Require(ExportTerrain(*Source, Single, Error))) { return false; }
	Single->SetNumberField(TEXT("channel"), 1);
	Single->SetBoolField(TEXT("flipX"), true);
	if (!Require(ImportTerrain(*Target, Single, Error))) { return false; }
	TestTrue(TEXT("独立导入灰度通道可翻转且不污染其他七层"), Target->Layers.Weights0[0] == FColor(40, 31, 18, 0)
		&& Target->Layers.Weights1 == Layers.Weights1);

	Options->SetStringField(TEXT("only"), TEXT("height"));
	Options->SetBoolField(TEXT("flipY"), false);
	if (!Require(ImportTerrain(*Target, Options, Error))) { return false; }
	TestTrue(TEXT("按需反转上下方向"), FMath::IsNearlyEqual(Target->Field.Cells[0].BaseHeight, 353.f, .006f));
	TestTrue(TEXT("重导高程不重置编号和自动状态"),
		Target->Field.Cells[0].TerrainPaletteIndex == 0 && Target->Field.Cells[0].SurfaceMode == 1);
	return true;
}

/** 用同一张图同时验证旧格、自动格和手动覆盖格。图像方向、通道分配及目标旧权重都故意不同。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainSurfaceIOTest, "WarSim.M2.Editor.TerrainField.SurfaceImages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainSurfaceIOTest::RunTest(const FString&)
{
	using namespace WSFTerrainEditor;
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TerrainIO") / FGuid::NewGuid().ToString());
	if (!IFileManager::Get().MakeDirectory(*Dir, true)) { return false; }
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };

	TStrongObjectPtr<UWSFBattleFieldAsset> Source(NewObject<UWSFBattleFieldAsset>());
	TStrongObjectPtr<UWSFBattleFieldAsset> Target(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Source, {3, 2, 100}) || !InitializeFlatField(*Target, {3, 2, 100})) { return false; }
	auto& Layers = Source->Layers;
	Layers.MaskWidth = 3;
	Layers.MaskHeight = 2;
	Layers.Weights0.Init(FColor(0, 0, 255, 0), 6);
	Layers.Weights0[0] = FColor(0, 165, 0, 0);
	Layers.Weights0[1] = FColor(255, 0, 0, 0);
	auto& Cells = Source->Field.Cells;
	Layers.BakeSurface(Source->Field, 0);
	Cells[1].BaseSurfaceIndex = 1;
	Cells[1].SurfaceMode = 2;
	Cells[1].TerrainPaletteIndex = 2;
	Cells[2].TerrainPaletteIndex = 1;
	Target->Layers.MaskWidth = 1;
	Target->Layers.MaskHeight = 1;
	Target->Layers.Weights1 = {FColor(255, 0, 0, 0)};
	Target->Layers.LayerSlots = {2, 0, 1, 0, 2, 0, 1, 0};
	FString Error;
	auto Options = MakeShared<FJsonObject>();
	Options->SetStringField(TEXT("allowedRoot"), Dir);
	Options->SetStringField(TEXT("manifest"), TEXT("all.json"));
	Options->SetBoolField(TEXT("flipX"), true);
	if (!ExportTerrain(*Source, Options, Error)) { AddError(Error); return false; }
	Options->RemoveField(TEXT("flipX"));
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	const auto& Out = Target->Field.Cells;
	TestTrue(TEXT("自动格保存原来的固定底色"), Out[0].SurfaceMode == 1
		&& Out[0].TerrainPaletteIndex == 1 && Out[0].VisualBase() == 0);
	TestTrue(TEXT("手动覆盖和未激活旧格不会被整套重导重新计算"),
		Out[1].SurfaceMode == 2 && Out[1].TerrainPaletteIndex == 2 && Out[1].VisualBase() == 1
		&& Out[2].SurfaceMode == 0 && Out[2].TerrainPaletteIndex == 1);
	TestTrue(TEXT("整套快照不会混入目标另一组权重和映射"), Target->Layers.Weights0 == Layers.Weights0
		&& Target->Layers.Weights1.IsEmpty() && Target->Layers.LayerSlots.IsEmpty());

	// 只替换编号，读取目标场地自己的底色。随后重导权重不会绕过显式锁定。
	Target->Field.Cells[1].BaseSurfaceIndex = 0;
	Options->SetStringField(TEXT("only"), TEXT("indices"));
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("单独导入编号冻结玩法，不覆盖外观底色"),
		Out[0].SurfaceMode == 2 && Out[1].VisualBase() == 0 && Out[2].SurfaceMode == 2);
	Options->SetStringField(TEXT("only"), TEXT("weights"));
	Target->Layers.BakeSurface(Target->Field, 1, true);
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("只重导权重默认联动已解除覆盖的格子"), Out[1].TerrainPaletteIndex == 0
		&& Out[1].SurfaceMode == 1 && Out[2].TerrainPaletteIndex == 1 && Out[2].SurfaceMode == 2);
	Options->SetBoolField(TEXT("bake"), false);
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("显式禁止烘焙时冻结旧主地表"), Out[1].SurfaceMode == 2 && Out[1].TerrainPaletteIndex == 0);
	Options->RemoveField(TEXT("only"));
	Options->RemoveField(TEXT("bake"));

	// 旧版没有状态图。清单中的编号同时作为玩法和透明处的底色。
	Options->SetStringField(TEXT("manifest"), TEXT("old.json"));
	if (!FFileHelper::SaveStringToFile(TEXT("{\"indices\":\"all_indices.png\",\"mask0\":\"all_mask0.png\",\"flipX\":true}"),
		*(Dir / TEXT("old.json"))) || !ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("旧清单保留编号与底色，即使权重偏向其他地表"),
		Out[1].SurfaceMode == 0 && Out[1].TerrainPaletteIndex == 2 && Out[1].VisualBase() == 2);

	Options->SetStringField(TEXT("manifest"), TEXT("all.json"));
	WSFTerrainImage::FImageData Bad;
	Bad.W = 3;
	Bad.H = 2;
	Bad.Bytes.SetNumZeroed(12);
	Bad.Bytes[1] = 3;
	if (!Bad.Save(Dir / TEXT("all_surfaces.png"), WSFTerrainImage::EPlane::Scalar16, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("状态图中未知覆盖模式拒绝整组导入"), !ImportTerrain(*Target, Options, Error)
		&& Error.Contains(TEXT("覆盖模式")) && Out[1].SurfaceMode == 0 && Out[1].TerrainPaletteIndex == 2);
	Options->SetStringField(TEXT("manifest"), TEXT("bad.json"));
	if (!FFileHelper::SaveStringToFile(TEXT("{\"indices\":\"all_indices.png\",\"surfaces\":\"../outside.png\"}"),
		*(Dir / TEXT("bad.json")))) { return false; }
	TestTrue(TEXT("新状态图同样受交换目录限制"), !ImportTerrain(*Target, Options, Error) && Error.Contains(TEXT("交换目录")));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainSurfaceResizeTest, "WarSim.M2.Editor.TerrainField.SurfaceResize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainSurfaceResizeTest::RunTest(const FString&)
{
	using namespace WSFTerrainEditor;
	TStrongObjectPtr<UWSFBattleFieldAsset> Asset(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Asset, {3, 2, 100})) { return false; }
	auto& Cells = Asset->Field.Cells;
	auto& Layers = Asset->Layers;
	Layers.MaskWidth = 2;
	Layers.MaskHeight = 1;
	Layers.Weights0 = {FColor(0, 60, 0, 0), FColor(0, 255, 0, 0)};
	Cells[0].SurfaceMode = 2;
	Cells[0].TerrainPaletteIndex = 1;
	Cells[1].TerrainPaletteIndex = 2;
	Layers.BakeSurface(Asset->Field, 1);
	TestTrue(TEXT("原中心插值得到林地"), Cells[1].TerrainPaletteIndex == 1 && Cells[1].VisualBase() == 2);
	if (!TestTrue(TEXT("缩小后权重图宽按密度取整为一像素"),
		ResizeField(*Asset, {2, 2, 100}, false) && Layers.MaskWidth == 1)) { return false; }
	TestTrue(TEXT("插值变化后重新推导自动格，保留覆盖与旧格"),
		Cells[1].TerrainPaletteIndex == 2 && Cells[1].SurfaceMode == 1
		&& Cells[0].SurfaceMode == 2 && Cells[0].TerrainPaletteIndex == 1 && Cells[2].SurfaceMode == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainRawTest, "WarSim.M2.Editor.TerrainField.RawImport",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainRawTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	const FString Dir = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("TerrainIO") / FGuid::NewGuid().ToString());
	if (!IFileManager::Get().MakeDirectory(*Dir, true)) { return false; }
	ON_SCOPE_EXIT { IFileManager::Get().DeleteDirectory(*Dir, false, true); };
	TStrongObjectPtr<UWSFBattleFieldAsset> Asset(NewObject<UWSFBattleFieldAsset>());
	if (!InitializeFlatField(*Asset, {2, 1, 100})) { return false; }
	FString Error;
	const TArray64<uint8> Bytes{0, 0, 0, 1, 255, 1, 255, 255};
	if (!FFileHelper::SaveArrayToFile(Bytes, *(Dir / TEXT("source.r16")))) { return false; }
	auto Options = MakeShared<FJsonObject>();
	Options->SetStringField(TEXT("height"), Dir / TEXT("source.r16"));
	Options->SetStringField(TEXT("allowedRoot"), Dir);
	Options->SetNumberField(TEXT("width"), 4);
	Options->SetNumberField(TEXT("heightPixels"), 1);
	Options->SetNumberField(TEXT("maxCm"), 65535);
	if (!ImportTerrain(*Asset, Options, Error))
	{
		AddError(Error);
		return false;
	}
	TestEqual(TEXT("小端数值和格心对齐"), Asset->Field.Cells[0].BaseHeight, 128.f);
	TestTrue(TEXT("高分辨率高度图仅保留格心高程，不再生成第二份高度"),
		Asset->Field.Cells[1].BaseHeight == 33023.f && Asset->Layers.DetailCm.IsEmpty()
		&& Asset->Layers.DetailWidth == 0 && Asset->Layers.DetailHeight == 0);
	// 复原旧版数据，不经过新版导入，以独立检验兼容导出。
	auto& Legacy = Asset->Layers;
	Legacy.DetailWidth = 4;
	Legacy.DetailHeight = 1;
	for (int32 X = 0; X < 4; ++X)
	{
		const uint16 OldHeight = Bytes[2 * X] | (uint16(Bytes[2 * X + 1]) << 8);
		Legacy.DetailCm.Add(float(OldHeight) - Asset->Field.SampleGroundHeight(FVector2f(-75.f + X * 50.f, 0.f)));
	}
	const auto Original = Legacy.DetailCm;
	TestTrue(TEXT("旧图未确认替换时不丢失原始细节"),
		!ImportTerrain(*Asset, Options, Error) && Error.Contains(TEXT("replaceLegacyDetail")) && Legacy.DetailCm == Original);
	auto Manifest = MakeShared<FJsonObject>();
	Manifest->SetStringField(TEXT("manifest"), Dir / TEXT("legacy.json"));
	if (!FFileHelper::SaveStringToFile(TEXT("{\"height\":\"source.r16\",\"width\":4,\"heightPixels\":1,\"replaceLegacyDetail\":true}"),
		*(Dir / TEXT("legacy.json")))) { return false; }
	TestTrue(TEXT("描述文件不能代替用户确认清除旧细节"),
		!ImportTerrain(*Asset, Manifest, Error) && Error.Contains(TEXT("replaceLegacyDetail")) && Legacy.DetailCm == Original);
	Options->SetStringField(TEXT("height"), Dir / TEXT("roundtrip.r16"));
	TArray64<uint8> Result;
	TestTrue(TEXT("从逻辑地形与源残差重建 R16"), ExportTerrain(*Asset, Options, Error)
		&& FFileHelper::LoadFileToArray(Result, *(Dir / TEXT("roundtrip.r16"))) && Result == Bytes);

	Options->SetBoolField(TEXT("overwrite"), true);
	Options->SetStringField(TEXT("mask0"), Dir / TEXT("no-mask.png"));
	Options->SetBoolField(TEXT("flipX"), true);
	TestTrue(TEXT("权重图导出失败时保留同批的原始高程文件"), !ExportTerrain(*Asset, Options, Error)
		&& FFileHelper::LoadFileToArray(Result, *(Dir / TEXT("roundtrip.r16"))) && Result == Bytes);
	Options->RemoveField(TEXT("mask0"));
	Options->RemoveField(TEXT("flipX"));
	Asset->Field.Cells[0].BaseHeight = -42;
	Options->SetBoolField(TEXT("replaceLegacyDetail"), true);
	Options->SetStringField(TEXT("mask1"), Dir / TEXT("missing.png"));
	TestFalse(TEXT("任意一层读取失败时拒绝整组变更"), ImportTerrain(*Asset, Options, Error));
	TestEqual(TEXT("失败不会覆盖已有雕刻"), Asset->Field.Cells[0].BaseHeight, -42.f);
	Options->RemoveField(TEXT("mask1"));
	TestTrue(TEXT("其余图像出错时也保留旧残差"), Legacy.DetailCm == Original);
	TestTrue(TEXT("确认并成功重导后切换到单高度场"),
		ImportTerrain(*Asset, Options, Error) && Legacy.DetailWidth == 0 && Legacy.DetailHeight == 0
		&& Legacy.DetailCm.IsEmpty() && Asset->Field.Cells[0].BaseHeight == 128.f);
	Options->SetNumberField(TEXT("width"), 3);
	TestFalse(TEXT("拒绝不匹配的 R16 文件"), ImportTerrain(*Asset, Options, Error));
	Options->RemoveField(TEXT("height"));
	Options->SetStringField(TEXT("manifest"), Dir / TEXT("bad.json"));
	if (!FFileHelper::SaveStringToFile(TEXT("{\"allowedRoot\":\".\",\"height\":\"../outside.r16\"}"), *(Dir / TEXT("bad.json"))))
	{
		return false;
	}
	TestTrue(TEXT("描述文件不能覆盖工具指定的交换根目录"),
		!ImportTerrain(*Asset, Options, Error) && Error.Contains(TEXT("交换目录")));
	return true;
}

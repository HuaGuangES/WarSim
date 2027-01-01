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
		Source->Field.Cells[Index].SetVisualBase(uint8(Index % 3));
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
	Layers.BakeSurfaces(Source->Field, FIntRect(0, 0, 3, 2));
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

	// 独立权重图在另一张地图上导出，其他通道的含义不同，仅同步本次导入的通道。
	TArray<TSharedPtr<FJsonValue>> Slots;
	for (int32 K = 0; K < 8; ++K) { Slots.Add(MakeShared<FJsonValueNumber>(K == 1 ? 2 : 0)); }
	Single->SetArrayField(TEXT("slots"), Slots);
	if (!Require(ImportTerrain(*Target, Single, Error))) { return false; }
	TestTrue(TEXT("导入单一通道时保留其他层的映射"),
		Target->Layers.Slot(0) == 2 && Target->Layers.Slot(1) == 2 && Target->Layers.Slot(7) == 1);

	Options->SetStringField(TEXT("only"), TEXT("height"));
	Options->SetBoolField(TEXT("flipY"), false);
	if (!Require(ImportTerrain(*Target, Options, Error))) { return false; }
	TestTrue(TEXT("按需反转上下方向"), FMath::IsNearlyEqual(Target->Field.Cells[0].BaseHeight, 353.f, .006f));
	TestTrue(TEXT("重导高程不重置编号和自动状态"),
		Target->Field.Cells[0].TerrainPaletteIndex == 0 && Target->Field.Cells[0].SurfaceMode == 1);
	return true;
}

/** 地表快照不重复存储派生编号。图像方向、通道分配及目标旧权重都故意不同。 */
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
	Source->Field.Cells[1].SetVisualBase(1);
	Source->Field.Cells[2].SetVisualBase(1);
	Layers.BakeSurfaces(Source->Field, FIntRect(0, 0, 3, 2));
	Target->Layers.MaskWidth = 1;
	Target->Layers.MaskHeight = 1;
	Target->Layers.Weights1 = {FColor(255, 0, 0, 0)};
	Target->Layers.LayerSlots = {2, 0, 1, 0, 2, 0, 1, 0};
	Target->Layers.BakeSurfaces(Target->Field, FIntRect(0, 0, 3, 2));
	FString Error;
	auto Options = MakeShared<FJsonObject>();
	Options->SetStringField(TEXT("allowedRoot"), Dir);
	Options->SetStringField(TEXT("manifest"), TEXT("all.json"));
	Options->SetBoolField(TEXT("flipX"), true);
	if (!ExportTerrain(*Source, Options, Error)) { AddError(Error); return false; }
	Options->RemoveField(TEXT("flipX"));
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	const auto& Out = Target->Field.Cells;
	FString Json;
	TestTrue(TEXT("整套导出仅记录底色和权重，省略旧状态图"),
		FFileHelper::LoadFileToString(Json, *(Dir / TEXT("all.json"))) && Json.Contains(TEXT("surfaceVersion"))
		&& !Json.Contains(TEXT("surfaces")) && !IFileManager::Get().FileExists(*(Dir / TEXT("all_surfaces.png"))));
	TestTrue(TEXT("透明余量与完全被遮住的底色均可往返"),
		Out[0].TerrainPaletteIndex == 1 && Out[0].VisualBase() == 0
		&& Out[1].TerrainPaletteIndex == 0 && Out[1].VisualBase() == 1
		&& Out[2].TerrainPaletteIndex == 2 && Out[2].VisualBase() == 1);
	TestTrue(TEXT("整套快照不会混入目标另一组权重和映射"), Target->Layers.Weights0 == Layers.Weights0
		&& Target->Layers.Weights1.IsEmpty() && Target->Layers.LayerSlots.IsEmpty());

	Target->Field.Cells[1].SetVisualBase(0);
	Target->Layers.Weights0[2] = FColor(0, 0, 0, 0);
	Target->Field.Cells[2].SetVisualBase(2);
	Options->SetStringField(TEXT("only"), TEXT("indices"));
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("只重导底色沿用目标权重，透明处和非透明处均自动推导"),
		Out[1].VisualBase() == 1 && Out[1].TerrainPaletteIndex == 0
		&& Out[2].VisualBase() == 1 && Out[2].TerrainPaletteIndex == 1);
	Options->SetStringField(TEXT("only"), TEXT("weights"));
	Target->Layers.LayerSlots = {2, 0, 1, 0, 2, 0, 1, 0};
	Target->Layers.Weights1.Init(FColor(255, 0, 0, 0), 6);
	Target->Layers.BakeSurfaces(Target->Field, FIntRect(0, 0, 3, 2));
	if (!ImportTerrain(*Target, Options, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("从完整快照重导权重还原源映射，保留目标底色"), Out[2].TerrainPaletteIndex == 2 && Out[2].VisualBase() == 1
		&& Target->Layers.Weights1.IsEmpty() && Target->Layers.LayerSlots.IsEmpty());
	Options->SetBoolField(TEXT("bake"), true);
	TestTrue(TEXT("命令不再接受手工重算参数"), !ImportTerrain(*Target, Options, Error) && Error.Contains(TEXT("bake")));
	Options->RemoveField(TEXT("only"));
	Options->RemoveField(TEXT("bake"));

	Options->SetStringField(TEXT("manifest"), TEXT("old.json"));
	auto ImportOld = [&](const TCHAR* Text)
	{
		return FFileHelper::SaveStringToFile(Text, *(Dir / TEXT("old.json"))) && ImportTerrain(*Target, Options, Error);
	};
	TestTrue(TEXT("拒绝旧清单显式冻结地表并提供迁移提示"),
		!ImportOld(TEXT("{\"mask0\":\"all_mask0.png\",\"bake\":false}")) && Error.Contains(TEXT("bake=false")));
	TestTrue(TEXT("拒绝未识别的地表格式"),
		!ImportOld(TEXT("{\"surfaceVersion\":3,\"indices\":\"all_indices.png\"}")) && Error.Contains(TEXT("surfaceVersion")));
	TestTrue(TEXT("无状态图的旧清单将编号视为底色，再按权重推导主地表"),
		ImportOld(TEXT("{\"indices\":\"all_indices.png\",\"mask0\":\"all_mask0.png\",\"flipX\":true}"))
		&& Out[1].TerrainPaletteIndex == 0 && Out[1].VisualBase() == 1);

	// 旧图中编号 1 的自动格原底色为 2，下一格有视觉与玩法相同的旧覆盖。翻转后对应文件中最后两像素。
	using namespace WSFTerrainImage;
	FImageData States, Indices;
	States.W = Indices.W = 3;
	States.H = Indices.H = 2;
	Indices.Bytes.SetNumZeroed(6);
	Indices.Bytes[5] = 1;
	Indices.Bytes[3] = 2;
	States.Bytes.SetNumZeroed(12);
	States.Bytes[10] = 2;
	States.Bytes[11] = 1;
	States.Bytes[8] = 2;
	States.Bytes[9] = 2;
	const FString StatePath = Dir / TEXT("legacy_surfaces.png");
	const FString IndexPath = Dir / TEXT("legacy_indices.png");
	if (!States.Save(StatePath, EPlane::Scalar16, Error) || !Indices.Save(IndexPath, EPlane::Scalar, Error)
		|| !ImportOld(TEXT("{\"indices\":\"legacy_indices.png\",\"surfaces\":\"legacy_surfaces.png\",\"mask0\":\"all_mask0.png\",\"flipX\":true}")))
	{
		AddError(Error);
		return false;
	}
	TestTrue(TEXT("旧状态图只迁移底色，覆盖格转入自动推导"),
		Out[0].VisualBase() == 2 && Out[0].TerrainPaletteIndex == 1
		&& Out[1].VisualBase() == 2 && Out[1].TerrainPaletteIndex == 0 && Out[1].SurfaceMode == 1
		&& Out[2].VisualBase() == 2);
	Target->Field.Cells[0].SetVisualBase(0);
	Target->Layers.BakeSurface(Target->Field, 0);
	Options->SetStringField(TEXT("only"), TEXT("indices"));
	TestTrue(TEXT("从旧清单只取底色时不错误地使用派生编号"),
		ImportTerrain(*Target, Options, Error) && Out[0].VisualBase() == 2 && Out[0].TerrainPaletteIndex == 1);
	Options->RemoveField(TEXT("only"));
	Target->Field.Cells[0].SetVisualBase(0);
	Target->Layers.BakeSurface(Target->Field, 0);
	Indices.Bytes[4] = 2;
	if (!Indices.Save(IndexPath, EPlane::Scalar, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("旧覆盖与外观冲突时拒绝替换并指出格子，前面已读取的格子也不改变"),
		!ImportTerrain(*Target, Options, Error) && Error.Contains(TEXT("(1, 0)")) && Out[0].VisualBase() == 0);
	States.Bytes[11] = 2;
	if (!States.Save(StatePath, EPlane::Scalar16, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("旧覆盖即使与主编号相同，存在其他混合成分仍需提示"),
		!ImportTerrain(*Target, Options, Error) && Error.Contains(TEXT("(0, 0)")) && Out[0].VisualBase() == 0);
	States.Bytes[11] = 3;
	if (!States.Save(StatePath, EPlane::Scalar16, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("拒绝状态图中未知覆盖模式"), !ImportTerrain(*Target, Options, Error) && Error.Contains(TEXT("覆盖模式")));
	TestTrue(TEXT("旧状态图同样受交换目录限制"),
		!ImportOld(TEXT("{\"indices\":\"all_indices.png\",\"surfaces\":\"../outside.png\"}")) && Error.Contains(TEXT("交换目录")));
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
	Cells[1].SetVisualBase(2);
	Layers.BakeSurfaces(Asset->Field, FIntRect(0, 0, 3, 2));
	TestTrue(TEXT("原中心插值得到林地"), Cells[1].TerrainPaletteIndex == 1 && Cells[1].VisualBase() == 2);
	if (!TestTrue(TEXT("缩小后权重图宽按密度取整为一像素"),
		ResizeField(*Asset, {2, 2, 100}, false) && Layers.MaskWidth == 1)) { return false; }
	TestTrue(TEXT("缩放后按当前格心重新推导主地表并保留底色"),
		Cells[1].TerrainPaletteIndex == 2 && Cells[1].VisualBase() == 2
		&& Cells[0].TerrainPaletteIndex == 0 && Cells[2].TerrainPaletteIndex == 0);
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

// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "HAL/FileManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainEdMode.h"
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
	TestEqual(TEXT("只重导权重忽略原清单中的烘焙要求"), Target->Field.Cells[0].TerrainPaletteIndex, uint8(0));
	Options->SetStringField(TEXT("manifest"), Dir / TEXT("field.json"));
	Options->SetBoolField(TEXT("bake"), true);
	Target->Field.Cells[0].BaseHeight = -500;
	if (!Require(ImportTerrain(*Target, Options, Error))) { return false; }
	TestEqual(TEXT("只重导 Mask 不影响已雕刻的格子"), Target->Field.Cells[0].BaseHeight, -500.f);
	TestEqual(TEXT("最大权重使用映射后的编号"), Target->Field.Cells[0].TerrainPaletteIndex, uint8(2));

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
	TestEqual(TEXT("重导高程不重置编号"), Target->Field.Cells[0].TerrainPaletteIndex, uint8(2));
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
	TestEqual(TEXT("源图细节独立保存"), Asset->Layers.DetailCm.Num(), 4);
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
	Options->SetStringField(TEXT("mask1"), Dir / TEXT("missing.png"));
	TestFalse(TEXT("任意一层读取失败时拒绝整组变更"), ImportTerrain(*Asset, Options, Error));
	TestEqual(TEXT("失败不会覆盖已有雕刻"), Asset->Field.Cells[0].BaseHeight, -42.f);
	Options->RemoveField(TEXT("mask1"));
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

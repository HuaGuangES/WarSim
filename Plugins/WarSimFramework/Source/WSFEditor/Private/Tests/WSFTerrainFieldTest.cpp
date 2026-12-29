// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFChecksum.h"
#include "HAL/FileManager.h"
#include "Math/Ray.h"
#include "Misc/AutomationTest.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainBrush.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"

/**
 * @file WSFTerrainFieldTest.cpp
 * @brief 以解析交点核对关卡视口拾取。独立临时包验证从初始平地到真实写盘、重载的制作流程。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainFieldTraceTest, "WarSim.M2.Editor.TerrainField.Trace",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainFieldTraceTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	auto Hit = [&](const TCHAR* Label, FVector Origin, FVector Direction, FVector Expected, double Tolerance = 0.005)
	{
		const FRay Ray(Origin, Direction);
		double Depth = -1;
		const bool bHit = WSFTerrainEditor::Trace(Field, Ray, Depth);
		if (!bHit || Depth < 0 || !Ray.PointAt(Depth).Equals(Expected, Tolerance))
		{
			AddError(FString::Printf(TEXT("%s，预期 %s，实际 %s"), Label, *Expected.ToString(),
				bHit ? *Ray.PointAt(Depth).ToString() : TEXT("未命中")));
		}
	};
	auto Miss = [&](const TCHAR* Label, FVector Origin, FVector Direction)
	{
		double Depth = 0;
		TestFalse(Label, WSFTerrainEditor::Trace(Field, FRay(Origin, Direction), Depth));
	};

	const FVector Down(0, 0, -1);
	Miss(TEXT("拒绝空场地"), FVector(0, 128, 320), Down);
	// 格心之间的斜面高程为 (X + 192) / 2 + (Y - 128) / 2，外围半格钳至最近格心。
	Field.Initialize(4, 2, 128, FVector2f(-256, 64));
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			Field.GetCellMutable(X, Y).BaseHeight = 64.f * (X + Y);
		}
	}
	Hit(TEXT("竖直射线命中格间斜面"), FVector(0, 192, 320), Down, FVector(0, 192, 128));
	Hit(TEXT("下界计入场地"), FVector(-256, 64, 320), Down, FVector(-256, 64, 0));
	Hit(TEXT("右上半格不外推坡面"), FVector(255, 319, 320), Down, FVector(255, 319, 256));
	Hit(TEXT("从左侧入场后穿过多个格间段"), FVector(-320, 128, 416), FVector(1, 0, -1), FVector(0, 128, 96));
	Hit(TEXT("反向入场求相同交点"), FVector(320, 128, 416), FVector(-1, 0, -1), FVector(0, 128, 96));
	Hit(TEXT("射线从地面出发"), FVector(0, 192, 128), Down, FVector(0, 192, 128));
	Miss(TEXT("右侧界外"), FVector(256, 128, 320), Down);
	Miss(TEXT("上方界外"), FVector(0, 320, 320), Down);
	Miss(TEXT("平行于场地外边界"), FVector(-320, 32, 416), FVector(1, 0, -1));
	Miss(TEXT("交点在射线背后"), FVector(0, 192, 320), -Down);
	Miss(TEXT("拒绝零方向"), FVector(0, 192, 320), FVector::ZeroVector);

	// 先后穿过两座山脊，同一条水平射线换方向后应分别拾到靠近各自入口的坡面。
	Field.Initialize(5, 1, 100);
	Field.GetCellMutable(1, 0).BaseHeight = 96;
	Field.GetCellMutable(3, 0).BaseHeight = 96;
	Hit(TEXT("左侧首交"), FVector(-50, 50, 48), FVector(1, 0, 0), FVector(100, 50, 48));
	Hit(TEXT("右侧首交"), FVector(550, 50, 48), FVector(-1, 0, 0), FVector(400, 50, 48));
	Miss(TEXT("高于全部山脊"), FVector(-50, 50, 97), FVector(1, 0, 0));

	// 对角线上的鞍面高度为 256t(1-t)。高度 48 在同一格间段有两个交点，端点同号。
	Field.Initialize(2, 2, 128);
	Field.GetCellMutable(0, 1).BaseHeight = 128;
	Field.GetCellMutable(1, 0).BaseHeight = 128;
	const FVector Diagonal(1, 1, 0);
	Hit(TEXT("鞍面取靠近起点的一根"), FVector(64, 64, 48), Diagonal, FVector(96, 96, 48));
	Hit(TEXT("反向取另一根"), FVector(192, 192, 48), -Diagonal, FVector(160, 160, 48));
	// 单精度高度在极值附近有小段相等值，切点的平面误差允许半毫米。
	Hit(TEXT("与鞍面相切"), FVector(64, 64, 64), Diagonal, FVector(128, 128, 64), 0.05);
	Miss(TEXT("高于鞍面极值"), FVector(64, 64, 65), Diagonal);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainFieldRoundTripTest, "WarSim.M2.Editor.TerrainField.RoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainFieldRoundTripTest::RunTest(const FString& Parameters)
{
	// 写盘与读回使用不同包名，避免加载器复用仍在内存中的场地和地表子对象。
	const FString Name = TEXT("WSFTerrainTrial_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString TrialName = TEXT("/Temp/") + Name;
	const FString ReloadName = TrialName + TEXT("_Reload");
	const FString Filename = FPackageName::LongPackageNameToFilename(ReloadName, FPackageName::GetAssetPackageExtension());
	if (!TestTrue(TEXT("唯一临时文件位于工程 Saved"), FPaths::IsUnderDirectory(Filename, FPaths::ProjectSavedDir())
		&& !FPaths::FileExists(Filename)))
	{
		return false;
	}
	UPackage* Trial = CreatePackage(*TrialName);
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Trial, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
	UPackage* Loaded = nullptr;
	UWSFBattleFieldAsset* Copy = nullptr;
	ON_SCOPE_EXIT
	{
		if (Copy)
		{
			Copy->ClearFlags(RF_Standalone | RF_Public);
		}
		if (Loaded)
		{
			Loaded->SetDirtyFlag(false);
			ResetLoaders(Loaded);
		}
		Asset->ClearFlags(RF_Standalone | RF_Public);
		Trial->SetDirtyFlag(false);
		if (FPaths::FileExists(Filename))
		{
			TestTrue(TEXT("删除本次场地临时文件"), IFileManager::Get().Delete(*Filename));
		}
	};

	WSFTerrainEditor::InitializeFlatField(*Asset);
	FString Error;
	if (!TestTrue(TEXT("初始场地可用且地表与配色对应"), Asset->ValidateField(Error)
		&& Asset->Palette.Num() == 3 && Asset->PaletteColors.Num() == Asset->Palette.Num()))
	{
		return false;
	}
	const auto& Field = Asset->Field;
	if (!TestTrue(TEXT("默认平地以世界原点为中心"), Field.GridWidth == 64 && Field.GridHeight == 32
		&& Field.CellSize == 100.f && Field.Origin2D == FVector2f(-3200, -1600)
		&& !Field.Cells.ContainsByPredicate([](const FWSFBattleCell& Cell)
			{ return Cell.BaseHeight != 0.f || Cell.TerrainPaletteIndex != 0; })))
	{
		return false;
	}
	TestTrue(TEXT("默认地表标签"), Asset->Palette[0]->TerrainTag == WSFTags::Terrain::Plain
		&& Asset->Palette[1]->TerrainTag == WSFTags::Terrain::Forest
		&& Asset->Palette[2]->TerrainTag == WSFTags::Terrain::HighPlateau);
	auto* Profile = Asset->Palette[1].Get();
	Profile->MaxClimbScale = 0.625f;
	Asset->PaletteColors[1] = FLinearColor(0.25f, 0.5f, 0.75f);

	WSFTerrainBrush::FSettings Brush;
	FIntRect Dirty;
	const FVector2f Center = Field.CellToWorldCenter(32, 16);
	TestTrue(TEXT("创建后直接雕刻"), WSFTerrainBrush::Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	Brush.Tool = WSFTerrainBrush::ETool::Paint;
	Brush.PaletteIndex = 1;
	TestTrue(TEXT("涂绘内嵌地表"), WSFTerrainBrush::Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	FWSFChecksum Expected;
	Field.AppendChecksum(Expected);
	WSFTerrainEditor::InitializeFlatField(*Asset);
	if (!TestTrue(TEXT("重复初始化不覆盖已有场地"), Asset->ValidateField(Error)
		&& Asset->Palette.Num() == 3 && Asset->Palette[1] == Profile && Field.IsValidCell(32, 16)
		&& Field.GetCell(32, 16).BaseHeight > 0.f && Field.GetCell(32, 16).TerrainPaletteIndex == 1))
	{
		return false;
	}

	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	if (!TestTrue(TEXT("保存场地资产及子对象"), UPackage::SavePackage(Trial, Asset, *Filename, Args)))
	{
		return false;
	}
	Loaded = LoadPackage(nullptr, *ReloadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
	Copy = Loaded ? FindObject<UWSFBattleFieldAsset>(Loaded, *Name) : nullptr;
	if (!TestTrue(TEXT("重载为独立有效场地"), Loaded != Trial && Copy && Copy != Asset
		&& Copy->ValidateField(Error) && Copy->Palette.Num() == 3))
	{
		return false;
	}
	FWSFChecksum Actual;
	Copy->Field.AppendChecksum(Actual);
	TestEqual(TEXT("全部格子的高度、编号及场地尺寸一致"), Actual.Finalize(), Expected.Finalize());
	TestTrue(TEXT("保留自定义地表颜色"), Copy->PaletteColors == Asset->PaletteColors);
	for (int32 Index = 0; Index < Copy->Palette.Num(); ++Index)
	{
		const auto* LoadedProfile = Copy->Palette[Index].Get();
		const auto* Original = Asset->Palette[Index].Get();
		TestTrue(TEXT("地表各自归属于对应场地，保留标签与名称"), LoadedProfile != Original
			&& LoadedProfile->GetOuter() == Copy && Original->GetOuter() == Asset
			&& LoadedProfile->TerrainTag == Original->TerrainTag
			&& LoadedProfile->DisplayName.EqualTo(Original->DisplayName));
	}
	TestEqual(TEXT("地表规则随子对象重载"), Copy->Palette[1]->MaxClimbScale, 0.625f);
	return true;
}

#endif

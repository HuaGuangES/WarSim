// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFChecksum.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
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
#include "UObject/StrongObjectPtr.h"
#include <limits>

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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainFieldResizeTest, "WarSim.M2.Editor.TerrainField.Resize",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainFieldResizeTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainEditor;
	if (!TestTrue(TEXT("调整场地时没有外部事务"), GEditor && !GEditor->IsTransactionActive()))
	{
		return false;
	}
	// ResizeField 使用真实的编辑器事务。临时替换撤销缓冲，保留原有用户历史。
	TStrongObjectPtr<UTransactor> OriginalHistory(GEditor->Trans.Get());
	auto* Buffer = NewObject<UTransBuffer>();
	Buffer->Initialize(4 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> Scope(GEditor->Trans, TObjectPtr<UTransactor>(Buffer));
	const FString Name = TEXT("WSFTerrainResize_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	UPackage* Trial = CreatePackage(*(TEXT("/Temp/") + Name));
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Trial, FName(*Name), RF_Transactional);
	ON_SCOPE_EXIT
	{
		Trial->SetDirtyFlag(false);
	};
	const auto& Field = Asset->Field;
	FString Error;
	TestTrue(TEXT("恰好达到预览顶点上限"), FFieldSize{1499, 999, 100.f}.Validate(Error));
	TestFalse(TEXT("无效创建不生成地表子对象"), InitializeFlatField(*Asset, {0, 5, 125.f}));
	TestTrue(TEXT("创建失败保留空资产"), Field.Cells.IsEmpty() && Asset->Palette.IsEmpty() && Asset->PaletteColors.IsEmpty());
	if (!TestTrue(TEXT("不指定尺寸沿用原有默认值"), InitializeFlatField(*Asset)
		&& Field.GridWidth == 64 && Field.GridHeight == 32 && Field.CellSize == 100.f
		&& Field.Origin2D == FVector2f(-3200, -1600) && Asset->ValidateField(Error)
		&& Asset->Palette.Num() == 3 && Asset->PaletteColors.Num() == 3))
	{
		return false;
	}

	// 使用偏移原点和逐格不同的高度端点检测意外重居中、复制错行和缩小后残留。
	Asset->Field.Origin2D = FVector2f(160.f, -275.f);
	Asset->PaletteColors[2] = FLinearColor(0.6f, 0.45f, 0.2f);
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			auto& Cell = Asset->Field.GetCellMutable(X, Y);
			Cell.BaseHeight = float(Y * 100 + X) - 50.5f;
			Cell.TerrainPaletteIndex = static_cast<uint8>((X + Y) % 3);
		}
	}
	const auto Before = Field;
	const auto Palette = Asset->Palette;
	const auto Colors = Asset->PaletteColors;
	const int32 InitialTransactions = Buffer->GetQueueLength();
	auto Check = [&](const TCHAR* Label, const FFieldSize& Size, int32 KeptWidth, int32 KeptHeight)
	{
		if (!TestTrue(Label, ResizeField(*Asset, Size) && Asset->ValidateField(Error)
			&& Field.GridWidth == Size.Width && Field.GridHeight == Size.Height && Field.CellSize == Size.CellSize
			&& Field.Origin2D == Before.Origin2D && Asset->Palette == Palette && Asset->PaletteColors == Colors))
		{
			return false;
		}
		const FWSFBattleCell Empty;
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				const auto& Expected = X < KeptWidth && Y < KeptHeight ? Before.GetCell(X, Y) : Empty;
				const auto& Actual = Field.GetCell(X, Y);
				if (Actual.BaseHeight != Expected.BaseHeight || Actual.TerrainPaletteIndex != Expected.TerrainPaletteIndex)
				{
					AddError(FString::Printf(TEXT("%s，格子 (%d, %d) 高度或编号错误"), Label, X, Y));
					return false;
				}
			}
		}
		return true;
	};
	const FFieldSize FinalSize{37, 21, 80.f};
	if (!Check(TEXT("扩展保留重叠区，右侧及上方新增零高平地"), {69, 37, 100.f}, 64, 32)
		|| !Check(TEXT("只改格长不动原点和格号"), {69, 37, 80.f}, 64, 32)
		|| !Check(TEXT("裁剪只保留左下区域"), {31, 13, 80.f}, 31, 13)
		|| !Check(TEXT("再次扩展不复活已裁掉的数据"), FinalSize, 31, 13))
	{
		return false;
	}
	TestEqual(TEXT("每次调整各占一笔撤销"), Buffer->GetQueueLength(), InitialTransactions + 4);
	FWSFChecksum Expected;
	Field.AppendChecksum(Expected);
	TestFalse(TEXT("相同尺寸无需改写"), ResizeField(*Asset, FinalSize));
	auto Reject = [&](const TCHAR* Label, const FFieldSize& Size)
	{
		FString Reason;
		TestTrue(Label, !Size.Validate(Reason) && !Reason.IsEmpty() && !ResizeField(*Asset, Size));
	};
	Reject(TEXT("拒绝零列"), {0, 5, 100.f});
	Reject(TEXT("拒绝负行数"), {7, -1, 100.f});
	Reject(TEXT("拒绝不足一厘米的格长"), {7, 5, 0.5f});
	Reject(TEXT("拒绝无效格长"), {7, 5, std::numeric_limits<float>::quiet_NaN()});
	Reject(TEXT("拒绝世界尺寸溢出"), {7, 5, MAX_flt});
	Reject(TEXT("按顶点数量限制预览，格子总数未超限也需拒绝"), {1500, 999, 100.f});
	Reject(TEXT("拒绝整数乘积回绕"), {MAX_int32, MAX_int32, 100.f});
	FWSFChecksum Actual;
	Field.AppendChecksum(Actual);
	TestTrue(TEXT("失败与无变化操作保留场地和全部配置"), Expected.Finalize() == Actual.Finalize()
		&& Field.Origin2D == Before.Origin2D && Asset->Palette == Palette && Asset->PaletteColors == Colors);
	TestEqual(TEXT("无效操作不占用撤销记录"), Buffer->GetQueueLength(), InitialTransactions + 4);
	// 回退最后一次扩展和之前的裁剪，核对曾离开边界的格子也能恢复。
	if (!TestTrue(TEXT("撤销扩展恢复裁剪后的尺寸"), Buffer->Undo() && Field.GridWidth == 31 && Field.GridHeight == 13)
		|| !TestTrue(TEXT("撤销裁剪恢复原有高程和地表"), Buffer->Undo() && Field.GridWidth == 69 && Field.GridHeight == 37
			&& Field.GetCell(63, 31).BaseHeight == Before.GetCell(63, 31).BaseHeight
			&& Field.GetCell(63, 31).TerrainPaletteIndex == Before.GetCell(63, 31).TerrainPaletteIndex))
	{
		return false;
	}
	TestTrue(TEXT("重做裁剪和扩展"), Buffer->Redo() && Buffer->Redo());
	FWSFChecksum Redone;
	Field.AppendChecksum(Redone);
	TestEqual(TEXT("重做后场地指纹一致"), Redone.Finalize(), Expected.Finalize());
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

	const WSFTerrainEditor::FFieldSize Size{65, 33, 125.f};
	FString Error;
	if (!TestTrue(TEXT("初始场地可用且地表与配色对应"), WSFTerrainEditor::InitializeFlatField(*Asset, Size)
		&& Asset->ValidateField(Error)
		&& Asset->Palette.Num() == 3 && Asset->PaletteColors.Num() == Asset->Palette.Num()))
	{
		return false;
	}
	const auto& Field = Asset->Field;
	if (!TestTrue(TEXT("奇数宽高按自定义格长居中"), Field.GridWidth == Size.Width && Field.GridHeight == Size.Height
		&& Field.CellSize == Size.CellSize && Field.Origin2D == FVector2f(-4062.5f, -2062.5f)
		&& Field.CellToWorldCenter(32, 16).IsNearlyZero()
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
	TestTrue(TEXT("重载保留自定义尺寸与中心地表编号"), Copy->Field.GridWidth == Size.Width
		&& Copy->Field.GridHeight == Size.Height && Copy->Field.CellSize == Size.CellSize
		&& Copy->Field.Origin2D == Field.Origin2D && Copy->Field.GetCell(32, 16).TerrainPaletteIndex == 1);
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

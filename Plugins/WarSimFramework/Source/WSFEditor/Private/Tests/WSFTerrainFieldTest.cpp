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
#include "Terrain/WSFTerrainLibrary.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/Linker.h"
#include "UObject/SavePackage.h"
#include "UObject/StrongObjectPtr.h"
#include <limits>

/**
 * @file WSFTerrainFieldTest.cpp
 * @brief 以解析交点核对关卡视口拾取。独立临时包验证从初始平地到真实写盘、重载的制作流程。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainAssetDirectoryTest, "WarSim.M2.Editor.TerrainField.AssetDirectory",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainAssetDirectoryTest::RunTest(const FString& Parameters)
{
	// 使用宿主的实际挂载目录模拟首次建图和后续创建地表库，不创建资产或改变编辑器的上次目录。
	const FString Content = FPaths::ProjectContentDir();
	const FString BaseName = TEXT("WSFDirectory_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Root = FPackageName::GetLongPackagePath(FPackageName::FilenameToLongPackageName(Content / BaseName));
	auto CheckFolder = [this, &BaseName](const FString& Input, const FString& Expected)
	{
		FString Folder, Name;
		WSFTerrainEditor::SuggestTerrainAsset(Input, BaseName, Folder, Name);
		TestEqual(TEXT("保留有效目录，失效目录回到内容根"), Folder, Expected);
		TestFalse(TEXT("传给资产浏览器的目录没有尾斜杠"), Folder.EndsWith(TEXT("/")));
		TestTrue(TEXT("建议名称构成合法包名"), !Name.IsEmpty() && FPackageName::IsValidLongPackageName(Folder / Name));
	};
	CheckFolder(Content, Root);
	CheckFolder(FPaths::ConvertRelativePathToFull(Content), Root);
	CheckFolder(Root, Root);
	CheckFolder(Root / TEXT("Terrain/"), Root / TEXT("Terrain"));
	CheckFolder(Content / TEXT("Terrain/"), Root / TEXT("Terrain"));
	CheckFolder(FString(), Root);
	CheckFolder(FPaths::ProjectSavedDir(), Root);
	return true;
}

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
	Asset->Layers.MaskWidth = 2;
	Asset->Layers.MaskHeight = 1;
	Asset->Layers.Weights1 = {FColor(10, 20, 40, 80), FColor(3, 9, 27, 81)};
	Asset->Layers.LayerSlots = {0,1,2,0,1,2,1,0};
	Asset->Layers.DetailWidth = 1;
	Asset->Layers.DetailHeight = 2;
	Asset->Layers.DetailCm = {-12.5f, 31.25f};
	Asset->Layers.RenderScale = 4;

	WSFTerrainBrush::FSettings Brush;
	FIntRect Dirty;
	const FVector2f Center = Field.CellToWorldCenter(32, 16);
	TestTrue(TEXT("创建后直接雕刻"), WSFTerrainBrush::Apply(*Asset, Brush, Center, false, 0.f, Dirty));
	Brush.Tool = WSFTerrainBrush::ETool::Paint;
	Brush.PaletteIndex = 1;
	Asset->Layers.BakeSurfaces(Asset->Field, FIntRect(0, 0, Field.GridWidth, Field.GridHeight));
	const FVector2f PixelCenter = Field.Origin2D + FVector2f(Field.GridWidth * .25f, Field.GridHeight * .5f) * Field.CellSize;
	TestTrue(TEXT("在已有第二组的低分辨率图上补绘第一组"), WSFTerrainBrush::Apply(*Asset, Brush, PixelCenter, false, 0.f, Dirty)
		&& Asset->Layers.Weights0.Num() == 2 && Asset->Layers.Weights0[0].G == 128);
	FWSFChecksum Expected;
	Field.AppendChecksum(Expected);
	WSFTerrainEditor::InitializeFlatField(*Asset);
	if (!TestTrue(TEXT("重复初始化不覆盖已有场地"), Asset->ValidateField(Error)
		&& Asset->Palette.Num() == 3 && Asset->Palette[1] == Profile && Field.IsValidCell(32, 16)
		&& Field.GetCell(32, 16).BaseHeight > 0.f && Field.GetCell(32, 16).TerrainPaletteIndex == Asset->Layers.SurfaceAt(Field, Field.GetCellIndex(32, 16)).Slots[0]))
	{
		return false;
	}

	// 在文件中保留一格 T18 的历史覆盖和一格较早的隐式底色。
	// 读取时二者都必须使用外观配方，重新保存无需再做特殊处理。
	auto& Old = Asset->Field.Cells;
	const auto First = Old[0];
	const auto Last = Old.Last();
	Old[0].SurfaceMode = 2;
	Old[0].TerrainPaletteIndex = 2;
	Old.Last().SurfaceMode = 0;
	Old.Last().TerrainPaletteIndex = Last.VisualBase();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	if (!TestTrue(TEXT("保存场地资产及子对象"), UPackage::SavePackage(Trial, Asset, *Filename, Args)))
	{
		return false;
	}
	Old[0] = First;
	Old.Last() = Last;
	AddExpectedError(TEXT("将按底色和权重更新 2 格玩法属性"), EAutomationExpectedErrorFlags::Contains, 1);
	Loaded = LoadPackage(nullptr, *ReloadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
	Copy = Loaded ? FindObject<UWSFBattleFieldAsset>(Loaded, *Name) : nullptr;
	if (!TestTrue(TEXT("重载为独立有效场地"), Loaded != Trial && Copy && Copy != Asset
		&& Copy->ValidateField(Error) && Copy->Palette.Num() == 3 && Copy->MigratedSurfaceCount == 2))
	{
		return false;
	}
	FWSFChecksum Actual;
	Copy->Field.AppendChecksum(Actual);
	TestEqual(TEXT("全部格子的高度、编号及场地尺寸一致"), Actual.Finalize(), Expected.Finalize());
	for (int32 I = 0; I < Field.Cells.Num(); ++I)
	{
		if (Copy->Field.Cells[I].SurfaceMode != Field.Cells[I].SurfaceMode
			|| Copy->Field.Cells[I].BaseSurfaceIndex != Field.Cells[I].BaseSurfaceIndex)
		{
			AddError(TEXT("重载后地表底色丢失"));
			return false;
		}
	}
	TestTrue(TEXT("重载保留自定义尺寸与中心地表编号"), Copy->Field.GridWidth == Size.Width
		&& Copy->Field.GridHeight == Size.Height && Copy->Field.CellSize == Size.CellSize
		&& Copy->Field.Origin2D == Field.Origin2D && Copy->Field.GetCell(32, 16).TerrainPaletteIndex == Asset->Layers.SurfaceAt(Field, Field.GetCellIndex(32, 16)).Slots[0]);
	TestTrue(TEXT("保留自定义地表颜色"), Copy->PaletteColors == Asset->PaletteColors);
	TestTrue(TEXT("旧版残差和倍率字段读写兼容，权重通道顺序不变"),
		Copy->Layers.Weights0 == Asset->Layers.Weights0 && Copy->Layers.Weights1 == Asset->Layers.Weights1
		&& Copy->Layers.LayerSlots == Asset->Layers.LayerSlots
		&& Copy->Layers.DetailCm == Asset->Layers.DetailCm && Copy->Layers.RenderScale == 4);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainPaletteTest, "WarSim.M2.Editor.TerrainField.Library",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainPaletteTest::RunTest(const FString& Parameters)
{
	auto* Asset = NewObject<UWSFBattleFieldAsset>();
	auto* Library = NewObject<UWSFTerrainPalette>();
	WSFTerrainEditor::InitializeFlatField(*Asset, {2, 1, 100.f});
	Asset->Field.GetCellMutable(1, 0).TerrainPaletteIndex = 1;
	auto* Style = NewObject<UWSFTerrainSurfaceStyle>(Library);
	Style->BaseColor = FLinearColor::Green;
	for (int32 I = 0; I < 3; ++I)
	{
		auto& Entry = Library->Entries.AddDefaulted_GetRef();
		Entry.Id = FName(*FString::Printf(TEXT("Surface_%d"), I));
		Entry.Profile = Asset->Palette[I];
	}
	Library->Entries[1].Style = Style;
	auto* First = Asset->Palette[0].Get();
	auto* Second = Asset->Palette[1].Get();
	FWSFChecksum Before, After;
	Asset->Field.AppendChecksum(Before);
	FString Error;
	if (!TestTrue(TEXT("旧地形首次绑定库"), Asset->ApplyPalette(Library, Error))) { return false; }
	const auto Bound = Asset->PaletteIds;
	Library->Entries.Swap(0, 1);
	Style->BaseColor = FLinearColor::Blue;
	TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
	TArray<FLinearColor> Colors;
	TestTrue(TEXT("库重排和外观更新后按稳定标识解析"), Asset->ResolveSurfaces(Profiles, Colors, Error)
		&& Profiles[0] == First && Profiles[1] == Second && Colors[1] == FLinearColor::Blue);
	TestTrue(TEXT("重新应用保持编号"), Asset->ApplyPalette(Library, Error) && Asset->PaletteIds == Bound);
	Library->Entries[0].Id = Library->Entries[1].Id;
	TestTrue(TEXT("重复 ID 不能破坏既有映射"), !Asset->ApplyPalette(Library, Error) && Asset->PaletteIds == Bound);
	Library->Entries[0].Id = TEXT("Missing");
	TestFalse(TEXT("缺少已绑定项无法开战"), Asset->ValidateField(Error));
	Library->Entries[0].Id = Bound[1];
	Asset->Field.AppendChecksum(After);
	TestEqual(TEXT("外观不参与逻辑指纹"), After.Finalize(), Before.Finalize());

	auto& L = Asset->Layers;
	L.DetailWidth = L.MaskWidth = 2;
	L.DetailHeight = L.MaskHeight = 1;
	L.DetailCm = {-20.f, 10.f};
	L.Weights1 = {FColor(0, 0, 0, 255), FColor(0, 0, 0, 0)};
	TestFalse(TEXT("非零权重必须有可用的地表"), Asset->ValidateField(Error));
	L.LayerSlots = {0, 1, 2, 0, 1, 2, 1, 2};
	float W[8];
	L.SampleWeights(.5f, .5f, W);
	TestTrue(TEXT("双线性插值覆盖第八通道，细节不受显示上限影响"),
		W[7] == .5f && W[3] == 0 && L.SampleDetail(.5f, .5f) == -5.f && L.SampleDetail(0, 0) == -20.f);
	TestTrue(TEXT("扩展附加图按原点补零"), WSFTerrainEditor::ResizeField(*Asset, {3, 2, 100.f}, false)
		&& L.MaskWidth == 3 && L.MaskHeight == 2 && L.DetailCm[1] == 10.f && L.DetailCm[3] == 0
		&& L.Weights1[0].A == 255 && L.Weights1[2].A == 0);
	TestTrue(TEXT("缩小裁掉图外像素"), WSFTerrainEditor::ResizeField(*Asset, {1, 1, 100.f}, false)
		&& L.DetailCm.Num() == 1 && L.DetailCm[0] == -20.f && L.Weights1.Num() == 1);
	for (int32 I = 3; I <= 256; ++I)
	{
		auto& Entry = Library->Entries.AddDefaulted_GetRef();
		Entry.Id = FName(*FString::Printf(TEXT("Surface_%d"), I));
		Entry.Profile = First;
	}
	TestTrue(TEXT("全局库可超过 256 项，单场地保留 256 项"), Asset->ApplyPalette(Library, Error)
		&& Asset->Palette.Num() == 256 && Asset->PaletteIds[1] == Bound[1]);
	Asset->Field.GetCellMutable(0, 0).TerrainPaletteIndex = 255;
	TestTrue(TEXT("编号 255 有效"), Asset->ValidateField(Error));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainSharedPackageTest, "WarSim.M2.Editor.TerrainField.SharedPackages",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainSharedPackageTest::RunTest(const FString& Parameters)
{
	// 模拟面板的「从场地创建」。分开保存库与场地，避免单包内的指针恰好有效而漏检跨包访问权限。
	const FString Token = FGuid::NewGuid().ToString(EGuidFormats::Digits);
	const FString Base = TEXT("/Temp/WSF_Terrain_") + Token;
	const FString FieldName = Base + TEXT("_Field");
	const FString LibraryName = Base + TEXT("_Library");
	const FString ReadName = FieldName + TEXT("_Reload");
	const FString FieldFile = FPackageName::LongPackageNameToFilename(ReadName, FPackageName::GetAssetPackageExtension());
	const FString LibraryFile = FPackageName::LongPackageNameToFilename(LibraryName, FPackageName::GetAssetPackageExtension());
	if (!TestTrue(TEXT("全新临时库和场地文件"), FPaths::IsUnderDirectory(FieldFile, FPaths::ProjectSavedDir())
		&& FPaths::IsUnderDirectory(LibraryFile, FPaths::ProjectSavedDir())
		&& !FPaths::FileExists(FieldFile) && !FPaths::FileExists(LibraryFile))) { return false; }
	auto* MapPackage = CreatePackage(*FieldName);
	auto* LibPackage = CreatePackage(*LibraryName);
	const auto Flags = RF_Public | RF_Standalone | RF_Transactional;
	auto* Asset = NewObject<UWSFBattleFieldAsset>(MapPackage, FName(*FPackageName::GetShortName(FieldName)), Flags);
	auto* Library = NewObject<UWSFTerrainPalette>(LibPackage, FName(*FPackageName::GetShortName(LibraryName)), Flags);
	UPackage* Reload = nullptr;
	ON_SCOPE_EXIT
	{
		if (Reload)
		{
			ResetLoaders(Reload);
			Reload->SetDirtyFlag(false);
			if (auto* Loaded = FindObject<UWSFBattleFieldAsset>(Reload, *Asset->GetName()))
			{
				Loaded->ClearFlags(RF_Standalone | RF_Public);
			}
		}
		Asset->ClearFlags(RF_Standalone | RF_Public);
		Library->ClearFlags(RF_Standalone | RF_Public);
		MapPackage->SetDirtyFlag(false);
		LibPackage->SetDirtyFlag(false);
		ResetLoaders(LibPackage);
		for (const auto& File : {FieldFile, LibraryFile})
		{
			if (FPaths::FileExists(File)) { TestTrue(TEXT("回收本次临时文件"), IFileManager::Get().Delete(*File)); }
		}
	};
	FString Error;
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	if (!WSFTerrainEditor::InitializeFlatField(*Asset)) { return false; }
	Asset->PaletteColors.SetNum(1);
	if (!TestTrue(TEXT("提取新库并保存"), WSFTerrainEditor::CopyFieldLibrary(*Asset, *Library, Error)
		&& !Library->Entries[0].bAutomaticColor && Library->Entries[1].bAutomaticColor
		&& Library->Entries[0].Profile->GetOuter() == Library
		&& Library->Entries[0].Profile->HasAnyFlags(RF_Public)
		&& UPackage::SavePackage(LibPackage, Library, *LibraryFile, Args))) { return false; }
	if (!TestTrue(TEXT("场地可跨包引用库内地表"), Asset->ApplyPalette(Library, Error)
		&& Asset->PaletteColors[1].A < 0.f
		&& UPackage::SavePackage(MapPackage, Asset, *FieldFile, Args))) { return false; }
	Reload = LoadPackage(nullptr, *ReadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
	auto* Copy = Reload ? FindObject<UWSFBattleFieldAsset>(Reload, *Asset->GetName()) : nullptr;
	TestTrue(TEXT("重载后共享库引用和本地编号仍然有效"), Copy && Copy != Asset && Copy->ValidateField(Error)
		&& Copy->PaletteLibrary == Library && Copy->PaletteIds == Asset->PaletteIds && Copy->Palette == Asset->Palette);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainGridBaseline, "WarSim.M2.Editor.TerrainField.GridBaseline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainGridBaseline::RunTest(const FString& Parameters)
{
	// 仅记录数据阶段。每次创建独立平地并全量校验，不把机器耗时作为正确性判据。
	for (int32 N : {256, 512, 1024})
	{
		auto* Asset = NewObject<UWSFBattleFieldAsset>();
		FString Error;
		const double Start = FPlatformTime::Seconds();
		const bool bCreated = WSFTerrainEditor::InitializeFlatField(*Asset, {N, N, 100.f});
		const double Created = FPlatformTime::Seconds();
		const bool bValid = Asset->ValidateField(Error);
		const double End = FPlatformTime::Seconds();
		TestTrue(TEXT("大图基础格与原点有效"), bCreated && bValid && Asset->Field.Cells.Num() == N * N);
		AddInfo(FString::Printf(TEXT("地形数据 %d² | 分配 %.3f ms | 校验 %.3f ms | 格子 %lld 字节"),
			N, (Created - Start) * 1000, (End - Created) * 1000, int64(Asset->Field.Cells.GetAllocatedSize())));
	}
	return true;
}

#endif

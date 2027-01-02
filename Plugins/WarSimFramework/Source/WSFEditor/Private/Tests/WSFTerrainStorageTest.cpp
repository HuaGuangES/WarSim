// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Determinism/WSFChecksum.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/PackageName.h"
#include "Misc/Parse.h"
#include "Misc/Paths.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainDefaults.h"
#include "Terrain/WSFVegetation.h"
#include "UObject/Package.h"
#include "UObject/SavePackage.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainStorageTest, "WarSim.M2.Editor.TerrainField.VegetationStorage",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

namespace WSFTerrainStorage
{
	/** 逻辑指纹不包含底色和兼容标记。逐字段核对磁盘数据，忽略单格末尾的内存对齐字节。 */
	static bool CheckField(FAutomationTestBase& Test, const FWSFBattleField25D& Expected, const FWSFBattleField25D& Actual)
	{
		if (!Test.TestTrue(TEXT("重载保留网格宽高、格长、原点和格数"),
			Actual.GridWidth == Expected.GridWidth && Actual.GridHeight == Expected.GridHeight
			&& FMath::AsUInt(Actual.CellSize) == FMath::AsUInt(Expected.CellSize)
			&& Actual.Origin2D == Expected.Origin2D && Actual.Cells.Num() == Expected.Cells.Num())) { return false; }
		for (int32 I = 0; I < Expected.Cells.Num(); ++I)
		{
			const auto& A = Expected.Cells[I];
			const auto& B = Actual.Cells[I];
			if (FMath::AsUInt(A.BaseHeight) != FMath::AsUInt(B.BaseHeight)
				|| A.TerrainPaletteIndex != B.TerrainPaletteIndex || A.BaseSurfaceIndex != B.BaseSurfaceIndex
				|| A.SurfaceMode != B.SurfaceMode)
			{
				Test.AddError(FString::Printf(TEXT("格 (%d, %d) 高度位、主编号、底色、模式不一致，写入 %08x/%u/%u/%u，重载 %08x/%u/%u/%u"),
					I % Expected.GridWidth, I / Expected.GridWidth,
					FMath::AsUInt(A.BaseHeight), uint32(A.TerrainPaletteIndex), uint32(A.BaseSurfaceIndex), uint32(A.SurfaceMode),
					FMath::AsUInt(B.BaseHeight), uint32(B.TerrainPaletteIndex), uint32(B.BaseSurfaceIndex), uint32(B.SurfaceMode)));
				return false;
			}
		}
		return true;
	}

	/** 每档使用新包名。改用另一包名重载，确认子对象和源数据真正来自磁盘，不能依赖编辑器内存里的原资产。 */
	static bool RoundTrip(FAutomationTestBase& Test, int32 Side)
	{
		const FString Name = TEXT("WSFPlantIO_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
		const FString TrialName = TEXT("/Temp/") + Name;
		const FString ReadName = TrialName + TEXT("_Reload");
		const FString Filename = FPackageName::LongPackageNameToFilename(ReadName, FPackageName::GetAssetPackageExtension());
		if (!Test.TestTrue(TEXT("临时植被包在工程 Saved 内且未被占用"),
			FPaths::IsUnderDirectory(Filename, FPaths::ProjectSavedDir()) && !FPaths::FileExists(Filename))) { return false; }
		auto* Trial = CreatePackage(*TrialName);
		auto* Asset = NewObject<UWSFBattleFieldAsset>(Trial, FName(*Name), RF_Public | RF_Standalone | RF_Transactional);
		UPackage* Loaded = nullptr;
		UWSFBattleFieldAsset* Copy = nullptr;
		ON_SCOPE_EXIT
		{
			if (Copy) { Copy->ClearFlags(RF_Public | RF_Standalone); }
			if (Loaded) { Loaded->SetDirtyFlag(false); ResetLoaders(Loaded); }
			Asset->ClearFlags(RF_Public | RF_Standalone);
			Trial->SetDirtyFlag(false);
			ResetLoaders(Trial);
			if (FPaths::FileExists(Filename))
			{
				Test.TestTrue(TEXT("回收该档临时包"), IFileManager::Get().Delete(*Filename));
			}
		};

		const auto Memory = FPlatformMemory::GetStats();
		const uint64 Minimum = uint64(512 + Side * Side / 512) * 1024 * 1024;
		if ((Memory.AvailablePhysical && Memory.AvailablePhysical < Minimum)
			|| (Memory.AvailableVirtual && Memory.AvailableVirtual < Minimum))
		{
			Test.AddError(TEXT("临时场地写盘与独立重载需要更多内存"));
			return false;
		}
		// 非默认格长和偏心原点，防止重载时靠默认参数重建网格也能通过校验。
		if (!WSFTerrainEditor::InitializeFlatField(*Asset, {Side, Side, 100.125f})) { return false; }
		Asset->Field.Origin2D += FVector2f(31.375f, -43.625f);
		auto& Data = Asset->Vegetation;
		Data.Library = WSFVegetation::CreateDefaultLibrary(Asset);
		Data.Seed = 731029;
		if (!Data.Library || Data.Library->Types.Num() != 3) { return false; }
		for (const auto& Type : Data.Library->Types)
		{
			auto& Layer = Data.Layers.AddDefaulted_GetRef();
			Layer.TypeId = Type->Id;
			Layer.Density.Init(0, Side * Side);
		}
		for (int32 I = 0; I < Side * Side; ++I)
		{
			const int32 X = I % Side, Y = I / Side;
			auto& Cell = Asset->Field.Cells[I];
			Cell.BaseHeight = float(2 * FMath::Abs(X % 64 - 32) + FMath::Abs(Y % 64 - 32) - 48) + float(I % 257) * .001f;
			Cell.TerrainPaletteIndex = uint8((X / 32 + Y / 24) % 3);
			Data.Layers[0].Density[I] = uint8((X + Y) % 16);
			Data.Layers[1].Density[I] = uint8(X % 19 == 0 ? 80 : 0);
			Data.Layers[2].Density[I] = uint8(Y % 29 == 0 ? 210 : 0);
		}
		// 与大图笔刷测量相同，额外保留每轴两倍分辨率的一张高频残差和一张四通道权重。
		auto& Images = Asset->Layers;
		Images.DetailWidth = Images.DetailHeight = Images.MaskWidth = Images.MaskHeight = Side * 2;
		const int32 Pixels = Images.MaskWidth * Images.MaskHeight;
		Images.DetailCm.SetNumUninitialized(Pixels);
		Images.Weights0.SetNumUninitialized(Pixels);
		for (int32 I = 0; I < Pixels; ++I)
		{
			Images.DetailCm[I] = (I % 113 - 56) * .125f;
			Images.Weights0[I] = FColor(uint8(I % 168), uint8(167 - I % 168), 88, 0);
		}
		// 首格正好对应 2×2 个透明像素。纯底色可以保留模式 0，其余混合格使用模式 1。
		// 这里不应触发迁移，历史覆盖和隐式底色与权重冲突的情况另由场地往返用例验证。
		Images.Weights0[0] = Images.Weights0[1] = FColor::Transparent;
		Images.Weights0[Images.MaskWidth] = Images.Weights0[Images.MaskWidth + 1] = FColor::Transparent;
		Images.BakeSurfaces(Asset->Field, FIntRect(0, 0, Side, Side));
		Asset->Field.Cells[0].SurfaceMode = 0;
		Asset->Field.Cells[0].BaseHeight = FMath::AsFloat(0x80000000u); // 负零，数值相等不能代替逐位相等。
		FString Error;
		if (!Asset->ValidateField(Error)) { Test.AddError(Error); return false; }
		const FWSFBattleField25D ExpectedField = Asset->Field;
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		const double WriteStart = FPlatformTime::Seconds();
		const bool bSaved = UPackage::SavePackage(Trial, Asset, *Filename, Args);
		const double WriteMs = 1000. * (FPlatformTime::Seconds() - WriteStart);
		const int64 Bytes = IFileManager::Get().FileSize(*Filename);
		if (!Test.TestTrue(TEXT("场地与内嵌类型保存成功"), bSaved && Bytes > 0)) { return false; }
		// 每格 7 字节场地和 3 字节密度，另有四个像素的浮点残差与 RGBA 权重。
		// 为包头、反射信息及内嵌库留固定余量，避免按格增长的属性标签开销重新混入。
		const int64 MaxBytes = int64(Side) * Side * (7 + 3) + int64(Pixels) * (sizeof(float) + sizeof(FColor)) + 64 * 1024;
		if (!Test.TestTrue(FString::Printf(TEXT("%d² 场地包 %lld 字节，应不超过 %lld 字节"), Side, Bytes, MaxBytes),
			Bytes <= MaxBytes)) { return false; }

		const double ReadStart = FPlatformTime::Seconds();
		Loaded = LoadPackage(nullptr, *ReadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
		Copy = Loaded ? FindObject<UWSFBattleFieldAsset>(Loaded, *Name) : nullptr;
		const double ReadMs = 1000. * (FPlatformTime::Seconds() - ReadStart);
		if (!Test.TestTrue(TEXT("场地与库从独立包重载"), Copy && Copy != Asset && Copy->ValidateField(Error)
			&& Copy->Vegetation.Seed == Data.Seed && Copy->Vegetation.Library && Copy->Vegetation.Library->GetOuter() == Copy
			&& Copy->Vegetation.Layers.Num() == 3 && Copy->Vegetation.Library->Types.Num() == 3)) { return false; }

		if (!CheckField(Test, ExpectedField, Copy->Field)) { return false; }
		FWSFChecksum Before, After;
		ExpectedField.AppendChecksum(Before);
		Copy->Field.AppendChecksum(After);
		if (!Test.TestTrue(TEXT("正常场地无需迁移，逻辑指纹、高频残差与四通道权重一致"),
			Copy->MigratedSurfaceCount == 0 && Before.Finalize() == After.Finalize()
			&& Copy->Layers.DetailCm == Images.DetailCm && Copy->Layers.Weights0 == Images.Weights0)) { return false; }
		for (const auto& Layer : Data.Layers)
		{
			auto* Restored = Copy->Vegetation.FindLayer(Layer.TypeId);
			const auto* Type = Copy->Vegetation.Library->Find(Layer.TypeId);
			if (!Test.TestTrue(TEXT("植被类型和密度独立重载"), Type && Type->GetOuter() == Copy->Vegetation.Library
				&& Restored && Layer.Density == Restored->Density)) { return false; }
			const FIntRect Bounds(0, 0, 64, 64);
			TArray<FWSFVegetationInstance> A, B;
			if (!WSFVegetation::Generate(*Asset, *Data.Library->Find(Layer.TypeId), Bounds, A)
				|| !WSFVegetation::Generate(*Copy, *Type, Bounds, B) || A.IsEmpty() || A.Num() != B.Num()) { return false; }
			for (int32 I = 0; I < A.Num(); ++I)
			{
				if (A[I].StableId != B[I].StableId || A[I].Location != B[I].Location
					|| A[I].YawDegrees != B[I].YawDegrees || A[I].Scale != B[I].Scale)
				{
					Test.AddError(TEXT("重载后同种子派生的植被变换发生变化"));
					return false;
				}
			}
		}
		Test.AddInfo(FString::Printf(TEXT("地形场地写盘 %d² | 三层密度 2×残差 2×RGBA | 包 %lld 字节 | 保存 %.3f ms | 重载 %.3f ms"),
			Side, Bytes, WriteMs, ReadMs));
		return true;
	}
}

bool FWSFTerrainStorageTest::RunTest(const FString&)
{
	const bool bFull = FApp::IsUnattended() && FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleFull"));
	for (int32 Side : {256, 512, 1024})
	{
		if (!bFull && Side != 256) { continue; }
		if (!WSFTerrainStorage::RoundTrip(*this, Side))
		{
			AddError(FString::Printf(TEXT("%d² 场地保存或回读验证失败"), Side));
			return false;
		}
	}
	return true;
}

#endif

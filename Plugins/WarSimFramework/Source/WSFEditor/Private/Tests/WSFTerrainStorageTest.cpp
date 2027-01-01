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
		if (!WSFTerrainEditor::InitializeFlatField(*Asset, {Side, Side, 100.f})) { return false; }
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
			Cell.BaseHeight = float(2 * FMath::Abs(X % 64 - 32) + FMath::Abs(Y % 64 - 32));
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
			Images.Weights0[I] = FColor(uint8(I % 128), uint8(127 - I % 128), 128, 0);
		}
		// 测量正常关卡的写盘和重载。手工构造的像素必须先更新派生格，旧图迁移另由关卡往返用例覆盖。
		Images.BakeSurfaces(Asset->Field, FIntRect(0, 0, Side, Side));
		FString Error;
		if (!Asset->ValidateField(Error)) { Test.AddError(Error); return false; }
		FSavePackageArgs Args;
		Args.TopLevelFlags = RF_Public | RF_Standalone;
		const double WriteStart = FPlatformTime::Seconds();
		const bool bSaved = UPackage::SavePackage(Trial, Asset, *Filename, Args);
		const double WriteMs = 1000. * (FPlatformTime::Seconds() - WriteStart);
		const int64 Bytes = IFileManager::Get().FileSize(*Filename);
		if (!Test.TestTrue(TEXT("场地与内嵌类型保存成功"), bSaved && Bytes > 0)) { return false; }

		const double ReadStart = FPlatformTime::Seconds();
		Loaded = LoadPackage(nullptr, *ReadName, LOAD_ForDiff | LOAD_DisableCompileOnLoad);
		Copy = Loaded ? FindObject<UWSFBattleFieldAsset>(Loaded, *Name) : nullptr;
		const double ReadMs = 1000. * (FPlatformTime::Seconds() - ReadStart);
		if (!Test.TestTrue(TEXT("场地与库从独立包重载"), Copy && Copy != Asset && Copy->ValidateField(Error)
			&& Copy->Vegetation.Seed == Data.Seed && Copy->Vegetation.Library && Copy->Vegetation.Library->GetOuter() == Copy
			&& Copy->Vegetation.Layers.Num() == 3 && Copy->Vegetation.Library->Types.Num() == 3)) { return false; }

		FWSFChecksum Before, After;
		Asset->Field.AppendChecksum(Before);
		Copy->Field.AppendChecksum(After);
		Test.TestTrue(TEXT("逻辑格、高频残差与四通道权重逐项一致"), Copy->MigratedSurfaceCount == 0 && Before.Finalize() == After.Finalize()
			&& Copy->Layers.DetailCm == Images.DetailCm && Copy->Layers.Weights0 == Images.Weights0);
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

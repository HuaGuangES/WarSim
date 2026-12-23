// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFBuildExamplesCommandlet.h"

#include "AssetCompilingManager.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/World.h"
#include "Examples/WSFExampleBuilder.h"
#include "UObject/SavePackage.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBuildExamplesCommandlet)

bool WSFExamples::Save(UObject* Asset, TArray<FString>* NewFiles)
{
	if (!Asset)
	{
		return false;
	}

	// 先完成异步网格和贴图构建，保证落盘数据与本次输入一致。
	FAssetCompilingManager::Get().FinishAllCompilation();
	UPackage* Package = Asset->GetOutermost();
	const bool bMap = Asset->IsA<UWorld>();
	const FString Filename = FPackageName::LongPackageNameToFilename(Package->GetName(),
		bMap ? FPackageName::GetMapPackageExtension() : FPackageName::GetAssetPackageExtension());
	if (!Package->GetName().StartsWith(PackageName(TEXT(""))) || FPaths::FileExists(Filename))
	{
		UE_LOG(LogWSFEditor, Error, TEXT("禁止覆盖已有内容或写入插件以外的目录：%s"), *Filename);
		return false;
	}

	FAssetRegistryModule::AssetCreated(Asset);
	Package->MarkPackageDirty();
	FSavePackageArgs Args;
	Args.TopLevelFlags = RF_Public | RF_Standalone;
	Args.SaveFlags = SAVE_NoError;
	if (!UPackage::SavePackage(Package, Asset, *Filename, Args))
	{
		UE_LOG(LogWSFEditor, Error, TEXT("范例包保存失败：%s"), *Filename);
		return false;
	}
	if (NewFiles) { NewFiles->Add(Filename); }
	UE_LOG(LogWSFEditor, Display, TEXT("已生成 %s"), *Package->GetName());
	return true;
}

UWSFBuildExamplesCommandlet::UWSFBuildExamplesCommandlet()
{
	IsClient = false;
	IsEditor = true;
	IsServer = false;
	LogToConsole = true;
}

int32 UWSFBuildExamplesCommandlet::Main(const FString& Params)
{
	FString Stage;
	FString Input;
	FParse::Value(*Params, TEXT("Stage="), Stage);
	FParse::Value(*Params, TEXT("Input="), Input);
	bool bSuccess = false;
	if (Stage == TEXT("Materials"))
	{
		bSuccess = WSFExamples::BuildMaterials();
	}
	else if (Stage == TEXT("Meshes"))
	{
		bSuccess = WSFExamples::BuildMeshes(Input);
	}
	else if (Stage == TEXT("Data"))
	{
		bSuccess = WSFExamples::BuildData();
	}
	else if (Stage == TEXT("SkillLibrary"))
	{
		bSuccess = WSFExamples::BuildSkillLibrary();
	}
	else if (Stage == TEXT("Tactics"))
	{
		bSuccess = WSFExamples::BuildTactics();
	}
	else if (Stage == TEXT("Hero"))
	{
		bSuccess = WSFExamples::BuildHero(Input);
	}
	else if (Stage == TEXT("Elements"))
	{
		bSuccess = WSFExamples::BuildElements(Input);
	}
	else if (Stage == TEXT("Maps") || Stage == TEXT("Scenario"))
	{
		// Maps 遍历布局目录，也可以显式指定单个布局。单独生产剧本时要求明确给出布局名。
		FString Layout;
		FParse::Value(*Params, TEXT("Layout="), Layout);
		bSuccess = (Stage == TEXT("Maps") || !Layout.IsEmpty()) && WSFExamples::BuildMaps(Input, Layout);
	}
	else
	{
		UE_LOG(LogWSFEditor, Error, TEXT("未知生产阶段：%s"), *Stage);
	}
	return bSuccess ? 0 : 1;
}

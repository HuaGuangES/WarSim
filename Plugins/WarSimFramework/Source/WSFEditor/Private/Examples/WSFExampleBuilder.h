// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Misc/PackageName.h"
#include "Math/Float16Color.h"
#include "Engine/Texture2D.h"
#include "UObject/Package.h"
#include "WSFEditorModule.h"

class FJsonObject;
class UStaticMesh;

/**
 * @file WSFExampleBuilder.h
 * @brief 范例生产管线共用的包路径和创建约定。只在独立的编辑器命令行进程中写入内容。
 */
namespace WSFExamples
{
	/** 以插件挂载点为根，避免将宿主内容引用写入可分发的资产。 */
	inline FString PackageName(const FString& Path)
	{
		return TEXT("/WarSimFramework/") + Path;
	}

	template<typename T>
	T* Load(const FString& Path)
	{
		const FString Name = PackageName(Path);
		return LoadObject<T>(nullptr, *(Name + TEXT(".") + FPackageName::GetShortName(Name)));
	}

	/** 使用全新包。重建应在空白副本进行，不覆盖工作区中已由美术修改的同名资产。 */
	template<typename T>
	T* Create(const FString& Path)
	{
		const FString Name = PackageName(Path);
		if (!FPackageName::IsValidLongPackageName(Name) || FPackageName::DoesPackageExist(Name) || FindPackage(nullptr, *Name))
		{
			UE_LOG(LogWSFEditor, Error, TEXT("范例包名无效或已存在：%s"), *Name);
			return nullptr;
		}

		UPackage* Package = CreatePackage(*Name);
		return NewObject<T>(Package, *FPackageName::GetShortName(Name), RF_Public | RF_Standalone | RF_Transactional);
	}

	/** 成功后才登记实际新建的包文件。批量生成中断时仅撤销这份清单内的输出。 */
	bool Save(UObject* Asset, TArray<FString>* NewFiles = nullptr);
	UTexture2D* MakeMotionTexture(const FString& Path, int32 Width, const TArray<FFloat16Color>& Samples, int32 Height = 48);
	bool BuildMaterials();
	bool BuildMeshes(const FString& Input);
	bool BuildHero(const FString& Input);
	bool BuildData();
	bool BuildSkillLibrary();
	bool BuildTactics();
	bool BuildElements(const FString& Input);
	bool BuildElementMaterial();
	UStaticMesh* BuildGround(const FString& Input, const FString& Name);
	bool BuildMaps(const FString& Input, const FString& Layout);
	bool AddScenario(UWorld& World, const FString& Name, const FJsonObject& Layout, TArray<UObject*>& Assets);
}

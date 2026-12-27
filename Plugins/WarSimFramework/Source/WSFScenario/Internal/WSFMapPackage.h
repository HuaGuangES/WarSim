// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "AssetRegistry/AssetData.h"
#include "Engine/World.h"
#include "Misc/AssetRegistryInterface.h"
#include "Misc/PackageName.h"
#include "Misc/PackagePath.h"

namespace WSFMapPackage
{
	/** 切图前检查已挂载包及关卡类型。不提前加载目标世界，目录和战略交接共用同一判定。 */
	inline bool CanTravelTo(const FString& PackageName)
	{
		FPackagePath Path, Found;
		if (!FPackageName::IsValidLongPackageName(PackageName)
			|| !FPackagePath::TryFromMountedName(PackageName, Path)
			|| !FPackageName::DoesPackageExist(Path, &Found))
		{
			return false;
		}

		// 散装地图可直接读包头扩展名。IoStore 只确认包存在，返回空扩展名，
		// 必须另查烘焙注册表中的主资产类型，避免把同样存在的普通资源当成地图。
		const EPackageExtension Extension = Found.GetHeaderExtension();
		if (Extension != EPackageExtension::EmptyString)
		{
			return Extension == EPackageExtension::Map || Extension == EPackageExtension::TextMap;
		}
		const IAssetRegistryInterface* Registry = IAssetRegistryInterface::GetPtr();
		const FSoftObjectPath Object(PackageName + TEXT(".") + FPackageName::GetShortName(PackageName));
		FAssetData Asset;
		return Registry && Registry->TryGetAssetByObjectPath(Object, Asset) == UE::AssetRegistry::EExists::Exists
			&& Asset.AssetClassPath == UWorld::StaticClass()->GetClassPathName();
	}
}

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFScenarioAssets.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFTerrainProfile.h"

namespace WSFTerrainEditor
{
	/**
	 * 在新建的库中收录当前场地的地表配置。原本独立的地表资产保留共享关系。
	 * 场地私有的配置复制到库后须对外可见，才能被其他场地包的本地槽位引用。
	 */
	inline bool CopyFieldLibrary(const UWSFBattleFieldAsset& Asset, UWSFTerrainPalette& Library, FString& Error)
	{
		TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
		TArray<FLinearColor> Colors;
		if (!Library.Entries.IsEmpty() || !Asset.ResolveSurfaces(Profiles, Colors, Error)) { return false; }
		for (int32 I = 0; I < Profiles.Num(); ++I)
		{
			auto& Entry = Library.Entries.AddDefaulted_GetRef();
			auto* Profile = Profiles[I].Get();
			Entry.Id = Asset.PaletteIds.IsValidIndex(I) ? Asset.PaletteIds[I] : FName(*FString::Printf(TEXT("Surface_%03d"), I));
			if (Profile->IsAsset())
			{
				Entry.Profile = Profile;
			}
			else
			{
				Entry.Profile = DuplicateObject<UWSFTerrainProfile>(Profile, &Library, Entry.Id);
				Entry.Profile->SetFlags(RF_Public | RF_Transactional);
			}
			Entry.bAutomaticColor = !Colors.IsValidIndex(I) || Colors[I].A < 0.f;
			if (!Entry.bAutomaticColor) { Entry.Color = Colors[I]; }
		}
		Library.GroundMaterial = Asset.ResolveGroundMaterial();
		return true;
	}
}

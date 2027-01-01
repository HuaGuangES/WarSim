// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainLevel.h"

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "HAL/FileManager.h"
#include "LevelUtils.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "ScopedTransaction.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainActorFactory.h"
#include "Terrain/WSFTerrainDefaults.h"

namespace WSFTerrainEditor
{
	ULevel* CurrentTerrainLevel()
	{
		UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
		return IsValid(World) && World->WorldType == EWorldType::Editor ? World->GetCurrentLevel() : nullptr;
	}

	AWSFTerrainActor* FindLevelTerrain(ULevel* Level, FString& Error)
	{
		Error.Reset();
		if (!IsValid(Level))
		{
			Error = TEXT("请先打开要编辑的关卡");
			return nullptr;
		}
		bool bAmbiguous = false;
		auto* Terrain = AWSFTerrainActor::FindInLevel(Level, bAmbiguous);
		if (bAmbiguous) { Error = TEXT("当前关卡有多个 WSF 地形，请在大纲中只保留一个"); }
		return Terrain;
	}

	// 笔画中已有事务，此处只检查关卡，不因连续绘制中断手势。
	static bool Writable(ULevel* Level, FString& Error)
	{
		Error.Reset();
		if (!IsValid(Level) || Level != CurrentTerrainLevel() || GEditor->PlayWorld)
		{
			Error = TEXT("请在非 PIE 状态下编辑当前关卡");
		}
		else if (FLevelUtils::IsLevelLocked(Level)) { Error = TEXT("当前关卡已锁定，请先解锁"); }
		else if (!Level->bIsVisible) { Error = TEXT("请先显示当前关卡"); }
		return Error.IsEmpty();
	}

	bool CanEditLevelTerrain(const AWSFTerrainActor* Actor, FString& Error)
	{
		ULevel* Level = CurrentTerrainLevel();
		if (!Writable(Level, Error)) { return false; }
		if (!IsValid(Actor) || Actor != FindLevelTerrain(Level, Error))
		{
			if (Error.IsEmpty()) { Error = TEXT("当前关卡地形已变化，请重新选择工具"); }
		}
		else if (!IsValid(Actor->FieldAsset)) { Error = TEXT("请先在当前关卡创建地形"); }
		else if (Actor->IsHiddenEd()) { Error = TEXT("请先在大纲中显示当前地形"); }
		else if (!Actor->OwnsField()) { Error = TEXT("旧地图引用外部场地，请先迁移到当前关卡"); }
		return Error.IsEmpty();
	}

	static bool Embed(AWSFTerrainActor& Actor, const UWSFBattleFieldAsset& Source, FString& Error)
	{
		FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "EmbedTerrain", "将地形复制到关卡"));
		Actor.Modify(false);
		if (!Actor.AdoptFieldTemplate(Source))
		{
			Transaction.Cancel();
			Error = TEXT("复制地形失败，原数据保持不变");
			return false;
		}
		Actor.MarkPackageDirty();
		Actor.PostEditChange();
		ULevel::LevelDirtiedEvent.Broadcast();
		GEditor->RedrawLevelEditingViewports();
		return true;
	}

	bool MigrateLevelTerrain(AWSFTerrainActor& Actor, FString& Error)
	{
		ULevel* Level = CurrentTerrainLevel();
		if (!Writable(Level, Error)) { return false; }
		if (&Actor != FindLevelTerrain(Level, Error) || !IsValid(Actor.FieldAsset) || Actor.OwnsField())
		{
			if (Error.IsEmpty()) { Error = TEXT("当前关卡没有待迁移的旧地形"); }
			return false;
		}
		if (Actor.IsHiddenEd()) { Error = TEXT("请先在大纲中显示当前地形"); return false; }
		// 旧地图可能引用已经从共享植被库移除的类型。先保留原始密度迁入关卡，再由修复面板重映射。
		return Actor.FieldAsset->ValidateGround(Error) && Embed(Actor, *Actor.FieldAsset, Error);
	}

	AWSFTerrainActor* ImportLevelTerrain(UWSFBattleFieldAsset& Source, FString& Error)
	{
		ULevel* Level = CurrentTerrainLevel();
		if (!Writable(Level, Error)) { return nullptr; }
		auto* Actor = FindLevelTerrain(Level, Error);
		if (!Error.IsEmpty()) { return nullptr; }
		if (Actor && Actor->FieldAsset)
		{
			Error = TEXT("当前关卡已有地形，不会覆盖");
			return nullptr;
		}
		if (Actor && Actor->IsHiddenEd()) { Error = TEXT("请先在大纲中显示当前地形"); return nullptr; }
		if (!Source.ValidateField(Error)) { return nullptr; }
		if (Actor) { return Embed(*Actor, Source, Error) ? Actor : nullptr; }
		Actor = PlaceTerrainActor(*Level->OwningWorld, Source);
		if (!Actor) { Error = TEXT("无法在当前关卡放置地形，请检查关卡状态"); }
		return Actor;
	}

	AWSFTerrainActor* CreateLevelTerrain(const FFieldSize& Size, FString& Error)
	{
		Error.Reset();
		if (!Size.Validate(Error)) { return nullptr; }
		TStrongObjectPtr<UWSFBattleFieldAsset> Flat(NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transient));
		if (!InitializeFlatField(*Flat, Size)) { Error = TEXT("初始化平地失败"); return nullptr; }
		return ImportLevelTerrain(*Flat, Error);
	}

	// 与 UE 保存当前关卡的筛选规则一致。移除 Actor 后原包可能仍在磁盘，但已不在关卡的 Actor 列表中。
	static bool ExternalNeedsSave(UPackage& Package)
	{
		return FPackageName::IsValidLongPackageName(Package.GetName())
			&& (Package.IsDirty() || Package.HasAnyPackageFlags(PKG_NewlyCreated)
				|| (UPackage::IsEmptyPackage(&Package) && FPackageName::DoesPackageExist(Package.GetName())));
	}

	bool IsTerrainLevelDirty(const ULevel& Level)
	{
		if (Level.GetPackage()->IsDirty() || Level.GetPackage()->HasAnyPackageFlags(PKG_NewlyCreated)) { return true; }
		for (UPackage* Package : Level.GetLoadedExternalObjectPackages())
		{
			if (IsValid(Package) && ExternalNeedsSave(*Package)) { return true; }
		}
		return false;
	}

	bool SaveTerrainLevel(FString& Error, bool bInteractive)
	{
		ULevel* Level = CurrentTerrainLevel();
		if (!Writable(Level, Error)) { return false; }
		// 只交给 UE 的关卡保存流程，连同此关卡的外部 Actor 一起写入。绝不保存别的脏关卡或共享库。
		FString Filename;
		const bool bProjectMap = FPackageName::DoesPackageExist(Level->GetPackage()->GetName(), &Filename)
			&& FPaths::IsUnderDirectory(FPaths::ConvertRelativePathToFull(Filename),
				FPaths::ConvertRelativePathToFull(FPaths::ProjectContentDir()))
			&& FPaths::GetExtension(Filename, true) == FPackageName::GetMapPackageExtension();
		if (!bProjectMap && !bInteractive)
		{
			Error = TEXT("请先在编辑器中把当前关卡另存到项目内容目录");
			return false;
		}
		if (!GWorld || GWorld->GetCurrentLevel() != Level || GEditor->IsTransactionActive() || GIsTransacting)
		{
			Error = TEXT("关卡正在切换或编辑中，请稍后再保存");
			return false;
		}
		if (!bInteractive && IFileManager::Get().IsReadOnly(*Filename))
		{
			Error = TEXT("当前关卡文件只读，请先签出或另存关卡");
			return false;
		}
		if (!bProjectMap)
		{
			if (FEditorFileUtils::SaveLevelAs(Level)) { return true; }
		}
		else if (bInteractive)
		{
			if (FEditorFileUtils::SaveCurrentLevel() && CurrentTerrainLevel() == Level && !IsTerrainLevelDirty(*Level))
			{
				return true;
			}
		}
		else
		{
			// 与手工保存的范围相同。MCP 不能停在首次命名、检出或确认窗口中。
			TArray<UPackage*> Packages;
			if (Level->GetPackage()->IsDirty()) { Packages.Add(Level->GetPackage()); }
			for (UPackage* Package : Level->GetLoadedExternalObjectPackages())
			{
				if (IsValid(Package) && ExternalNeedsSave(*Package)) { Packages.Add(Package); }
			}
			if (Packages.IsEmpty() || (UEditorLoadingAndSavingUtils::SavePackages(Packages, false)
				&& CurrentTerrainLevel() == Level && !IsTerrainLevelDirty(*Level))) { return true; }
		}
		Error = TEXT("关卡未保存，请检查保存路径和写入权限");
		return false;
	}
}

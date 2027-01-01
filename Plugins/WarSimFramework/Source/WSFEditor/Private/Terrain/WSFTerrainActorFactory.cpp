// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainActorFactory.h"

#include "AssetSelection.h"
#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "LevelUtils.h"
#include "ScopedTransaction.h"
#include "Subsystems/PlacementSubsystem.h"
#include "Terrain/WSFTerrainActor.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainActorFactory)

namespace WSFTerrainEditor
{
	// 两套注册表各自保活工厂。只记录本模块补注册的入口，重载时不移除引擎已有的实例。
	static TWeakObjectPtr<UActorFactory> AddedActorFactory;
	static TWeakObjectPtr<UActorFactory> AddedPlacementFactory;

	void RegisterTerrainActorFactory()
	{
		if (!GEditor) { return; }
		UClass* Type = UWSFTerrainActorFactory::StaticClass();
		auto* Factory = GEditor->FindActorFactoryByClass(Type);
		if (!Factory)
		{
			Factory = NewObject<UWSFTerrainActorFactory>();
			GEditor->ActorFactories.Add(Factory);
			AddedActorFactory = Factory;
		}
		auto* Placement = GEditor->GetEditorSubsystem<UPlacementSubsystem>();
		if (Placement && !Placement->GetAssetFactoryFromFactoryClass(Type))
		{
			Placement->RegisterAssetFactory(Factory);
			AddedPlacementFactory = Factory;
		}
	}

	void UnregisterTerrainActorFactory()
	{
		if (!IsEngineExitRequested() && GEditor && UObjectInitialized())
		{
			if (AddedPlacementFactory.IsValid())
			{
				if (auto* Placement = GEditor->GetEditorSubsystem<UPlacementSubsystem>())
				{
					Placement->UnregisterAssetFactory(AddedPlacementFactory.Get());
				}
			}
			if (AddedActorFactory.IsValid()) { GEditor->ActorFactories.Remove(AddedActorFactory.Get()); }
		}
		AddedPlacementFactory.Reset();
		AddedActorFactory.Reset();
	}

	static bool CanPlace(ULevel* Level)
	{
		if (!GEditor || GEditor->PlayWorld || !IsValid(Level) || !IsValid(Level->OwningWorld)
			|| Level->OwningWorld->WorldType != EWorldType::Editor || Level != Level->OwningWorld->GetCurrentLevel()
			|| !Level->bIsVisible || FLevelUtils::IsLevelLocked(Level)) { return false; }
		bool bAmbiguous = false;
		return !AWSFTerrainActor::FindInLevel(Level, bAmbiguous) && !bAmbiguous;
	}

	AWSFTerrainActor* PlaceTerrainActor(UWorld& World, UWSFBattleFieldAsset& Asset)
	{
		ULevel* Level = World.GetCurrentLevel();
		if (!CanPlace(Level) || !IsValid(&Asset)) { return nullptr; }
		auto* Factory = GEditor->FindActorFactoryByClass(UWSFTerrainActorFactory::StaticClass());
		TArray<FTransform> Transforms{ FTransform::Identity };
		if (!Factory || !ActorPlacementUtils::IsLevelValidForActorPlacement(Level, Transforms)) { return nullptr; }

		// 地形和关卡内副本属于同一笔事务。撤销放置不触及内容浏览器中的源模板。
		FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "PlaceTerrainActor", "创建关卡地形"));
		auto* Terrain = Cast<AWSFTerrainActor>(Factory->CreateActor(&Asset, Level, FTransform::Identity));
		if (!Terrain)
		{
			Transaction.Cancel();
			return nullptr;
		}
		Terrain->MarkPackageDirty();
		ULevel::LevelDirtiedEvent.Broadcast();
		FEditorDelegates::OnNewActorsPlaced.Broadcast(&Asset, { Terrain });
		if (GEditor->GetEditorWorldContext().World() == &World)
		{
			GEditor->SelectNone(false, true, false);
			GEditor->SelectActor(Terrain, true, true);
			GEditor->RedrawLevelEditingViewports();
		}
		return Terrain;
	}
}

UWSFTerrainActorFactory::UWSFTerrainActorFactory()
{
	DisplayName = NSLOCTEXT("WSFEditor", "TerrainActorFactory", "WSF 地形");
	NewActorClass = AWSFTerrainActor::StaticClass();
	bUsePlacementExtent = false;
	bUseSurfaceOrientation = false;
}

bool UWSFTerrainActorFactory::CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg)
{
	// 拖动悬停时只判断类型，不加载资产，也不接收地表库、配置和外观。
	if (AssetData.IsValid() && AssetData.IsInstanceOf<UWSFBattleFieldAsset>()) { return true; }
	OutErrorMsg = NSLOCTEXT("WSFEditor", "TerrainActorAssetRequired", "请选择战术地形模板。");
	return false;
}

UObject* UWSFTerrainActorFactory::GetAssetFromActorInstance(AActor* ActorInstance)
{
	auto* Terrain = Cast<AWSFTerrainActor>(ActorInstance);
	// 关卡内副本不能作为内容浏览器资产返回，避免把内部对象当作可再次拖放的模板。
	return Terrain && IsValid(Terrain->FieldAsset) && Terrain->FieldAsset->IsAsset() ? Terrain->FieldAsset.Get() : nullptr;
}

bool UWSFTerrainActorFactory::PreSpawnActor(UObject* Asset, FTransform& InOutTransform)
{
	// 高度场原点已包含世界偏移，不能再次叠加鼠标落点、地面法线或用户缩放。
	InOutTransform = FTransform::Identity;
	return GEditor && !GEditor->PlayWorld && IsValid(Asset) && !Asset->IsTemplate() && Asset->IsA<UWSFBattleFieldAsset>();
}

AActor* UWSFTerrainActorFactory::SpawnActor(UObject* Asset, ULevel* Level, const FTransform& Transform,
	const FActorSpawnParameters& Params)
{
	ULevel* Destination = Level ? Level : Params.OverrideLevel;
	auto* Source = Cast<UWSFBattleFieldAsset>(Asset);
	FString Error;
	if (!WSFTerrainEditor::CanPlace(Destination) || !IsValid(Source) || !Source->ValidateField(Error))
	{
		// 绝不把已有实例交给拖放系统，取消拖动时引擎会销毁它认为是预览的对象。
		return nullptr;
	}
	FActorSpawnParameters SpawnParams(Params);
	if (Params.bTemporaryEditorActor || EnumHasAnyFlags(Params.ObjectFlags, RF_Transient))
	{
		SpawnParams.ObjectFlags = RF_Transient;
		SpawnParams.bTemporaryEditorActor = true;
		SpawnParams.bHideFromSceneOutliner = true;
		SpawnParams.bCreateActorPackage = false;
	}
	// 原生拖放会经 CreateActor 和 PostPlaceAsset 两次调用 PostSpawnActor。
	// 在唯一一次 SpawnActor 中完成复制，避免重复克隆大图或在导入失败后留下空 Actor。
	auto* Terrain = Cast<AWSFTerrainActor>(Super::SpawnActor(Asset, Destination, Transform, SpawnParams));
	if (!Terrain) { return nullptr; }
	if (Terrain->HasAnyFlags(RF_Transient)) { Terrain->FieldAsset = Source; }
	else if (!Terrain->AdoptFieldTemplate(*Source))
	{
		Destination->OwningWorld->EditorDestroyActor(Terrain, false);
		return nullptr;
	}
	return Terrain;
}

FString UWSFTerrainActorFactory::GetDefaultActorLabel(UObject* Asset) const
{
	return Asset && Asset->IsAsset() ? FString::Printf(TEXT("WSF 地形 - %s"), *Asset->GetName()) : TEXT("WSF 地形");
}

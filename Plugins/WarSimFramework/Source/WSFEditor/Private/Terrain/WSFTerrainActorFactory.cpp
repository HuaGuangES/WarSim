// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainActorFactory.h"

#include "AssetSelection.h"
#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Engine/Level.h"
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

	static AWSFTerrainActor* FindPlacedTerrain(ULevel& Level, const UWSFBattleFieldAsset& Asset)
	{
		// 只查当前关卡，不把其他流送关卡的地形或鼠标下的临时拖放对象当成已放置实例。
		for (AActor* Actor : Level.Actors)
		{
			auto* Terrain = Cast<AWSFTerrainActor>(Actor);
			if (IsValid(Terrain) && !Terrain->HasAnyFlags(RF_Transient) && Terrain->FieldAsset == &Asset)
			{
				return Terrain;
			}
		}
		return nullptr;
	}

	AWSFTerrainActor* PlaceTerrainActor(UWorld& World, UWSFBattleFieldAsset& Asset)
	{
		ULevel* Level = World.GetCurrentLevel();
		if (!GEditor || GEditor->PlayWorld || World.WorldType != EWorldType::Editor || !IsValid(Level)
			|| FLevelUtils::IsLevelLocked(Level) || !IsValid(&Asset))
		{
			return nullptr;
		}
		auto* Terrain = FindPlacedTerrain(*Level, Asset);
		if (!Terrain)
		{
			auto* Factory = GEditor->FindActorFactoryByClass(UWSFTerrainActorFactory::StaticClass());
			TArray<FTransform> Transforms{ FTransform::Identity };
			if (!Factory || !ActorPlacementUtils::IsLevelValidForActorPlacement(Level, Transforms)) { return nullptr; }

			// 只把关卡放置记为一次撤销。撤销时不应连同先前在内容浏览器创建的场地一起删除。
			FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "PlaceTerrainActor", "放置 WSF 地形"));
			Terrain = Cast<AWSFTerrainActor>(Factory->CreateActor(&Asset, Level, FTransform::Identity));
			if (!Terrain)
			{
				Transaction.Cancel();
				return nullptr;
			}
			Terrain->MarkPackageDirty();
			ULevel::LevelDirtiedEvent.Broadcast();
			FEditorDelegates::OnNewActorsPlaced.Broadcast(&Asset, { Terrain });
		}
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
	OutErrorMsg = NSLOCTEXT("WSFEditor", "TerrainActorAssetRequired", "请选择战术场地资产。");
	return false;
}

UObject* UWSFTerrainActorFactory::GetAssetFromActorInstance(AActor* ActorInstance)
{
	auto* Terrain = Cast<AWSFTerrainActor>(ActorInstance);
	return Terrain ? Terrain->FieldAsset.Get() : nullptr;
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
	if (!IsValid(Destination) || !Destination->OwningWorld || Destination->OwningWorld->WorldType != EWorldType::Editor
		|| FLevelUtils::IsLevelLocked(Destination)
		|| WSFTerrainEditor::FindPlacedTerrain(*Destination, *CastChecked<UWSFBattleFieldAsset>(Asset)))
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
	return Super::SpawnActor(Asset, Destination, Transform, SpawnParams);
}

void UWSFTerrainActorFactory::PostSpawnActor(UObject* Asset, AActor* NewActor)
{
	// UE 的 CreateActor 和 PostPlaceAsset 都会在此之后调用 PostEditChange。
	// 这里只绑定引用，让下一帧或当前编辑模式统一构建一次，避免在拖放事务内重复生成整张网格。
	CastChecked<AWSFTerrainActor>(NewActor)->FieldAsset = CastChecked<UWSFBattleFieldAsset>(Asset);
}

FString UWSFTerrainActorFactory::GetDefaultActorLabel(UObject* Asset) const
{
	return FString::Printf(TEXT("WSF 地形 - %s"), *GetNameSafe(Asset));
}

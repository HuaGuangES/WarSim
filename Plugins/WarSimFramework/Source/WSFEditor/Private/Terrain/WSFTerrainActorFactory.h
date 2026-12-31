// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "ActorFactories/ActorFactory.h"
#include "WSFTerrainActorFactory.generated.h"

class AWSFTerrainActor;
class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	/** 编辑器模块在引擎工厂枚举结束后加载，补接原生拖放和传统资源放置入口。 */
	void RegisterTerrainActorFactory();
	void UnregisterTerrainActorFactory();

	/** 在当前可编辑关卡放置场地。相同场地优先复用，失败时不修改原有实例或资产。 */
	AWSFTerrainActor* PlaceTerrainActor(UWorld& World, UWSFBattleFieldAsset& Asset);
}

/** 内容浏览器拖动的是场地资产，关卡实际保存的是引用该资产的地形 Actor。 */
UCLASS()
class UWSFTerrainActorFactory final : public UActorFactory
{
	GENERATED_BODY()

public:
	UWSFTerrainActorFactory();
	virtual bool CanCreateActorFrom(const FAssetData& AssetData, FText& OutErrorMsg) override;
	virtual UObject* GetAssetFromActorInstance(AActor* ActorInstance) override;

protected:
	virtual bool PreSpawnActor(UObject* Asset, FTransform& InOutTransform) override;
	virtual AActor* SpawnActor(UObject* Asset, ULevel* Level, const FTransform& Transform,
		const FActorSpawnParameters& Params) override;
	virtual void PostSpawnActor(UObject* Asset, AActor* NewActor) override;
	virtual FString GetDefaultActorLabel(UObject* Asset) const override;
};

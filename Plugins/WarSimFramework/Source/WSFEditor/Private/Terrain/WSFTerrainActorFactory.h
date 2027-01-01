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

	/** 向空关卡放置地形副本。已有地形时拒绝放置，不改动模板或关卡。 */
	AWSFTerrainActor* PlaceTerrainActor(UWorld& World, UWSFBattleFieldAsset& Asset);
}

/** 内容浏览器提供模板，正式放置时将地形数据复制到关卡 Actor。 */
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
	virtual FString GetDefaultActorLabel(UObject* Asset) const override;
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "WSFCampaignSimulation.h"
#include "WarCampaignBriefing.generated.h"

class AWSFCampaignPawn;

/** 战略地图附加读数。只在宿主战略世界创建，战场不保留推演副本或定时器。 */
UCLASS()
class AWarCampaignBriefing : public AActor
{
	GENERATED_BODY()
public:
	AWarCampaignBriefing();
	void Tick(float DeltaSeconds) override;
	void BeginPlay() override;
	void EndPlay(const EEndPlayReason::Type Reason) override;

	/** 沿用战略层的升级规则。零表示仅累计经验。 */
	UPROPERTY(EditAnywhere, Category="Campaign", meta=(ClampMin="0"))
	int32 ExperiencePerLevel = 100;

	/** 预测只看未来有限个时段。遇到第一场战斗即停止，不猜测胜负。 */
	UPROPERTY(EditAnywhere, Category="Campaign", meta=(ClampMin="1", ClampMax="32"))
	int32 Horizon = 12;

	UPROPERTY(EditAnywhere, Category="Campaign")
	TMap<FWSFSettlementId, FString> Labels;

	/** 用剧本开局编制对照实际损耗，读取存档或更换世界也无需保存一份旧世界指针。 */
	UPROPERTY(EditAnywhere, Category="Campaign")
	TMap<FWSFArmyId, int32> OpeningStrength;

	FString StrengthText;
	FString ForecastText;
	int64 ContactPhase = INDEX_NONE;
	float ContactTime = 0;
	FWSFSettlementId Source;
	int32 DrawCount = 0;

private:
	void Draw(class AHUD* HUD, class UCanvas* Canvas);
	void Invalidate();
	void Forecast(const FWSFCampaignSimulation& Live, const FWSFCampaignArmy& Army);
	TWeakObjectPtr<AWSFCampaignPawn> View;
	FWSFArmyId CachedArmy;
	FWSFSettlementId CachedTarget;
	int64 CachedPhase = INDEX_NONE;
	bool bContact = false;
};

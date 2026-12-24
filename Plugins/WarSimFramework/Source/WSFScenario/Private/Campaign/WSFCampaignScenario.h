// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFCampaignPawn.h"
#include "WSFCampaignScenario.generated.h"

/** 据点只补充空间节点缺少的开局经济数据。名称用于地图标注，不参与路径和归属判断。 */
USTRUCT()
struct FWSFScenarioSettlement
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FWSFGraphNode Node;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FString Label;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (ClampMin = "0"))
	int32 Grain = 0;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FIntPoint GridSize = FIntPoint(6, 4);
};

/** 可在关卡中编辑的战略初态。道路、军团与阵营直接沿用战略层的强类型句柄。 */
USTRUCT()
struct FWSFCampaignScenarioSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FString Title;

	/** 开局操作说明由剧本提供，允许不指定推荐目标。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FString OpeningHint;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FWSFFactionId Player;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (ClampMin = "0.01"))
	float SecondsPerPhase = 1.5f;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	bool bStartPaused = true;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (TitleProperty = "Label"))
	TArray<FWSFScenarioSettlement> Settlements;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (TitleProperty = "EdgeId"))
	TArray<FWSFGraphEdge> Roads;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TArray<FWSFCampaignArmy> Armies;
};

/** 单机战略场景入口。装配静态初态，运行中的唯一仿真和交互仍由战略视图管理。 */
UCLASS()
class AWSFCampaignScenario : public AWSFCampaignPawn
{
	GENERATED_BODY()

public:
	AWSFCampaignScenario();
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FWSFCampaignScenarioSettings Settings;

protected:
	virtual void BeginPlay() override;

private:
	/** 稳定句柄到地图标签的索引，避免逐帧为每座城遍历全图。 */
	TMap<FWSFSettlementId, FString> Names;

	bool LoadOpening();
	void RestartOpening();
	void DrawStatus(class AHUD* HUD, class UCanvas* Canvas);
	FString SettlementName(FWSFSettlementId Id) const;
};

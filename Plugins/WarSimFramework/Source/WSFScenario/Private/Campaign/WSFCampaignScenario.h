// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFCampaignPawn.h"
#include "WSFBattleContracts.h"
#include "WSFMapScenario.h"
#include "Campaign/WSFEncounterRoster.h"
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

	/** 开局建材及不能建设的格坐标。原点在左上，越界配置拒绝装配。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (ClampMin = "0"))
	int32 Materials = 0;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TArray<FIntPoint> BlockedCells;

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

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (ClampMin = "0.1"))
	float SecondsPerPhase = 1.5f;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	bool bStartPaused = true;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (TitleProperty = "Label"))
	TArray<FWSFScenarioSettlement> Settlements;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (TitleProperty = "EdgeId"))
	TArray<FWSFGraphEdge> Roads;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TArray<FWSFCampaignArmy> Armies;

	/** 留空时从战略地图起步，填入本方据点句柄则直接打开内政。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FWSFSettlementId StartingCity;

	/** 配置后允许在遭遇冻结时进入战场。军团的行名只在此表解析，未配置仍停在战略层。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TSoftObjectPtr<class UDataTable> EncounterTroops;

	/** 非空时以独立世界承载战场。空值保留同世界切换，战略地图无需依赖沙盒。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TSoftObjectPtr<UWorld> EncounterMap;

	/** 战场入口只能接收游戏实例的单次交接，不能自行初始化一局战略。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	bool bEncounterStage = false;

	/** 战场复用正式剧本中的场地、规则、武将表和技能引用。时辰与参战者来自战略快照。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TSoftObjectPtr<class UWSFBattleScenarioAsset> EncounterPreset;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TArray<FWSFEncounterDetachment> Detachments;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (ClampMin = "0"))
	int32 BattleExperience = 0;

	/** 当前剧本的建筑目录。留空时沿用战略视图原有的模板。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (TitleProperty = "Type"))
	TArray<FWSFConstructionSpec> Plans;
};

/** 单机战略场景入口。装配静态初态，运行中的唯一仿真和交互仍由战略视图管理。 */
UCLASS()
class AWSFCampaignScenario : public AWSFCampaignPawn, public IWSFMapScenario
{
	GENERATED_BODY()

public:
	AWSFCampaignScenario();
	virtual bool IsMapReady() const override { return GetPlayerFaction().IsValid(); }
	virtual bool IsMapLeaving() const override { return bLeaving; }
	virtual FString DescribeMap() const override { return Settings.Title; }
#if WITH_DEV_AUTOMATION_TESTS
	/** 仅供离屏验收读取绘制工作量，不在正式构建中采样。 */
	/** 仅用于向真实完成回调注入上一世界的迟到通知。 */
	uint64 GetJourneyId() const { return JourneyId; }
	void DeliverOldResult(const FWSFBattleResult& Report, uint64 Trip, uint64 Revision) { FinishEncounter(Report, Trip, Revision); }
	int32 GetPinCount() const { return Pins.Num(); }
	int32 LayoutPasses = 0;
	int32 DrawPasses = 0;
	double DrawSeconds = 0;
#endif
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FWSFCampaignScenarioSettings Settings;

protected:
	virtual void BeginPlay() override;
	virtual void OnMarchOrder(bool bAccepted, FWSFSettlementId Target) override;

private:
	/** 稳定句柄到地图标签的索引，避免逐帧为每座城遍历全图。 */
	TMap<FWSFSettlementId, FString> Names;

	bool LoadOpening();
	void RestartOpening();
	bool ResumeJourney();
	void TravelCampaign(const FString& Target, const FString& Message);
	void CancelEncounter();
	void ConfigureCityLabels();
	bool bLeaving = false;
	FString ReturnMap;
	FDelegateHandle TravelFailure;
	uint64 JourneyId = 0;
	void DrawStatus(class AHUD* HUD, class UCanvas* Canvas);
	void DrawCityStatus(class AHUD* HUD, class UCanvas* Canvas, const FWSFCampaignCity& City);
	FString SettlementName(FWSFSettlementId Id) const;
	/** 只回收本入口创建的战局与表现。遭遇序号校验战略状态，版本号校验世界战局。 */
	uint64 BattleRevision = 0;
	int64 EncounterSerial = 0;
	TArray<TWeakObjectPtr<AActor>> BattleActors;
	class UWSFBattleWorldSubsystem* OwnedBattle() const;
	void ConfirmEncounter();
	void FinishEncounter(const FWSFBattleResult& Report, uint64 ExpectedJourney, uint64 ExpectedBattle);
	void CloseEncounter();
	void AdvanceOrder();
	void HoldOrder();
	void ChangeSpeed();
	void DeployNorth();
	void DeploySouth();
	void MoveDeployment(float Delta);
	FWSFEncounterRoster Roster;
	void NextDetachment();
	FWSFSquadId PlayerSquad;
	FVector2f Deployment = FVector2f::ZeroVector;
	void SingleStep();
	void ToggleRoad();
	void CycleOwner();
	void SaveCheckpoint();
	void LoadCheckpoint();
	/** 剧本私有试验槽。随正式往返传递，重新从目录进入时清空。 */
	TArray<uint8> Checkpoint;
	FWSFArmyId SavedSelection;
	FWSFSettlementId SavedCity;
	void Notify(const FString& Message);
	FString RouteText(const FWSFCampaignArmy& Army);

	/** 路线只在军令、时段或地图条件改变后重算，镜头移动不触发寻路。 */
	FWSFArmyId PreviewArmy;
	FWSFSettlementId PreviewGoal;
	int64 PreviewPhase = INDEX_NONE;
	FString PreviewText;
	FString Notice;
	double NoticeUntil = 0;
	uint64 PreviewRevision = 0;

	/** 静态读数独立缓存。军团沿曲线移动时只重投影当前军团。 */
	struct FMapPin
	{
		FBox2f Box;
		FString Text;
		FLinearColor Tint;
	};
	TArray<FMapPin> Pins;
	uint64 PinRevision = MAX_uint64;
	FMatrix PinProjection = FMatrix::Identity;
	FVector2f PinSize = FVector2f::ZeroVector;
	FTransform PinTransform = FTransform::Identity;
};

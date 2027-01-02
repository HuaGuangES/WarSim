// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFCampaignPawn.h"
#include "BattleField/WSFObstacleField25D.h"
#include "WSFBattleResult.h"
#include "WSFMapScenario.h"
#include "Campaign/WSFEncounterRoster.h"
#include "Campaign/WSFCityLevel.h"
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

	/** 城建和同城战共用此关卡的唯一地形及预摆构筑物，开局提取建设区地基与可选的城市水情。 */
	UPROPERTY(EditAnywhere, Category = "WSF|City", meta = (DisplayName = "城市关卡"))
	TSoftObjectPtr<UWorld> CityMap;

	/** 可选规则、武将、天气等参数。只有未指定城市关卡的旧配置才从预设读取场地。 */
	UPROPERTY(EditAnywhere, Category = "WSF|City", meta = (DisplayName = "同城战场预设"))
	TSoftObjectPtr<class UWSFBattleScenarioAsset> CityPreset;

	/** 一个建设格的边长占多少个战术格。 */
	UPROPERTY(EditAnywhere, Category = "WSF|City", meta = (ClampMin = "1", ClampMax = "32", DisplayName = "建设格边长（战术格）"))
	int32 CellsPerPlot = 4;

	/** 底图地形或植被规则发生不兼容变更时由作者递增。 */
	UPROPERTY(EditAnywhere, Category = "WSF|City", meta = (ClampMin = "1", DisplayName = "底图版本"))
	int32 LayoutVersion = 1;

	/** 键为建筑模板 Type。完工模型按原始占地等比调整高度、按双轴贴合占地，未配置时使用体块。 */
	UPROPERTY(EditAnywhere, Category = "WSF|City", meta = (DisplayName = "建筑模型"))
	TMap<FName, TSoftObjectPtr<class UStaticMesh>> BuildingMeshes;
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

	/** 按实际外流连接已启用水文的城市。下游接收区域填战术格坐标，不与常流进口重叠。 */
	UPROPERTY(EditAnywhere, Category = "WSF|Campaign", meta = (DisplayName = "城际河段"))
	TArray<FWSFCampaignWaterRoute> WaterRoutes;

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

	/** 关卡地形优先。预设补充规则、武将表和技能，未配置地形及旧版同世界战略背景可沿用预设场地。 */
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
	bool HasDynamicTerrain() const { return TerrainRevision != 0; }
	const class AWSFTerrainActor* GetCitySurface() const;
	virtual void Tick(float DeltaSeconds) override;
	virtual FString DescribeMap() const override { return Settings.Title; }
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	FWSFCampaignScenarioSettings Settings;

protected:
	virtual void BeginPlay() override;
	/** 首次阶段通知时尚未登记战报归属，地形接管版本也必须阻止同序号存档替换原遭遇。 */
	virtual bool CanReplaceCampaign() const override { return !BattleRevision && !TerrainRevision && !bLeaving && !bResolvingLevel; }
	virtual void OnMarchOrder(bool bAccepted, FWSFSettlementId Target) override;
	virtual bool RefreshCityScene(const FWSFCampaignCity* City, FVector2f& OutOriginCm, float& OutCellSizeCm) override;
	virtual bool RequiresCityLevel(FWSFSettlementId Id) const override;
	virtual float SampleCityGround(FVector2f Local) const override;
	virtual bool CanRestoreState(const FWSFCampaignState& Candidate) const override;
	virtual bool TraceCityGround(const FVector& WorldStart, const FVector& WorldDirection, FVector& WorldHit) const override;
	FWSFSettlementId VisibleCity;
	int32 VisibleNextId = 0;
	int32 VisibleBuildings = 0;
	int32 VisibleFinished = 0;
	FVector2f VisibleOrigin = FVector2f::ZeroVector;
	float VisiblePitch = 0;

private:
#if WITH_DEV_AUTOMATION_TESTS
	// 临时世界没有跨地图旅程。测试直接触发本入口的开局与确认，战报仍由战局子系统正式派发。
	friend class FWSFCityEncounterSessionTest;
	friend class FWSFCityLevelSessionTest;
#endif

	/** 稳定句柄到地图标签的索引，避免逐帧为每座城遍历全图。 */
	TMap<FWSFSettlementId, FString> Names;

	bool LoadOpening();
	bool ResumeJourney();
	void TravelCampaign(const FString& Target, const FString& Message);
	void CancelEncounter();
	void ConfigureCityLabels();
	bool bLeaving = false;
	/** 同步流送可能触发宿主 BeginPlay/EndPlay。此时不能替换正在读取的战略状态。 */
	bool bResolvingLevel = false;
	FString ReturnMap;
	FDelegateHandle TravelFailure;
	uint64 JourneyId = 0;
	void DrawStatus(class AHUD* HUD, class UCanvas* Canvas);
	void DrawCityStatus(class AHUD* HUD, class UCanvas* Canvas, const FWSFCampaignCity& City);
	FString SettlementName(FWSFSettlementId Id) const;
	/** 只回收本入口创建的战局与表现。遭遇序号校验战略状态，版本号校验世界战局。 */
	uint64 BattleRevision = 0;
	/** 部署完成即让静态场地退出。首次阶段回调可能中止或替换战局，故接管版本先于战报归属生效。 */
	uint64 TerrainRevision = 0;
	int64 EncounterSerial = 0;
	TArray<TWeakObjectPtr<AActor>> BattleActors;
	class UWSFBattleWorldSubsystem* OwnedBattle() const;
	void ConfirmEncounter();
	void FinishEncounter(const FWSFBattleResult& Report, uint64 ExpectedJourney, uint64 ExpectedBattle);
	void CloseEncounter();
	void RetreatOrder();
	TWeakObjectPtr<class AWSFTerrainActor> CitySurface;
	/** 已上传到当前临时城建地面的时段，地面重建时失效。 */
	int64 VisibleWaterPhase = INDEX_NONE;
	bool bCityWaterPending = false;
	bool RefreshCityWater();
	TWeakObjectPtr<AActor> CityBuildings;
	/** 城建和战局各自归还自己载入的关卡，提交战报触发的战略刷新不会提前拆掉战场。 */
	FWSFCityLevel CityLevel;
	FWSFCityLevel BattleLevel;
	FWSFCityBattleChanges CityChanges;
	TMap<uint64, FWSFObstacleId> CityTrees;
	bool bVerticalApproach = false;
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

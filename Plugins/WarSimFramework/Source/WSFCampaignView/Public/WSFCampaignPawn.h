// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "GameFramework/Pawn.h"
#include "Graph/WSFCampaignGraph.h"
#include "Grid/WSFCityGrid2D.h"
#include "WSFCampaignSimulation.h"
#include "WSFCampaignPawn.generated.h"

class UCameraComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;
struct FWSFBattleResult;

/**
 * @file WSFCampaignPawn.h
 * @brief 战略地图与城建视图共用相机和输入，仿真持有唯一可写状态。宿主监听遭遇并负责战场切换。
 */

UCLASS()
class WSFCAMPAIGNVIEW_API AWSFCampaignPawn : public APawn
{
	GENERATED_BODY()

public:
	AWSFCampaignPawn();
	virtual void Tick(float DeltaSeconds) override;
	virtual void SetupPlayerInputComponent(UInputComponent* Input) override;
	virtual void PawnClientRestart() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void UnPossessed() override;

	/** 切换剧本或读档后清空失效选择。失败时原场景与选中对象不变。 */
	bool InitializeCampaign(FWSFCampaignState Scenario, FWSFFactionId Player);
	bool RestoreCampaign(TConstArrayView<uint8> Bytes);
	const FWSFCampaignSimulation& GetSimulation() const { return *Simulation; }
	FWSFFactionId GetPlayerFaction() const { return PlayerFaction; }

	/** 在 Tick 中向已绑定的宿主交接当前遭遇。每个序列号只通知一次，允许在回调中同步提交战报。 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FEncounterReady, int64);
	FEncounterReady OnEncounter;
	/** 宿主可直接结算未接管的遭遇。场景正在切图或已有战局时，旧回调即使携带相同序号也不能抢先提交。 */
	bool SubmitBattle(int64 Serial, const FWSFBattleResult& Result, const struct FWSFCityBattleChanges* Changes = nullptr);

	/** 城建仅开放本方据点，摆放与拆除统一交给战略层检验。 */
	bool EnterCity(FWSFSettlementId City);
	void LeaveCity();
	bool SelectArmy(FWSFArmyId Id);
	bool OrderMarch(FWSFSettlementId City);
	/** 战略命令只修改正式仿真，成功后立即同步地图，单步时不等待实时插值。 */
	bool StepCampaign();
	/** 可在城内或离城后下达。修改本城后续时段的气象输入，不触发即时推进或重建地面。 */
	bool SetCityWaterWeather(FWSFSettlementId City, float RainMmPerHour, float EvaporationMmPerHour, bool bUseBattleWeather);
	bool SetCityWaterWeather(FWSFSettlementId City, const FWSFWaterWeather& Weather);
	/** 城内外都能安排水利操作。战局接管或遭遇挂起时拒绝修改战略快照。 */
	bool SetCityGateOpening(FWSFSettlementId City, int32 Id, float Opening);
	bool BreachCityDam(FWSFSettlementId City, int32 Id);
	bool SetRoadCost(int32 EdgeId, float Cost);
	bool SetControl(FWSFSettlementId Site, int32 Group);
	bool PreviewBuilding(FIntPoint Cell, int32 QuarterTurns);
	bool PlaceBuilding();
	bool RemoveBuilding(FIntPoint Cell);

	/** 战略坐标、曲线路段与城建格坐标都在地图局部空间计算。 */
	FVector2f GetArmyPosition(const FWSFCampaignArmy& Army) const;
	static FVector2f RoadPoint(const FWSFCampaignGraph& Graph, const FWSFGraphEdge& Road, float Alpha);
	static FIntPoint LocalToCell(FVector2f Local, const FWSFCityGrid2D& Grid);
	FWSFSettlementId GetOpenCity() const { return OpenCity; }
	FWSFArmyId GetSelectedArmy() const { return Selection; }
	FString GetStatus() const;

	UPROPERTY(EditAnywhere, Category = "WSF|Campaign")
	TArray<FWSFConstructionSpec> Blueprints;

protected:
	virtual void BeginPlay() override;
	/** 替换战略状态前由宿主确认。尚有战报待提交时，初始化、读档和跨地图接管均须保留原会话。 */
	virtual bool CanReplaceCampaign() const { return true; }
	/** 仅供已经核对战局与旅程归属的场景入口使用。人数、遭遇序号和城市布局仍由战略层统一校验。 */
	bool CommitBattleReport(int64 Serial, const FWSFBattleResult& Result, const FWSFCityBattleChanges* Changes);
	/** 读档完成数值校验后、替换当前战略会话前，允许宿主校验外部场景资源。 */
	virtual bool CanRestoreState(const FWSFCampaignState& Candidate) const { return true; }
	/** 剧本可以将已初始化的会话交给下一世界。仅在游戏线程使用，不持有任何场景表现对象。 */
	TSharedRef<FWSFCampaignSimulation> ShareCampaign() const { return Simulation; }
	void AttachCampaign(TSharedRef<FWSFCampaignSimulation> Session, FWSFFactionId Player);
	/** 将鼠标投影到地图局部平面，供上层交互复用相同的坐标系和命中半径。 */
	bool CursorLocal(FVector2f& Local, float Height = 0.0f) const;
	FWSFSettlementId PickNode(FVector2f Local) const;
	virtual void OnMarchOrder(bool bAccepted, FWSFSettlementId Target) {}
	/** 仅在重建地图实例时递增。上层标注可据此失效，不必逐帧扫描图和库存。 */
	uint64 GetMapRevision() const { return MapRevision; }
	/** 城建标注使用视图已有的格坐标、旋转和提交预检结果，避免界面另算摆放规则。 */
	FIntPoint GetHoveredCell() const { return Hover; }
	int32 GetPlanRotation() const { return Rotation; }
	const FWSFConstructionSpec* GetActivePlan() const { return Blueprints.IsValidIndex(BlueprintIndex) ? &Blueprints[BlueprintIndex] : nullptr; }
	EWSFBuildCheck GetBuildCheck() const { return BuildCheck; }
	/**
	 * 进城、换城和城市状态变化时交由宿主同步场地与建筑。返回 true 后仅保留视图的网格与建造框。
	 * OutOriginCm 为首格左下角，OutCellSizeCm 为建设格边长，均使用 Pawn 局部厘米。
	 * 返回 false 沿用居中的百厘米方格。收到空指针时释放场景，不跨调用持有城市数据地址。
	 */
	virtual bool RefreshCityScene(const FWSFCampaignCity* City, FVector2f& OutOriginCm, float& OutCellSizeCm) { return false; }
	/** 宿主指定关卡是城建的必要条件时，装配失败就退回战略界面，避免在错误坐标的网格上施工。 */
	virtual bool RequiresCityLevel(FWSFSettlementId Id) const { return false; }
	/** 与城市场地共用连续逻辑高程。输入局部平面坐标，输出局部 Z，忽略建筑与视觉细节。 */
	virtual float SampleCityGround(FVector2f Local) const { return 0.f; }
	/** 由宿主按真实场地求地表首交点。输入与输出均为世界坐标，未命中时禁止回退到零高平面。 */
	virtual bool TraceCityGround(const FVector& WorldStart, const FVector& WorldDirection, FVector& WorldHit) const { return false; }
	/** 仅切换战略视图自己的实例批次，宿主可在同一世界中保留独立地形和建筑。 */
	void SetMapBatchesVisible(bool bVisible);
	/** Z 是相对地面的抬升，返回值位于 Pawn 局部空间，可直接交给同一套标签投影。 */
	FVector CityCellCenter(const FWSFCityGrid2D& Grid, FIntPoint Anchor, FIntPoint Size, float Z) const;

private:
	UPROPERTY(VisibleAnywhere, Category = "WSF|Campaign")
	TObjectPtr<UCameraComponent> Camera;

	UPROPERTY(Transient)
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> MapBatches;

	UPROPERTY()
	TObjectPtr<UMaterialInterface> Material;

	TSharedRef<FWSFCampaignSimulation> Simulation = MakeShared<FWSFCampaignSimulation>();
	uint64 MapRevision = 0;
	FWSFFactionId PlayerFaction;
	FWSFSettlementId OpenCity;
	FWSFArmyId Selection;
	FIntPoint Hover = FIntPoint(-1, -1);
	int32 Rotation = 0;
	int32 BlueprintIndex = 0;
	float VisualPhase = 1.0f;
	int64 NotifiedSerial = 0;
	bool bReady = false;
	EWSFBuildCheck BuildCheck = EWSFBuildCheck::Invalid;
	bool bSavedCursor = false;
	TWeakObjectPtr<APlayerController> CursorOwner;
	FVector2f Focus = FVector2f::ZeroVector;
	float Zoom = 1600.0f;
	FVector2f MapFocus = FVector2f::ZeroVector;
	float MapZoom = 1600.0f;
	bool bTerrainCity = false;
	FVector2f CityOriginCm = FVector2f::ZeroVector;
	float CityCellSizeCm = 100.f;
	FIntRect VisibleGrid = FIntRect(0, 0, 0, 0);

	void ResetView();
	void UpdateLocalInput(float DeltaSeconds);
	void RefreshScene(bool bFocusCity = false);
	FIntPoint CursorCityCell(const FWSFCityGrid2D& Grid) const;
	void RefreshCityGrid(const FWSFCityGrid2D& Grid);
	void DrawCityBorder(int32 Layer, FIntPoint Anchor, FIntPoint Size);
	void UpdateArmies();
	void UpdateCamera();
	void RestoreCursor();
	void AddBlock(int32 Layer, FVector Center, FVector Size, float Yaw = 0);
	void Primary();
	void Secondary();
	void RotatePlan();
	void NextPlan();
	void Pause();
	void ZoomIn();
	void ZoomOut();
};

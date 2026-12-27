// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "WSFCampaignSimulation.h"
#include "WSFCampaignPawn.generated.h"

class UCameraComponent;
class UInstancedStaticMeshComponent;
class UMaterialInterface;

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

	/** 只在尚未处理的新遭遇触发一次，回调中可通过 GetSimulation 准备入战快照。 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FEncounterReady, int64);
	FEncounterReady OnEncounter;
	bool SubmitBattle(int64 Serial, const FWSFBattleResult& Result);

	/** 城建仅开放本方据点，摆放与拆除统一交给战略层检验。 */
	bool EnterCity(FWSFSettlementId City);
	void LeaveCity();
	bool SelectArmy(FWSFArmyId Id);
	bool OrderMarch(FWSFSettlementId City);
	/** 战略命令只修改正式仿真，成功后立即同步地图，单步时不等待实时插值。 */
	bool StepCampaign();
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
	static FVector CityCellCenter(const FWSFCityGrid2D& Grid, FIntPoint Anchor, FIntPoint Size, float Z);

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

	void ResetView();
	void RefreshScene();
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

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Hydrology/WSFWaterCycle.h"
#include "WSFCampaignWater.h"
#include "WSFWaterPreviewActor.generated.h"

class AWSFTerrainActor;
class AWSFBattleScenario;
class SWSFWaterPreview;
class UGameViewportClient;

UENUM(BlueprintType)
enum class EWSFWaterPreviewCommand : uint8
{
	Toggle, Inject, Drain, Cycle, Pause, Reset, View, Rain, Dry,
	Groundwater, Reservoir, Winter, Farming, River
};

/** 每个观察点可单独构图。冬季镜头的焦点同时是破冰圆心。 */
USTRUCT()
struct FWSFWaterObservation
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="观察目标"))
	FVector Focus = FVector::ZeroVector;

	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="相机偏移"))
	FVector Offset = FVector(1600., 1800., 1400.);
};

/** 在有完整配套设施的地图上按需配置。旧关卡默认只提供原有水体试验。 */
USTRUCT()
struct FWSFWaterTour
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="启用流域演示"))
	bool bEnabled = false;

	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="井泉"))
	FWSFWaterObservation Groundwater;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="闸坝"))
	FWSFWaterObservation Reservoir;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="冰面"))
	FWSFWaterObservation Winter;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="农田"))
	FWSFWaterObservation Farming;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="河网"))
	FWSFWaterObservation River;

	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="含水区序号", ClampMin="0"))
	int32 Aquifer = 0;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="灌溉地块序号", ClampMin="0"))
	int32 IrrigatedPlot = 0;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="雨养地块序号", ClampMin="0"))
	int32 RainfedPlot = 1;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="闸门 ID", ClampMin="1"))
	int32 GateId = 1;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="可决口坝段 ID", ClampMin="1"))
	int32 DamId = 2;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="破冰半径", Units="cm", ClampMin="1"))
	float BreakRadiusCm = 650.f;
	/** 上游来水与下游出流只在试验时添加，受实际河床水深、流量和水位上限约束。 */
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="库区来水"))
	FWSFWaterBoundary Inlet;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="下游断面"))
	FWSFWaterBoundary Outlet;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="河程延迟（步）", ClampMin="1", ClampMax="40"))
	int32 DelaySteps = 12;
	UPROPERTY(EditAnywhere, Category="WSF", meta=(DisplayName="邻城接收能力（立方米每秒）", ClampMin="0.01"))
	float DeliveryRate = 6.f;
};

/**
 * 同一张地形上的全图水文试验。实例原点的 XY 定义注水圆心，Z 只用作观察目标。
 * 仅在开发关卡显式放置时启用，既不创建战局，也不改变场景的开局水量和地形。
 */
UCLASS(meta=(DisplayName="WSF 水体演示"), HideCategories=(Physics, Collision, Replication))
class AWSFWaterPreviewActor final : public AActor
{
	GENERATED_BODY()

public:
	AWSFWaterPreviewActor();

	/** 允许不指定剧本。正式战局接管时释放本预览。 */
	UPROPERTY(EditInstanceOnly, Category="WSF|Water", meta=(DisplayName="关联剧本"))
	TObjectPtr<AWSFBattleScenario> Scenario;

	UPROPERTY(EditInstanceOnly, Category="WSF|Water", meta=(DisplayName="注水半径", Units="cm", ClampMin="1"))
	float RadiusCm = 5000.f;

	UPROPERTY(EditInstanceOnly, Category="WSF|Water", meta=(DisplayName="水源最大涨幅", Units="cm", ClampMin="1"))
	float MaxRiseCm = 300.f;

	UPROPERTY(EditInstanceOnly, Category="WSF|Water", meta=(DisplayName="播放时自动演示"))
	bool bAutoPreview = false;

	/** 切换到观察镜头时以圆心为目标。退出或再次切换时还原玩家镜头，玩家位置不变。 */
	UPROPERTY(EditInstanceOnly, Category="WSF|Water", meta=(DisplayName="观察镜头偏移"))
	FVector ViewOffset = FVector(-4800, 6800, 5900);

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview")
	bool bPreviewActive = false;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview")
	float SoilPercent = 0.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview")
	int32 MuddyCells = 0;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview")
	FWSFWaterBudget Budget;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview", meta=(DisplayName="当前最大涨幅", Units="cm"))
	float RiseCm = 0.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview", meta=(DisplayName="漫滩面积（平方米）"))
	float FloodedM2 = 0.f;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview", meta=(DisplayName="暂停水文演示"))
	bool bPaused = false;

	UPROPERTY(EditInstanceOnly, Category="WSF|Water", meta=(DisplayName="流域演示"))
	FWSFWaterTour Tour;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview", meta=(DisplayName="当前过程"))
	FString Stage;

	UPROPERTY(VisibleInstanceOnly, BlueprintReadOnly, Transient, Category="WSF|Preview", meta=(DisplayName="流域观测"))
	FString Readout;

	/** 键盘、蓝图和编辑器自动化共用这一套状态切换。 */
	UFUNCTION(BlueprintCallable, Category="WSF|Preview")
	void WaterCommand(EWSFWaterPreviewCommand Command);

	virtual void CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult) override;
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	const FWSFWaterObservation* Observation() const;
	void Observe();
	bool PrepareTourStep();
	bool FinishTourStep();
	void RefreshTour();
	void ClearTour();
	bool bTourComplete = false;
	int32 BrokenCells = 0;
	int32 AppliedStage = INDEX_NONE;
	double LastOutflow = 0.;
	double Received = 0.;
	TArray<FWSFCampaignWaterRoute> Routes;
	TArray<FWSFRiverReceipt> RiverReports;

	bool StartPreview();
	void StopPreview();
	void RestoreView();
	void RefreshWater();
	void RefreshPanel();
	bool CanPreview() const;
	void HandleKeys(APlayerController& Controller);

	/** 只持有控制权。深度、土壤、预算和渲染均由当前关卡持有。 */
	TWeakObjectPtr<AWSFTerrainActor> Terrain;
	bool bStartPending = false;
	bool ApplyForcing(EWSFWaterPreviewCommand Phase);
	EWSFWaterPreviewCommand Applied = EWSFWaterPreviewCommand::Reset;
	TWeakObjectPtr<AActor> PreviousView;
	TWeakObjectPtr<UGameViewportClient> Viewport;
	TSharedPtr<SWSFWaterPreview> Panel;
	EWSFWaterPreviewCommand Mode = EWSFWaterPreviewCommand::Reset;
	double Remainder = 0.;
	int32 StepInCycle = 0;
	float HintSeconds = 0.f;
};

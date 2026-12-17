// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Battle/WSFBattleScenario.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "WSFMarchSandbox.generated.h"

class ACameraActor;
class AWSFBattleScenario;

/** 操作参数按界面实时读取的兵种列表和门列表解释，所有输入共用一个分发入口。 */
namespace WSFMarchSandbox
{
	enum class EAction : uint8
	{
		March, Step, Reset, Troop, Radius, Slope, Narrow, Cost, Ground, Flow, Speed, ChooseTroop, ToggleGate
	};

	struct FReadout;
}

/** 只承担本地输入和镜头。场景重开、行军、门状态和渲染完全交给场景入口。 */
UCLASS()
class AWSFMarchSandboxController : public APlayerController
{
	GENERATED_BODY()

public:
	void StartExperiment();
	void ExecuteAction(WSFMarchSandbox::EAction Action, int32 Index = INDEX_NONE);
	bool ResolveCell(FVector2D Screen, FIntPoint& Cell);
	void PickDestination(FVector2D Screen);
	virtual void PlayerTick(float DeltaSeconds) override;
	AWSFBattleScenario* GetScenario() const { return Scenario.Get(); }
	bool ShowFlow() const { return bFlow; }
	bool AwaitingDestination() const;
	const FString& GetFeedback() const;

private:
	void FitView();
	void RecordInput(const FString& Command, int64 InputFrame, bool bAccepted);

	/** 局部提示只在下一次场景反馈前有效，蓝图触发的到达或拒绝仍可直接显示。 */
	FString LocalFeedback;
	FString LastSceneMessage;

	TWeakObjectPtr<AWSFBattleScenario> Scenario;
	TWeakObjectPtr<ACameraActor> Camera;
	FIntPoint LastSize = FIntPoint::ZeroValue;
	/** 每次新战局重新测量高程范围，平移、缩放和视口尺寸变化复用同一基面。 */
	uint64 LastSession = 0;
	double GroundBase = 0.0;
	double GroundRange = 0.0;
	bool bFlow = false;
	float Zoom = 1.0f;
	FVector Offset = FVector::ZeroVector;
};

/** 场景标注、通行组与槽位路线、可交互实验面板。 */
UCLASS()
class AWSFMarchSandboxHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;
	virtual void NotifyHitBoxClick(FName BoxName) override;

private:
	void DrawField(const WSFMarchSandbox::FReadout& Readout, bool bFlow);
	void DrawPanel(const WSFMarchSandbox::FReadout& Readout, bool bFlow);
	void Label(const FString& Text, float X, float Y, float Height, FLinearColor Tint, bool bCenter = false,
		float MaxWidth = 0.0f);
	/** 翻页只改变列表，直到点选具体兵种才执行重开。 */
	FName LastSelectedTroop;
	int32 TroopPage = 0;
	int32 PageCount = 1;
	float Scale = 1.0f;
};

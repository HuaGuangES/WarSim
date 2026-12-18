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
		March, Step, Reset, Troop, Radius, Slope, Narrow, Cost, Ground, Flow, Speed, ChooseTroop, ToggleGate,
		FewerMembers, MoreMembers, DefaultMembers,
		Inspect, Observe, Formation, ToggleLeader, NextLeader, Capability, Focus, Combat
	};

	/** 面板宽度连同两侧留白。全景镜头与 HUD 使用同一可用区域，调试时仍能点击远端目标。 */
	inline constexpr float InspectorWidth = 350.0f;

	inline float ViewScale(float Width, float Height)
	{
		return FMath::Min(Width / 1280.0f, Height / 720.0f);
	}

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
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;

	/** 只显示本场最近一次点击，金色目标圈仍指向实际集结位置。 */
	bool GetClickFeedback(FVector2f& Point, bool& bAccepted) const;
	virtual void PlayerTick(float DeltaSeconds) override;
	AWSFBattleScenario* GetScenario() const { return Scenario.Get(); }
	bool ShowFlow() const { return bFlow; }
	bool IsTracking() const { return bTracking; }
	bool ShowInspector() const { return bInspector; }
	int32 GetObservedMember() const;

	/** 只允许撤销本地按钮在当前战局添加的禁用层，不替装备、技能或蓝图恢复能力。 */
	bool IsSuppressed(FGameplayTag Capability) const;
	const FString& GetFeedback() const;

private:
	void FitView(float DeltaSeconds = 0.0f);
	void ResetView();
	bool ExecuteTactic(WSFMarchSandbox::EAction Action, int32 Index, AWSFBattleScenario& Entry);
	void RecordInput(const FString& Command, int64 InputFrame, bool bAccepted);

	/** 一帧内只消费最后一次场地按下。保存按下时的坐标，防止鼠标移走改变目的地。 */
	TOptional<FVector2D> PendingClick;
	uint64 PendingSession = 0;
	FVector2f ClickPosition = FVector2f::ZeroVector;
	bool bClickAccepted = false;
	uint64 ClickSession = 0;
	double ClickUntil = 0.0;
	double LastSlowFrame = 0.0;

	/** 切阵失败也允许下一次点击尝试后续阵型。重开、换兵或外部切阵后丢弃上次失败位置。 */
	int32 FailedFormation = INDEX_NONE;
	int32 PreviousFormation = INDEX_NONE;
	uint64 FormationSession = 0;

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
	/** 观察对象记录原始编制下标。换兵重开时旧会话中的选择自动失效，面板显隐保留。 */
	bool bInspector = true;
	uint64 ObservedSession = 0;
	int32 ObservedMember = INDEX_NONE;
	/** 战术跟拍只调整镜头。手动平移或滚轮接管时保留当前位置，重置时恢复全景。 */
	bool bTracking = false;
	bool bFlow = false;
	uint64 CapabilitySession = 0;
	TSet<FGameplayTag> Suppressed;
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
	void DrawTactics(const WSFMarchSandbox::FReadout& Readout);
	void DrawInspector(const WSFMarchSandbox::FReadout& Readout);
	void DrawPanel(const WSFMarchSandbox::FReadout& Readout, bool bFlow);
	void Label(const FString& Text, float X, float Y, float Height, FLinearColor Tint, bool bCenter = false,
		float MaxWidth = 0.0f);
	/** 翻页只改变列表，直到点选具体兵种才执行重开。 */
	FName LastSelectedTroop;
	static constexpr int32 MembersPerPage = 6;
	uint64 MemberSession = 0;
	int32 MemberPage = 0;
	int32 MemberPageCount = 1;
	int32 TroopPage = 0;
	int32 PageCount = 1;
	float Scale = 1.0f;
};

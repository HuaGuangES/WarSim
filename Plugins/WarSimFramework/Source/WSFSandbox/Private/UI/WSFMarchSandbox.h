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
		Inspect, Observe, Formation, ToggleLeader, NextLeader, Capability, Focus, Combat,
		Trajectory, Scatter, Motion, Smoke, Ballistics, RaiseBed, Levee, Freeze, Thaw, Impact,
		DayNight, Fog, Campfire, Illumination, WindDirection, WindStrength, Oil, Ignite, Rain, Count
	};

	/** 面板宽度连同两侧留白。全景镜头与 HUD 使用同一可用区域，调试时仍能点击远端目标。 */
	inline constexpr float InspectorWidth = 350.0f;

	inline float ViewScale(float Width, float Height)
	{
		return FMath::Min(Width / 1280.0f, Height / 720.0f);
	}

	/** 主选军团的阵线观察记录。以首次硬直为起点，使用逻辑帧计时，不随暂停或显示帧率累加。 */
	struct FRecovery
	{
		int64 Hit = INDEX_NONE;
		int64 Stable = INDEX_NONE;
		int64 Recovered = INDEX_NONE;
		float Peak = 0.0f;

		/** 只统计一轮连续冲击。八成在场成员回到槽位一米内且无人硬直，持续半秒才算恢复。 */
		void Sample(int64 Frame, bool bStaggered, int32 Close, int32 Alive, float Distance)
		{
			if (bStaggered && (Hit == INDEX_NONE || Recovered != INDEX_NONE))
			{
				Hit = Frame;
				Recovered = INDEX_NONE;
				Peak = 0.0f;
			}
			if (Hit == INDEX_NONE || Recovered != INDEX_NONE)
			{
				return;
			}
			Peak = FMath::Max(Peak, Distance);
			if (bStaggered || Alive == 0 || Close * 5 < Alive * 4)
			{
				Stable = INDEX_NONE;
			}
			else if (Stable == INDEX_NONE)
			{
				Stable = Frame;
			}
			else if (Frame - Stable >= 15)
			{
				Recovered = Frame;
			}
		}
	};

	/** 演练时让最近的异阵营军团前出，进入接敌距离后由原行为模式接管。 */
	bool RequestApproach(AWSFBattleScenario& Scene, FWSFSquadId Defender, FString& Feedback);

	struct FReadout;
	struct FMarchDisplay;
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
	void PickDestination(FVector2D Screen, TOptional<FVector2D> End = {});
	bool GetOrderDrag(FVector2D& Start, FVector2D& End) const;
	bool IsOpponent() const { return Opponent.IsValid(); }
	void SwitchSide();
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;

	/** 只显示本场最近一次点击，金色目标圈仍指向实际集结位置。 */
	bool GetClickFeedback(FVector2f& Point, bool& bAccepted) const;
	virtual void PlayerTick(float DeltaSeconds) override;
	AWSFBattleScenario* GetScenario() const { return Scenario.Get(); }
	bool ShowFlow() const { return bFlow; }
	bool IsTool(WSFMarchSandbox::EAction Action) const { return Tool.IsSet() && Tool.GetValue() == Action; }
	TOptional<FIntPoint> GetLeveeStart() const { return LeveeStart; }
	bool ShowIllumination() const { return bIllumination; }
	bool ShowBallistics() const { return bBallistics; }
	bool FixedDeployment() const { return bFixedDeployment; }
	/** 布阵时即便选择定位交战也允许移动。仅开战后锁定双方的主动军令。 */
	bool IsFixedCombat() const;
	TOptional<FIntPoint> GetSurfaceSample() const { return SurfaceSample; }
	TOptional<FVector2f> GetSmokePoint() const { return SmokePoint; }
	bool IsTracking() const { return bTracking; }
	bool ShowInspector() const { return bInspector; }
	int32 GetObservedMember() const;

	/** 选择只改变本地观察和军令接收者。多选时第一个军团负责展示详情，只有移动命令同时作用于所有选中军团。 */
	FWSFSquadId GetFocusSquad() const;
	const TArray<FWSFSquadId>& GetSelection() const { return Selection; }
	FWSFFactionId GetCommandFaction() const;
	void GetFriendlySquads(TArray<FWSFSquadId>& Out) const;
	void SelectSquad(FWSFSquadId Id, bool bToggle);

	/** 在视口坐标中点选或框选军团，追加时保留原有主选。 */
	void SelectArea(FVector2D Start, FVector2D End, bool bAdd);
	bool HasMultipleSquads() const { return bMultipleSquads; }
	bool GetSelectionBox(FVector2D& Start, FVector2D& End) const;

	/** 只允许撤销本地按钮在当前战局添加的禁用层，不替装备、技能或蓝图恢复能力。 */
	bool IsSuppressed(FGameplayTag Capability) const;
	const FString& GetFeedback() const;

private:
	void FitView(float DeltaSeconds = 0.0f);
	void ResetView();
	void RefreshObservation();
	bool RestartComparison(TFunctionRef<bool()> Restart);
	FWSFScenarioOptions InitialOptions;
	/** 水区工具只消费本次战局的右键，完成一次后自动回到发令模式。 */
	TOptional<WSFMarchSandbox::EAction> Tool;
	TOptional<FIntPoint> LeveeStart;
	void UseSurfaceTool(FIntPoint Cell);
	bool bIllumination = false;
	bool bBallistics = false;
	bool bFixedDeployment = false;
	/** 最近一次落笔的格号。观察火势时鼠标可以离开场地，重开后不继承旧格号。 */
	TOptional<FIntPoint> SurfaceSample;
	TOptional<FVector2f> SmokePoint;
	bool ExecuteTactic(WSFMarchSandbox::EAction Action, int32 Index, AWSFBattleScenario& Entry);
	void RecordInput(FString Command, int64 InputFrame, bool bAccepted);

	/** 选择按会话隔离。队伍全灭后移出多选，重开后旧编号即使相同也须重新解析。 */
	void RefreshSelection();
	void ApplySelection(TArray<FWSFSquadId> Next);
	TArray<FWSFSquadId> Selection;
	uint64 SelectionSession = 0;
	TOptional<FVector2D> DragStart;
	bool bMultipleSquads = false;

	/** 沙盒只切换观察和发令权限，不改变军团阵营或其他军团正在执行的命令。 */
	FWSFSquadId Opponent;

	/** 多军团模式松开时提交，单队模式仍按下即走。每帧只处理最后一次完整操作。 */
	TOptional<FVector2D> OrderStart;
	TOptional<FVector2D> OrderEnd;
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
	TMap<FWSFSquadId, TSet<FGameplayTag>> Suppressed;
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

#if WITH_DEV_AUTOMATION_TESTS
	/** 真实视口按绘制序号采样。计时只包括行军 HUD 的游戏线程工作。 */
	struct FDrawSample
	{
		bool bEnabled = false;
		uint64 Serial = 0;
		double Milliseconds = 0;
		int32 StatusQueries = 0;
		int32 Members = 0;
		int32 Leader = INDEX_NONE;
		int32 MemberCapacity = 0;
		int32 BadgeProjections = 0;
		int32 Badges = 0;
		bool bHit = false;
	} DrawSample;
#endif

private:
	TSharedPtr<WSFMarchSandbox::FMarchDisplay> Display;
	void DrawField(const WSFMarchSandbox::FReadout& Readout, bool bFlow);
	void DrawTactics(const WSFMarchSandbox::FReadout& Readout);
	void DrawSquadSelection(const WSFMarchSandbox::FReadout& Readout);
	void DrawInspector(const WSFMarchSandbox::FReadout& Readout);
	void DrawBallistics(const WSFMarchSandbox::FReadout& Readout);
	void DrawPanel(const WSFMarchSandbox::FReadout& Readout, bool bFlow);
	void Label(const FString& Text, float X, float Y, float Height, FLinearColor Tint, bool bCenter = false,
		float MaxWidth = 0.0f);
	/** 翻页只改变列表，直到点选具体兵种才执行重开。 */
	FName LastSelectedTroop;
	static constexpr int32 MembersPerPage = 6;
	/** 仅在查看环境时按战局和地表版本统计，正常渲染帧不重复遍历全场。 */
	uint64 SurfaceSession = MAX_uint64;
	uint32 SurfaceRevision = 0;
	int32 BurningCells = 0;
	int32 AshCells = 0;
	int32 OilCells = 0;
	uint64 RecoverySession = 0;
	FWSFSquadId RecoverySquad;
	WSFMarchSandbox::FRecovery Recovery;
	uint64 MemberSession = 0;
	FWSFSquadId PageSquad;
	int32 MemberPage = 0;
	int32 MemberPageCount = 1;
	int32 TroopPage = 0;
	int32 PageCount = 1;
	float Scale = 1.0f;
};

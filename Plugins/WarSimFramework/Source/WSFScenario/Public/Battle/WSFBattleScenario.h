// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Battle/WSFScenarioAssets.h"
#include "Battle/WSFScenarioPlacement.h"
#include "Data/WSFUnitHandleTypes.h"
#include "GameFramework/GameModeBase.h"
#include "WSFBattleOrders.h"
#include "WSFBattleResult.h"
#include "WSFBattleScenario.generated.h"

class UWSFBattleWorldSubsystem;
class AWSFBattleCrowdRendererActor;
class AWSFBattlePlayerController;
class AWSFDynamicBattleTerrainActor;
struct FWSFScenarioPlan;

/**
 * @file WSFBattleScenario.h
 * @brief 世界中的战术场景入口。负责装配和命令转交，时间、单位位置与行军指令由战局持有。
 */

/** 正式战术场景可直接使用的镜头与控制器，不要求启用调试界面。 */
UCLASS()
class WSFSCENARIO_API AWSFBattleScenarioMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AWSFBattleScenarioMode();
};

/** 只在行军状态变化时通知蓝图，成员的连续变化由调用者按需查询。 */
UENUM(BlueprintType)
enum class EWSFMarchStatus : uint8
{
	Idle,
	Marching,
	Blocked,
	Arrived
};

USTRUCT(BlueprintType)
struct WSFSCENARIO_API FWSFMarchProgress
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "WSF|March")
	EWSFMarchStatus Status = EWSFMarchStatus::Idle;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|March")
	FVector2D Goal = FVector2D::ZeroVector;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|March")
	int32 Total = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|March")
	int32 Arrived = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|March")
	int32 Stranded = 0;

	UPROPERTY(BlueprintReadOnly, Category = "WSF|March")
	bool bPushed = false;
};

/** 战术配置由显式指令改变。领袖在战斗中失联或阵亡则通过独立的状态事件报告。 */
UENUM(BlueprintType)
enum class EWSFScenarioTacticChange : uint8
{
	Leader,
	HeroLeader,
	Formation,
	Capability,
	Strength
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE(FWSFScenarioReady);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWSFScenarioRejected, const FString&, Reason);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWSFScenarioGateChanged, FName, Key, bool, bClosed);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWSFScenarioMarchChanged, FWSFSquadId, Squad, EWSFMarchStatus, Status);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_ThreeParams(FWSFScenarioTacticsChanged, FWSFSquadId, Squad, EWSFScenarioTacticChange, Change, int32, Member);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_TwoParams(FWSFScenarioLeaderStateChanged, FWSFSquadId, Squad, EWSFLeaderState, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FWSFScenarioFinished, const FWSFBattleResult&, Report);

/**
 * 一个世界只运行一套战术场景。开局收集摆放对象并作预检，随后统一启动世界子系统。
 * 交互层可调用命令和只读查询。重置先验证新预设，错误可通过 LastMessage 或事件读取。
 */
UCLASS(BlueprintType)
class WSFSCENARIO_API AWSFBattleScenario : public AActor
{
	GENERATED_BODY()

public:
	AWSFBattleScenario();

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	TObjectPtr<UWSFBattleScenarioAsset> Preset;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	bool bAutoStart = true;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Scenario")
	FWSFScenarioOptions Options;

	UPROPERTY(BlueprintReadOnly, Transient, Category = "WSF|Scenario")
	FString LastMessage;

	/** 每次成功发令、调整战术编组或切换通行障碍递增，重新启动时从初始指令计数。 */
	UPROPERTY(BlueprintReadOnly, Transient, Category = "WSF|Scenario")
	int32 Revision = 0;

	UPROPERTY(BlueprintReadOnly, Transient, Category = "WSF|Scenario")
	int32 PushFrames = 0;

	UPROPERTY(BlueprintAssignable, Category = "WSF|Scenario")
	FWSFScenarioReady OnReady;

	UPROPERTY(BlueprintAssignable, Category = "WSF|Scenario")
	FWSFScenarioRejected OnRejected;

	UPROPERTY(BlueprintAssignable, Category = "WSF|Scenario")
	FWSFScenarioGateChanged OnGateChanged;

	UPROPERTY(BlueprintAssignable, Category = "WSF|Scenario")
	FWSFScenarioMarchChanged OnMarchChanged;

	/** 已接收本局战术指令。Member 为编制内序号，-1 表示整队或解除领袖。 */
	UPROPERTY(BlueprintAssignable, Category = "WSF|Tactics")
	FWSFScenarioTacticsChanged OnTacticsChanged;

	/** 同一军团仅在领袖有无或存活状态变化时通知。个别成员失联通过 GetTacticalStatus 查询。 */
	UPROPERTY(BlueprintAssignable, Category = "WSF|Tactics")
	FWSFScenarioLeaderStateChanged OnLeaderStateChanged;

	UPROPERTY(BlueprintAssignable, Category = "WSF|Scenario")
	FWSFScenarioFinished OnFinished;

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario", meta = (WorldContext = "WorldContextObject"))
	static AWSFBattleScenario* Find(const UObject* WorldContextObject);

	/** 在临时仿真中校验整队部署、门、地表与目标，不改变当前世界。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool ValidateScenario(FString& OutError) const;

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool RestartScenario(FWSFScenarioOptions NewOptions);

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	void StopScenario();

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	bool IsReady() const;

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	UWSFBattleWorldSubsystem* GetBattle() const;

	AWSFBattleCrowdRendererActor* GetCrowd() const;

	/** 动态战场接管地面时，后来加载的关卡地形也应暂停静态显示。 */
	bool HasDynamicTerrain() const { return bHasDynamicTerrain; }

	/** 运行中只读取本局采用的配置。编辑器可修改下一次启动的 Preset，预检失败不会替换此快照。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	const UWSFBattleScenarioAsset* GetActivePreset() const { return ActivePreset.Get(); }

	/** 以关卡中的稳定编号查询当前局句柄。延迟指令应保留发起时的完整句柄，重开后重新获取。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	FWSFSquadId GetSquadByNumber(int32 SquadNumber) const;

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	FWSFSquadId GetPrimarySquad() const { return PrimarySquad; }

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	FName GetTroopName() const { return PrimaryTroop; }

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	TArray<FName> GetTroopNames() const;

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	const TArray<FWSFScenarioGateState>& GetGates() const { return GateStates; }

	/** 由当前战局中的真实首撞句柄反查活动门。非活动段、旧句柄与失效战局返回空指针。 */
	const FWSFScenarioGateState* FindGateByObstacle(FWSFObstacleId Obstacle) const
	{
		const int32 Index = IsReady() && Obstacle.IsValid() ? GateHandles.IndexOfByKey(Obstacle) : INDEX_NONE;
		return GateStates.IsValidIndex(Index) ? &GateStates[Index] : nullptr;
	}

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	bool IsGateOccupied(FName Key) const;

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool SetGateClosed(FName Key, bool bClosed);

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool RequestMarch(FWSFSquadId SquadId, FVector2D Goal);

	/** 交互式行军，容许两格内就近集结和临时收紧阵型。实际落点从行军进度读取。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool RequestNearbyMarch(FWSFSquadId SquadId, FVector2D Goal);

	/** 向独立友军同时下达集结令，成功后各军团的实际目标由 GetMarchProgress 返回。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool RequestSquadsMarch(const TArray<FWSFSquadId>& Squads, FVector2D Goal);

	/** 为一支或多支军团指定到达时的世界朝向。方向向量无需归一化，不能为零。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool RequestFacingMarch(const TArray<FWSFSquadId>& Squads, FVector2D Goal, FVector2D Forward);

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool CancelMarch(FWSFSquadId SquadId);

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	FWSFMarchProgress GetMarchProgress(FWSFSquadId SquadId) const;

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool SetFormation(FWSFSquadId SquadId, EWSFFormationType Formation);

	/** 由布阵进入正式战斗并恢复时间。战术编组和已切换的配置继续生效，战前行军目标失效。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool BeginCombat();

	/** 调整本局主军团的在场人数，-1 恢复地图摆放人数。沿用现有军令、领袖和时钟。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool SetPrimarySquadSize(int32 Count);

	/** 只调整指定军团在场人数。传入 -1 恢复该军团的原始摆放人数，其他军团的覆盖不变。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool SetSquadSize(FWSFSquadId Squad, int32 Count);

	/** 从当前战局读取实际兵种，失效句柄返回空行名。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Tactics")
	FName GetSquadTroop(FWSFSquadId Squad) const;

	/** 保留其他军团的启动参数，预检通过后重新部署全场。空行名恢复摆放值，成功后需重新取得句柄。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool SetSquadTroop(FWSFSquadId Squad, FName Name);

	/** 将指定军团的成员设为所在编组的领袖。Member 从零起算，-1 表示解除当前领袖。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool SetLeader(FWSFSquadId Squad, int32 Member);

	/** 由本局独立武将接任领袖。武将仍按原有名册结算，不占用普通成员编号。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool SetHeroLeader(FWSFSquadId Squad, FWSFHeroId Hero);

	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool SetFormationProfile(FWSFSquadId Squad, UWSFFormationProfile* Profile);

	/** 读取本局生效的兵种行为，切换兵种请按新的表行重开场景。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Tactics")
	UWSFBehaviorProfile* GetBehaviorProfile(FWSFSquadId Squad) const;

	UFUNCTION(BlueprintPure, Category = "WSF|Tactics")
	UWSFFormationProfile* GetFormationProfile(FWSFSquadId Squad) const;

	/** 动态授予和禁用按来源计数，各自配对解除。Member 为 -1 时作用于整队。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Tactics")
	bool ChangeCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability, EWSFCapabilityChange Change);

	/** 已授权的能力可能被临时禁用，区别于从未获得的能力。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Tactics")
	bool HasCapability(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const;

	UFUNCTION(BlueprintPure, Category = "WSF|Tactics")
	bool IsCapabilityEnabled(FWSFSquadId Squad, int32 Member, FGameplayTag Capability) const;

	/** 查询当前逻辑帧的行为、目标与阵型槽位。成员编号按初始编制查找，不随减员补位而变化。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Tactics")
	bool GetTacticalStatus(FWSFSquadId Squad, int32 Member, FWSFTacticalStatus& Out) const;

	/** 读取该军团最近一次决策。未启用策略或受军令接管时策略名称为空。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	bool GetSquadTactic(FWSFSquadId Squad, FWSFTacticStatus& Out) const;

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool IssueCommand(FWSFFactionId Side, EWSFMacroCommandType Command);

	/** 临时交接对手指挥权。接管时解除驻守，保留当前军团行军路线，重开时恢复自动指挥。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool SetOpponentManualControl(bool bManual);

	UFUNCTION(BlueprintCallable, Category = "WSF|Scenario")
	bool StepOnce();

	UFUNCTION(BlueprintPure, Category = "WSF|Scenario")
	bool PickGround(APlayerController* Player, FVector2D Screen, FVector2D& OutPoint) const;

protected:
	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;

private:
	bool SubmitSquadsMarch(const TArray<FWSFSquadId>& Squads, FVector2D Goal, TOptional<float> Facing);

	enum class ENotification : uint8;
	struct FNotification;

	bool Assemble(const FWSFScenarioOptions& Settings, FWSFScenarioPlan& Plan, FString& Error) const;
	bool StartPresentation(const FWSFScenarioPlan& Plan);
	void SetDynamicTerrainActive(bool bActive);
	void ReleaseSession();
	void DetachSession();
	void HandlePhaseChanged(EWSFBattlePhase Phase);
	void DispatchNotifications();
	FNotification& EnqueueNotification(ENotification Kind);
	bool CanApplyCommand();
	void RefreshBarriers();
	bool SubmitMarch(FWSFSquadId SquadId, FVector2D Goal, bool bAllowAdjustment);
	void ObserveMarches(bool bCountFrame);
	void ObserveLeaders();
	void AcceptTactic(FWSFSquadId Squad, EWSFScenarioTacticChange Change, const TCHAR* Message, int32 Member = INDEX_NONE);
	void HandleStep();

	/** 自动接敌保持本步的暂停状态，显式开战仍按原契约恢复时间。 */
	bool StartScenarioCombat(bool bResume);
	bool UsesAutomaticContact() const;
	void HandleFinish(const FWSFBattleResult& Result);
	void Retry();
	bool Reject(FString Reason);

	/** 同步回调可以继续下令。先把变化按提交顺序放入队列，再逐条交给蓝图，避免嵌套广播颠倒顺序。 */
	enum class ENotification : uint8
	{
		Ready,
		March,
		Tactics,
		LeaderState,
		Gate,
		Rejected
	};

	struct FNotification
	{
		ENotification Kind = ENotification::Ready;
		FWSFSquadId Squad;
		EWSFMarchStatus Status = EWSFMarchStatus::Idle;
		EWSFScenarioTacticChange Tactic = EWSFScenarioTacticChange::Leader;
		EWSFLeaderState LeaderState = EWSFLeaderState::Unassigned;
		int32 Member = INDEX_NONE;
		FName Gate;
		bool bClosed = false;
		int32 Depth = 0;
		FString Reason;
	};

	TArray<FNotification> Notifications;
	int32 DispatchDepth = 0;
	TWeakObjectPtr<AWSFBattlePlayerController> BoundPlayer;
	/** 保留宿主原有的命令入口和选中状态，避免场景公共头暴露 BattleView 的私有委托类型。 */
	TFunction<void(AWSFBattlePlayerController&)> RestorePlayer;
	bool bChangingSession = false;
	bool bReportingRejection = false;

	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleScenarioAsset> ActivePreset;

	UPROPERTY(Transient)
	TObjectPtr<AWSFBattleCrowdRendererActor> Crowd;

	UPROPERTY(Transient)
	TObjectPtr<AWSFDynamicBattleTerrainActor> Terrain;

	/** 包含生成和释放渲染器的过渡阶段，防止重开时短暂重建整张关卡地形。 */
	bool bHasDynamicTerrain = false;

	UPROPERTY(Transient)
	TArray<FWSFScenarioGateState> GateStates;

	struct FWall
	{
		TWeakObjectPtr<AWSFScenarioBarrier> Source;
		TArray<FWSFObstacleId> Sections;
	};

	/** 切换动态地表时只临时覆盖可见性和碰撞，结束后恢复原设置。 */
	struct FGroundState
	{
		TWeakObjectPtr<AActor> Actor;
		bool bHidden;
		bool bCollision;
	};
	TArray<FGroundState> SuppressedGround;
	TArray<FWall> Walls;
	TArray<FWSFObstacleId> GateHandles;
	TMap<FWSFSquadId, EWSFMarchStatus> StatusBySquad;
	TMap<FWSFSquadId, EWSFLeaderState> LeaderBySquad;
	FWSFSquadId PrimarySquad;
	FName PrimaryTroop;
	/** 本局开始时的地图编制，按摆放编号查询，不随增援、伤亡或兵种覆盖变化。 */
	TMap<int32, int32> SpawnCounts;
	/** 上一次成功开局时记下的会话编号。宿主直接开新局后，旧入口只能释放自己的表现对象。 */
	uint64 OwnedSession = 0;
	bool bReady = false;
	bool bDispatching = false;
};

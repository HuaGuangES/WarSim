// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Subsystems/WorldSubsystem.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFBattleWorldSubsystem.generated.h"

/**
 * @file WSFBattleWorldSubsystem.h
 * @brief 世界级战局生命周期、固定步长调度与阶段通知。
 */

DECLARE_MULTICAST_DELEGATE_OneParam(FOnWSFBattlePhaseChanged, EWSFBattlePhase /*NewPhase*/);
DECLARE_MULTICAST_DELEGATE(FOnWSFBattleStep);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnWSFBattleFinished, const FWSFBattleResult& /*Result*/);

/**
 * 承载 30Hz 确定性战术单局仿真（FWSFBattleSimulation）的世界子系统。
 * 世界帧提供时间增量，累加器按有效倍率换算出逻辑步数。表现层通过余量在相邻快照间插值。
 */
UCLASS()
class WSFBATTLE_API UWSFBattleWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/**
	 * 初始化战局。可选的部署函数只用于空闲世界，在首次阶段通知前同步装配障碍和指令。
	 * 部署失败时丢弃尚未发布的仿真，外部监听者不会收到半成品战局。
	 */
	bool StartNewBattleSession(
		const FWSFBattleInitContext& InContext,
		const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable,
		const UWSFElementReactionMatrix* InReactionMatrix = nullptr,
		TFunction<bool(FWSFBattleSimulation&)> PrepareDeployment = nullptr);

	/** 提前退出不生成战报。若已进入自然结算通知，则先交付既有战报再执行结束请求。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void EndBattleSession();

	/** 仅接受指定会话的结束请求。时间轴、固定步和结算末步通知内延后执行，完成以阶段通知为准。 */
	bool RequestEndBattleSession(uint64 ExpectedSession);

	/** 返回当前是否允许同步更换会话，避免回调重开时先拆掉正在运行的战局。 */
	bool CanReplaceSession() const;

	/** 暂停时只提交一个完整的固定步，保持原倍率与暂停状态。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	bool StepPausedBattle();

	/** 请求结束布阵并进入交战阶段，阶段不允许切换时返回 false。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	bool BeginCombatPhase();

	/** 暂停或恢复战局，保留玩家原先设定的倍率。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetBattlePaused(bool bInPaused);

	/** 翻转单局暂停状态并返回最新是否暂停。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	bool ToggleBattlePaused();

	/** 查询显式暂停开关，瞄准减速与暂停分别记录。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	bool IsBattlePaused() const { return StepAccumulator.IsPaused(); }

	/** 设置常规战斗倍率。接近零时暂停，正倍率退出瞄准减速，bAutoUnpause 控制是否解除暂停。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetBattleTimeScale(float NewTimeScale, bool bAutoUnpause = true);

	/** 获取玩家设定的常规战斗倍速（不受瞄准临时子弹时间或暂停态覆盖）。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	float GetUserBattleTimeScale() const { return UserTimeScale; }

	/** 获取当前实际生效的战斗时间缩放倍率（暂停时为 0.0，瞄准子弹时间中为 AimingBulletTimeScale）。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	float GetEffectiveBattleTimeScale() const { return StepAccumulator.GetEffectiveTimeScale(); }

	/** 获取当前规则资产配置的战术子弹时间倍率（默认 0.1x）。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	float GetAimingBulletTimeScale() const;

	/** 开启或退出技能瞄准战术子弹时间（不改变暂停状态，两种减速均结束后恢复常规倍率）。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetTacticalAimingSlowMo(bool bAimingActive);

	/** 查询是否处于瞄准减速状态。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	bool IsTacticalAimingSlowMo() const { return bIsAimingSlowMo; }

	/** 手动减速与技能瞄准独立记录，切换时保留暂停状态及玩家设定的常规倍率。 */
	void SetManualSlowMo(bool bEnabled);

	/** 任一减速来源生效时使用规则资产中的子弹时间倍率。 */
	bool IsSlowMoActive() const { return bManualSlowMo || bIsAimingSlowMo; }

	/** 当前世界是否持有有效战局。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	bool IsBattleActive() const { return bHasActiveSession; }

	/** 仅用于本世界内核对会话归属。成功开局和释放都会递增，军团编号可在不同战局中复用。 */
	uint64 GetSessionRevision() const { return SessionRevision; }

	/** 返回上一帧与当前帧之间的表现插值权重。 */
	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	float GetRenderInterpolationAlpha() const
	{
		// 暂停与单步都应显示本步终点，恢复后等待下一逻辑步再插值，避免画面短暂倒退。
		return IsBattlePaused() || bHoldCurrentSnapshot ? 1.0f : StepAccumulator.GetRenderInterpolationAlpha();
	}

	FWSFBattleSimulation& GetSimulation() { return Simulation; }
	const FWSFBattleSimulation& GetSimulation() const { return Simulation; }
	const FWSFFixedStepAccumulator& GetStepAccumulator() const { return StepAccumulator; }

public:
	/** 战局阶段发生变化时通知宿主。 */
	FOnWSFBattlePhaseChanged OnBattlePhaseChanged;

	/** 每个逻辑步完成后广播一次，监听者可在此暂停本帧尚未提交的其余步骤。 */
	FOnWSFBattleStep OnBattleStep;

	/** 自然结算时按阶段、末步、完成的顺序各广播一次。进入完成回调后允许同步重开。 */
	FOnWSFBattleFinished OnBattleFinished;

private:
	/** 根据两种减速状态在规则倍率与玩家倍率之间切换。 */
	void SyncAccumulatorTimeScale();

	/** 正常运行和暂停单步共用时钟与通知顺序。监听器结束或替换战局时立即中止旧帧。 */
	bool AdvanceOneStep();
	void BroadcastSettlement();

private:
	/** 宿主未指定规则时使用的默认资产，由世界子系统持有。 */
	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleRuleConfig> FallbackRuleConfig = nullptr;

	/** 当前世界独立持有的战局状态。 */
	FWSFBattleSimulation Simulation;

	/** 将世界帧时间转换为固定逻辑步与插值余量。 */
	FWSFFixedStepAccumulator StepAccumulator;

	/** 玩家指定的常规倍率，退出瞄准后恢复。 */
	float UserTimeScale = 1.0f;

	/** 是否暂时使用瞄准倍率。 */
	bool bIsAimingSlowMo = false;

	/** 手动减速仅在本局有效，明确选择常规倍率时清除。 */
	bool bManualSlowMo = false;

	/** 会话是否已成功初始化。 */
	bool bHasActiveSession = false;

	void FlushPendingEnd();

	/** 未发布的初始部署和正在遍历的仿真状态均不能被嵌套初始化覆盖。 */
	bool bPreparingDeployment = false;
	uint64 PendingEndSession = 0;

	/** 仅在自然结算的阶段、末步通知期间持有。交付前禁止更换会话，避免旧战报被回调清空。 */
	TOptional<FWSFBattleResult> PendingSettlement;

	/** 回调可暂停，末步通知完成后可重开，禁止递归推进。 */
	bool bAdvancing = false;
	bool bHoldCurrentSnapshot = false;
	uint64 SessionRevision = 0;
};

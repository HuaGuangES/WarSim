// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Subsystems/WorldSubsystem.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFBattleWorldSubsystem.generated.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FOnWSFBattlePhaseChanged, EWSFBattlePhase /*NewPhase*/);
DECLARE_MULTICAST_DELEGATE_OneParam(FOnWSFBattleFinished, const FWSFBattleResult& /*Result*/);

/**
 * 承载 30Hz 确定性战术单局仿真（FWSFBattleSimulation）的世界子系统。
 * 负责桥接固定步长时钟、正交暂停开关、任意浮点时间倍率、可配战术子弹时间（AimingBulletTimeScale）、顿帧（HitStop）与渲染插值权重。
 */
UCLASS()
class WSFBATTLE_API UWSFBattleWorldSubsystem : public UTickableWorldSubsystem
{
	GENERATED_BODY()

public:
	// ~UTickableWorldSubsystem interface
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual TStatId GetStatId() const override;
	virtual bool DoesSupportWorldType(const EWorldType::Type WorldType) const override;

	/** 在当前世界中初始化并启动一局新的战术单局会话。 */
	bool StartNewBattleSession(
		const FWSFBattleInitContext& InContext,
		const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable,
		const UWSFElementReactionMatrix* InReactionMatrix = nullptr);

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	bool BeginCombatPhase();

	/** 设置单局暂停或恢复状态（正交控制，绝不覆盖玩家当前选定的 UserTimeScale 倍速）。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetBattlePaused(bool bInPaused);

	/** 翻转单局暂停状态并返回最新是否暂停。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	bool ToggleBattlePaused();

	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	bool IsBattlePaused() const { return StepAccumulator.IsPaused(); }

	/** 设置玩家期望的非暂停浮点战斗倍速（如 0.1 / 1.0 / 2.0 / 4.0 等任意正浮点数）。 */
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

	/** 开启或退出技能瞄准战术子弹时间（不改变暂停状态，退出时自动恢复至 UserTimeScale）。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetTacticalAimingSlowMo(bool bAimingActive);

	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	bool IsTacticalAimingSlowMo() const { return bIsAimingSlowMo; }

	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	bool IsBattleActive() const { return bHasActiveSession; }

	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	float GetRenderInterpolationAlpha() const { return StepAccumulator.GetRenderInterpolationAlpha(); }

	FWSFBattleSimulation& GetSimulation() { return Simulation; }
	const FWSFBattleSimulation& GetSimulation() const { return Simulation; }
	const FWSFFixedStepAccumulator& GetStepAccumulator() const { return StepAccumulator; }

public:
	FOnWSFBattlePhaseChanged OnBattlePhaseChanged;
	FOnWSFBattleFinished OnBattleFinished;

private:
	void SyncAccumulatorTimeScale();

private:
	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleRuleConfig> FallbackRuleConfig = nullptr;

	FWSFBattleSimulation Simulation;
	FWSFFixedStepAccumulator StepAccumulator;
	float UserTimeScale = 1.0f;
	bool bIsAimingSlowMo = false;
	bool bHasActiveSession = false;
	bool bBroadcastedFinish = false;
};

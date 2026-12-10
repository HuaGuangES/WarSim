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
 * Tickable World Subsystem hosting the 30Hz deterministic FWSFBattleSimulation in any battle UWorld.
 * Bridges fixed-step simulation, tactical 0.1x bullet-time, HitStop pauses, and presentation interpolation alpha.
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

	/** Initializes a new single-battle session in this world. */
	void StartNewBattleSession(
		const FWSFBattleInitContext& InContext,
		const FWSFBattleField25D& InField,
		const TMap<FName, FWSFTroopTableRow>& InTroopTable,
		const TMap<FName, FWSFHeroTableRow>& InHeroTable,
		const UWSFElementReactionMatrix* InReactionMatrix = nullptr);

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	bool BeginCombatPhase();

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetBattleSpeedPreset(EWSFBattleSpeedPreset NewPreset);

	UFUNCTION(BlueprintPure, Category = "WSF|Battle")
	EWSFBattleSpeedPreset GetBattleSpeedPreset() const { return CurrentSpeedPreset; }

	/** Temporarily engages 0.1x tactical bullet-time while aiming a skill or making a key commander decision. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle")
	void SetTacticalAimingSlowMo(bool bAimingActive);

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
	UPROPERTY(Transient)
	TObjectPtr<UWSFBattleRuleConfig> FallbackRuleConfig = nullptr;

	FWSFBattleSimulation Simulation;
	FWSFFixedStepAccumulator StepAccumulator;
	EWSFBattleSpeedPreset CurrentSpeedPreset = EWSFBattleSpeedPreset::Normal1x;
	EWSFBattleSpeedPreset PreAimSpeedPreset = EWSFBattleSpeedPreset::Normal1x;
	bool bIsAimingSlowMo = false;
	bool bHasActiveSession = false;
	bool bBroadcastedFinish = false;
};

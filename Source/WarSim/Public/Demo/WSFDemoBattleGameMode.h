// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "WSFDemoBattleGameMode.generated.h"

class AWSFBattleCrowdRendererActor;
class AWSFDynamicBattleTerrainActor;

/**
 * Zero-asset-setup playable M2 Single-Battle Demo GameMode ("博望河谷·水火决战").
 * Drop into any empty or existing UE level (World Settings -> GameMode Override = AWSFDemoBattleGameMode)
 * and press Play to launch the 1,600-unit 2.5D tactical battle with automatic lighting, procedural terrain,
 * hybrid ISM crowd renderer, broadside commander camera, and Slate tactical/sandbox HUD.
 */
UCLASS(BlueprintType)
class WARSIM_API AWSFDemoBattleGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AWSFDemoBattleGameMode();

	virtual void StartPlay() override;

	/** Rebuilds and (re-)launches the 1,600-unit Bowang River Valley battle session cleanly. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Demo")
	void LaunchOrResetDemoScenario();

public:
	/** Base deterministic seed for the Bowang River Valley scenario (incremented on replay restarts). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Demo")
	int32 BaseScenarioSeed = 20809;

private:
	void EnsureFallbackWorldLighting();
	void EnsurePresentationActors();
	void BindAndFocusPlayerCommander(FVector2f FocusCenter2D);
	void HandleRestartScenarioRequested();

private:
	/** Retains runtime-constructed DataAssets (skills, terrain profiles, rule config, reaction matrix) against GC. */
	UPROPERTY(Transient)
	TArray<TObjectPtr<UObject>> RootedScenarioAssets;

	UPROPERTY(Transient)
	TObjectPtr<AWSFDynamicBattleTerrainActor> ActiveTerrainActor = nullptr;

	UPROPERTY(Transient)
	TObjectPtr<AWSFBattleCrowdRendererActor> ActiveCrowdRendererActor = nullptr;

	int32 ScenarioLaunchCounter = 0;
};

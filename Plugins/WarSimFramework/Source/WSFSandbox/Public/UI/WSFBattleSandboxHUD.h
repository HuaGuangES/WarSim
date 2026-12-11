// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/WSFBattlePlayerController.h"
#include "GameFramework/HUD.h"
#include "WSFBattleSandboxHUD.generated.h"

class SWSFBattleTacticalOverlay;
class SWidget;
class FWSFBattleSimulation;

/**
 * In-game tactical commander HUD, F1~F5 Visual Telemetry host, & Live Playtest Sandbox host.
 * Combines 3D->2D projected UCanvas plates/reticles/wind-compass/callout-banners and FWSFBattleVisualDebugger
 * telemetry overlays with a responsive pure-C++ Slate Commander Deck and Collapsible Sandbox Drawer.
 */
UCLASS(BlueprintType)
class WSFSANDBOX_API AWSFBattleSandboxHUD : public AHUD
{
	GENERATED_BODY()

public:
	AWSFBattleSandboxHUD();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void DrawHUD() override;

	bool IsSandboxDrawerOpen() const;

public:
	/** Fired when the player clicks [再来一局] on the Settlement screen. */
	FOnWSFRequestRestartScenario OnRequestRestartScenario;

private:
	void EnsureRestartDelegateForwarding(AWSFBattlePlayerController* BattlePC);
	void UnbindRestartDelegateForwarding();

	void DrawEnvironmentDimmingVignette(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);
	void DrawPreBattleAndSelectionRings(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);
	void DrawSkillAimingGroundReticle(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);
	void DrawFloatingSquadPlates(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);
	void DrawHeroCommanderPlates(const FWSFBattleSimulation& Simulation, float InterpAlpha);
	void DrawTopRightWindCompass(const FWSFBattleSimulation& Simulation);
	void DrawCenterDramaticBanner(const FWSFBattleSimulation& Simulation);

	void DrawTerrainCircle3D(
		const FWSFBattleSimulation& Simulation,
		FVector2f Center2D,
		float Radius,
		const FLinearColor& LineColor,
		float Thickness,
		int32 NumSegments = 36);

	bool ProjectWorldToHud(const FVector& WorldLocation, FVector2D& OutScreenPos) const;
	void DrawCanvasSlateText(
		const FText& TextToDraw,
		const FVector2D& ScreenPos,
		int32 FontSize,
		const FLinearColor& TextColor,
		bool bBold = true,
		bool bCenterHorizontally = false);

private:
	TSharedPtr<SWSFBattleTacticalOverlay> TacticalOverlayWidget;
	TSharedPtr<SWidget> ViewportWeakContainer;

	TWeakObjectPtr<AWSFBattlePlayerController> BoundBattlePC;
	FDelegateHandle BoundRestartDelegateHandle;

	float HudAnimTimeSeconds = 0.0f;
};

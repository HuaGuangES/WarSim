// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFBattleContracts.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class AWSFBattleSandboxHUD;
class SHorizontalBox;
class UWSFBattleWorldSubsystem;

/**
 * Pure C++ Slate Tactical Commander Overlay & Collapsible Playtest Sandbox Drawer (with F1~F5 Visual Telemetry Toggles).
 * Empty screen areas remain SelfHitTestInvisible so 3D terrain mouse clicks & drag-panning pass straight through.
 */
class SWSFBattleTacticalOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFBattleTacticalOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AWSFBattleSandboxHUD>, OwningHUD)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	bool IsSandboxDrawerExpanded() const { return bSandboxDrawerExpanded; }

private:
	// --- Sub-panel builders ---
	TSharedRef<SWidget> BuildTopStatusStrip();
	TSharedRef<SWidget> BuildBottomCommanderDeck();
	TSharedRef<SWidget> BuildPreBattleDeck();
	TSharedRef<SWidget> BuildCombatDeck();
	TSharedRef<SWidget> BuildSettlementPanel();
	TSharedRef<SWidget> BuildRightSandboxDrawer();

	void RefreshDynamicSkillButtonsIfNeeded();

	// --- Context helpers ---
	UWSFBattleWorldSubsystem* GetBattleSubsystem() const;
	AWSFBattlePlayerController* GetBattlePlayerController() const;

	// --- Dynamic Top Strip Bindings ---
	FText GetPhaseTitleText() const;
	FText GetCountdownText() const;
	FSlateColor GetCountdownColor() const;
	FText GetLeftTroopCountText() const;
	FText GetRightTroopCountText() const;
	TOptional<float> GetLeftTroopBalanceRatio() const;
	FText GetEnvironmentSummaryText() const;
	FText GetBulletTimeButtonText() const;
	FSlateColor GetPauseButtonTint() const;
	FSlateColor GetBulletTimeButtonTint() const;
	FSlateColor GetTimeScaleButtonTint(float TargetScale) const;

	// --- Dynamic Deck Visibility & State ---
	EVisibility GetPreBattleDeckVisibility() const;
	EVisibility GetCombatDeckVisibility() const;
	EVisibility GetSettlementVisibility() const;
	EVisibility GetSandboxDrawerBodyVisibility() const;
	FText GetSandboxDrawerToggleLabel() const;

	FText GetSelectedSquadLabel() const;
	FSlateColor GetFormationButtonTint(EWSFFormationType FormationType) const;
	FText GetDrumCooldownText() const;
	FSlateColor GetMacroCommandButtonTint(EWSFMacroCommandType CommandType) const;
	FSlateColor GetDebugLayerButtonTint(EWSFBattleDebugLayerFlags LayerFlag) const;

	FText GetSettlementHeadlineText() const;
	FSlateColor GetSettlementHeadlineColor() const;
	FText GetSettlementDetailsText() const;

	// --- Dynamic Sandbox Rule Readouts ---
	FText GetFireBoostRuleValueText() const;
	FText GetHighGroundRuleValueText() const;
	FText GetBraceRuleValueText() const;

	// --- Commander Action Handlers ---
	FReply OnClickTogglePause();
	FReply OnClickTimeScale(float TargetScale);
	FReply OnClickBulletTimeToggle();
	FReply OnClickSetFormation(EWSFFormationType FormationType);
	FReply OnClickStartCombat();
	FReply OnClickMacroCommand(EWSFMacroCommandType CommandType);
	FReply OnClickHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex);
	FReply OnClickRestartScenario();

	// --- Sandbox Mutator & Visual Debugger Handlers ---
	FReply OnClickToggleSandboxDrawer();
	FReply OnClickToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag);
	FReply OnClickSandboxTimeOfDay(float NewTimeOfDayNormalized);
	FReply OnClickSandboxWeatherPreset(int32 PresetIndex);
	FReply OnClickSandboxBreachDamFlood();
	FReply OnClickSandboxCenterFire();
	FReply OnClickSandboxSpawnReinforcement(bool bHeavyCavalry);
	FReply OnClickAdjustFireSpreadBoost(float Delta);
	FReply OnClickAdjustHighGroundBonus(float Delta);
	FReply OnClickAdjustBraceResistance(float Delta);

	TSharedRef<SWidget> MakeStyledActionButton(
		const TAttribute<FText>& LabelAttr,
		FOnClicked OnClickedDelegate,
		const TAttribute<FSlateColor>& BackgroundTintAttr,
		const FVector2D& MinSize = FVector2D(88.0f, 32.0f),
		int32 FontSize = 11);

private:
	TWeakObjectPtr<AWSFBattleSandboxHUD> OwningHUD;
	TSharedPtr<SHorizontalBox> PreBattleSkillsContainer;
	TSharedPtr<SHorizontalBox> CombatSkillsContainer;

	bool bSandboxDrawerExpanded = true;
	uint64 CachedSkillListSignature = 0;
	EWSFBattlePhase CachedSkillPhase = EWSFBattlePhase::None;
};

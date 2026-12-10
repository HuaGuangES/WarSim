// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Time/WSFFixedTickClock.h"
#include "Types/WSFHandleTypes.h"
#include "WSFBattlePlayerController.generated.h"

class UWSFBattleWorldSubsystem;
class UWSFSkillDataAsset;

DECLARE_MULTICAST_DELEGATE(FOnWSFRequestRestartScenario);

/**
 * Tactical commander PlayerController handling cursor ground raycasting, PreBattle squad deployment,
 * 0.1x Bullet-Time Hero Skill aiming/casting, camera drag-panning, and battle speed hotkeys.
 */
UCLASS(BlueprintType)
class WSFPRESENTATION_API AWSFBattlePlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AWSFBattlePlayerController();

	virtual void BeginPlay() override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;

	/** Projects current mouse cursor onto the 2.5D battlefield terrain (ECC_Visibility mesh trace + heightfield fallback). */
	bool TraceCursorToBattleGround(FVector2f& OutWorldPos2D, FVector& OutWorldPos3D) const;

	/** Enters 0.1x Tactical Bullet-Time aiming mode for the specified Hero skill slot. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	bool ArmSkillAiming(FWSFHeroId InHeroId, int32 InSkillSlotIndex);

	/** Cancels active skill aiming and restores pre-aim battle speed. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void CancelSkillAiming();

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Control")
	bool IsSkillAiming() const { return bIsSkillAiming; }

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Control")
	FWSFHeroId GetAimingHeroId() const { return AimingHeroId; }

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Control")
	int32 GetAimingSkillSlotIndex() const { return AimingSkillSlotIndex; }

	FVector2f GetAimWorldPos2D() const { return AimWorldPos2D; }
	FVector GetAimWorldPos3D() const { return AimWorldPos3D; }
	const UWSFSkillDataAsset* GetActiveAimingSkillAsset() const;

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Control")
	FWSFSquadId GetSelectedSquadId() const { return SelectedSquadId; }

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void SetSelectedSquadId(FWSFSquadId InSquadId) { SelectedSquadId = InSquadId; }

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void TogglePauseBattle();

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void ApplySpeedPreset(EWSFBattleSpeedPreset NewPreset);

	/** Broadcasts OnRequestRestartScenario (also notifies AWSFBattleSandboxHUD if present) for Settlement replay. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void RequestRestartScenario();

public:
	/** Fired when the player clicks [再来一局] in the Settlement overlay. */
	FOnWSFRequestRestartScenario OnRequestRestartScenario;

private:
	void HandleLeftMousePressed();
	void HandleRightMousePressed();
	void HandleRightMouseReleased();
	void HandleMiddleMousePressed();
	void HandleMiddleMouseReleased();
	void HandleMouseWheel(float WheelAxisValue);

	void HandleSpeed1x() { ApplySpeedPreset(EWSFBattleSpeedPreset::Normal1x); }
	void HandleSpeed2x() { ApplySpeedPreset(EWSFBattleSpeedPreset::Fast2x); }
	void HandleSpeed4x() { ApplySpeedPreset(EWSFBattleSpeedPreset::Fast4x); }
	void HandleFocusNextHero();

	bool ProjectCursorOntoHorizontalPlane(float PlaneZ, FVector& OutHitPoint) const;
	UWSFBattleWorldSubsystem* GetBattleSubsystem() const;
	void EnsureDefaultSelectedSquad();

private:
	FWSFSquadId SelectedSquadId;

	bool bIsSkillAiming = false;
	FWSFHeroId AimingHeroId;
	int32 AimingSkillSlotIndex = INDEX_NONE;
	FVector2f AimWorldPos2D = FVector2f::ZeroVector;
	FVector AimWorldPos3D = FVector::ZeroVector;

	EWSFBattleSpeedPreset LastNonPausedSpeed = EWSFBattleSpeedPreset::Normal1x;

	bool bIsDragPanning = false;
	float DragReferencePlaneZ = 0.0f;
	FVector LastDragPlanePoint = FVector::ZeroVector;
};

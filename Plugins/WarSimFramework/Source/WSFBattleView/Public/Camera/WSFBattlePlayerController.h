// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "GameFramework/PlayerController.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFBattlePlayerController.generated.h"

class UWSFBattleWorldSubsystem;
class UWSFSkillDataAsset;

DECLARE_MULTICAST_DELEGATE(FOnWSFRequestRestartScenario);

/**
 * Live F1~F5 tactical visual telemetry layer bitflags toggled via keyboard hotkeys or the Sandbox Drawer.
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFBattleDebugLayerFlags : uint8
{
	None                  = 0 UMETA(Hidden),
	/** F1: 碰撞圆与驻定/冲锋质量态 */
	F1_CollisionAndMass   = 1 << 0 UMETA(DisplayName = "F1: 碰撞圆与驻定/冲锋质量态"),
	/** F2: 阵型槽位与锚点牵引线 */
	F2_FormationAndSlots  = 1 << 1 UMETA(DisplayName = "F2: 阵型槽位与锚点牵引线"),
	/** F3: 2.5D 流场方向箭头与悬崖/斜坡格 */
	F3_FlowFieldAndCliffs = 1 << 2 UMETA(DisplayName = "F3: 2.5D 流场方向箭头与悬崖/斜坡格"),
	/** F4: 双轨弹道轨迹与索敌连线/射程圈 */
	F4_BallisticsAndSight = 1 << 3 UMETA(DisplayName = "F4: 双轨弹道轨迹与索敌连线/射程圈"),
	/** F5: 子夜火光照明圈与夜战视野边界 */
	F5_NightIllumination  = 1 << 4 UMETA(DisplayName = "F5: 子夜火光照明圈与夜战视野边界")
};
ENUM_CLASS_FLAGS(EWSFBattleDebugLayerFlags);

/**
 * Tactical commander PlayerController handling cursor ground raycasting, PreBattle squad deployment,
 * 0.1x Bullet-Time Hero Skill aiming/casting, camera drag-panning, battle speed hotkeys,
 * and F1~F5 live visual telemetry toggles.
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFBattlePlayerController : public APlayerController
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
	void SetBattlePaused(bool bInPaused);

	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void ApplyBattleTimeScale(float NewTimeScale);

	/** Broadcasts OnRequestRestartScenario for Settlement replay. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void RequestRestartScenario();

	// --- F1~F5 Live Tactical Visual Telemetry Controls ---
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Debug")
	void ToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag);

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Debug")
	bool IsDebugLayerEnabled(EWSFBattleDebugLayerFlags LayerFlag) const;

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Debug")
	uint8 GetActiveDebugLayerMask() const { return ActiveDebugLayerMask; }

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

	void HandleSpeed1x() { ApplyBattleTimeScale(1.0f); }
	void HandleSpeed2x() { ApplyBattleTimeScale(2.0f); }
	void HandleSpeed4x() { ApplyBattleTimeScale(4.0f); }
	void HandleFocusNextHero();

	void HandleToggleDebugF1() { ToggleDebugLayer(EWSFBattleDebugLayerFlags::F1_CollisionAndMass); }
	void HandleToggleDebugF2() { ToggleDebugLayer(EWSFBattleDebugLayerFlags::F2_FormationAndSlots); }
	void HandleToggleDebugF3() { ToggleDebugLayer(EWSFBattleDebugLayerFlags::F3_FlowFieldAndCliffs); }
	void HandleToggleDebugF4() { ToggleDebugLayer(EWSFBattleDebugLayerFlags::F4_BallisticsAndSight); }
	void HandleToggleDebugF5() { ToggleDebugLayer(EWSFBattleDebugLayerFlags::F5_NightIllumination); }

	bool ProjectCursorOntoHorizontalPlane(float PlaneZ, FVector& OutHitPoint) const;
	UWSFBattleWorldSubsystem* GetBattleSubsystem() const;
	void EnsureDefaultSelectedSquad();

private:
	FWSFSquadId SelectedSquadId;
	uint8 ActiveDebugLayerMask = 0;

	/** 仅瞄准期间监听阶段变化，取消时解除绑定，避免重开后沿用旧目标。 */
	FDelegateHandle AimingPhaseHandle;

	bool bIsSkillAiming = false;
	FWSFHeroId AimingHeroId;
	int32 AimingSkillSlotIndex = INDEX_NONE;
	FVector2f AimWorldPos2D = FVector2f::ZeroVector;
	FVector AimWorldPos3D = FVector::ZeroVector;

	bool bIsDragPanning = false;
	float DragReferencePlaneZ = 0.0f;
	FVector LastDragPlanePoint = FVector::ZeroVector;
};

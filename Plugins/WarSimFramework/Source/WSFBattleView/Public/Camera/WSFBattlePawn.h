// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "GameFramework/Pawn.h"
#include "WSFBattlePawn.generated.h"

class UCameraComponent;
class USceneComponent;
class USpringArmComponent;

/**
 * Fixed-yaw broadside tactical commander camera pawn.
 * Locks horizontal orientation to Yaw = -90 deg (looking -Y) so Left Faction (-X) sits on Screen-Left
 * and Right Faction (+X) sits on Screen-Right, while dynamically coupling camera Pitch (-33 deg .. -58 deg)
 * to zoom arm length (1500 .. 9500) and applying transient FeelFeedback zoom/shake impulses.
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFBattlePawn : public APawn
{
	GENERATED_BODY()

public:
	AWSFBattlePawn();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaTime) override;

	/** Accumulates screen-aligned broadside pan input (RightAxis: +1 = Screen Right/+X, UpAxis: +1 = Screen Up/-Y). */
	void AddBroadsidePanInput(float RightAxis, float UpAxis);

	/** Applies a 1:1 world-space XY drag offset from middle/right mouse ground dragging. */
	void AddWorldDragOffset(const FVector2D& WorldDeltaXY);

	/** Steps target camera zoom arm length via mouse wheel input (+1 = zoom in, -1 = zoom out). */
	UFUNCTION(BlueprintCallable, Category = "WSF|Camera")
	void AddCameraZoomStep(float WheelDelta);

	/** Cycles camera follow-lock across alive player (Left Faction) Hero commanders. */
	UFUNCTION(BlueprintCallable, Category = "WSF|Camera")
	FWSFHeroId CycleFollowPlayerHero();

	/** Smoothly focuses camera onto an explicit 2D world coordinate and clears hero follow-lock. */
	void FocusWorldPosition2D(FVector2f TargetWorldPos2D, bool bInstantSnap = false);

	FWSFHeroId GetFollowedHeroId() const { return FollowedHeroId; }
	float GetBroadsideYawDegrees() const { return BroadsideYawDegrees; }
	UCameraComponent* GetCameraComponent() const { return CameraComponent; }

public:
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Camera")
	TObjectPtr<USceneComponent> FocusRootComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Camera")
	TObjectPtr<USpringArmComponent> SpringArmComponent;

	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, Category = "WSF|Camera")
	TObjectPtr<UCameraComponent> CameraComponent;

	/** Locked broadside camera yaw (-90 deg looks along -Y, placing -X on Screen-Left and +X on Screen-Right). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera")
	float BroadsideYawDegrees = -90.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "500.0"))
	float MinZoomArmLength = 1500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "1000.0"))
	float MaxZoomArmLength = 9500.0f;

	/** Visceral low-angle clash pitch when zoomed all the way in (1500 arm length). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera")
	float NearZoomPitchDegrees = -33.0f;

	/** Strategic panorama pitch when zoomed all the way out (9500 arm length). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera")
	float FarZoomPitchDegrees = -58.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "100.0"))
	float BasePanSpeed = 3400.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "50.0"))
	float ZoomWheelStepSize = 520.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "1.0"))
	float FocusInterpSpeed = 12.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "1.0"))
	float ZoomInterpSpeed = 10.0f;

private:
	FVector2f DesiredFocusPos2D = FVector2f::ZeroVector;
	FVector2f CurrentFocusPos2D = FVector2f::ZeroVector;
	FVector2f PendingPanInput = FVector2f::ZeroVector;
	float CurrentFocusGroundZ = 0.0f;

	float DesiredArmLength = 4800.0f;
	float CurrentArmLength = 4800.0f;
	float ShakePhaseTime = 0.0f;

	FWSFHeroId FollowedHeroId;
	bool bHasAutoCenteredOnField = false;
	uint32 LastCenteredFieldWidth = 0;
	uint32 LastCenteredFieldHeight = 0;
};

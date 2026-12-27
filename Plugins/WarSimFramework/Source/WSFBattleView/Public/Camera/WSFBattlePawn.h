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
 * 固定偏航的横轴战场镜头。
 * 默认朝向负 Y 轴，使负 X 阵营位于屏幕左侧。
 * 拉远镜头时同步增大俯视角，近景保留交战细节，远景覆盖全局。
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFBattlePawn : public APawn
{
	GENERATED_BODY()

public:
	AWSFBattlePawn();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaTime) override;

	/** 累计沿屏幕水平和垂直方向的平移输入。 */
	void AddBroadsidePanInput(float RightAxis, float UpAxis);

	/** 按世界空间平面位移调整目标焦点。 */
	void AddWorldDragOffset(const FVector2D& WorldDeltaXY);

	/** 保持抓取点位于光标下方，两个投影点必须位于同一水平面。 */
	void DragGroundAnchor(const FVector& Anchor, const FVector& CursorPoint);

	/** 滚轮正向拉近，反向拉远。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Camera")
	void AddCameraZoomStep(float WheelDelta);

	/** 循环跟随己方存活主将。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Camera")
	FWSFHeroId CycleFollowPlayerHero();

	/** 聚焦指定位置并解除跟随，可选立即对齐。 */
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

	/** 横轴偏航角，默认朝向世界负 Y 轴。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera")
	float BroadsideYawDegrees = -90.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "500.0"))
	float MinZoomArmLength = 1500.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera", meta = (ClampMin = "1000.0"))
	float MaxZoomArmLength = 9500.0f;

	/** 最近观察距离的俯仰角。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Camera")
	float NearZoomPitchDegrees = -33.0f;

	/** 最远观察距离的俯仰角。 */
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
	bool bPendingExplicitFocus = false;
	FVector2f LastFieldOrigin = FVector2f::ZeroVector;
	FVector2f LastFieldSize = FVector2f::ZeroVector;
};

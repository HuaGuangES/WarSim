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

/** 场景入口接管整队行军，返回本次军令是否受理。坐标使用战场的世界平面厘米值。 */
DECLARE_DELEGATE_RetVal_TwoParams(bool, FWSFSubmitScenarioMarch, FWSFSquadId, FVector2D);

/**
 * 战场调试图层位标记，可组合开启。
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
 * 主帅输入控制器，负责地面拾取、战前部署、镜头操作与战斗倍率。
 * 技能瞄准期间请求战术慢放，阶段切换时释放请求。
 */
UCLASS(BlueprintType)
class WSFBATTLEVIEW_API AWSFBattlePlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AWSFBattlePlayerController();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void SetupInputComponent() override;
	virtual void PlayerTick(float DeltaTime) override;

	/** 接入场景后直接拾取连续地表。独立宿主先检查可见性遮挡，未命中时再回退到高度场。 */
	bool TraceCursorToBattleGround(FVector2f& OutWorldPos2D, FVector& OutWorldPos3D) const;

	/** 从视口像素坐标拾取，鼠标和自定义输入使用相同的遮挡规则。 */
	bool TraceScreenToBattleGround(FVector2D Screen, FVector2f& OutWorldPos2D, FVector& OutWorldPos3D) const;

	/** 默认左键即时布阵。开启后左键选军，右键在布阵和交战时下达整队行军指令。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void SetDeploymentMarchEnabled(bool bEnabled) { bDeploymentMarchEnabled = bEnabled; }

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Control")
	bool IsDeploymentMarchEnabled() const { return bDeploymentMarchEnabled; }

	/** 对已选己方军团提交拾取位置。由战局统一校验阵型、通行条件和当前阶段。 */
	bool SubmitDeploymentTarget(FVector2f GroundPos2D);

	/** 为指定主将技能进入瞄准并请求战术慢放。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	bool ArmSkillAiming(FWSFHeroId InHeroId, int32 InSkillSlotIndex);

	/** 取消瞄准并释放战术慢放请求。 */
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

	/** 向宿主广播重开请求。 */
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Control")
	void RequestRestartScenario();

	// 切换战场调试图层。
	UFUNCTION(BlueprintCallable, Category = "WSF|Battle|Debug")
	void ToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag);

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Debug")
	bool IsDebugLayerEnabled(EWSFBattleDebugLayerFlags LayerFlag) const;

	UFUNCTION(BlueprintPure, Category = "WSF|Battle|Debug")
	uint8 GetActiveDebugLayerMask() const { return ActiveDebugLayerMask; }

public:
	/** 结算界面点击再来一局时触发。 */
	FOnWSFRequestRestartScenario OnRequestRestartScenario;

	/** 场景启动时绑定，结束时解除。未绑定的宿主仍可直接向战局提交行军。 */
	FWSFSubmitScenarioMarch OnSubmitScenarioMarch;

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
	UPROPERTY(EditDefaultsOnly, Category = "WSF|Battle|Control")
	bool bDeploymentMarchEnabled = false;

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

	/** 右键超过拖动阈值后清除候选，即使拖回原位也不在松手时补发军令。 */
	TOptional<FVector2D> PendingMarchClick;
	bool IsMarchClick() const;
	float DragReferencePlaneZ = 0.0f;
	FVector DragAnchor = FVector::ZeroVector;
};

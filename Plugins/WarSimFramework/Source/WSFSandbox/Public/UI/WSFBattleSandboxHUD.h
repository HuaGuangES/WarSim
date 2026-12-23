// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Camera/WSFBattlePlayerController.h"
#include "GameFramework/HUD.h"
#include "WSFBattleSandboxHUD.generated.h"

/**
 * @file WSFBattleSandboxHUD.h
 * @brief 战场调试界面的生命周期与画布绘制。
 */

class SWSFBattleTacticalOverlay;
class SWidget;
class FWSFBattleSimulation;

/**
 * 沙盒界面由投影到屏幕的战场标记和 Slate 操作面板组成。
 * 画布负责名牌、瞄准范围、风向盘、公告与调试层。
 * 世界销毁或控制器更换时解除旧绑定，避免多次响应重开请求。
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

	/** 查询抽屉是否展开，供其他画布元素避让。 */
	bool IsSandboxDrawerOpen() const;
#if WITH_DEV_AUTOMATION_TESTS
	TWeakPtr<SWidget> GetOverlayForTest() const { return ViewportWeakContainer; }
#endif

public:
	/** 玩家在结算界面请求重开时转交宿主处理。 */
	FOnWSFRequestRestartScenario OnRequestRestartScenario;

private:
	/** 控制器变化时重新绑定重开请求。 */
	void EnsureRestartDelegateForwarding(AWSFBattlePlayerController* BattlePC);

	/** 解除当前控制器上的重开委托。 */
	void UnbindRestartDelegateForwarding();

	/** 根据本局表现反馈绘制环境压暗效果。 */
	void DrawEnvironmentDimmingVignette(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);

	/** 显示己方部署范围与选中军团标记。 */
	void DrawPreBattleAndSelectionRings(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);

	/** 按照当前瞄准技能的首个有效判定绘制范围。 */
	void DrawSkillAimingGroundReticle(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);

	/** 绘制军团的生命与士气状态。 */
	void DrawFloatingSquadPlates(const FWSFBattleSimulation& Simulation, const AWSFBattlePlayerController* BattlePC);

	/** 按玩家视野筛选并绘制武将名牌。 */
	void DrawHeroCommanderPlates(const FWSFBattleSimulation& Simulation, float InterpAlpha);

	/** 将世界风向转换到镜头坐标。 */
	void DrawTopRightWindCompass(const FWSFBattleSimulation& Simulation);

	/** 按剩余显示时间淡出本局公告。 */
	void DrawCenterDramaticBanner(const FWSFBattleSimulation& Simulation);

	/** 分段采样地表高度，避免标记被起伏地形截断。 */
	void DrawTerrainCircle3D(
		const FWSFBattleSimulation& Simulation,
		FVector2f Center2D,
		float Radius,
		const FLinearColor& LineColor,
		float Thickness,
		int32 NumSegments = 36);

	/** 将世界坐标投影到当前玩家的画布。 */
	bool ProjectWorldToHud(const FVector& WorldLocation, FVector2D& OutScreenPos) const;
	void DrawCanvasSlateText(
		const FText& TextToDraw,
		const FVector2D& ScreenPos,
		int32 FontSize,
		const FLinearColor& TextColor,
		bool bBold = true,
		bool bCenterHorizontally = false);

private:
	/** 由 HUD 持有的操作面板。 */
	TSharedPtr<SWSFBattleTacticalOverlay> TacticalOverlayWidget;

	/** 用于从视口准确移除当前面板的弱引用容器。 */
	TSharedPtr<SWidget> ViewportWeakContainer;

	/** 只在原世界实际挂载的视口拆除，避免多 PIE 和切图期间访问其他视口。 */
	TWeakObjectPtr<class UGameViewportClient> OverlayViewport;

	/** 当前转发重开请求的控制器。 */
	TWeakObjectPtr<AWSFBattlePlayerController> BoundBattlePC;

	/** 用于成对移除重开绑定的委托句柄。 */
	FDelegateHandle BoundRestartDelegateHandle;

	/** 界面动画累计时间（秒），不参与战局结算。 */
	float HudAnimTimeSeconds = 0.0f;
};

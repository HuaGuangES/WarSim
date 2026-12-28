// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Framework/SlateDelegates.h"
#include "WSFBattleOrders.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

/**
 * @file SWSFBattleTacticalOverlay.h
 * @brief 战术指挥面板、结算战报与调试抽屉。
 */

class AWSFBattleCrowdRendererActor;
class AWSFBattlePlayerController;
class AWSFBattleSandboxHUD;
class AWSFBattleScenario;
class SHorizontalBox;
class SScrollBox;
class SVerticalBox;
class UWSFBattleScenarioAsset;
class UWSFBattleWorldSubsystem;
enum class EWSFBattleDebugLayerFlags : uint8;
struct FWSFSquadSpawnSnapshot;

/**
 * 战术操作面板与可折叠调试抽屉，状态从所属世界的战局读取。
 * 空白区域允许输入穿透，保留地面点选与镜头拖动。
 */
class SWSFBattleTacticalOverlay : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFBattleTacticalOverlay) {}
		SLATE_ARGUMENT(TWeakObjectPtr<AWSFBattleSandboxHUD>, OwningHUD)
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	virtual void Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime) override;

	/** 查询调试抽屉的展开状态。 */
	bool IsSandboxDrawerExpanded() const { return bSandboxDrawerExpanded; }

private:
#if WITH_DEV_AUTOMATION_TESTS
	friend struct FWSFSandboxTestScene;
	friend class FWSFSandboxCommandsTest;
#endif

	/** 结算后的沙盒只保留观察与重开。直接调用回调时同样检查会话阶段。 */
	UWSFBattleWorldSubsystem* GetEditableSubsystem() const;
	bool CanEditBattle() const { return GetEditableSubsystem() != nullptr; }

	/** 仅军令、开战与变阵使用。返回空指针时拒绝提交，成功且无场景时才允许直调独立战局。 */
	UWSFBattleWorldSubsystem* ResolveCommandTarget(AWSFBattleScenario*& OutScenario) const;

	// 各区域独立构建，战局阶段决定显示内容。
	TSharedRef<SWidget> BuildTopStatusStrip();
	TSharedRef<SWidget> BuildBottomCommanderDeck();
	TSharedRef<SWidget> BuildPreBattleDeck();
	TSharedRef<SWidget> BuildCombatDeck();
	TSharedRef<SWidget> BuildSettlementPanel();
	TSharedRef<SWidget> BuildRightSandboxDrawer();

	/** 各区只构建控件。编组弱绑定当前模式，时辰、天气和规则按值保存操作参数。 */
	TSharedRef<SWidget> BuildRosterControls();
	TSharedRef<SWidget> BuildTimeOfDayButtons();
	TSharedRef<SWidget> BuildWeatherRow(const TCHAR* First, int32 FirstPreset, const TCHAR* Second, int32 SecondPreset);
	TSharedRef<SWidget> MakeRuleStepper(const TCHAR* Title, const TAttribute<FText>& ValueAttr,
		FOnClicked MinusAction, FOnClicked PlusAction);

	/** 阶段、技能槽位或类别权限变化时重新生成技能按钮。 */
	void RefreshDynamicSkillButtonsIfNeeded();

	/** 按句柄和槽位读取最新名称与冷却，热改显示文本不需要重建按钮。 */
	FText GetSkillLabel(FWSFHeroId HeroId, int32 SlotIndex, bool bPreBattle) const;
	FSlateColor GetSkillButtonTint(FWSFHeroId HeroId, int32 SlotIndex, bool bPreBattle) const;

	// 通过弱引用定位当前世界与玩家控制器。
	UWSFBattleWorldSubsystem* GetBattleSubsystem() const;
	AWSFBattlePlayerController* GetBattlePlayerController() const;

	// 顶部状态栏随战局实时更新。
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

	// 布阵、交战和结算操作区互斥显示。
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

	/** 按胜方和终局原因生成标题。 */
	FText GetSettlementHeadlineText() const;
	FSlateColor GetSettlementHeadlineColor() const;

	/** 按双方统计士兵去向与溃散军团数。 */
	FText GetSettlementDetailsText() const;

	/** 每个逻辑步仅检查军团统计。结算时一次性整理双方明细，不在绘制时反复拼接文本。 */
	void ObserveBattleStep();
	uint64 ReportSession = 0;
	bool bRecordedLoss = false;
	bool bRecordedRout = false;
	bool bRecordedPursuit = false;
	FString Milestones;
	FText LeftReport;
	FText RightReport;
	FText EventReport;
	TSharedPtr<SScrollBox> ReportScroll;

	// 调节器显示当前战局实例的规则值。
	FText GetFireBoostRuleValueText() const;
	FText GetHighGroundRuleValueText(bool bRange) const;
	FText GetBraceRuleValueText() const;

	// 玩家操作统一转发给控制器或世界子系统。
	FReply OnClickTogglePause();
	FReply OnClickTimeScale(float TargetScale);
	FReply OnClickBulletTimeToggle();
	FReply OnClickSetFormation(EWSFFormationType FormationType);
	FReply OnClickStartCombat();
	FReply OnClickMacroCommand(EWSFMacroCommandType CommandType);
	FReply OnClickHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex);
	FReply OnClickRestartScenario();

	// 只读调试层可在结算后查看，修改战局前必须重新校验阶段。
	FReply OnClickToggleSandboxDrawer();
	FReply OnClickToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag);
	FReply OnClickSandboxTimeOfDay(float NewTimeOfDayNormalized);
	FReply OnClickSandboxWeatherPreset(int32 PresetIndex);
	FReply OnClickSandboxBreachDamFlood();
	FReply OnClickSandboxCenterFire();
	void RefreshReinforcementsIfNeeded();
	FReply OnClickSandboxSpawnReinforcement(FWSFSquadSpawnSnapshot Snapshot, uint64 Session);
	bool DeployReserve(const FWSFSquadSpawnSnapshot& Snapshot, uint64 Session,
		const UWSFBattleScenarioAsset& Preset, AWSFBattleCrowdRendererActor* Crowd);
	FReply OnClickAdjustFireSpreadBoost(float Delta);
	FReply OnClickAdjustHighGroundBonus(float Delta, bool bRange);
	FReply OnClickAdjustBraceResistance(float Delta);

	/** 统一按钮样式，默认仅在战局可编辑时启用。 */
	TSharedRef<SWidget> MakeStyledActionButton(
		const TAttribute<FText>& LabelAttr,
		FOnClicked OnClickedDelegate,
		const TAttribute<FSlateColor>& BackgroundTintAttr,
		const FVector2D& MinSize = FVector2D(88.0f, 32.0f),
		int32 FontSize = 11,
		bool bRequiresEdit = true);

private:
	/** 不延长所属 HUD 的生命周期。 */
	TWeakObjectPtr<AWSFBattleSandboxHUD> OwningHUD;

	/** 布阵时可用的技能按钮容器。 */
	TSharedPtr<SHorizontalBox> PreBattleSkillsContainer;

	/** 正式交战时可用的技能按钮容器。 */
	TSharedPtr<SHorizontalBox> CombatSkillsContainer;

	/** 仅战局切换时收集剧本和摆放，按钮只捕获值快照，旧局的点击由会话版本拒绝。 */
	TSharedPtr<SVerticalBox> Reinforcements;
	uint64 ReinforcementSession = 0;

	/** 抽屉展开状态独立于调试层开关。 */
	bool bSandboxDrawerExpanded = true;

	/** 缓存上次构建时的技能顺序与阶段权限。 */
	uint64 CachedSkillListSignature = 0;

	/** 上次生成按钮时的战局阶段。 */
	EWSFBattlePhase CachedSkillPhase = EWSFBattlePhase::None;
};

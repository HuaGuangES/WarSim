// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Engine/World.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Styling/CoreStyle.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "WSFBattleWorldSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFBattleTacticalOverlay.cpp
 * @brief 统一管理控件树、弱引用和刷新时机。子面板共享同一 HUD、战局时钟与编辑权限。
 */

void SWSFBattleTacticalOverlay::Construct(const FArguments& InArgs)
{
	OwningHUD = InArgs._OwningHUD;
	SetCanTick(true);
	if (auto* Sub = GetBattleSubsystem())
	{
		// 弱绑定不延长控件寿命。固定步通知覆盖暂停单步和加速时同一渲染帧内的多次变化。
		Sub->OnBattleStep.AddSP(this, &SWSFBattleTacticalOverlay::ObserveBattleStep);
	}

	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(EVisibility::SelfHitTestInvisible)

		// 顶部状态栏。
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.Padding(12.0f, 8.0f, 12.0f, 0.0f)
		[
			BuildTopStatusStrip()
		]

		// 右侧调试抽屉，可单独折叠。
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 60.0f, 12.0f, 116.0f)
		[
			BuildRightSandboxDrawer()
		]

		// 结算时显示战报与重开按钮。
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			BuildSettlementPanel()
		]

		// 底部操作区按阶段切换。
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Bottom)
		.Padding(16.0f, 0.0f, 16.0f, 14.0f)
		[
			BuildBottomCommanderDeck()
		]
	];
}

void SWSFBattleTacticalOverlay::Tick(const FGeometry& AllottedGeometry, const double InCurrentTime, const float InDeltaTime)
{
	SCompoundWidget::Tick(AllottedGeometry, InCurrentTime, InDeltaTime);
	RefreshDynamicSkillButtonsIfNeeded();
	RefreshReinforcementsIfNeeded();
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::MakeStyledActionButton(
	const TAttribute<FText>& LabelAttr,
	FOnClicked OnClickedDelegate,
	const TAttribute<FSlateColor>& BackgroundTintAttr,
	const FVector2D& MinSize,
	int32 FontSize,
	bool bRequiresEdit)
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	return SNew(SBox)
		.MinDesiredWidth(MinSize.X)
		.MinDesiredHeight(MinSize.Y)
		[
			SNew(SButton)
			.IsEnabled(bRequiresEdit
				? TAttribute<bool>::CreateSP(this, &SWSFBattleTacticalOverlay::CanEditBattle)
				: TAttribute<bool>(true))
			.ButtonStyle(&FCoreStyle::Get().GetWidgetStyle<FButtonStyle>("Button"))
			.ButtonColorAndOpacity(BackgroundTintAttr)
			.ContentPadding(FMargin(8.0f, 4.0f))
			.HAlign(HAlign_Center)
			.VAlign(VAlign_Center)
			.OnClicked(OnClickedDelegate)
			[
				SNew(SBorder)
				.Padding(FMargin(2.0f, 1.0f))
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f))
				[
					SNew(STextBlock)
					.Text(LabelAttr)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", FontSize))
					.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
					.ShadowOffset(FVector2D(1.0f, 1.0f))
					.ShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f))
					.Justification(ETextJustify::Center)
				]
			]
		];
}

UWSFBattleWorldSubsystem* SWSFBattleTacticalOverlay::GetBattleSubsystem() const
{
	if (!OwningHUD.IsValid())
	{
		return nullptr;
	}
	UWorld* CurrentWorld = OwningHUD->GetWorld();
	return CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
}

AWSFBattlePlayerController* SWSFBattleTacticalOverlay::GetBattlePlayerController() const
{
	return OwningHUD.IsValid() ? Cast<AWSFBattlePlayerController>(OwningHUD->GetOwningPlayerController()) : nullptr;
}

UWSFBattleWorldSubsystem* SWSFBattleTacticalOverlay::GetEditableSubsystem() const
{
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return nullptr;
	}
	const EWSFBattlePhase Phase = Sub->GetSimulation().GetPhase();
	return Phase == EWSFBattlePhase::None || Phase == EWSFBattlePhase::Settlement ? nullptr : Sub;
}

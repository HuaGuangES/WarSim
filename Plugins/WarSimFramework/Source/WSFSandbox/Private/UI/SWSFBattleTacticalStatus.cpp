// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Styling/CoreStyle.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFBattleTacticalStatus.cpp
 * @brief 顶栏展示阶段、兵力、天气与时钟。刷新只求值 Slate 属性，无需按帧重建按钮。
 */

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildTopStatusStrip()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	// 速度按钮的显示、点击倍率和选中态取同一参数，避免修改档位后只改到一处。
	const auto MakeSpeedButton = [this](int32 Speed)
	{
		const float Scale = static_cast<float>(Speed);
		return MakeStyledActionButton(
			FText::FromString(FString::Printf(TEXT("%dx"), Speed)),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickTimeScale, Scale),
			TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetTimeScaleButtonTint, Scale),
			FVector2D(40.0f, 28.0f), 10);
	};

	return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
		.Padding(FMargin(14.0f, 7.0f))
		[
			SNew(SHorizontalBox)

			// 显示当前阶段及本阶段剩余时间。
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0.0f, 0.0f, 18.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 10.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(this, &SWSFBattleTacticalOverlay::GetPhaseTitleText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))
					.ColorAndOpacity(WSFSandboxUIColors::TextGold)
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					SNew(STextBlock)
					.Text(this, &SWSFBattleTacticalOverlay::GetCountdownText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 15))
					.ColorAndOpacity(this, &SWSFBattleTacticalOverlay::GetCountdownColor)
				]
			]

			// 两侧人数与兵力条使用相同统计方式。
			+ SHorizontalBox::Slot()
			.FillWidth(1.0f)
			.VAlign(VAlign_Center)
			.Padding(12.0f, 0.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(0.0f, 0.0f, 8.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(this, &SWSFBattleTacticalOverlay::GetLeftTroopCountText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
					.ColorAndOpacity(FLinearColor(0.38f, 0.75f, 1.0f, 1.0f))
				]
				+ SHorizontalBox::Slot()
				.FillWidth(1.0f)
				.VAlign(VAlign_Center)
				[
					SNew(SBox)
					.HeightOverride(14.0f)
					[
						SNew(SBorder)
						.BorderImage(WhiteBrush)
						.BorderBackgroundColor(WSFSandboxUIColors::RightVermilionBg)
						.Padding(1.0f)
						[
							SNew(SProgressBar)
							.Percent(this, &SWSFBattleTacticalOverlay::GetLeftTroopBalanceRatio)
							.FillColorAndOpacity(WSFSandboxUIColors::LeftAzureFill)
							.BackgroundImage(WhiteBrush)
							.FillImage(WhiteBrush)
						]
					]
				]
				+ SHorizontalBox::Slot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(8.0f, 0.0f, 0.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(this, &SWSFBattleTacticalOverlay::GetRightTroopCountText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 12))
					.ColorAndOpacity(FLinearColor(1.0f, 0.42f, 0.34f, 1.0f))
				]
			]

			// 当前时刻、天气与风场。
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(14.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetEnvironmentSummaryText)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
				.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
			]

			// 暂停、战术慢放与玩家倍率分别保存，退出瞄准后恢复原有速度。
			+ SHorizontalBox::Slot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("暂停")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickTogglePause),
						TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetPauseButtonTint),
						FVector2D(52.0f, 28.0f), 10)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetBulletTimeButtonText),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickBulletTimeToggle),
						TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetBulletTimeButtonTint),
						FVector2D(94.0f, 28.0f), 10)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeSpeedButton(1) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeSpeedButton(2) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeSpeedButton(4) ]
			]
		];
}

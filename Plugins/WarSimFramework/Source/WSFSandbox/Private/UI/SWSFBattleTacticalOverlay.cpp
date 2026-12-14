// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Styling/CoreStyle.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "WSFBattleWorldSubsystem.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSpacer.h"
#include "Widgets/Notifications/SProgressBar.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFSandboxUIColors
{
	static const FLinearColor PanelBgDark(0.025f, 0.032f, 0.048f, 0.86f);
	static const FLinearColor PanelHeaderGold(0.160f, 0.125f, 0.065f, 0.94f);
	static const FLinearColor BtnIdleSlate(0.085f, 0.105f, 0.145f, 0.92f);
	static const FLinearColor BtnActiveGold(0.720f, 0.510f, 0.120f, 0.98f);
	static const FLinearColor BtnDebugActiveEmeraldGold(0.180f, 0.580f, 0.300f, 0.98f);
	static const FLinearColor BtnWarDrumCrimson(0.620f, 0.140f, 0.095f, 0.98f);
	static const FLinearColor BtnStratagemAzure(0.105f, 0.340f, 0.650f, 0.95f);
	static const FLinearColor BtnSkillReady(0.145f, 0.285f, 0.480f, 0.95f);
	static const FLinearColor BtnSkillCooldown(0.055f, 0.062f, 0.075f, 0.78f);
	static const FLinearColor TextParchment(0.95f, 0.92f, 0.84f, 1.0f);
	static const FLinearColor TextGold(1.00f, 0.82f, 0.32f, 1.0f);
	static const FLinearColor TextMuted(0.68f, 0.72f, 0.78f, 1.0f);
	static const FLinearColor LeftAzureFill(0.16f, 0.56f, 0.98f, 1.0f);
	static const FLinearColor RightVermilionBg(0.78f, 0.18f, 0.14f, 0.88f);
}

void SWSFBattleTacticalOverlay::Construct(const FArguments& InArgs)
{
	OwningHUD = InArgs._OwningHUD;
	SetCanTick(true);

	ChildSlot
	[
		SNew(SOverlay)
		.Visibility(EVisibility::SelfHitTestInvisible)

		// 1. Top Status Strip
		+ SOverlay::Slot()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Top)
		.Padding(12.0f, 8.0f, 12.0f, 0.0f)
		[
			BuildTopStatusStrip()
		]

		// 2. Right Collapsible Playtest Sandbox Drawer
		+ SOverlay::Slot()
		.HAlign(HAlign_Right)
		.VAlign(VAlign_Center)
		.Padding(0.0f, 60.0f, 12.0f, 116.0f)
		[
			BuildRightSandboxDrawer()
		]

		// 3. Center Settlement Modal Card (shown only in Settlement phase)
		+ SOverlay::Slot()
		.HAlign(HAlign_Center)
		.VAlign(VAlign_Center)
		[
			BuildSettlementPanel()
		]

		// 4. Bottom Commander Deck (PreBattleDeployment vs CombatActive)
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
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::MakeStyledActionButton(
	const TAttribute<FText>& LabelAttr,
	FOnClicked OnClickedDelegate,
	const TAttribute<FSlateColor>& BackgroundTintAttr,
	const FVector2D& MinSize,
	int32 FontSize)
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	return SNew(SBox)
		.MinDesiredWidth(MinSize.X)
		.MinDesiredHeight(MinSize.Y)
		[
			SNew(SButton)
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

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildTopStatusStrip()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	return SNew(SBorder)
		.Visibility(EVisibility::Visible)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
		.Padding(FMargin(14.0f, 7.0f))
		[
			SNew(SHorizontalBox)

			// Phase & 90s Countdown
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

			// Left vs Right Total Troops Tug-of-War Bar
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

			// Time-of-Day + Weather/Wind Readout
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

			// Speed Controls: 暂停 | 子弹时间 | 1x | 2x | 4x (正交暂停 + 无级浮点倍速)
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
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetPauseButtonTint)),
						FVector2D(52.0f, 28.0f), 10)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetBulletTimeButtonText)),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickBulletTimeToggle),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetBulletTimeButtonTint)),
						FVector2D(94.0f, 28.0f), 10)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("1x")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickTimeScale, 1.0f),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetTimeScaleButtonTint, 1.0f)),
						FVector2D(40.0f, 28.0f), 10)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("2x")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickTimeScale, 2.0f),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetTimeScaleButtonTint, 2.0f)),
						FVector2D(40.0f, 28.0f), 10)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("4x")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickTimeScale, 4.0f),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetTimeScaleButtonTint, 4.0f)),
						FVector2D(40.0f, 28.0f), 10)
				]
			]
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildBottomCommanderDeck()
{
	return SNew(SVerticalBox)
		.Visibility(EVisibility::SelfHitTestInvisible)

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildPreBattleDeck()
		]

		+ SVerticalBox::Slot()
		.AutoHeight()
		[
			BuildCombatDeck()
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildPreBattleDeck()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	return SNew(SBorder)
		.Visibility(this, &SWSFBattleTacticalOverlay::GetPreBattleDeckVisibility)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
		.Padding(FMargin(16.0f, 10.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 6.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetSelectedSquadLabel)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
				.ColorAndOpacity(WSFSandboxUIColors::TextGold)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)

				// Formation Preset Buttons
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 4.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("严整方阵")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSetFormation, EWSFFormationType::CloseLine),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetFormationButtonTint, EWSFFormationType::CloseLine)),
						FVector2D(92.0f, 36.0f), 11)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("锋矢冲阵")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSetFormation, EWSFFormationType::ChargeWedge),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetFormationButtonTint, EWSFFormationType::ChargeWedge)),
						FVector2D(92.0f, 36.0f), 11)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f, 14.0f, 0.0f)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("散开疏阵")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSetFormation, EWSFFormationType::LooseSkirmish),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetFormationButtonTint, EWSFFormationType::LooseSkirmish)),
						FVector2D(92.0f, 36.0f), 11)
				]

				// Pre-Battle Advisor Stratagems (军师技)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f, 16.0f, 0.0f)
				[
					SAssignNew(PreBattleSkillsContainer, SHorizontalBox)
				]

				// Large 【擂鼓开战】 Start Battle Button
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					MakeStyledActionButton(
						FText::FromString(TEXT("【擂鼓开战】")),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickStartCombat),
						FSlateColor(WSFSandboxUIColors::BtnWarDrumCrimson),
						FVector2D(156.0f, 42.0f), 13)
				]
			]
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildCombatDeck()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	auto MakeDrumBtn = [this](const TCHAR* Title, EWSFMacroCommandType CmdType) -> TSharedRef<SWidget>
	{
		return MakeStyledActionButton(
			FText::FromString(Title),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickMacroCommand, CmdType),
			TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetMacroCommandButtonTint, CmdType)),
			FVector2D(92.0f, 36.0f), 11);
	};

	return SNew(SBorder)
		.Visibility(this, &SWSFBattleTacticalOverlay::GetCombatDeckVisibility)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
		.Padding(FMargin(16.0f, 10.0f))
		[
			SNew(SVerticalBox)

			// Row 1: Drum Cooldown + 6 Macro Drum Commands
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0.0f, 0.0f, 0.0f, 8.0f)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 12.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(this, &SWSFBattleTacticalOverlay::GetDrumCooldownText)
					.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
					.ColorAndOpacity(WSFSandboxUIColors::TextGold)
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("驻定死守"), EWSFMacroCommandType::HoldAndBrace) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("全军推进"), EWSFMacroCommandType::AdvanceAndEngage) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("击鼓猛进"), EWSFMacroCommandType::AllOutCharge) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("两翼迂回"), EWSFMacroCommandType::FlankManeuver) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("武将出击"), EWSFMacroCommandType::HeroSoloAssault) ]
				+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f) [ MakeDrumBtn(TEXT("鸣金收兵"), EWSFMacroCommandType::SoundRetreat) ]
			]

			// Row 2: Player Hero Active Skills (武将决胜技 -> enters 0.1x Tactical Bullet-Time aiming)
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("武将决胜技 (点击进入0.1x子弹时间瞄准):")))
					.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
					.ColorAndOpacity(WSFSandboxUIColors::TextMuted)
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SAssignNew(CombatSkillsContainer, SHorizontalBox)
				]
			]
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildSettlementPanel()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	return SNew(SBorder)
		.Visibility(this, &SWSFBattleTacticalOverlay::GetSettlementVisibility)
		.BorderImage(WhiteBrush)
		.BorderBackgroundColor(FLinearColor(0.020f, 0.024f, 0.036f, 0.94f))
		.Padding(FMargin(32.0f, 24.0f))
		[
			SNew(SVerticalBox)

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(0.0f, 0.0f, 0.0f, 12.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetSettlementHeadlineText)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 22))
				.ColorAndOpacity(this, &SWSFBattleTacticalOverlay::GetSettlementHeadlineColor)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			.Padding(0.0f, 0.0f, 0.0f, 20.0f)
			[
				SNew(STextBlock)
				.Text(this, &SWSFBattleTacticalOverlay::GetSettlementDetailsText)
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 12))
				.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
				.Justification(ETextJustify::Center)
			]

			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				MakeStyledActionButton(
					FText::FromString(TEXT("【再来一局】")),
					FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickRestartScenario),
					FSlateColor(WSFSandboxUIColors::BtnWarDrumCrimson),
					FVector2D(168.0f, 42.0f), 13)
			]
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildRightSandboxDrawer()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	auto MakeSectionHeader = [](const TCHAR* HeaderText) -> TSharedRef<SWidget>
	{
		return SNew(STextBlock)
			.Text(FText::FromString(HeaderText))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.ColorAndOpacity(WSFSandboxUIColors::TextGold);
	};

	auto MakeDebugToggleRow = [this](const TCHAR* Label, EWSFBattleDebugLayerFlags LayerFlag) -> TSharedRef<SWidget>
	{
		return MakeStyledActionButton(
			FText::FromString(Label),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickToggleDebugLayer, LayerFlag),
			TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetDebugLayerButtonTint, LayerFlag)),
			FVector2D(258.0f, 25.0f),
			10);
	};

	auto MakeStepperRow = [this](
		const TCHAR* Title,
		const TAttribute<FText>& ValueAttr,
		FOnClicked MinusAction,
		FOnClicked PlusAction) -> TSharedRef<SWidget>
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1.0f).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text(FText::FromString(Title))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
				.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f)
			[
				SNew(STextBlock)
				.Text(ValueAttr)
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
				.ColorAndOpacity(WSFSandboxUIColors::TextGold)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				MakeStyledActionButton(FText::FromString(TEXT("-")), MinusAction, FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(28.0f, 24.0f), 11)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(2.0f, 0.0f)
			[
				MakeStyledActionButton(FText::FromString(TEXT("+")), PlusAction, FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(28.0f, 24.0f), 11)
			];
	};

	return SNew(SBox)
		.WidthOverride(288.0f)
		.MaxDesiredHeight(620.0f)
		[
			SNew(SVerticalBox)
			.Visibility(EVisibility::Visible)

			// Drawer Toggle Header
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeStyledActionButton(
					TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetSandboxDrawerToggleLabel)),
					FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickToggleSandboxDrawer),
					FSlateColor(WSFSandboxUIColors::PanelHeaderGold),
					FVector2D(288.0f, 32.0f), 11)
			]

			// Collapsible Sandbox Body
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SBorder)
				.Visibility(this, &SWSFBattleTacticalOverlay::GetSandboxDrawerBodyVisibility)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
				.Padding(FMargin(10.0f, 8.0f))
				[
					SNew(SScrollBox)

					// 0. Live Tactical Visual Telemetry Layers (F1~F5)
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("【透视调试层 (F1~F5)】")) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F1] 碰撞与驻定质量"), EWSFBattleDebugLayerFlags::F1_CollisionAndMass) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F2] 阵型槽位牵引"), EWSFBattleDebugLayerFlags::F2_FormationAndSlots) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F3] 2.5D流场与斜坡"), EWSFBattleDebugLayerFlags::F3_FlowFieldAndCliffs) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F4] 双轨弹道与索敌"), EWSFBattleDebugLayerFlags::F4_BallisticsAndSight) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f, 0.0f, 8.0f) [ MakeDebugToggleRow(TEXT("[F5] 夜战火光视野圈"), EWSFBattleDebugLayerFlags::F5_NightIllumination) ]

					// 1. Time of Day (连续归一化天时快捷预设)
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("时辰光影 (连续天时 / 火光即视野)")) ]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(0.95f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("破晓")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay, WSFTimeOfDayNormalized::Dawn),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(54.0f, 26.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(0.95f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("白昼")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay, WSFTimeOfDayNormalized::Noon),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(54.0f, 26.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(0.95f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("黄昏")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay, WSFTimeOfDayNormalized::Dusk),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(54.0f, 26.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(1.15f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("子夜夜战")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay, WSFTimeOfDayNormalized::Midnight),
								FSlateColor(WSFSandboxUIColors::BtnStratagemAzure), FVector2D(76.0f, 26.0f), 10)
						]
					]

					// 2. Weather & Wind
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("天象与风向反应")) ]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 3.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("晴朗东风")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset, 0),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 26.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("狂风助火")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset, 1),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 26.0f), 10)
						]
					]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("暴雨灭火化泥")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset, 2),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 26.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("严寒冰封河道")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset, 3),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 26.0f), 10)
						]
					]

					// 3. Instant Battlefield Actions
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("即时战场改造与援军")) ]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 3.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("决堤水淹")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxBreachDamFlood),
								FSlateColor(WSFSandboxUIColors::BtnStratagemAzure), FVector2D(120.0f, 28.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("中路纵火")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxCenterFire),
								FSlateColor(WSFSandboxUIColors::BtnWarDrumCrimson), FVector2D(120.0f, 28.0f), 10)
						]
					]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("+援军长枪")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement, false),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 28.0f), 10)
						]
						+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f)
						[
							MakeStyledActionButton(
								FText::FromString(TEXT("+援军重骑")),
								FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement, true),
								FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 28.0f), 10)
						]
					]

					// 4. Live RuleConfig Steppers
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("UWSFBattleRuleConfig 实时热调")) ]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeStepperRow(
							TEXT("顺风火势"),
							TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetFireBoostRuleValueText)),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost, -0.25f),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost, 0.25f))
					]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeStepperRow(
							TEXT("高地加成"),
							TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetHighGroundRuleValueText)),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, -0.05f),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, 0.05f))
					]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeStepperRow(
							TEXT("驻定抗冲"),
							TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetBraceRuleValueText)),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance, -0.15f),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance, 0.15f))
					]
				]
			]
		];
}

void SWSFBattleTacticalOverlay::RefreshDynamicSkillButtonsIfNeeded()
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const EWSFBattlePhase Phase = Sim.GetPhase();
	const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();

	uint64 Signature = static_cast<uint64>(Phase) * 1099511628211ULL;
	for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
	{
		if (Hero.FactionId == LeftFaction)
		{
			Signature ^= static_cast<uint64>(Hero.HeroId.Value + 131) * 1469598103934665603ULL;
			Signature ^= static_cast<uint64>(GetTypeHash(Hero.HeroRowName)) * 1099511628211ULL;
			Signature ^= static_cast<uint64>(Hero.Skills.Num() + 17) * 16777619ULL;
			for (const TObjectPtr<UWSFSkillDataAsset>& SkillPtr : Hero.Skills)
			{
				Signature ^= static_cast<uint64>(PointerHash(SkillPtr.Get())) * 2654435761ULL;
			}
		}
	}

	if (Signature == CachedSkillListSignature && Phase == CachedSkillPhase)
	{
		return;
	}

	CachedSkillListSignature = Signature;
	CachedSkillPhase = Phase;

	const UWSFBattleRuleConfig* RuleConfig = Sim.GetRuleConfig();

	if (PreBattleSkillsContainer.IsValid())
	{
		PreBattleSkillsContainer->ClearChildren();
		for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
		{
			if (Hero.FactionId != LeftFaction)
			{
				continue;
			}

			for (int32 SlotIdx = 0; SlotIdx < Hero.Skills.Num(); ++SlotIdx)
			{
				const UWSFSkillDataAsset* Skill = Hero.Skills[SlotIdx];
				if (!Skill)
				{
					continue;
				}

				bool bAllowedPreBattle = false;
				if (RuleConfig && !RuleConfig->PreBattleAllowedSkillCategories.IsEmpty() && Skill->SkillCategoryTag.IsValid())
				{
					bAllowedPreBattle = RuleConfig->IsSkillCategoryAllowedInPhase(EWSFBattlePhase::PreBattleDeployment, Skill->SkillCategoryTag);
				}
				else if (Skill->SkillCategoryTag.MatchesTag(WSFTags::Skill::Category::AdvisorStratagem)
					|| (!Skill->AllowedPhaseTags.IsEmpty() && Skill->IsAllowedInPhase(WSFTags::Phase::PreBattle)))
				{
					bAllowedPreBattle = true;
				}
				else
				{
					const FString CatStr = Skill->SkillCategoryTag.ToString();
					bAllowedPreBattle = CatStr.Contains(TEXT("Advisor"), ESearchCase::IgnoreCase)
						|| CatStr.Contains(TEXT("Stratagem"), ESearchCase::IgnoreCase)
						|| CatStr.Contains(TEXT("PreBattle"), ESearchCase::IgnoreCase)
						|| Skill->AllowedPhaseTags.ToString().Contains(TEXT("PreBattle"), ESearchCase::IgnoreCase);
				}

				if (!bAllowedPreBattle)
				{
					continue;
				}

				const FWSFHeroId CapturedHeroId = Hero.HeroId;
				const int32 CapturedSlot = SlotIdx;
				const FText HeroDisplay = Hero.DisplayName.IsEmpty() ? FText::FromName(Hero.HeroRowName) : Hero.DisplayName;
				const FText SkillDisplay = Skill->DisplayName.IsEmpty() ? FText::FromString(TEXT("军师奇策")) : Skill->DisplayName;

				PreBattleSkillsContainer->AddSlot()
				.AutoWidth()
				.Padding(3.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([HeroDisplay, SkillDisplay]()
						{
							return FText::Format(FText::FromString(TEXT("军师技·{0} ({1})")), SkillDisplay, HeroDisplay);
						})),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickHeroSkill, CapturedHeroId, CapturedSlot),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateLambda([this, CapturedHeroId, CapturedSlot]() -> FSlateColor
						{
							const AWSFBattlePlayerController* PC = GetBattlePlayerController();
							if (PC && PC->IsSkillAiming() && PC->GetAimingHeroId() == CapturedHeroId && PC->GetAimingSkillSlotIndex() == CapturedSlot)
							{
								return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
							}
							const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
							if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().CanCastHeroSkill(CapturedHeroId, CapturedSlot))
							{
								return FSlateColor(WSFSandboxUIColors::BtnStratagemAzure);
							}
							return FSlateColor(WSFSandboxUIColors::BtnSkillCooldown);
						})),
						FVector2D(138.0f, 36.0f), 10)
				];
			}
		}
	}

	if (CombatSkillsContainer.IsValid())
	{
		CombatSkillsContainer->ClearChildren();
		for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
		{
			if (Hero.FactionId != LeftFaction)
			{
				continue;
			}

			for (int32 SlotIdx = 0; SlotIdx < Hero.Skills.Num(); ++SlotIdx)
			{
				const UWSFSkillDataAsset* Skill = Hero.Skills[SlotIdx];
				if (!Skill)
				{
					continue;
				}

				if (RuleConfig && !RuleConfig->CombatAllowedSkillCategories.IsEmpty() && Skill->SkillCategoryTag.IsValid())
				{
					if (!RuleConfig->IsSkillCategoryAllowedInPhase(EWSFBattlePhase::CombatActive, Skill->SkillCategoryTag))
					{
						continue;
					}
				}

				const FWSFHeroId CapturedHeroId = Hero.HeroId;
				const int32 CapturedSlot = SlotIdx;
				const FText HeroDisplay = Hero.DisplayName.IsEmpty() ? FText::FromName(Hero.HeroRowName) : Hero.DisplayName;
				const FText SkillDisplay = Skill->DisplayName.IsEmpty() ? FText::FromString(TEXT("武将战法")) : Skill->DisplayName;

				CombatSkillsContainer->AddSlot()
				.AutoWidth()
				.Padding(3.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateLambda([this, CapturedHeroId, CapturedSlot, HeroDisplay, SkillDisplay]()
						{
							const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
							if (Sub && Sub->IsBattleActive())
							{
								for (const FWSFHeroBattleRuntime& LiveHero : Sub->GetSimulation().GetHeroes())
								{
									if (LiveHero.HeroId == CapturedHeroId && LiveHero.SkillCooldownRemaining.IsValidIndex(CapturedSlot))
									{
										const float Cd = LiveHero.SkillCooldownRemaining[CapturedSlot];
										if (Cd > 0.05f)
										{
											return FText::FromString(FString::Printf(TEXT("%s·%s (%.1fs)"),
												*HeroDisplay.ToString(), *SkillDisplay.ToString(), Cd));
										}
									}
								}
							}
							return FText::FromString(FString::Printf(TEXT("%s·【%s】"),
								*HeroDisplay.ToString(), *SkillDisplay.ToString()));
						})),
						FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickHeroSkill, CapturedHeroId, CapturedSlot),
						TAttribute<FSlateColor>::Create(TAttribute<FSlateColor>::FGetter::CreateLambda([this, CapturedHeroId, CapturedSlot]() -> FSlateColor
						{
							const AWSFBattlePlayerController* PC = GetBattlePlayerController();
							if (PC && PC->IsSkillAiming() && PC->GetAimingHeroId() == CapturedHeroId && PC->GetAimingSkillSlotIndex() == CapturedSlot)
							{
								return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
							}
							const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
							if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().CanCastHeroSkill(CapturedHeroId, CapturedSlot))
							{
								return FSlateColor(WSFSandboxUIColors::BtnSkillReady);
							}
							return FSlateColor(WSFSandboxUIColors::BtnSkillCooldown);
						})),
						FVector2D(142.0f, 34.0f), 10)
				];
			}
		}
	}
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

FText SWSFBattleTacticalOverlay::GetPhaseTitleText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("待机"));
	}

	switch (Sub->GetSimulation().GetPhase())
	{
	case EWSFBattlePhase::PreBattleDeployment: return FText::FromString(TEXT("【战前布阵】"));
	case EWSFBattlePhase::CombatActive:        return FText::FromString(TEXT("【两军交锋】"));
	case EWSFBattlePhase::Pursuit:             return FText::FromString(TEXT("【乘胜追击】"));
	case EWSFBattlePhase::Settlement:          return FText::FromString(TEXT("【战役结算】"));
	default:                                   return FText::FromString(TEXT("【战场筹备】"));
	}
}

FText SWSFBattleTacticalOverlay::GetCountdownText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("90.0s"));
	}

	const float Remaining = FMath::Max(0.0f, Sub->GetSimulation().GetRemainingCombatSeconds());
	return FText::FromString(FString::Printf(TEXT("%04.1fs"), Remaining));
}

FSlateColor SWSFBattleTacticalOverlay::GetCountdownColor() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().GetRemainingCombatSeconds() <= 15.0f)
	{
		return FSlateColor(FLinearColor(1.0f, 0.30f, 0.22f, 1.0f));
	}
	return FSlateColor(WSFSandboxUIColors::TextParchment);
}

FText SWSFBattleTacticalOverlay::GetLeftTroopCountText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("我军 0"));
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	return FText::FromString(FString::Printf(TEXT("我军 %d"), Sim.GetTotalAliveSoldiers(Sim.GetLeftFactionId())));
}

FText SWSFBattleTacticalOverlay::GetRightTroopCountText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("0 敌军"));
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	return FText::FromString(FString::Printf(TEXT("%d 敌军"), Sim.GetTotalAliveSoldiers(Sim.GetRightFactionId())));
}

TOptional<float> SWSFBattleTacticalOverlay::GetLeftTroopBalanceRatio() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return 0.5f;
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const int32 LeftAlive = Sim.GetTotalAliveSoldiers(Sim.GetLeftFactionId());
	const int32 RightAlive = Sim.GetTotalAliveSoldiers(Sim.GetRightFactionId());
	const int32 Total = LeftAlive + RightAlive;
	return (Total > 0) ? (static_cast<float>(LeftAlive) / static_cast<float>(Total)) : 0.5f;
}

FText SWSFBattleTacticalOverlay::GetEnvironmentSummaryText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::GetEmpty();
	}

	const FWSFBattleEnvironmentState& Env = Sub->GetSimulation().GetEnvironment();

	const TCHAR* TimeStr = TEXT("白昼");
	if (Env.IsNightBattle())
	{
		TimeStr = TEXT("子夜");
	}
	else if (Env.IsDawnWindow())
	{
		TimeStr = TEXT("破晓");
	}
	else if (Env.IsDuskWindow())
	{
		TimeStr = TEXT("黄昏");
	}

	const TCHAR* WeatherStr = TEXT("晴朗");
	if (Env.AmbientColdness >= 0.6f
		|| Env.WeatherTag.MatchesTag(WSFTags::Weather::FreezingSnow)
		|| Env.WeatherTag.ToString().Contains(TEXT("Freez"))
		|| Env.WeatherTag.ToString().Contains(TEXT("Snow")))
	{
		WeatherStr = TEXT("严寒冰封");
	}
	else if (Env.AmbientWetness >= 0.5f
		|| Env.WeatherTag.MatchesTag(WSFTags::Weather::HeavyRain)
		|| Env.WeatherTag.ToString().Contains(TEXT("Rain")))
	{
		WeatherStr = TEXT("暴雨泥泞");
	}
	else if (Env.WeatherTag.MatchesTag(WSFTags::Weather::DenseFog))
	{
		WeatherStr = TEXT("浓雾遮蔽");
	}
	else if (Env.WindStrength >= 0.75f || Env.WeatherTag.MatchesTag(WSFTags::Weather::EastGale))
	{
		WeatherStr = TEXT("烈风");
	}

	const int32 WindPct = FMath::RoundToInt(Env.WindStrength * 100.0f);
	return FText::FromString(FString::Printf(TEXT("天时:%s(%s) | 天象:%s | 风力:%d%%"), TimeStr, *Env.Format24HourClock(), WeatherStr, WindPct));
}

FText SWSFBattleTacticalOverlay::GetBulletTimeButtonText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const float BulletScale = Sub ? Sub->GetAimingBulletTimeScale() : 0.1f;
	return FText::FromString(FString::Printf(TEXT("%.2gx子弹时间"), BulletScale));
}

FSlateColor SWSFBattleTacticalOverlay::GetPauseButtonTint() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattlePaused())
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetBulletTimeButtonTint() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && !Sub->IsBattlePaused())
	{
		const float BulletScale = Sub->GetAimingBulletTimeScale();
		if (Sub->IsTacticalAimingSlowMo() || FMath::IsNearlyEqual(Sub->GetEffectiveBattleTimeScale(), BulletScale, 0.01f))
		{
			return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
		}
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetTimeScaleButtonTint(float TargetScale) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && !Sub->IsBattlePaused() && !Sub->IsTacticalAimingSlowMo()
		&& FMath::IsNearlyEqual(Sub->GetEffectiveBattleTimeScale(), TargetScale, 0.02f))
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

EVisibility SWSFBattleTacticalOverlay::GetPreBattleDeckVisibility() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		return EVisibility::Visible;
	}
	return EVisibility::Collapsed;
}

EVisibility SWSFBattleTacticalOverlay::GetCombatDeckVisibility() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive())
	{
		const EWSFBattlePhase Phase = Sub->GetSimulation().GetPhase();
		if (Phase == EWSFBattlePhase::CombatActive || Phase == EWSFBattlePhase::Pursuit)
		{
			return EVisibility::Visible;
		}
	}
	return EVisibility::Collapsed;
}

EVisibility SWSFBattleTacticalOverlay::GetSettlementVisibility() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && Sub->GetSimulation().GetPhase() == EWSFBattlePhase::Settlement)
	{
		return EVisibility::Visible;
	}
	return EVisibility::Collapsed;
}

EVisibility SWSFBattleTacticalOverlay::GetSandboxDrawerBodyVisibility() const
{
	return bSandboxDrawerExpanded ? EVisibility::Visible : EVisibility::Collapsed;
}

FText SWSFBattleTacticalOverlay::GetSandboxDrawerToggleLabel() const
{
	return bSandboxDrawerExpanded
		? FText::FromString(TEXT("【玩法打磨沙盒 Sandbox】 [收起 ▲]"))
		: FText::FromString(TEXT("【玩法打磨沙盒 Sandbox】 [展开 ▼]"));
}

FText SWSFBattleTacticalOverlay::GetSelectedSquadLabel() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (!Sub || !Sub->IsBattleActive() || !PC)
	{
		return FText::FromString(TEXT("左键点击我方部队选定阵型，点击左侧阵地调整站位"));
	}

	const FWSFSquadId SelId = PC->GetSelectedSquadId();
	for (const FWSFSquadRuntime& Squad : Sub->GetSimulation().GetSquads())
	{
		if (Squad.SquadId == SelId)
		{
			const FString NameStr = Squad.DisplayName.IsEmpty() ? Squad.TroopRowName.ToString() : Squad.DisplayName.ToString();
			return FText::FromString(FString::Printf(TEXT("当前选定: 【%s】 (%d人) — 左键点击我方阵地调整布阵位置"), *NameStr, Squad.AliveCount));
		}
	}
	return FText::FromString(TEXT("左键点击我方部队选定阵型，点击左侧阵地调整站位"));
}

FSlateColor SWSFBattleTacticalOverlay::GetFormationButtonTint(EWSFFormationType FormationType) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (Sub && Sub->IsBattleActive() && PC && PC->GetSelectedSquadId().IsValid())
	{
		for (const FWSFSquadRuntime& Squad : Sub->GetSimulation().GetSquads())
		{
			if (Squad.SquadId == PC->GetSelectedSquadId() && Squad.Formation == FormationType)
			{
				return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
			}
		}
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FText SWSFBattleTacticalOverlay::GetDrumCooldownText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("主帅战鼓"));
	}

	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const float Cd = Sim.GetFactionCommandCooldown(Sim.GetLeftFactionId());
	if (Cd > 0.05f)
	{
		return FText::FromString(FString::Printf(TEXT("战鼓冷却 %.1fs"), Cd));
	}
	return FText::FromString(TEXT("主帅战鼓【就绪】"));
}

FSlateColor SWSFBattleTacticalOverlay::GetMacroCommandButtonTint(EWSFMacroCommandType CommandType) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive())
	{
		const FWSFBattleSimulation& Sim = Sub->GetSimulation();
		const FWSFFactionId LeftId = Sim.GetLeftFactionId();
		if (Sim.GetFactionMacroCommand(LeftId) == CommandType)
		{
			return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
		}
		if (Sim.GetFactionCommandCooldown(LeftId) > 0.05f)
		{
			return FSlateColor(WSFSandboxUIColors::BtnSkillCooldown);
		}
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetDebugLayerButtonTint(EWSFBattleDebugLayerFlags LayerFlag) const
{
	const AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (PC && PC->IsDebugLayerEnabled(LayerFlag))
	{
		return FSlateColor(WSFSandboxUIColors::BtnDebugActiveEmeraldGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FText SWSFBattleTacticalOverlay::GetSettlementHeadlineText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("战役结束"));
	}

	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleResult& Res = Sim.GetSettlementResult();
	if (Res.bIsDrawTimeout || !Res.WinnerFactionId.IsValid())
	{
		return FText::FromString(TEXT("【鸣金收兵 · 势均力敌】"));
	}
	if (Res.WinnerFactionId == Sim.GetLeftFactionId())
	{
		return FText::FromString(TEXT("【大获全胜 · 破敌凯旋】"));
	}
	return FText::FromString(TEXT("【兵败受挫 · 重整旗鼓】"));
}

FSlateColor SWSFBattleTacticalOverlay::GetSettlementHeadlineColor() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive())
	{
		const FWSFBattleSimulation& Sim = Sub->GetSimulation();
		const FWSFBattleResult& Res = Sim.GetSettlementResult();
		if (!Res.bIsDrawTimeout && Res.WinnerFactionId == Sim.GetLeftFactionId())
		{
			return FSlateColor(WSFSandboxUIColors::TextGold);
		}
		if (!Res.bIsDrawTimeout && Res.WinnerFactionId == Sim.GetRightFactionId())
		{
			return FSlateColor(FLinearColor(1.0f, 0.36f, 0.28f, 1.0f));
		}
	}
	return FSlateColor(WSFSandboxUIColors::TextParchment);
}

FText SWSFBattleTacticalOverlay::GetSettlementDetailsText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::GetEmpty();
	}

	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleResult& Res = Sim.GetSettlementResult();
	const FWSFFactionId LeftId = Sim.GetLeftFactionId();

	TMap<FWSFSquadId, FWSFFactionId> SquadFactionLookup;
	for (const FWSFSquadRuntime& Squad : Sim.GetSquads())
	{
		SquadFactionLookup.Add(Squad.SquadId, Squad.FactionId);
	}

	int32 LeftSurviving = 0;
	int32 LeftKilled = 0;
	int32 LeftRoutedSquads = 0;
	int32 RightSurviving = 0;
	int32 RightKilled = 0;
	int32 RightRoutedSquads = 0;

	for (const FWSFSquadBattleOutcome& Outcome : Res.SquadOutcomes)
	{
		const FWSFFactionId* FoundFaction = SquadFactionLookup.Find(Outcome.SquadId);
		if (FoundFaction && *FoundFaction == LeftId)
		{
			LeftSurviving += Outcome.SurvivingCount;
			LeftKilled += Outcome.KilledCount;
			if (Outcome.bRouted) { ++LeftRoutedSquads; }
		}
		else
		{
			RightSurviving += Outcome.SurvivingCount;
			RightKilled += Outcome.KilledCount;
			if (Outcome.bRouted) { ++RightRoutedSquads; }
		}
	}

	return FText::FromString(FString::Printf(
		TEXT("交战历时: %.1f 秒\n我军战果: 存留 %d 人 | 阵亡 %d 人 | 溃散 %d 队\n敌军战损: 存留 %d 人 | 阵亡 %d 人 | 溃散 %d 队"),
		Res.ElapsedBattleSeconds,
		LeftSurviving, LeftKilled, LeftRoutedSquads,
		RightSurviving, RightKilled, RightRoutedSquads));
}

FText SWSFBattleTacticalOverlay::GetFireBoostRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	return FText::FromString(FString::Printf(TEXT("%.2fx"), Cfg ? Cfg->DownwindFireSpreadBoost : 2.5f));
}

FText SWSFBattleTacticalOverlay::GetHighGroundRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	const int32 BonusPct = FMath::RoundToInt((Cfg ? Cfg->HighGroundDamageBonusPerCliff : 0.12f) * 100.0f);
	return FText::FromString(FString::Printf(TEXT("+%d%%"), BonusPct));
}

FText SWSFBattleTacticalOverlay::GetBraceRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	const float MassScale = Cfg ? Cfg->GlobalBracingMassScale : 1.0f;
	return FText::FromString(FString::Printf(TEXT("%.2fx"), MassScale));
}

FReply SWSFBattleTacticalOverlay::OnClickTogglePause()
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->TogglePauseBattle();
	}
	else if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		Sub->ToggleBattlePaused();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickTimeScale(float TargetScale)
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ApplyBattleTimeScale(TargetScale);
	}
	else if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		Sub->SetBattleTimeScale(TargetScale, /*bAutoUnpause=*/true);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickBulletTimeToggle()
{
	AWSFBattlePlayerController* PC = GetBattlePlayerController();
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (PC && PC->IsSkillAiming())
	{
		PC->CancelSkillAiming();
		return FReply::Handled();
	}

	if (Sub)
	{
		const float BulletScale = Sub->GetAimingBulletTimeScale();
		const bool bCurrentlySlowMo = !Sub->IsBattlePaused()
			&& (Sub->IsTacticalAimingSlowMo() || FMath::IsNearlyEqual(Sub->GetEffectiveBattleTimeScale(), BulletScale, 0.01f));
		const float TargetScale = bCurrentlySlowMo ? 1.0f : BulletScale;
		if (PC)
		{
			PC->ApplyBattleTimeScale(TargetScale);
		}
		else
		{
			Sub->SetBattleTimeScale(TargetScale, /*bAutoUnpause=*/true);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSetFormation(EWSFFormationType FormationType)
{
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (Sub && Sub->IsBattleActive() && PC && PC->GetSelectedSquadId().IsValid())
	{
		Sub->GetSimulation().SetSquadFormation(PC->GetSelectedSquadId(), FormationType);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickStartCombat()
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		if (PC->IsSkillAiming())
		{
			PC->CancelSkillAiming();
		}
	}
	if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		Sub->BeginCombatPhase();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickMacroCommand(EWSFMacroCommandType CommandType)
{
	if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			FWSFBattleSimulation& Sim = Sub->GetSimulation();
			Sim.IssueMacroCommand(Sim.GetLeftFactionId(), CommandType, /*bIgnoreCooldown=*/false);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickHeroSkill(FWSFHeroId HeroId, int32 SkillSlotIndex)
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ArmSkillAiming(HeroId, SkillSlotIndex);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickRestartScenario()
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->RequestRestartScenario();
	}
	else if (OwningHUD.IsValid())
	{
		OwningHUD->OnRequestRestartScenario.Broadcast();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickToggleSandboxDrawer()
{
	bSandboxDrawerExpanded = !bSandboxDrawerExpanded;
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag)
{
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ToggleDebugLayer(LayerFlag);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay(float NewTimeOfDayNormalized)
{
	if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			FWSFBattleSimulation& Sim = Sub->GetSimulation();
			Sim.SandboxSetTimeOfDayNormalized(NewTimeOfDayNormalized);
			const FWSFBattleEnvironmentState& Env = Sim.GetEnvironment();

			const TCHAR* BannerLabel = Env.IsNightBattle()
				? TEXT("子夜夜战开启 —— 火光即视野！")
				: (Env.IsDuskWindow()
					? TEXT("日暮黄昏 —— 残阳如血")
					: (Env.IsDawnWindow() ? TEXT("破晓晨光 —— 薄雾渐散") : TEXT("白昼晴明 —— 视野全开")));
			Sim.AnnounceBanner(FText::FromString(BannerLabel), 2.2f);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset(int32 PresetIndex)
{
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	FWSFBattleField25D& MutableField = Sim.GetBattleFieldMutable();
	const FVector2f FieldCenter = MutableField.IsValidGrid()
		? (MutableField.Origin2D + FVector2f(MutableField.GridWidth, MutableField.GridHeight) * (MutableField.CellSize * 0.5f))
		: FVector2f::ZeroVector;

	switch (PresetIndex)
	{
	case 0: // 晴朗东风
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::Clear,
			FVector2f(-1.0f, 0.12f).GetSafeNormal(),
			0.45f,
			0.0f,
			0.0f);
		Sim.AnnounceBanner(FText::FromString(TEXT("天朗气清 · 东风渐起")), 2.0f);
		break;

	case 1: // 狂风助火
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::EastGale,
			FVector2f(1.0f, 0.08f).GetSafeNormal(),
			1.0f,
			0.0f,
			0.0f);
		Sim.AnnounceBanner(FText::FromString(TEXT("烈风怒号 · 顺风火势暴涨！")), 2.4f);
		break;

	case 2: // 暴雨灭火化泥
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::HeavyRain,
			FVector2f(0.35f, 0.94f).GetSafeNormal(),
			0.55f,
			1.0f,
			0.0f);
		// Quench active surface fires into steam/mud bog on low ground for immediate tactile feedback
		Sim.GetEnvironmentSimulator().EnsureSized(MutableField.GetNumCells());
		for (FWSFCellElementState& Elem : Sim.GetEnvironmentSimulator().GetElementCellsMutable())
		{
			if (Elem.HasActiveElement()
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
				Elem.RemainingTicks = 30;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
			}
		}
		Sim.GetEnvironmentSimulator().RefreshHazardCosts(MutableField);
		Sim.SandboxApplySurfaceElementCircle(FieldCenter, 650.0f, EWSFBuiltinElementType::MudBog, 140);
		Sim.AnnounceBanner(FText::FromString(TEXT("暴雨倾盆 · 烈火熄灭、低地化泥！")), 2.5f);
		break;

	case 3: // 严寒冰封河道
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::FreezingSnow,
			FVector2f(0.0f, 1.0f),
			0.50f,
			0.05f,
			1.0f);
		Sim.GetEnvironmentSimulator().EnsureSized(MutableField.GetNumCells());
		for (int32 CellIdx = 0; CellIdx < MutableField.Cells.Num(); ++CellIdx)
		{
			if (Sim.GetEnvironmentSimulator().HasWater(CellIdx))
			{
				Sim.GetEnvironmentSimulator().GetElementCellsMutable()[CellIdx].bFrozenSurface = 1;
			}
		}
		Sim.GetEnvironmentSimulator().RefreshHazardCosts(MutableField);
		Sim.AnnounceBanner(FText::FromString(TEXT("朔风凛冽 · 河道冰封可渡铁骑！")), 2.5f);
		break;

	default:
		break;
	}

	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxBreachDamFlood()
{
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	FWSFBattleField25D& MutableField = Sim.GetBattleFieldMutable();
	if (!MutableField.IsValidGrid())
	{
		return FReply::Handled();
	}

	FVector2f DamMin(TNumericLimits<float>::Max(), TNumericLimits<float>::Max());
	FVector2f DamMax(TNumericLimits<float>::Lowest(), TNumericLimits<float>::Lowest());
	bool bFoundDamCells = false;

	for (int32 Cy = 0; Cy < MutableField.GridHeight; ++Cy)
	{
		for (int32 Cx = 0; Cx < MutableField.GridWidth; ++Cx)
		{
			if (Sim.GetCellElement(Cx, Cy).bWaterDamBarrier != 0)
			{
				const FVector2f Center = MutableField.CellToWorldCenter(Cx, Cy);
				DamMin.X = FMath::Min(DamMin.X, Center.X - MutableField.CellSize);
				DamMin.Y = FMath::Min(DamMin.Y, Center.Y - MutableField.CellSize);
				DamMax.X = FMath::Max(DamMax.X, Center.X + MutableField.CellSize);
				DamMax.Y = FMath::Max(DamMax.Y, Center.Y + MutableField.CellSize);
				bFoundDamCells = true;
			}
		}
	}

	if (bFoundDamCells)
	{
		Sim.SandboxBreachObstacleRect(DamMin, DamMax);

		// Boost reservoir water surge around breached dam
		const FIntPoint MinCell = MutableField.WorldToCell(DamMin);
		const FIntPoint MaxCell = MutableField.WorldToCell(DamMax);
		for (int32 Cy = FMath::Max(0, MinCell.Y - 3); Cy <= FMath::Min(MutableField.GridHeight - 1, MaxCell.Y + 3); ++Cy)
		{
			for (int32 Cx = FMath::Max(0, MinCell.X - 3); Cx <= FMath::Min(MutableField.GridWidth - 1, MaxCell.X + 3); ++Cx)
			{
				Sim.GetCellElementMutable(Cx, Cy).bFrozenSurface = 0;
				const float CurDepth = Sim.GetEnvironmentSimulator().GetWaterDepth(MutableField, Cx, Cy);
				Sim.GetEnvironmentSimulator().SetWaterDepth(MutableField, Cx, Cy, FMath::Max(CurDepth, 210.0f));
			}
		}
		Sim.GetEnvironmentSimulator().RefreshHazardCosts(MutableField);
	}
	else
	{
		// Fallback on maps without pre-placed dam cells: unleash upstream flood surge along upper central river channel
		const int32 MidX = MutableField.GridWidth / 2;
		for (int32 Cy = 0; Cy < FMath::Min(MutableField.GridHeight, 10); ++Cy)
		{
			for (int32 Cx = FMath::Max(0, MidX - 6); Cx <= FMath::Min(MutableField.GridWidth - 1, MidX + 6); ++Cx)
			{
				FWSFCellElementState& Elem = Sim.GetCellElementMutable(Cx, Cy);
				Elem.bWaterDamBarrier = 0;
				Elem.bFrozenSurface = 0;
				const float CurDepth = Sim.GetEnvironmentSimulator().GetWaterDepth(MutableField, Cx, Cy);
				Sim.GetEnvironmentSimulator().SetWaterDepth(MutableField, Cx, Cy, CurDepth + 240.0f);
			}
		}
		Sim.GetEnvironmentSimulator().RefreshHazardCosts(MutableField);
	}

	Sim.AnnounceBanner(FText::FromString(TEXT("决堤放水 · 浊浪排空淹没低地！")), 2.8f);
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxCenterFire()
{
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	const FVector2f Center2D = Field.IsValidGrid()
		? (Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * (Field.CellSize * 0.5f))
		: FVector2f::ZeroVector;

	const FVector2f DownwindDir = Sim.GetEnvironment().WindDirection.GetSafeNormal();
	Sim.SandboxApplySurfaceElementCircle(Center2D + DownwindDir * 500.0f, 620.0f, EWSFBuiltinElementType::FlammableOil, 160);
	Sim.SandboxApplySurfaceElementCircle(Center2D, 520.0f, EWSFBuiltinElementType::Fire, 110);
	Sim.AnnounceBanner(FText::FromString(TEXT("中路火起 · 烈焰借风席卷敌阵！")), 2.6f);
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement(bool bHeavyCavalry)
{
	UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	const FVector2f FieldMin = Field.IsValidGrid() ? Field.Origin2D : FVector2f(-4000.0f, -2500.0f);
	const FVector2f FieldSpan = Field.IsValidGrid()
		? FVector2f(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize)
		: FVector2f(8000.0f, 5000.0f);

	FWSFTroopTableRow ArchetypeRow;
	FWSFSquadSpawnSnapshot SpawnSnapshot;
	SpawnSnapshot.FactionId = Sim.GetLeftFactionId();
	SpawnSnapshot.InitialFacingYaw = 0.0f;

	if (bHeavyCavalry)
	{
		ArchetypeRow.DisplayName = FText::FromString(TEXT("玄甲突骑援军"));
		ArchetypeRow.TroopCategoryTag = WSFTags::Troop::Cavalry;
		ArchetypeRow.MovementTypeTag = WSFTags::MoveType::Cavalry;
		ArchetypeRow.MaxHealth = 175.0f;
		ArchetypeRow.AttackDamage = 26.0f;
		ArchetypeRow.Armor = 9.0f;
		ArchetypeRow.AttackInterval = 1.15f;
		ArchetypeRow.MoveSpeed = 575.0f;
		ArchetypeRow.CollisionRadius = 52.0f;
		ArchetypeRow.UnitMass = 215.0f;
		ArchetypeRow.BracingMassMultiplier = 1.4f;
		ArchetypeRow.ChargeBonusMultiplier = 2.15f;
		ArchetypeRow.AttackRange = 145.0f;
		ArchetypeRow.DefaultSquadSize = 32;
		ArchetypeRow.FormationSlotSpacing = 140.0f;
		ArchetypeRow.BaseMorale = 115.0f;
		ArchetypeRow.bCarriesTorchAtNight = true;

		SpawnSnapshot.TroopRowName = FName(TEXT("SandboxHeavyCavalry"));
		SpawnSnapshot.InitialSoldierCount = 32;
		SpawnSnapshot.DeployOffset2D = FVector2f(FieldMin.X + 750.0f, FieldMin.Y + FieldSpan.Y * 0.28f);
	}
	else
	{
		ArchetypeRow.DisplayName = FText::FromString(TEXT("重甲长枪援军"));
		ArchetypeRow.TroopCategoryTag = WSFTags::Troop::Spear;
		ArchetypeRow.MovementTypeTag = WSFTags::MoveType::Infantry;
		ArchetypeRow.MaxHealth = 135.0f;
		ArchetypeRow.AttackDamage = 18.0f;
		ArchetypeRow.Armor = 8.0f;
		ArchetypeRow.AttackInterval = 1.10f;
		ArchetypeRow.MoveSpeed = 330.0f;
		ArchetypeRow.CollisionRadius = 40.0f;
		ArchetypeRow.UnitMass = 95.0f;
		ArchetypeRow.BracingMassMultiplier = 3.80f;
		ArchetypeRow.ChargeBonusMultiplier = 1.15f;
		ArchetypeRow.AttackRange = 155.0f;
		ArchetypeRow.DefaultSquadSize = 56;
		ArchetypeRow.FormationSlotSpacing = 104.0f;
		ArchetypeRow.BaseMorale = 110.0f;
		ArchetypeRow.bCarriesTorchAtNight = true;

		SpawnSnapshot.TroopRowName = FName(TEXT("SandboxHeavySpear"));
		SpawnSnapshot.InitialSoldierCount = 56;
		SpawnSnapshot.DeployOffset2D = FVector2f(FieldMin.X + 750.0f, FieldMin.Y + FieldSpan.Y * 0.72f);
	}

	Sim.SandboxSpawnSquad(SpawnSnapshot, ArchetypeRow);
	Sim.AnnounceBanner(
		bHeavyCavalry
			? FText::FromString(TEXT("铁骑援军抵达侧翼！"))
			: FText::FromString(TEXT("重甲长枪援军入阵！")),
		2.2f);
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
			{
				Cfg->DownwindFireSpreadBoost = FMath::Clamp(Cfg->DownwindFireSpreadBoost + Delta, 1.0f, 6.0f);
			}
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
			{
				Cfg->HighGroundDamageBonusPerCliff = FMath::Clamp(Cfg->HighGroundDamageBonusPerCliff + Delta, 0.0f, 0.75f);
				Cfg->HighGroundRangeBonusPerCliff = FMath::Clamp(Cfg->HighGroundRangeBonusPerCliff + Delta, 0.0f, 0.85f);
			}
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			FWSFBattleSimulation& Sim = Sub->GetSimulation();
			if (UWSFBattleRuleConfig* Cfg = Sim.GetRuleConfigMutable())
			{
				Cfg->GlobalBracingMassScale = FMath::Clamp(Cfg->GlobalBracingMassScale + Delta, 0.25f, 3.50f);
				Cfg->FlankMoraleShockMultiplier = FMath::Clamp(Cfg->FlankMoraleShockMultiplier - Delta, 0.6f, 2.5f);
				Cfg->RoutingMoraleThreshold = FMath::Clamp(Cfg->RoutingMoraleThreshold - Delta * 20.0f, 5.0f, 35.0f);
			}
			if (Delta > 0.0f && Sim.GetPhase() == EWSFBattlePhase::CombatActive)
			{
				Sim.IssueMacroCommand(Sim.GetLeftFactionId(), EWSFMacroCommandType::HoldAndBrace, /*bIgnoreCooldown=*/true);
			}
		}
	}
	return FReply::Handled();
}

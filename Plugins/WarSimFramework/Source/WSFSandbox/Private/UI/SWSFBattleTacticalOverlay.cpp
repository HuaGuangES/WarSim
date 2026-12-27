// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"

#include "BattleField/WSFBattleField25D.h"
#include "Battle/WSFBattleScenario.h"
#include "Engine/DataTable.h"
#include "EngineUtils.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "UI/WSFExperimentReservePoint.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Styling/CoreStyle.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "UI/WSFBattleSandboxMode.h"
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

				// 选中军团的阵型预设。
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

				// 战前可用的军师技。
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(4.0f, 0.0f, 16.0f, 0.0f)
				[
					SAssignNew(PreBattleSkillsContainer, SHorizontalBox)
				]

				// 擂鼓开战。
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

			// 战鼓冷却与六种宏观军令。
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

			// 武将技的实际瞄准倍率取自战斗规则，暂停时仍可确认落点。
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.0f, 0.0f, 10.0f, 0.0f)
				[
					SNew(STextBlock)
					.Text(FText::FromString(TEXT("武将技　点击瞄准 · 左键施放 · 右键取消")))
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

	auto MakeColumn = [this](bool bLeft)
	{
		return SNew(STextBlock)
			.Text_Lambda([this, bLeft]() { return bLeft ? LeftReport : RightReport; })
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
			.ColorAndOpacity(WSFSandboxUIColors::TextParchment)
			.AutoWrapText(true);
	};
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
				SNew(STextBlock)
				.Text_Lambda([this]() { return EventReport; })
				.Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
				.ColorAndOpacity(WSFSandboxUIColors::TextGold)
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.Padding(0, 12)
			[
				SNew(SBox)
				.WidthOverride(670.f)
				.MaxDesiredHeight(215.f)
				[
					SAssignNew(ReportScroll, SScrollBox)
					+ SScrollBox::Slot()
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().Padding(6, 0)[ MakeColumn(true) ]
						+ SHorizontalBox::Slot().Padding(6, 0)[ MakeColumn(false) ]
					]
				]
			]
			+ SVerticalBox::Slot()
			.AutoHeight()
			.HAlign(HAlign_Center)
			[
				MakeStyledActionButton(
					FText::FromString(TEXT("【再来一局】")),
					FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickRestartScenario),
					FSlateColor(WSFSandboxUIColors::BtnWarDrumCrimson),
					FVector2D(168.0f, 42.0f), 13, /*bRequiresEdit=*/false)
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
			10, /*bRequiresEdit=*/false);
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

	// 实战沙盒按剧本提供编组操作。普通宿主复用战术界面时不增加空面板。
	const TWeakObjectPtr<AWSFBattleSandboxMode> Mode = OwningHUD.IsValid()
		? OwningHUD->GetWorld()->GetAuthGameMode<AWSFBattleSandboxMode>() : nullptr;
	using Action = EWSFRosterAction;
	auto Row = [this, Mode](std::initializer_list<TPair<const TCHAR*, Action>> Items)
	{
		auto Buttons = SNew(SHorizontalBox);
		for (const auto& Item : Items)
		{
			Buttons->AddSlot().FillWidth(1).Padding(1.f)
			[
				MakeStyledActionButton(FText::FromString(Item.Key), FOnClicked::CreateLambda([Mode, Command = Item.Value]()
				{
					if (Mode.IsValid()) { Mode->Compare(Command); }
					return FReply::Handled();
				}), FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(40, 24), 10, false)
			];
		}
		return Buttons;
	};

	return SNew(SBox)
		.WidthOverride(288.0f)
		.MaxDesiredHeight(620.0f)
		[
			SNew(SVerticalBox)
			.Visibility(EVisibility::Visible)

			// 抽屉标题始终可见。
			+ SVerticalBox::Slot()
			.AutoHeight()
			[
				MakeStyledActionButton(
					TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetSandboxDrawerToggleLabel)),
					FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickToggleSandboxDrawer),
					FSlateColor(WSFSandboxUIColors::PanelHeaderGold),
					FVector2D(288.0f, 32.0f), 11, /*bRequiresEdit=*/false)
			]

			// 展开后显示调试操作。
			+ SVerticalBox::Slot()
			.FillHeight(1.0f)
			[
				SNew(SBorder)
				.Visibility(this, &SWSFBattleTacticalOverlay::GetSandboxDrawerBodyVisibility)
				.BorderImage(WhiteBrush)
				.BorderBackgroundColor(WSFSandboxUIColors::PanelBgDark)
				.Padding(FMargin(10.0f, 8.0f))
				[
					SNew(SScrollBox).Tag(TEXT("WSF.DrawerScroll"))

					+ SScrollBox::Slot().Padding(0, 0, 0, 5)
					[
						SNew(SVerticalBox)
						.Visibility_Lambda([Mode]() { return Mode.IsValid() && Mode->HasRoster() ? EVisibility::Visible : EVisibility::Collapsed; })
						+ SVerticalBox::Slot().AutoHeight()[MakeSectionHeader(TEXT("编组对照 · 改编会重新布阵"))]
						+ SVerticalBox::Slot().AutoHeight().Padding(2, 4)
						[
							SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11))
							.Text_Lambda([Mode]() { return Mode.IsValid() ? Mode->Describe() : FText::GetEmpty(); })
						]
						+ SVerticalBox::Slot().AutoHeight()[Row({{TEXT("切将"), Action::Hero}, {TEXT("换模板"), Action::Template}, {TEXT("增将"), Action::Add}, {TEXT("减将"), Action::Remove}})]
						+ SVerticalBox::Slot().AutoHeight()[Row({{TEXT("选槽"), Action::Slot}, {TEXT("换技能"), Action::Equip}, {TEXT("选敌队"), Action::Target}})]
						+ SVerticalBox::Slot().AutoHeight()[Row({{TEXT("换敌兵种"), Action::Troop}, {TEXT("敌 −1"), Action::Fewer}, {TEXT("敌 +1"), Action::More}})]
						+ SVerticalBox::Slot().AutoHeight()[Row({{TEXT("重开"), Action::Retry}, {TEXT("还原"), Action::Restore}, {TEXT("单步"), Action::Step}, {TEXT("记录"), Action::Record}})]
						+ SVerticalBox::Slot().AutoHeight().Padding(2, 4)
						[
							SNew(STextBlock).AutoWrapText(true).Font(FCoreStyle::GetDefaultFontStyle("Regular", 10))
							.Text_Lambda([Mode]() { return Mode.IsValid() ? Mode->DescribeHistory() : FText::GetEmpty(); })
						]
					]

					// 五个透视层与键盘快捷键共用开关。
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

					// 天气与风场预设。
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

					// 立即作用于当前战场的调试操作。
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
						SAssignNew(Reinforcements, SVerticalBox)
					]

					// 独立调整本局规则。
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
							TEXT("高地伤害"),
							TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetHighGroundRuleValueText, false)),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, -0.05f, false),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, 0.05f, false))
					]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeStepperRow(
							TEXT("高地射程"),
							TAttribute<FText>::Create(TAttribute<FText>::FGetter::CreateSP(this, &SWSFBattleTacticalOverlay::GetHighGroundRuleValueText, true)),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, -0.05f, true),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, 0.05f, true))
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

FText SWSFBattleTacticalOverlay::GetSkillLabel(FWSFHeroId HeroId, int32 SlotIndex, bool bPreBattle) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::GetEmpty();
	}

	for (const FWSFHeroBattleRuntime& Hero : Sub->GetSimulation().GetHeroes())
	{
		if (Hero.HeroId != HeroId || !Hero.Skills.IsValidIndex(SlotIndex) || !Hero.Skills[SlotIndex])
		{
			continue;
		}
		const FText HeroName = Hero.DisplayName.IsEmpty() ? FText::FromName(Hero.HeroRowName) : Hero.DisplayName;
		const FText& Name = Hero.Skills[SlotIndex]->DisplayName;
		const FText SkillName = Name.IsEmpty() ? FText::FromString(bPreBattle ? TEXT("军师奇策") : TEXT("武将战法")) : Name;
		if (bPreBattle)
		{
			return FText::Format(FText::FromString(TEXT("军师技·{0} ({1})")), SkillName, HeroName);
		}
		if (Hero.SkillCooldownRemaining.IsValidIndex(SlotIndex) && Hero.SkillCooldownRemaining[SlotIndex] > 0.05f)
		{
			return FText::FromString(FString::Printf(TEXT("%s·%s (%.1fs)"),
				*HeroName.ToString(), *SkillName.ToString(), Hero.SkillCooldownRemaining[SlotIndex]));
		}
		return FText::Format(FText::FromString(TEXT("{0}·【{1}】")), HeroName, SkillName);
	}
	return FText::GetEmpty();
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

	const auto* Mode = BattleSubsystem->GetWorld()->GetAuthGameMode<AWSFBattleSandboxMode>();
	const FWSFHeroId Selected = Mode ? Mode->SelectedHero() : FWSFHeroId();
	uint64 Signature = static_cast<uint64>(Phase) * 1099511628211ULL + BattleSubsystem->GetSessionRevision();
	for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
	{
		if (Hero.FactionId == LeftFaction && (!Selected.IsValid() || Hero.HeroId == Selected))
		{
			Signature ^= static_cast<uint64>(GetTypeHash(Hero.HeroId)) * 1469598103934665603ULL;
			Signature ^= static_cast<uint64>(GetTypeHash(Hero.HeroRowName)) * 1099511628211ULL;
			Signature ^= static_cast<uint64>(Hero.Skills.Num() + 17) * 16777619ULL;
			for (const TObjectPtr<UWSFSkillDataAsset>& SkillPtr : Hero.Skills)
			{
				// 槽位换序或规则热改时同步刷新按钮，重复技能不能互相抵消。
				Signature = (Signature ^ PointerHash(SkillPtr.Get())) * 1099511628211ULL;
				if (SkillPtr)
				{
					Signature = (Signature ^ static_cast<uint64>(Sim.IsSkillAllowedInPhase(*SkillPtr, Phase))) * 1099511628211ULL;
				}
			}
		}
	}

	if (Signature == CachedSkillListSignature && Phase == CachedSkillPhase)
	{
		return;
	}

	CachedSkillListSignature = Signature;
	CachedSkillPhase = Phase;

	if (PreBattleSkillsContainer.IsValid())
	{
		PreBattleSkillsContainer->ClearChildren();
		for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
		{
			if (Hero.FactionId != LeftFaction || (Selected.IsValid() && Hero.HeroId != Selected))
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

				if (!Sim.IsSkillAllowedInPhase(*Skill, EWSFBattlePhase::PreBattleDeployment))
				{
					continue;
				}

				const FWSFHeroId CapturedHeroId = Hero.HeroId;
				const int32 CapturedSlot = SlotIdx;
				PreBattleSkillsContainer->AddSlot()
				.AutoWidth()
				.Padding(3.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetSkillLabel,
							CapturedHeroId, CapturedSlot, true),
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
			if (Hero.FactionId != LeftFaction || (Selected.IsValid() && Hero.HeroId != Selected))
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

				if (!Sim.IsSkillAllowedInPhase(*Skill, EWSFBattlePhase::CombatActive))
				{
					continue;
				}

				const FWSFHeroId CapturedHeroId = Hero.HeroId;
				const int32 CapturedSlot = SlotIdx;
				CombatSkillsContainer->AddSlot()
				.AutoWidth()
				.Padding(3.0f, 0.0f)
				[
					MakeStyledActionButton(
						TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetSkillLabel,
							CapturedHeroId, CapturedSlot, false),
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
	case EWSFBattlePhase::Pursuit:
	{
		const FWSFBattleSimulation& Sim = Sub->GetSimulation();
		return Sim.GetSettlementResult().WinnerFactionId == Sim.GetLeftFactionId()
			? FText::FromString(TEXT("【乘胜追击】"))
			: FText::FromString(TEXT("【败退撤离】"));
	}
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

	const float Remaining = Sub->GetSimulation().GetRemainingCombatSeconds();
	if (Remaining < 0.0f)
	{
		return FText::FromString(TEXT("不限时"));
	}
	return FText::FromString(FString::Printf(TEXT("%04.1fs"), Remaining));
}

FSlateColor SWSFBattleTacticalOverlay::GetCountdownColor() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && Sub->IsBattleActive() && FMath::IsWithinInclusive(Sub->GetSimulation().GetRemainingCombatSeconds(), 0.0f, 15.0f))
	{
		return FSlateColor(FLinearColor(1.0f, 0.30f, 0.22f, 1.0f));
	}
	return FSlateColor(WSFSandboxUIColors::TextParchment);
}

namespace WSFSandboxOutcome
{
	/** 士兵按去向互斥统计。溃散记录的是军团数，不能再次从存留人数中扣除。 */
	struct FSide
	{
		int32 Surviving = 0;
		int32 Killed = 0;
		int32 Captured = 0;
		int32 RoutedSquads = 0;
	};

	/** 结算快照按军团句柄关联，找不到归属的记录不能直接算到敌方。 */
	struct FSummary
	{
		FSide Left;
		FSide Right;

		explicit FSummary(const FWSFBattleSimulation& Sim, FString* LeftRows = nullptr, FString* RightRows = nullptr)
		{
			// 仿真按军团顺序生成战报。常规刷新只需一次线性扫描，不在 Slate 属性求值时重建哈希表。
			const auto& Squads = Sim.GetSquads();
			const auto& Outcomes = Sim.GetSettlementResult().SquadOutcomes;
			for (int32 Index = 0; Index < Outcomes.Num(); ++Index)
			{
				const auto& Outcome = Outcomes[Index];
				const auto* Squad = Squads.IsValidIndex(Index) && Squads[Index].SquadId == Outcome.SquadId
					? &Squads[Index]
					: Squads.FindByPredicate([&Outcome](const FWSFSquadRuntime& Item)
					{
						return Item.SquadId == Outcome.SquadId;
					});
				if (!Squad || (Squad->FactionId != Sim.GetLeftFactionId() && Squad->FactionId != Sim.GetRightFactionId()))
				{
					continue;
				}
				FSide& Side = Squad->FactionId == Sim.GetLeftFactionId() ? Left : Right;
				Side.Surviving += Outcome.SurvivingCount;
				Side.Killed += Outcome.KilledCount;
				Side.Captured += Outcome.CapturedCount;
				Side.RoutedSquads += Outcome.bRouted ? 1 : 0;
				if (auto* Rows = Squad->FactionId == Sim.GetLeftFactionId() ? LeftRows : RightRows)
				{
					const FString Name = Squad->DisplayName.IsEmpty() ? Squad->TroopRowName.ToString() : Squad->DisplayName.ToString();
					Rows->Appendf(TEXT("\n#%d %s　存%d  亡%d  俘%d  士气%.0f%s"),
						Outcome.SquadId.GetIndex(), *Name, Outcome.SurvivingCount, Outcome.KilledCount,
						Outcome.CapturedCount, Squad->CurrentMorale, Outcome.bRouted ? TEXT(" · 溃") : TEXT(""));
				}
			}
		}
	};

	/** 结算前沿用战场存活口径，结算后顶部人数和兵力条均显示扣除俘虏后的存留人数。 */
	static int32 Count(const FWSFBattleSimulation& Sim, FWSFFactionId Id)
	{
		if (Sim.GetPhase() == EWSFBattlePhase::Settlement)
		{
			const FSummary Summary(Sim);
			return Id == Sim.GetLeftFactionId() ? Summary.Left.Surviving : Summary.Right.Surviving;
		}
		return Sim.GetTotalAliveSoldiers(Id);
	}
}

FText SWSFBattleTacticalOverlay::GetLeftTroopCountText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("我军 0"));
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	return FText::FromString(FString::Printf(TEXT("我军 %d"), WSFSandboxOutcome::Count(Sim, Sim.GetLeftFactionId())));
}

FText SWSFBattleTacticalOverlay::GetRightTroopCountText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return FText::FromString(TEXT("0 敌军"));
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	return FText::FromString(FString::Printf(TEXT("%d 敌军"), WSFSandboxOutcome::Count(Sim, Sim.GetRightFactionId())));
}

TOptional<float> SWSFBattleTacticalOverlay::GetLeftTroopBalanceRatio() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive())
	{
		return 0.5f;
	}
	const FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const int32 LeftAlive = WSFSandboxOutcome::Count(Sim, Sim.GetLeftFactionId());
	const int32 RightAlive = WSFSandboxOutcome::Count(Sim, Sim.GetRightFactionId());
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
	if (Sub && Sub->IsSlowMoActive())
	{
		return FSlateColor(WSFSandboxUIColors::BtnActiveGold);
	}
	return FSlateColor(WSFSandboxUIColors::BtnIdleSlate);
}

FSlateColor SWSFBattleTacticalOverlay::GetTimeScaleButtonTint(float TargetScale) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	if (Sub && !Sub->IsBattlePaused() && !Sub->IsSlowMoActive()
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
		if (Phase == EWSFBattlePhase::CombatActive)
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
		return FText::FromString(TEXT("等待战局就绪"));
	}

	if (PC->IsSkillAiming())
	{
		return FText::FromString(TEXT("军师技瞄准中　左键施放 · 右键取消"));
	}
	const TCHAR* Hint = PC->IsDeploymentMarchEnabled()
		? TEXT("左键选军 · 右键行军 · 右键拖动镜头")
		: TEXT("左键选军 · 左键点击我方阵地调整站位");
	const FWSFSquadId SelId = PC->GetSelectedSquadId();
	for (const FWSFSquadRuntime& Squad : Sub->GetSimulation().GetSquads())
	{
		if (Squad.SquadId == SelId)
		{
			const FString NameStr = Squad.DisplayName.IsEmpty() ? Squad.TroopRowName.ToString() : Squad.DisplayName.ToString();
			return FText::FromString(FString::Printf(TEXT("已选【%s】%d 人　%s"), *NameStr, Squad.AliveCount, Hint));
		}
	}
	return FText::FromString(Hint);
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
	if (Res.EndReason == EWSFBattleEndReason::MutualDefeat)
	{
		return FText::FromString(TEXT("【两败俱伤 · 双方溃败】"));
	}
	if (Res.EndReason == EWSFBattleEndReason::Timeout)
	{
		return FText::FromString(TEXT("【时限已至 · 势均力敌】"));
	}
	if (!Res.WinnerFactionId.IsValid())
	{
		return FText::FromString(TEXT("【战役结束】"));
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

void SWSFBattleTacticalOverlay::ObserveBattleStep()
{
	const auto* Sub = GetBattleSubsystem();
	if (!Sub || !Sub->IsBattleActive()) { return; }
	const auto& Sim = Sub->GetSimulation();
	if (ReportSession != Sub->GetSessionRevision())
	{
		ReportSession = Sub->GetSessionRevision();
		bRecordedLoss = bRecordedRout = bRecordedPursuit = false;
		Milestones.Reset();
		LeftReport = RightReport = EventReport = FText::GetEmpty();
	}
	const auto Phase = Sim.GetPhase();
	if (Phase == EWSFBattlePhase::PreBattleDeployment) { return; }

	// 撤离同样会减少在场人数，故只记录“减员”，人数去向以最终战报为准。
	auto Record = [&](const TCHAR* Event)
	{
		if (!Milestones.IsEmpty()) { Milestones += TEXT("　·　"); }
		Milestones.Appendf(TEXT("%.1f 秒 %s"), Sim.GetElapsedCombatSeconds(), Event);
	};
	if (!bRecordedLoss || !bRecordedRout)
	{
		bool bLoss = false, bRout = false;
		for (const auto& Squad : Sim.GetSquads())
		{
			bLoss |= Squad.AliveCount < Squad.InitialCount;
			bRout |= Squad.bIsRouting;
		}
		if (bLoss && !bRecordedLoss) { Record(TEXT("首次减员")); bRecordedLoss = true; }
		if (bRout && !bRecordedRout) { Record(TEXT("首团溃退")); bRecordedRout = true; }
	}
	if (Phase == EWSFBattlePhase::Pursuit && !bRecordedPursuit)
	{
		Record(TEXT("开始追击"));
		bRecordedPursuit = true;
	}
	if (Phase != EWSFBattlePhase::Settlement) { return; }
	FString Left, Right;
	const WSFSandboxOutcome::FSummary Summary(Sim, &Left, &Right);
	LeftReport = FText::FromString(FString::Printf(TEXT("我军　损失 %d 人"), Summary.Left.Killed + Summary.Left.Captured) + Left);
	RightReport = FText::FromString(FString::Printf(TEXT("敌军　损失 %d 人"), Summary.Right.Killed + Summary.Right.Captured) + Right);
	const TCHAR* Reason = TEXT("战斗结束");
	switch (Sim.GetSettlementResult().EndReason)
	{
	case EWSFBattleEndReason::Rout: Reason = TEXT("溃败"); break;
	case EWSFBattleEndReason::Elimination: Reason = TEXT("全灭"); break;
	case EWSFBattleEndReason::PursuitEnded: Reason = TEXT("追击结束"); break;
	case EWSFBattleEndReason::Timeout: Reason = TEXT("时限已至"); break;
	case EWSFBattleEndReason::MutualDefeat: Reason = TEXT("双方失去战力"); break;
	default: break;
	}
	EventReport = FText::FromString(Milestones.IsEmpty() ? FString(Reason) : Milestones + TEXT("　·　") + Reason);
	if (ReportScroll) { ReportScroll->ScrollToStart(); }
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
	const WSFSandboxOutcome::FSummary Summary(Sim);
	const auto& Left = Summary.Left;
	const auto& Right = Summary.Right;
	return FText::FromString(FString::Printf(
		TEXT("交战历时 %.1f 秒\n我军  存留 %d 人 | 阵亡 %d 人 | 被俘 %d 人 | 溃散 %d 队\n")
		TEXT("敌军  存留 %d 人 | 阵亡 %d 人 | 被俘 %d 人 | 溃散 %d 队"),
		Res.ElapsedBattleSeconds,
		Left.Surviving, Left.Killed, Left.Captured, Left.RoutedSquads,
		Right.Surviving, Right.Killed, Right.Captured, Right.RoutedSquads));
}

FText SWSFBattleTacticalOverlay::GetFireBoostRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	return FText::FromString(FString::Printf(TEXT("%.2fx"), Cfg ? Cfg->DownwindFireSpreadBoost : 2.5f));
}

FText SWSFBattleTacticalOverlay::GetHighGroundRuleValueText(bool bRange) const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	const float Bonus = bRange ? (Cfg ? Cfg->HighGroundRangeBonusPerCliff : 0.15f)
		: (Cfg ? Cfg->HighGroundDamageBonusPerCliff : 0.12f);
	const int32 BonusPct = FMath::RoundToInt(Bonus * 100.0f);
	return FText::FromString(FString::Printf(TEXT("+%d%%"), BonusPct));
}

FText SWSFBattleTacticalOverlay::GetBraceRuleValueText() const
{
	const UWSFBattleWorldSubsystem* Sub = GetBattleSubsystem();
	const UWSFBattleRuleConfig* Cfg = (Sub && Sub->IsBattleActive()) ? Sub->GetSimulation().GetRuleConfig() : nullptr;
	const float MassScale = Cfg ? Cfg->GlobalBracingMassScale : 1.0f;
	return FText::FromString(FString::Printf(TEXT("%.2fx"), MassScale));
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

FReply SWSFBattleTacticalOverlay::OnClickTogglePause()
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->TogglePauseBattle();
	}
	else if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		Sub->ToggleBattlePaused();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickTimeScale(float TargetScale)
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		PC->ApplyBattleTimeScale(TargetScale);
	}
	else if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		Sub->SetBattleTimeScale(TargetScale, /*bAutoUnpause=*/true);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickBulletTimeToggle()
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		// 瞄准时沿用取消操作，普通切换不写入玩家倍率，也不解除暂停。
		if (AWSFBattlePlayerController* PC = GetBattlePlayerController(); PC && PC->IsSkillAiming())
		{
			PC->CancelSkillAiming();
		}
		else
		{
			Sub->SetManualSlowMo(!Sub->IsSlowMoActive());
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSetFormation(EWSFFormationType FormationType)
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	AWSFBattlePlayerController* PC = GetBattlePlayerController();
	if (Sub && PC && PC->GetSelectedSquadId().IsValid())
	{
		Sub->GetSimulation().SetSquadFormation(PC->GetSelectedSquadId(), FormationType);
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickStartCombat()
{
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
	if (AWSFBattlePlayerController* PC = GetBattlePlayerController())
	{
		if (PC->IsSkillAiming())
		{
			PC->CancelSkillAiming();
		}
	}
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		Sub->BeginCombatPhase();
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickMacroCommand(EWSFMacroCommandType CommandType)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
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
	if (!CanEditBattle())
	{
		return FReply::Handled();
	}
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
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (Sub->IsBattleActive())
		{
			FWSFBattleSimulation& Sim = Sub->GetSimulation();
			Sim.SandboxSetTimeOfDayNormalized(NewTimeOfDayNormalized);
			const FWSFBattleEnvironmentState& Env = Sim.GetEnvironment();

			// 切换昼夜不会清除雨雪或浓雾。以切换后的实际视野规则决定提示。
			const TCHAR* Period = Env.IsNightBattle() ? TEXT("子夜夜战")
				: Env.IsDuskWindow() ? TEXT("日暮黄昏")
				: Env.IsDawnWindow() ? TEXT("破晓晨光") : TEXT("白昼");
			const TCHAR* Vision = Env.IsNightBattle() ? TEXT("火光即视野")
				: Sim.IsDayVisionLimited() ? TEXT("视野受限") : TEXT("视野全开");
			Sim.AnnounceBanner(FText::FromString(FString::Printf(TEXT("%s · %s"), Period, Vision)), 2.2f);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset(int32 PresetIndex)
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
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
		// 显式切换天气不要求元素演算开启。关闭元素时保留既有火焰、烟雾与光源。
		if (!Sim.GetEnvironmentSimulator().Toggles.bEnableElements)
		{
			Sim.AnnounceBanner(FText::FromString(TEXT("已切换暴雨，元素演算关闭，地表保持不变")), 2.5f);
			break;
		}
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
		Sim.ApplySurfaceElementCircle(FieldCenter, 650.0f, EWSFBuiltinElementType::MudBog, 140);
		Sim.AnnounceBanner(FText::FromString(TEXT("暴雨倾盆 · 烈火熄灭、低地化泥！")), 2.5f);
		break;

	case 3: // 严寒冰封河道
		Sim.SandboxSetWeatherAndWind(
			WSFTags::Weather::FreezingSnow,
			FVector2f(0.0f, 1.0f),
			0.50f,
			0.05f,
			1.0f);
		// 即时寒潮与自然结冰共用深度开区间。关闭水文时仍可切换天气，但不写入冰面。
		if (FWSFEnvironmentSimulator& Env = Sim.GetEnvironmentSimulator(); Env.Toggles.bEnableHydrology)
		{
			Env.EnsureSized(MutableField.GetNumCells());
			const auto Depths = Env.GetWaterDepthCells();
			auto Cells = Env.GetElementCellsMutable();
			for (int32 Index = 0; Index < Depths.Num(); ++Index)
			{
				Cells[Index].bFrozenSurface = FWSFHydrologyStepConfig::CanFreezeDepth(
					Depths[Index], Env.HydrologyConfig.MaxFreezableDepth);
			}
			Env.RefreshHazardCosts(MutableField);
		}
		Sim.AnnounceBanner(FText::FromString(TEXT("朔风凛冽 · 寒潮来袭")), 2.5f);
		break;

	default:
		break;
	}

	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxBreachDamFlood()
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	FWSFBattleField25D& MutableField = Sim.GetBattleFieldMutable();
	if (!MutableField.IsValidGrid())
	{
		return FReply::Handled();
	}

	FWSFEnvironmentSimulator& Env = Sim.GetEnvironmentSimulator();
	if (!Env.Toggles.bEnableHydrology || !Env.Toggles.bEnableTerrainDeform)
	{
		Sim.AnnounceBanner(FText::FromString(TEXT("决堤需要启用水文和地形形变")), 2.0f);
		return FReply::Handled();
	}

	// 每行只合并相邻坝格。用格心界定破障区，不让两段坝之间的障碍被大矩形一并清除。
	// 涌水范围额外扩展三格，相邻段重叠时按最低水位合并，不累加水深。
	bool bFoundDam = false;
	for (int32 Y = 0; Y < MutableField.GridHeight; ++Y)
	{
		for (int32 X = 0; X < MutableField.GridWidth; ++X)
		{
			if (!Sim.GetCellElement(X, Y).bWaterDamBarrier)
			{
				continue;
			}
			bFoundDam = true;
			const int32 First = X;
			while (X + 1 < MutableField.GridWidth && Sim.GetCellElement(X + 1, Y).bWaterDamBarrier)
			{
				++X;
			}
			Sim.BreachObstacleRect(MutableField.CellToWorldCenter(First, Y), MutableField.CellToWorldCenter(X, Y));
			for (int32 Row = FMath::Max(0, Y - 3); Row <= FMath::Min(MutableField.GridHeight - 1, Y + 3); ++Row)
			{
				for (int32 Col = FMath::Max(0, First - 3); Col <= FMath::Min(MutableField.GridWidth - 1, X + 3); ++Col)
				{
					if (!Sim.GetCellElement(Col, Row).HasHydraulicStructure())
					{
						Sim.GetCellElementMutable(Col, Row).bFrozenSurface = 0;
						Env.SetWaterDepth(MutableField, Col, Row, FMath::Max(Env.GetWaterDepth(MutableField, Col, Row), 210.0f));
					}
				}
			}
		}
	}

	if (!bFoundDam)
	{
		// 无预设堤坝时保留上游注水入口，避开不可淹没的水工设施。
		const int32 MidX = MutableField.GridWidth / 2;
		for (int32 Y = 0; Y < FMath::Min(MutableField.GridHeight, 10); ++Y)
		{
			for (int32 X = FMath::Max(0, MidX - 6); X <= FMath::Min(MutableField.GridWidth - 1, MidX + 6); ++X)
			{
				if (!Sim.GetCellElement(X, Y).HasHydraulicStructure())
				{
					Sim.GetCellElementMutable(X, Y).bFrozenSurface = 0;
					Env.SetWaterDepth(MutableField, X, Y, Env.GetWaterDepth(MutableField, X, Y) + 240.0f);
				}
			}
		}
	}
	Env.RefreshHazardCosts(MutableField);

	Sim.AnnounceBanner(FText::FromString(TEXT("决堤放水 · 浊浪排空淹没低地！")), 2.8f);
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxCenterFire()
{
	UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem();
	if (!Sub)
	{
		return FReply::Handled();
	}

	FWSFBattleSimulation& Sim = Sub->GetSimulation();
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	if (!Field.IsValidGrid())
	{
		return FReply::Handled();
	}
	const FVector2f Center2D = Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * (Field.CellSize * 0.5f);
	constexpr float FireRadius = 520.0f;
	if (!Sim.GetEnvironmentSimulator().Toggles.bEnableElements)
	{
		Sim.AnnounceBanner(FText::FromString(TEXT("点火需要启用元素演算")), 2.0f);
		return FReply::Handled();
	}
	const FVector2f DownwindDir = Sim.GetEnvironment().WindDirection.GetSafeNormal();
	Sim.ApplySurfaceElementCircle(Center2D + DownwindDir * 500.0f, 620.0f, EWSFBuiltinElementType::FlammableOil, 160);
	Sim.ApplySurfaceElementCircle(Center2D, FireRadius, EWSFBuiltinElementType::Fire, 110);
	// 地表反应可能立即熄火。只检查本次施加范围，避免其他区域的火焰造成误报。
	bool bBurning = false;
	const FIntPoint CenterCell = Field.WorldToCell(Center2D);
	const int32 Reach = FMath::CeilToInt(FireRadius / Field.CellSize);
	const int32 MaxY = FMath::Min(Field.GridHeight - 1, CenterCell.Y + Reach);
	const int32 MaxX = FMath::Min(Field.GridWidth - 1, CenterCell.X + Reach);
	for (int32 Y = FMath::Max(0, CenterCell.Y - Reach); Y <= MaxY && !bBurning; ++Y)
	{
		for (int32 X = FMath::Max(0, CenterCell.X - Reach); X <= MaxX; ++X)
		{
			const FWSFCellElementState& Cell = Sim.GetCellElement(X, Y);
			if (Cell.HasActiveElement() && Cell.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)
				&& FVector2f::DistSquared(Field.CellToWorldCenter(X, Y), Center2D) <= FMath::Square(FireRadius))
			{
				bBurning = true;
				break;
			}
		}
	}
	Sim.AnnounceBanner(FText::FromString(bBurning ? TEXT("中路火起") : TEXT("中路未形成火势")), 2.6f);
	return FReply::Handled();
}

void SWSFBattleTacticalOverlay::RefreshReinforcementsIfNeeded()
{
	const auto* Sub = GetEditableSubsystem();
	if (!Sub || !Reinforcements || ReinforcementSession == Sub->GetSessionRevision()) { return; }
	ReinforcementSession = Sub->GetSessionRevision();
	Reinforcements->ClearChildren();
	const auto* Scene = AWSFBattleScenario::Find(Sub->GetWorld());
	const auto* Preset = Scene && Scene->IsReady() ? Scene->GetActivePreset() : nullptr;
	if (!Preset || !Preset->TroopTable) { return; }

	const auto& Sim = Sub->GetSimulation();
	const auto AddButton = [&](const FWSFSquadSpawnSnapshot& Snapshot)
	{
		const auto Name = Snapshot.TroopRowName;
		const auto* Row = Preset->TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("SandboxReserve"), false);
		const auto Label = Row && !Row->DisplayName.IsEmpty() ? Row->DisplayName.ToString() : Name.ToString();
		const auto Side = Snapshot.FactionId == Sim.GetRightFactionId() ? TEXT("右") : TEXT("左");
		auto Button = MakeStyledActionButton(
			FText::FromString(FString::Printf(TEXT("+ %s侧援军  %s ×%d"), Side, *Label, Snapshot.InitialSoldierCount)),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement, Snapshot, ReinforcementSession),
			FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 28.0f), 10);
		Button->SetTag(FName(*FString::Printf(TEXT("WSF.Reserve.%s"), *Name.ToString())));
		Button->SetToolTipText(FText::FromString(FString::Printf(TEXT("%s  (%.0f, %.0f)"), *Name.ToString(),
			Snapshot.DeployOffset2D.X, Snapshot.DeployOffset2D.Y)));
		Reinforcements->AddSlot().AutoHeight().Padding(1.5f)[Button];
	};

	TArray<AWSFExperimentReservePoint*> Points;
	for (TActorIterator<AWSFExperimentReservePoint> It(Sub->GetWorld()); It; ++It) { Points.Add(*It); }
	if (!Points.IsEmpty())
	{
		Points.Sort([](const auto& A, const auto& B) { return A.GetPathName() < B.GetPathName(); });
		for (const auto* Point : Points) { AddButton(Point->Describe(Sim)); }
		return;
	}

	// 旧地图没有单独的增援起点。每个候选兵种沿用主队编制、阵型与朝向，落在主队起点与己方边界之间。
	// 不搜索空位，不绕过碰撞或边界。场地过窄时由内容作者摆放独立起点。
	const auto* Primary = Sim.GetSquads().FindByPredicate([Scene](const auto& Squad) { return Squad.SquadId == Scene->GetPrimarySquad(); });
	if (!Primary) { return; }
	for (TActorIterator<AWSFSquadSpawner> It(Sub->GetWorld()); It; ++It)
	{
		if (It->SquadNumber != Primary->SquadId.GetIndex()) { continue; }
		const auto& Field = Sim.GetBattleField();
		const auto Start = It->GetActorLocation();
		const float Edge = Field.Origin2D.X + (It->bRightSide ? Field.GridWidth * Field.CellSize : 0.0f);
		const FVector2f Position((Edge + float(Start.X)) * 0.5f, float(Start.Y));
		for (FName Name : Scene->GetTroopNames())
		{
			AddButton({FWSFSquadId(), Primary->FactionId, Name, Primary->InitialCount,
				Position, float(It->GetActorRotation().Yaw), It->Formation});
		}
		break;
	}
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement(FWSFSquadSpawnSnapshot Snapshot, uint64 Session)
{
	auto* Sub = GetEditableSubsystem();
	if (!Sub || Sub->GetSessionRevision() != Session) { return FReply::Handled(); }
	auto* Scene = AWSFBattleScenario::Find(Sub->GetWorld());
	if (Scene && Scene->IsReady() && Scene->GetActivePreset())
	{
		DeployReserve(Snapshot, Session, *Scene->GetActivePreset(), Scene->GetCrowd());
	}
	return FReply::Handled();
}

bool SWSFBattleTacticalOverlay::DeployReserve(const FWSFSquadSpawnSnapshot& Snapshot, uint64 Session,
	const UWSFBattleScenarioAsset& Preset, AWSFBattleCrowdRendererActor* Crowd)
{
	auto* Sub = GetEditableSubsystem();
	if (!Sub || Sub->GetSessionRevision() != Session) { return false; }
	auto& Sim = Sub->GetSimulation();
	const FName Name = Snapshot.TroopRowName;
	const auto* Row = Preset.TroopTable ? Preset.TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("SandboxReserve"), false) : nullptr;
	if (!Row)
	{
		Sim.AnnounceBanner(FText::FromString(FString::Printf(TEXT("剧本缺少增援兵种 %s"), *Name.ToString())), 2.2f);
		return false;
	}
	// 同行共享表现批次。只有首次引入新行才加载并绑定表现，避免清空已经显示的同种军团。
	if (!Sim.GetSquads().ContainsByPredicate([Name](const auto& Squad) { return Squad.TroopRowName == Name; }))
	{
		if (!Row->VisualAsset.IsNull())
		{
			const auto* Visual = Row->VisualAsset.LoadSynchronous();
			if (!Crowd || !Visual || !Crowd->BindTroopVisual(Name, *Visual))
			{
				Sim.AnnounceBanner(FText::FromString(TEXT("增援兵种表现资源加载失败")), 2.2f);
				return false;
			}
		}
		else if (!Preset.bAllowFallbackVisuals)
		{
			Sim.AnnounceBanner(FText::FromString(TEXT("增援兵种缺少表现资源")), 2.2f);
			return false;
		}
	}

	if (!Sim.SpawnSquad(Snapshot, *Row).IsValid())
	{
		Sim.AnnounceBanner(FText::FromString(TEXT("当前阶段、兵种配置或部署位置不允许增援")), 2.2f);
		return false;
	}
	Sim.AnnounceBanner(FText::FromString(Sim.GetSquads().Last().DisplayName.ToString() + TEXT(" 援军抵达")), 2.2f);
	return true;
}

// 每个调节器只改对应读数，不代发军令，也不隐式联动其他规则。
FReply SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
		{
			Cfg->DownwindFireSpreadBoost = FMath::Clamp(Cfg->DownwindFireSpreadBoost + Delta, 1.0f, 6.0f);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus(float Delta, bool bRange)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
		{
			float& Bonus = bRange ? Cfg->HighGroundRangeBonusPerCliff : Cfg->HighGroundDamageBonusPerCliff;
			Bonus = FMath::Clamp(Bonus + Delta, 0.0f, bRange ? 0.85f : 0.75f);
		}
	}
	return FReply::Handled();
}

FReply SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance(float Delta)
{
	if (UWSFBattleWorldSubsystem* Sub = GetEditableSubsystem())
	{
		if (UWSFBattleRuleConfig* Cfg = Sub->GetSimulation().GetRuleConfigMutable())
		{
			Cfg->GlobalBracingMassScale = FMath::Clamp(Cfg->GlobalBracingMassScale + Delta, 0.25f, 3.50f);
		}
	}
	return FReply::Handled();
}

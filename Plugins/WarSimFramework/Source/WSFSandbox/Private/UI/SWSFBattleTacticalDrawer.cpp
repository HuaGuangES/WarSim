// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Engine/World.h"
#include "Styling/CoreStyle.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "UI/WSFBattleSandboxMode.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "WSFBattleEnvironmentState.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFBattleTacticalDrawer.cpp
 * @brief 调试抽屉布局。编组、时辰、天气与规则调节器各自构建，持久状态和增援容器仍由主控件持有。
 */

namespace WSFTacticalDrawer
{
	static TSharedRef<SWidget> MakeSectionHeader(const TCHAR* HeaderText)
	{
		return SNew(STextBlock)
			.Text(FText::FromString(HeaderText))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10))
			.ColorAndOpacity(WSFSandboxUIColors::TextGold);
	}
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildRosterControls()
{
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

	return SNew(SVerticalBox)
		.Visibility_Lambda([Mode]() { return Mode.IsValid() && Mode->HasRoster() ? EVisibility::Visible : EVisibility::Collapsed; })
		+ SVerticalBox::Slot().AutoHeight()[WSFTacticalDrawer::MakeSectionHeader(TEXT("编组对照 · 改编会重新布阵"))]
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
		];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::MakeRuleStepper(const TCHAR* Title,
	const TAttribute<FText>& ValueAttr, FOnClicked MinusAction, FOnClicked PlusAction)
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
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildTimeOfDayButtons()
{
	const auto MakeButton = [this](const TCHAR* Label, float Time, bool bHighlight = false)
	{
		const auto& Tint = bHighlight ? WSFSandboxUIColors::BtnStratagemAzure : WSFSandboxUIColors::BtnIdleSlate;
		return MakeStyledActionButton(FText::FromString(Label),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxTimeOfDay, Time),
			FSlateColor(Tint), FVector2D(bHighlight ? 76.0f : 54.0f, 26.0f), 10);
	};
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(0.95f).Padding(1.5f) [ MakeButton(TEXT("破晓"), WSFTimeOfDayNormalized::Dawn) ]
		+ SHorizontalBox::Slot().FillWidth(0.95f).Padding(1.5f) [ MakeButton(TEXT("白昼"), WSFTimeOfDayNormalized::Noon) ]
		+ SHorizontalBox::Slot().FillWidth(0.95f).Padding(1.5f) [ MakeButton(TEXT("黄昏"), WSFTimeOfDayNormalized::Dusk) ]
		+ SHorizontalBox::Slot().FillWidth(1.15f).Padding(1.5f) [ MakeButton(TEXT("子夜夜战"), WSFTimeOfDayNormalized::Midnight, true) ];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildWeatherRow(const TCHAR* First, int32 FirstPreset,
	const TCHAR* Second, int32 SecondPreset)
{
	const auto MakeButton = [this](const TCHAR* Label, int32 Preset)
	{
		return MakeStyledActionButton(FText::FromString(Label),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxWeatherPreset, Preset),
			FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 26.0f), 10);
	};
	return SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f) [ MakeButton(First, FirstPreset) ]
		+ SHorizontalBox::Slot().FillWidth(1.0f).Padding(1.5f) [ MakeButton(Second, SecondPreset) ];
}

TSharedRef<SWidget> SWSFBattleTacticalOverlay::BuildRightSandboxDrawer()
{
	const FSlateBrush* WhiteBrush = FCoreStyle::Get().GetBrush("WhiteBrush");

	using WSFTacticalDrawer::MakeSectionHeader;
	auto MakeDebugToggleRow = [this](const TCHAR* Label, EWSFBattleDebugLayerFlags LayerFlag) -> TSharedRef<SWidget>
	{
		return MakeStyledActionButton(
			FText::FromString(Label),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickToggleDebugLayer, LayerFlag),
			TAttribute<FSlateColor>::CreateSP(this, &SWSFBattleTacticalOverlay::GetDebugLayerButtonTint, LayerFlag),
			FVector2D(258.0f, 25.0f),
			10, /*bRequiresEdit=*/false);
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
					TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetSandboxDrawerToggleLabel),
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
						BuildRosterControls()
					]

					// 五个透视层与键盘快捷键共用开关。
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("【透视调试层 (F1~F5)】")) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F1] 碰撞与驻定质量"), EWSFBattleDebugLayerFlags::F1_CollisionAndMass) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F2] 阵型槽位牵引"), EWSFBattleDebugLayerFlags::F2_FormationAndSlots) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F3] 2.5D流场与斜坡"), EWSFBattleDebugLayerFlags::F3_FlowFieldAndCliffs) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f) [ MakeDebugToggleRow(TEXT("[F4] 双轨弹道与索敌"), EWSFBattleDebugLayerFlags::F4_BallisticsAndSight) ]
					+ SScrollBox::Slot().Padding(0.0f, 1.5f, 0.0f, 8.0f) [ MakeDebugToggleRow(TEXT("[F5] 夜战火光视野圈"), EWSFBattleDebugLayerFlags::F5_NightIllumination) ]

					// 时辰与天气独立切换，保留每行在抽屉中的滚动位置。
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("时辰光影 (连续天时 / 火光即视野)")) ]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						BuildTimeOfDayButtons()
					]

					// 天气与风场预设。
					+ SScrollBox::Slot().Padding(0.0f, 2.0f, 0.0f, 4.0f) [ MakeSectionHeader(TEXT("天象与风向反应")) ]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 3.0f)
					[
						BuildWeatherRow(TEXT("晴朗东风"), 0, TEXT("狂风助火"), 1)
					]
					+ SScrollBox::Slot().Padding(0.0f, 0.0f, 0.0f, 8.0f)
					[
						BuildWeatherRow(TEXT("暴雨灭火化泥"), 2, TEXT("严寒冰封河道"), 3)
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
						MakeRuleStepper(
							TEXT("顺风火势"),
							TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetFireBoostRuleValueText),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost, -0.25f),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustFireSpreadBoost, 0.25f))
					]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeRuleStepper(
							TEXT("高地伤害"),
							TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetHighGroundRuleValueText, false),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, -0.05f, false),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, 0.05f, false))
					]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeRuleStepper(
							TEXT("高地射程"),
							TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetHighGroundRuleValueText, true),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, -0.05f, true),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustHighGroundBonus, 0.05f, true))
					]
					+ SScrollBox::Slot().Padding(0.0f, 2.0f)
					[
						MakeRuleStepper(
							TEXT("驻定抗冲"),
							TAttribute<FText>::CreateSP(this, &SWSFBattleTacticalOverlay::GetBraceRuleValueText),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance, -0.15f),
							FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickAdjustBraceResistance, 0.15f))
					]
				]
			]
		];
}

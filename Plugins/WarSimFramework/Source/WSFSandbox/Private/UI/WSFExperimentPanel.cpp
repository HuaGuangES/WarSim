// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFExperimentDirectory.h"
#include "Styling/CoreStyle.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFDirectoryUI
{
	const FLinearColor Ink(.012f, .032f, .046f, .97f);
	const FLinearColor Tile(.038f, .085f, .096f);
	const FLinearColor Jade(.065f, .28f, .25f);
	const FLinearColor Gold(.96f, .69f, .30f);
	const FLinearColor Muted(.53f, .70f, .73f);

	static TSharedRef<STextBlock> Label(const FString& Text, int32 Size, FLinearColor Color = FLinearColor::White)
	{
		return SNew(STextBlock).Text(FText::FromString(Text)).ColorAndOpacity(Color)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), Size));
	}

	static TSharedRef<SBorder> Surface(FLinearColor Color, FMargin Padding)
	{
		return SNew(SBorder).BorderImage(FCoreStyle::Get().GetBrush("WhiteBrush"))
			.BorderBackgroundColor(Color).Padding(Padding);
	}

	/** 避免默认按钮再次压暗底色，保留悬停与按下反馈。 */
	static const FButtonStyle* FlatButton()
	{
		static const FButtonStyle Style = []()
		{
			FSlateBrush Normal = *FCoreStyle::Get().GetBrush("WhiteBrush");
			FSlateBrush Hover = Normal;
			FSlateBrush Pressed = Normal;
			Normal.TintColor = FLinearColor(.82f, .82f, .82f);
			Pressed.TintColor = FLinearColor(.64f, .64f, .64f);
			return FButtonStyle().SetNormal(Normal).SetHovered(Hover).SetPressed(Pressed);
		}();
		return &Style;
	}

	static TSharedRef<SButton> Button(FName Tag, const FString& Text, FOnClicked Click, bool bPrimary = false)
	{
		return SNew(SButton).Tag(Tag).ButtonStyle(FlatButton()).OnClicked(Click).HAlign(HAlign_Center).VAlign(VAlign_Center)
			.ContentPadding(FMargin(14, 8)).ButtonColorAndOpacity(bPrimary ? Gold : Tile)
			[ Label(Text, 13, bPrimary ? Ink : FLinearColor::White) ];
	}
}

TSharedRef<SWidget> UWSFExperimentWorld::BuildMenu()
{
	using namespace WSFDirectoryUI;
	if (!Entry()) { return Label(Feedback.IsEmpty() ? FString(TEXT("目录中没有可用的实验")) : Feedback, 16); }
	auto List = SNew(SScrollBox).Tag(TEXT("WSF.Entries"));
	for (int32 I = 0; I < Menu->Settings.Entries.Num(); ++I)
	{
		const int32 Number = Menu->Settings.Entries[I].DisplayNumber;
		List->AddSlot().Padding(0, 0, 0, 5)
		[
			SNew(SBox).HeightOverride(42)
			[
				SNew(SButton).Tag(FName(*FString::Printf(TEXT("WSF.Entry%d"), I))).ButtonStyle(FlatButton()).HAlign(HAlign_Left).VAlign(VAlign_Center).ContentPadding(FMargin(18, 0))
				.ButtonColorAndOpacity_Lambda([this, I]() { return Selection == I ? Jade : Tile; })
				.OnClicked_Lambda([this, I]() { Select(I); return FReply::Handled(); })
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 18, 0)[Label(FString::Printf(TEXT("%02d"), Number == INDEX_NONE ? I + 1 : Number), 15, Gold)]
					+ SHorizontalBox::Slot().AutoWidth()[Label(Menu->Settings.Entries[I].Title, 15)]
				]
			]
		];
	}

	auto Main = Surface(Ink, FMargin(32, 24));
	auto Details = SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Bold"), 22)).ColorAndOpacity(FLinearColor::White)
			.Text_Lambda([this]() { return FText::FromString(Entry()->Title); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 16)
		[
			SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 13))
			.ColorAndOpacity(Muted).AutoWrapText(true).Text_Lambda([this]() { return FText::FromString(Entry()->Hint); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 20, 0)[Label(TEXT("预设"), 14, Muted)]
			+ SHorizontalBox::Slot()
			[
				SNew(SButton).Tag(TEXT("WSF.Preset")).ButtonStyle(FlatButton()).ButtonColorAndOpacity(Tile).ContentPadding(FMargin(12, 8))
				.IsEnabled_Lambda([this]() { return Entry()->Presets.Num() > 1; })
				.OnClicked_Lambda([this]() { Cycle(); return FReply::Handled(); })
				[
					SNew(STextBlock).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 14))
					.ColorAndOpacity(FLinearColor::White).Text_Lambda([this]()
					{
						const auto& All = Entry()->Presets;
						const int32 Index = Draft().Preset;
						if (!All.IsValidIndex(Index)) { return FText::FromString(TEXT("不可用")); }
						return FText::FromString(All[Index].Label + (All.Num() > 1 ? TEXT("      切换  ›") : TEXT("")));
					})
				]
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox).Visibility_Lambda([this]() { return Entry()->bMapDefaults ? EVisibility::Collapsed : EVisibility::Visible; })
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 20, 0)[Label(TEXT("种子"), 14, Muted)]
			+ SHorizontalBox::Slot()
			[
				SAssignNew(SeedField, SEditableTextBox).Tag(TEXT("WSF.Seed")).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 14))
				.Padding(FMargin(12, 7)).Text(FText::FromString(Draft().Seed)).SelectAllTextWhenFocused(true)
				.OnTextChanged_Lambda([this](const FText& Text) { EditSeed(Text.ToString()); })
			]
		]
		+ SVerticalBox::Slot().VAlign(VAlign_Center)
		[
			SNew(STextBlock).ColorAndOpacity(Gold).Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 12))
			.AutoWrapText(true).Text_Lambda([this]() { return FText::FromString(Message()); })
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 10, 0)
			[Button(TEXT("WSF.Defaults"), TEXT("恢复默认"), FOnClicked::CreateLambda([this]() { ResetDraft(); return FReply::Handled(); }))]
			+ SHorizontalBox::Slot()
			[Button(TEXT("WSF.Enter"), TEXT("进入演武场   ›"), FOnClicked::CreateLambda([this]() { Enter(); return FReply::Handled(); }), true)]
		];

	Main->SetContent(SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 5)[Label(TEXT("W A R S I M     /     交互实验"), 11, Gold)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 22)[Label(Menu->Settings.Title, 26)]
		+ SVerticalBox::Slot()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(.43f)[List]
			+ SHorizontalBox::Slot().AutoWidth().Padding(26, 0)[SNew(SBox).WidthOverride(1)[Surface(Tile, FMargin(0))]]
			+ SHorizontalBox::Slot().FillWidth(.57f)[Details]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 18, 0, 0)[Label(Menu->Settings.Upcoming, 11, Muted)]);
	auto Backdrop = Surface(FLinearColor(.005f, .015f, .022f, .45f), FMargin(16));
	Backdrop->SetContent(SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
		[ SNew(SBox).WidthOverride(860).HeightOverride(566)[Main] ]);
	return Backdrop;
}

TSharedRef<SWidget> UWSFExperimentWorld::BuildReturn()
{
	using namespace WSFDirectoryUI;
	// 关卡拥有输入。仅按钮拦截点击，静态的开局读数和剩余视口均允许原有拾取。
	auto Strip = Surface(Ink, FMargin(5, 3));
	Strip->SetVisibility(EVisibility::SelfHitTestInvisible);
	Strip->SetContent(SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth()
		[Button(TEXT("WSF.Return"), TEXT("‹  返回目录"), FOnClicked::CreateLambda([this]() { Return(); return FReply::Handled(); }))]
		+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
		[SNew(SBox).Visibility(bFailed ? EVisibility::Collapsed : EVisibility::SelfHitTestInvisible)
			[Button(TEXT("WSF.Retry"), TEXT("原条件重试"), FOnClicked::CreateLambda([this]() { Retry(); return FReply::Handled(); }))]]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(10, 0)
		[SNew(SBox).MaxDesiredWidth(420).Visibility(EVisibility::HitTestInvisible)[SNew(STextBlock).ColorAndOpacity(Gold)
			.Font(FCoreStyle::GetDefaultFontStyle(TEXT("Regular"), 11)).AutoWrapText(true)
			.Text_Lambda([this]() { return FText::FromString(Message()); })]]);
	// 行军栏按画布像素缩放，Slate 使用视口 DPI。保留顶部空间，避免覆盖原关卡的兵种切换。
	return SNew(SVerticalBox).Visibility(EVisibility::SelfHitTestInvisible)
		+ SVerticalBox::Slot().FillHeight(.2f)[SNullWidget::NullWidget]
		+ SVerticalBox::Slot().FillHeight(.8f).HAlign(HAlign_Left).VAlign(VAlign_Top).Padding(12, 0)
		[SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)[Strip]];
}

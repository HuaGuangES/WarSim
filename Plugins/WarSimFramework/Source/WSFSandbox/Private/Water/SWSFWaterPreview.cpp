// Copyright WarSim Team. All Rights Reserved.

#include "Water/SWSFWaterPreview.h"

#include "Brushes/SlateRoundedBoxBrush.h"
#include "Internationalization/Internationalization.h"
#include "Styling/CoreStyle.h"
#include "Rendering/DrawElements.h"
#include "Widgets/SLeafWidget.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScaleBox.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFWaterPreviewUI
{
	static constexpr FLinearColor Amber(1.f, .68f, .26f);
	static constexpr FLinearColor Aqua(0.26f, 0.88f, 0.96f);
	static constexpr FLinearColor Caption(0.65f, 0.76f, 0.81f);

	// 键帽只作图例。整棵控件树不参与命中测试，也没有可获取键盘焦点的按钮。
	static TSharedRef<SWidget> Key(const TCHAR* Letter, const TCHAR* Action, TSharedPtr<STextBlock>* Label = nullptr)
	{
		static const FSlateRoundedBoxBrush Cap(FLinearColor(0.07f, 0.13f, 0.17f, 0.86f), 4.f,
			FLinearColor(0.36f, 0.63f, 0.72f, 0.32f), 1.f);
		const auto Text = SNew(STextBlock).Text(FText::FromString(Action))
			.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).ColorAndOpacity(Caption);
		if (Label) { *Label = Text; }
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).WidthOverride(22.f).HeightOverride(21.f)
				[
					SNew(SBorder).BorderImage(&Cap).Padding(0.f).HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text(FText::FromString(Letter))
						.Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).ColorAndOpacity(Aqua)
					]
				]
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6.f, 0.f, 0.f, 0.f)[Text];
	}

	static TSharedRef<SWidget> Metric(const TCHAR* Name, float MinWidth, TSharedPtr<STextBlock>& Value)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 7.f, 0.f)
			[
				SNew(STextBlock).Text(FText::FromString(Name))
				.Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).ColorAndOpacity(Caption)
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SBox).MinDesiredWidth(MinWidth).HAlign(HAlign_Right)
				[
					SAssignNew(Value, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 13))
					.ColorAndOpacity(Aqua)
				]
			];
	}
}

/** 两条曲线使用同一时间轴和量纲。只在新水文步提交时记录一次，暂停与渲染帧率均不改变采样。 */
class SWSFWaterHistory final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFWaterHistory) {}
	SLATE_END_ARGS()

	void Construct(const FArguments&) { SetCanTick(false); }

	void Push(int32 Step, FVector2f Sample)
	{
		if (Step == 0) { Values.Reset(); }
		if (Values.Num() == Step && Step <= 160)
		{
			Values.Add(Sample);
			Invalidate(EInvalidateWidgetReason::Paint);
		}
	}

	virtual FVector2D ComputeDesiredSize(float) const override { return FVector2D(360., 39.); }

	virtual int32 OnPaint(const FPaintArgs&, const FGeometry& Geometry, const FSlateRect&,
		FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle&, bool) const override
	{
		if (Values.Num() < 2) { return Layer; }
		float Low = Values[0].X;
		float High = Low;
		for (const auto& V : Values)
		{
			Low = FMath::Min3(Low, V.X, V.Y);
			High = FMath::Max3(High, V.X, V.Y);
		}
		const float W = Geometry.GetLocalSize().X;
		const float H = Geometry.GetLocalSize().Y - 5.f;
		const float Range = FMath::Max(High - Low, .01f);
		const float Spacing = W / FMath::Max(100, Values.Num() - 1);
		const auto Draw = [&](TArray<FVector2f> Points, FLinearColor Color, float Width)
		{
			FSlateDrawElement::MakeLines(Out, ++Layer, Geometry.ToPaintGeometry(), MoveTemp(Points),
				ESlateDrawEffect::None, Color, true, Width);
		};
		// 竖线每十刻一条，即两秒。初始横轴展示二十秒，超长河程延伸时保持两条曲线对齐。
		for (float X = 0.f; X <= W; X += 10.f * Spacing)
		{
			Draw({FVector2f(X, 1.f), FVector2f(X, H + 4.f)}, FLinearColor(.34f,.55f,.64f,.22f), 1.f);
			if (Spacing <= 0.f) { break; }
		}
		for (int32 Index = 0; Index < 2; ++Index)
		{
			TArray<FVector2f> Points;
			Points.Reserve(Values.Num());
			for (int32 I = 0; I < Values.Num(); ++I)
			{
				Points.Emplace(I * Spacing, 2.5f + H * (High - Values[I][Index]) / Range);
			}
			Draw(MoveTemp(Points), Index == 0 ? WSFWaterPreviewUI::Aqua : WSFWaterPreviewUI::Amber, 1.8f);
		}
		return Layer;
	}

private:
	TArray<FVector2f> Values;
};

void SWSFWaterPreview::Construct(const FArguments& InArgs)
{
	using namespace WSFWaterPreviewUI;
	SetCanTick(false);
	static const FSlateRoundedBoxBrush Panel(FLinearColor(0.007f, 0.017f, 0.027f, 0.88f), 10.f,
		FLinearColor(0.26f, 0.65f, 0.75f, 0.26f), 1.f);
	static const FSlateRoundedBoxBrush Badge(FLinearColor(0.024f, 0.18f, 0.22f, 0.80f), 5.f);

	const auto Status = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0.f, 0.f, 12.f, 0.f)
		[
			SNew(STextBlock).Text(FText::FromString(TEXT("水体演示")))
			.Font(FCoreStyle::GetDefaultFontStyle("Bold", 13)).ColorAndOpacity(FLinearColor::White)
		]
		+ SHorizontalBox::Slot().FillWidth(1.f).HAlign(HAlign_Left).VAlign(VAlign_Center)
		[
			SNew(SBorder).BorderImage(&Badge).Padding(9.f, 3.f)
			[
				SAssignNew(PhaseText, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 11))
				.ColorAndOpacity(Aqua)
			]
		]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(20.f, 0.f, 0.f, 0.f)
		[Metric(TEXT("峰值抬升"), 70.f, RiseText)]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(20.f, 0.f, 0.f, 0.f)
		[Metric(TEXT("新增漫滩"), 87.f, AreaText)];

	auto Keys = SNew(SHorizontalBox);
	auto AddKey = [&](const TCHAR* Letter, const TCHAR* Action, TSharedPtr<STextBlock>* Label = nullptr)
	{
		Keys->AddSlot().AutoWidth().Padding(9.f, 0.f)[Key(Letter, Action, Label)];
	};
	AddKey(TEXT("1"), TEXT("注水"));
	AddKey(TEXT("2"), TEXT("退水"));
	AddKey(TEXT("3"), TEXT("自动"));
	AddKey(TEXT("4"), TEXT("降雨"));
	AddKey(TEXT("5"), TEXT("放晴"));
	AddKey(TEXT("P"), TEXT("暂停"), &PauseAction);
	AddKey(TEXT("R"), TEXT("复位"));
	AddKey(TEXT("V"), TEXT("视角"));
	AddKey(TEXT("H"), TEXT("退出"));

	const auto BasicKeys = Keys;
	Keys = SNew(SHorizontalBox);
	TourKeys = Keys;
	AddKey(TEXT("6"), TEXT("泉井补给"));
	AddKey(TEXT("7"), TEXT("开闸与决堤"));
	AddKey(TEXT("8"), TEXT("积雪与破冰"));
	AddKey(TEXT("9"), TEXT("农田灌溉"));
	AddKey(TEXT("0"), TEXT("下游洪峰"));
	TourKeys->SetVisibility(EVisibility::Collapsed);

	PlotRow = SNew(SHorizontalBox)
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[SAssignNew(FirstSeries, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).ColorAndOpacity(Aqua)]
		+ SHorizontalBox::Slot().FillWidth(1.f).Padding(16.f, 0.f)[SAssignNew(History, SWSFWaterHistory)]
		+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
		[SAssignNew(SecondSeries, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Bold", 10)).ColorAndOpacity(Amber)];
	HidePlot();

	// 底部留白在缩放区域外。窄视口只等比缩小内容，宽视口保持原字号。
	ChildSlot.Padding(12.f, 0.f, 12.f, 28.f)
	[
		SNew(SScaleBox).Stretch(EStretch::ScaleToFit).StretchDirection(EStretchDirection::DownOnly)
		.HAlign(HAlign_Center).VAlign(VAlign_Bottom)
		[
			SNew(SBorder).BorderImage(&Panel).Padding(15.f, 9.f)
			[
				SAssignNew(Pages, SWidgetSwitcher)
				+ SWidgetSwitcher::Slot()[Key(TEXT("H"), TEXT("水体演示"))]
				+ SWidgetSwitcher::Slot()
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(9.f, 0.f, 9.f, 9.f)[Status]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(9.f, 0.f, 9.f, 9.f)
					[SAssignNew(BudgetText, STextBlock).Font(FCoreStyle::GetDefaultFontStyle("Regular", 11)).ColorAndOpacity(Caption)]
					+ SVerticalBox::Slot().AutoHeight().Padding(12.f, 0.f)[PlotRow.ToSharedRef()]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)[BasicKeys]
					+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0.f, 6.f, 0.f, 0.f)[Keys]
				]
			]
		]
	];
}

void SWSFWaterPreview::Plot(int32 Step, const TCHAR* First, const TCHAR* Second, double A, double B)
{
	if (Step == 0)
	{
		FirstSeries->SetText(FText::FromString(First));
		SecondSeries->SetText(FText::FromString(Second));
		PlotRow->SetVisibility(EVisibility::HitTestInvisible);
	}
	History->Push(Step, FVector2f(float(A), float(B)));
}

void SWSFWaterPreview::HidePlot()
{
	PlotRow->SetVisibility(EVisibility::Collapsed);
}

void SWSFWaterPreview::ShowHint()
{
	if (Pages->GetActiveWidgetIndex() != 0) { Pages->SetActiveWidgetIndex(0); }
}

void SWSFWaterPreview::ShowPreview(const FString& Phase, float RiseCm, float FloodedM2, bool bPaused, const FString& Budget, bool bTour)
{
	TourKeys->SetVisibility(bTour ? EVisibility::HitTestInvisible : EVisibility::Collapsed);
	BudgetText->SetText(FText::FromString(Budget));
	if (Phase != LastPhase || bPaused != bWasPaused)
	{
		PhaseText->SetText(FText::FromString(bPaused ? Phase + TEXT(" · 已暂停") : Phase));
		LastPhase = Phase;
	}
	if (bPaused != bWasPaused)
	{
		PauseAction->SetText(FText::FromString(bPaused ? TEXT("继续") : TEXT("暂停")));
		bWasPaused = bPaused;
	}
	const int32 Cm = FMath::RoundToInt(RiseCm);
	if (Cm != LastRiseCm)
	{
		LastRiseCm = Cm;
		RiseText->SetText(FText::FromString(FString::Printf(TEXT("%.2f m"), Cm / 100.0)));
	}
	const int32 Area = FMath::RoundToInt(FloodedM2);
	if (Area != LastAreaM2)
	{
		LastAreaM2 = Area;
		AreaText->SetText(FText::Format(INVTEXT("{0} m²"), FText::AsNumber(Area)));
	}
	if (Pages->GetActiveWidgetIndex() != 1) { Pages->SetActiveWidgetIndex(1); }
}

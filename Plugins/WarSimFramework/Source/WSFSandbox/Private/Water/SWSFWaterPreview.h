// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Widgets/DeclarativeSyntaxSupport.h"
#include "Widgets/SCompoundWidget.h"

class STextBlock;
class SWidgetSwitcher;

/** 只读水文演示条。宿主负责键盘、时钟和视口挂载，控件不持有世界或仿真对象。 */
class SWSFWaterPreview final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFWaterPreview)
	{
		_Visibility = EVisibility::HitTestInvisible;
	}
	SLATE_END_ARGS()

	void Construct(const FArguments& InArgs);
	void ShowPreview(const FString& Phase, float RiseCm, float FloodedM2, bool bPaused, const FString& Budget, bool bTour = false);
	void ShowHint();
	void Plot(int32 Step, const TCHAR* First, const TCHAR* Second, double A, double B);
	void HidePlot();

private:
	TSharedPtr<SWidgetSwitcher> Pages;
	TSharedPtr<STextBlock> PhaseText;
	TSharedPtr<STextBlock> RiseText;
	TSharedPtr<STextBlock> AreaText;
	TSharedPtr<STextBlock> PauseAction;
	TSharedPtr<STextBlock> BudgetText;
	TSharedPtr<SWidget> TourKeys;
	TSharedPtr<SWidget> PlotRow;
	TSharedPtr<class SWSFWaterHistory> History;
	TSharedPtr<STextBlock> FirstSeries;
	TSharedPtr<STextBlock> SecondSeries;

	// 缓存显示精度下的值，避免水位在同一厘米内浮动时反复排版。
	FString LastPhase;
	int32 LastRiseCm = MIN_int32;
	int32 LastAreaM2 = MIN_int32;
	bool bWasPaused = false;
};

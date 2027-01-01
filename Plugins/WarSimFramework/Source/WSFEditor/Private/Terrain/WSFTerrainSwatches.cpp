// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainSwatches.h"

#include "Editor.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SUniformGridPanel.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SOverlay.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFTerrainPanel
{
	FText SurfaceLabel(const UWSFTerrainEdMode& Mode, int32 Index)
	{
		const auto& Profiles = Mode.GetProfiles();
		if (!Profiles.IsValidIndex(Index) || !IsValid(Profiles[Index])) { return FText::GetEmpty(); }
		const auto* Profile = Profiles[Index].Get();
		return Profile->DisplayName.IsEmpty() ? FText::FromName(Profile->GetFName()) : Profile->DisplayName;
	}

	/** 色块只保存序号，名称、颜色、锁和选中状态都取自当前关卡。更换同样大小的库也能直接刷新。 */
	static TSharedRef<SWidget> Swatch(TWeakObjectPtr<UWSFTerrainEdMode> Mode, int32 Index)
	{
		auto Name = [Mode, Index]()
		{
			return Mode.IsValid() ? SurfaceLabel(*Mode.Get(), Index) : FText::GetEmpty();
		};
		auto Color = [Mode, Index]()
		{
			return Mode.IsValid() && Mode->GetColors().IsValidIndex(Index)
				? Mode->GetColors()[Index] : FLinearColor(0.f, 0.f, 0.f, -1.f);
		};
		return SNew(SCheckBox)
			.Style(FAppStyle::Get(), "PaletteToolBar.Tab")
			.HAlign(HAlign_Fill).Padding(FMargin(5))
			.ToolTipText_Lambda(Name)
			.IsChecked_Lambda([Mode, Index]()
			{
				return Mode.IsValid() && Mode->Brush.PaletteIndex == Index ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Mode, Index](ECheckBoxState)
			{
				if (!Mode.IsValid() || !Mode->IsReady() || !Mode->CanAutoSave() || !Mode->GetProfiles().IsValidIndex(Index)) { return; }
				Mode->Brush.PaletteIndex = Index;
				Mode->bPickSurface = false;
				Mode->ClearBrushNotice();
				GEditor->RedrawLevelEditingViewports();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					// 自动着色取决于坡度和高程，没有唯一色值，保留清楚的文字标记。
					SNew(SOverlay).Visibility(EVisibility::HitTestInvisible)
					+ SOverlay::Slot()
					[
						SNew(SColorBlock).Size(FVector2D(68, 28))
						.AlphaDisplayMode(EColorBlockAlphaDisplayMode::Ignore)
						.Color_Lambda([Color]()
						{
							const auto Value = Color();
							return Value.A < 0.f ? FLinearColor(.055f, .055f, .055f) : Value;
						})
					]
					+ SOverlay::Slot().HAlign(HAlign_Center).VAlign(VAlign_Center)
					[
						SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont")).Text(FText::FromString(TEXT("自动配色")))
						.Visibility_Lambda([Color]() { return Color().A < 0.f ? EVisibility::Visible : EVisibility::Collapsed; })
					]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 3, 0)
					[
						SNew(SImage).Image(FAppStyle::GetBrush("Icons.Lock")).DesiredSizeOverride(FVector2D(12, 12))
						.Visibility_Lambda([Mode, Index]()
						{
							return Mode.IsValid() && Mode->LockedSurfaces.Contains(Index) ? EVisibility::Visible : EVisibility::Collapsed;
						})
					]
					+ SHorizontalBox::Slot().FillWidth(1)
					[
						SNew(STextBlock).Justification(ETextJustify::Center).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda(Name)
					]
				]
			];
	}

	/** 窄面板自动换行，大型库独立滚动，避免把笔刷设置推到页面底部。只有行列数变化才重新构造按钮。 */
	class SSurfaceSwatches final : public SCompoundWidget
	{
	public:
		SLATE_BEGIN_ARGS(SSurfaceSwatches) {}
		SLATE_END_ARGS()

		void Construct(const FArguments&, TWeakObjectPtr<UWSFTerrainEdMode> InMode)
		{
			Mode = InMode;
			ChildSlot
			[
				SNew(SBox).MinDesiredHeight(60.f).MaxDesiredHeight(196.f)
				[
					SAssignNew(Scroll, SScrollBox)
					+ SScrollBox::Slot()
					[
						SAssignNew(Grid, SUniformGridPanel).SlotPadding(FMargin(2))
					]
				]
			];
		}

		virtual void Tick(const FGeometry& Geometry, double, float) override
		{
			if (!Mode.IsValid() || !Mode->IsReady()) { return; }
			const int32 Count = Mode->GetProfiles().Num();
			const int32 Columns = FMath::Min(Count, FMath::Max(1, FMath::FloorToInt(Geometry.GetLocalSize().X / 92.f)));
			if (Columns != LastColumns || Count != Grid->GetChildren()->Num())
			{
				Grid->ClearChildren();
				for (int32 I = 0; I < Count; ++I)
				{
					Grid->AddSlot(I % Columns, I / Columns)[Swatch(Mode, I)];
				}
				LastColumns = Columns;
				LastSelected = INDEX_NONE;
			}

			// 吸管可能选中当前可见范围外的图层。只在选择发生变化时跟随，允许用户自由翻看其余色块。
			const int32 Selected = Mode->Brush.PaletteIndex;
			if (Selected != LastSelected && Mode->GetProfiles().IsValidIndex(Selected))
			{
				Scroll->ScrollDescendantIntoView(Grid->GetChildren()->GetChildAt(Selected), false);
				LastSelected = Selected;
			}
		}

	private:
		TWeakObjectPtr<UWSFTerrainEdMode> Mode;
		TSharedPtr<SUniformGridPanel> Grid;
		TSharedPtr<SScrollBox> Scroll;
		int32 LastColumns = 0;
		int32 LastSelected = INDEX_NONE;
	};

	TSharedRef<SWidget> SurfaceSwatches(TWeakObjectPtr<UWSFTerrainEdMode> Mode)
	{
		return SNew(SSurfaceSwatches, Mode);
	}
}

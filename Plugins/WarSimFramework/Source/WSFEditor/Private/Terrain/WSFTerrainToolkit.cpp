// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Assets/WSFAssetDefinitions.h"
#include "AssetToolsModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Toolkits/BaseToolkit.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file WSFTerrainToolkit.cpp
 * @brief 关卡编辑器左侧面板。控件只弱引用模式，模式退出或资产切换后，
 *        菜单、属性选择器和数值框不会继续写入先前的场地。
 */

namespace WSFTerrainEditor
{
	using ETool = WSFTerrainBrush::ETool;
	using FModeRef = TWeakObjectPtr<UWSFTerrainEdMode>;
	using FSettings = WSFTerrainBrush::FSettings;

	static FText Label(const TCHAR* Text)
	{
		return FText::FromString(Text);
	}

	static FText SurfaceName(FModeRef Mode, int32 Index)
	{
		const auto* Asset = Mode.IsValid() ? Mode->GetField() : nullptr;
		if (Asset && Mode->GetProfiles().IsValidIndex(Index) && Mode->GetProfiles()[Index])
		{
			const auto* Profile = Mode->GetProfiles()[Index].Get();
			return FText::FromString(FString::Printf(TEXT("%d    %s"), Index,
				Profile->DisplayName.IsEmpty() ? *Profile->GetName() : *Profile->DisplayName.ToString()));
		}
		return Label(TEXT("请选择地表"));
	}

	static TSharedRef<SWidget> SurfaceMenu(FModeRef Mode)
	{
		FMenuBuilder Menu(true, nullptr);
		if (Mode.IsValid() && Mode->IsReady())
		{
			for (int32 Index = 0; Index < Mode->GetField()->Palette.Num(); ++Index)
			{
				Menu.AddMenuEntry(SurfaceName(Mode, Index), FText::GetEmpty(), FSlateIcon(),
					FUIAction(FExecuteAction::CreateLambda([Mode, Index]
					{
						if (Mode.IsValid() && Mode->IsReady() && Mode->GetField()->Palette.IsValidIndex(Index))
						{
							Mode->Brush.PaletteIndex = Index;
						}
					})));
			}
		}
		return Menu.MakeWidget();
	}

	static TSharedRef<SWidget> Number(FModeRef Mode, const TCHAR* Name, float FSettings::* Member)
	{
		const bool bRadius = Member == &FSettings::Radius;
		auto CellSize = [Mode]()
		{
			return Mode.IsValid() && Mode->IsReady() ? Mode->GetField()->Field.CellSize : 100.f;
		};
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(.4f).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(Label(Name))
			]
			+ SHorizontalBox::Slot().FillWidth(.6f)
			[
				SNew(SSpinBox<float>)
				.Value_Lambda([Mode, Member]() { return Mode.IsValid() ? Mode->Brush.*Member : 0.f; })
				.MinValue_Lambda([CellSize, bRadius]() -> TOptional<float> { return bRadius ? CellSize() : 0.f; })
				.MaxValue_Lambda([CellSize, bRadius]() -> TOptional<float>
				{
					return bRadius ? CellSize() * WSFTerrainBrush::MaxRadiusCells : 1.f;
				})
				.MaxSliderValue_Lambda([CellSize, bRadius]() -> TOptional<float> { return bRadius ? CellSize() * 20 : 1.f; })
				.Delta(bRadius ? 1.f : .01f)
				.MaxFractionalDigits(2)
				.OnValueChanged_Lambda([Mode, Member](float Value)
				{
					if (Mode.IsValid())
					{
						Mode->Brush.*Member = Value;
						GEditor->RedrawLevelEditingViewports();
					}
				})
			];
	}

	static FReply NewField(FModeRef Mode)
	{
		FFieldSize Size;
		if (!Mode.IsValid() || !ChooseFieldSize(Size, false))
		{
			return FReply::Handled();
		}
		auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		auto* Asset = Cast<UWSFBattleFieldAsset>(Tools.CreateAssetWithDialog(
			UWSFBattleFieldAsset::StaticClass(), NewObject<UWSFBattleFieldFactory>()));
		if (Asset && InitializeFlatField(*Asset, Size) && Mode.IsValid())
		{
			Mode->SetField(Asset);
			Mode->FocusField();
		}
		return FReply::Handled();
	}

	static FReply ChangeSize(FModeRef Mode)
	{
		if (!Mode.IsValid() || !Mode->IsReady())
		{
			return FReply::Handled();
		}
		TWeakObjectPtr<UWSFBattleFieldAsset> Asset = Mode->GetField();
		const auto& Field = Asset->Field;
		FFieldSize Size{Field.GridWidth, Field.GridHeight, Field.CellSize};
		const FFieldSize Before = Size;
		if (!ChooseFieldSize(Size, true))
		{
			return FReply::Handled();
		}
		if ((Size.Width < Before.Width || Size.Height < Before.Height)
			&& FMessageDialog::Open(EAppMsgType::YesNo,
				Label(TEXT("超出新边界的格子将被裁掉。可用 Ctrl+Z 撤销。本次调整是否继续？"))) != EAppReturnType::Yes)
		{
			return FReply::Handled();
		}
		if (Mode.IsValid() && Mode->IsReady() && Mode->GetField() == Asset.Get()
			&& ResizeField(*Asset.Get(), Size))
		{
			const int32 Selected = Mode->Brush.PaletteIndex;
			Mode->SetField(Asset.Get());
			Mode->Brush.PaletteIndex = Selected;
			Mode->FocusField();
		}
		return FReply::Handled();
	}

	static FText Hint(ETool Tool)
	{
		switch (Tool)
		{
		case ETool::Sculpt: return Label(TEXT("左键抬升，Shift + 左键降低。拖动可连续雕刻。"));
		case ETool::Flatten: return Label(TEXT("在目标高度按下左键，拖过需要平整的区域。"));
		case ETool::Smooth: return Label(TEXT("拖动左键，柔化地形起伏。强度越高，平滑越明显。"));
		case ETool::Paint: return Label(TEXT("选择地表后拖动左键。强度控制衰减区的覆盖范围。"));
		}
		return FText::GetEmpty();
	}

	static TSharedRef<SWidget> BrushPanel(FModeRef Mode)
	{
		auto Selected = [Mode]() { return Mode.IsValid() ? Mode->Brush.Tool : ETool::Sculpt; };
		return SNew(SVerticalBox)
			.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady(); })
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
			[
				SNew(SSegmentedControl<ETool>)
				.Value_Lambda(Selected)
				.UniformPadding(FMargin(5, 6))
				.OnValueChanged_Lambda([Mode](ETool Tool) { if (Mode.IsValid()) { Mode->Brush.Tool = Tool; } })
				+ SSegmentedControl<ETool>::Slot(ETool::Sculpt).Text(Label(TEXT("雕刻")))
				+ SSegmentedControl<ETool>::Slot(ETool::Flatten).Text(Label(TEXT("平整")))
				+ SSegmentedControl<ETool>::Slot(ETool::Smooth).Text(Label(TEXT("平滑")))
				+ SSegmentedControl<ETool>::Slot(ETool::Paint).Text(Label(TEXT("涂绘")))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 3, 0, 12)
			[
				SNew(STextBlock).AutoWrapText(true).Text_Lambda([Selected]() { return Hint(Selected()); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[
				SNew(SComboButton)
				.Visibility_Lambda([Selected]() { return Selected() == ETool::Paint ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnGetMenuContent_Lambda([Mode]() { return SurfaceMenu(Mode); })
				.ButtonContent()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
					[
						SNew(SColorBlock).Size(FVector2D(20, 16))
						.Visibility_Lambda([Mode]()
						{
							return Mode.IsValid() && Mode->IsReady() && Mode->GetColors().IsValidIndex(Mode->Brush.PaletteIndex)
								&& Mode->GetColors()[Mode->Brush.PaletteIndex].A >= 0.f
								? EVisibility::Visible : EVisibility::Collapsed;
						})
						.Color_Lambda([Mode]()
						{
							if (Mode.IsValid() && Mode->IsReady() && Mode->GetColors().IsValidIndex(Mode->Brush.PaletteIndex))
							{
								return Mode->GetColors()[Mode->Brush.PaletteIndex];
							}
							return FLinearColor::Transparent;
						})
					]
					+ SHorizontalBox::Slot().VAlign(VAlign_Center)
					[
						SNew(STextBlock).Text_Lambda([Mode]() { return SurfaceName(Mode, Mode.IsValid() ? Mode->Brush.PaletteIndex : 0); })
					]
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("半径 (cm)"), &FSettings::Radius)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("强度"), &FSettings::Strength)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("衰减"), &FSettings::Falloff)];
	}

	class FTerrainToolkit final : public FModeToolkit
	{
	public:
		virtual FName GetToolkitFName() const override { return TEXT("WSFTerrain"); }
		virtual FText GetBaseToolkitName() const override { return Label(TEXT("WSF 地形编辑")); }
		virtual TSharedPtr<SWidget> GetInlineContent() const override { return Panel; }

		explicit FTerrainToolkit(FModeRef Mode)
		{
			auto Ready = [Mode]() { return Mode.IsValid() && Mode->IsReady(); };
			Panel = SNew(SBox).Padding(10, 10)
				[
				SNew(SScrollBox)
				+ SScrollBox::Slot()
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
						[
							SNew(STextBlock).Text(Label(TEXT("地形场地"))).Font(FAppStyle::GetFontStyle("BoldFont"))
						]
						+ SHorizontalBox::Slot().AutoWidth()
						[
							SNew(SButton).Text(Label(TEXT("调整尺寸"))).IsEnabled_Lambda(Ready)
							.OnClicked_Lambda([Mode]() { return ChangeSize(Mode); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						SNew(SObjectPropertyEntryBox).AllowedClass(UWSFBattleFieldAsset::StaticClass())
						.ObjectPath_Lambda([Mode]() { return Mode.IsValid() ? GetPathNameSafe(Mode->GetField()) : FString(); })
						.OnObjectChanged_Lambda([Mode](const FAssetData& Asset)
						{
							if (Mode.IsValid())
							{
								Mode->SetField(Cast<UWSFBattleFieldAsset>(Asset.GetAsset()));
								Mode->FocusField();
							}
						})
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
					[
						SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().FillWidth(1)
						[
							SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("新建平地")))
							.OnClicked_Lambda([Mode]() { return NewField(Mode); })
						]
						+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0)
						[
							SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("聚焦"))).IsEnabled_Lambda(Ready)
							.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->FocusField(); } return FReply::Handled(); })
						]
						+ SHorizontalBox::Slot().FillWidth(1)
						[
							SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("保存场地"))).IsEnabled_Lambda(Ready)
							.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->SaveField(); } return FReply::Handled(); })
						]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						SNew(STextBlock).AutoWrapText(true)
						.Text_Lambda([Mode]() { return Mode.IsValid() ? Mode->GetStatus() : FText::GetEmpty(); })
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)[SNew(SSeparator)]
					+ SVerticalBox::Slot().AutoHeight()[TerrainDataPanel(Mode)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)[SNew(SSeparator)]
					+ SVerticalBox::Slot().AutoHeight()[BrushPanel(Mode)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 12)[SNew(SSeparator)]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).AutoWrapText(true)
						.Text(Label(TEXT("每笔可单独撤销。保存会影响所有引用此场地的剧本。")))
					]
				]
				];
		}
	private:
		TSharedPtr<SWidget> Panel;
	};
}

void UWSFTerrainEdMode::CreateToolkit()
{
	Toolkit = MakeShared<WSFTerrainEditor::FTerrainToolkit>(this);
}

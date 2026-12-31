// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Dialog/SCustomDialog.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SEditableTextBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file WSFTerrainSizeDialog.cpp
 * @brief 新建和调整复用尺寸窗口。编辑中的空值和超限数值立即阻止提交，
 *        确认前不分配网格，也不修改当前资产或撤销历史。
 */

namespace WSFTerrainEditor
{
	static TSharedRef<SWidget> DimensionRow(const TCHAR* Name, const FString& Initial, FOnTextChanged Changed)
	{
		return SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Text(FText::FromString(Name))
			]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SEditableTextBox).Text(FText::FromString(Initial))
				.SelectAllTextWhenFocused(true)
				.OnTextChanged(Changed)
			];
	}

	static int32 ParseCellCount(const FText& Text)
	{
		const FString Number = Text.ToString().TrimStartAndEnd();
		if (Number.Len() > 10 || !Number.IsNumeric() || Number.Contains(TEXT(".")))
		{
			return 0;
		}
		const int64 Count = FCString::Atoi64(*Number);
		return Count > 0 && Count <= MAX_int32 ? static_cast<int32>(Count) : 0;
	}

	bool ChooseFieldSize(FFieldSize& Size, bool bResize, bool* bPlaceInLevel, UWSFBattleFieldAsset* Source)
	{
		const FFieldSize Original = Size;
		auto Draft = MakeShared<FFieldSize>(Size);
		auto Place = MakeShared<bool>(bPlaceInLevel && *bPlaceInLevel);
		const TWeakObjectPtr<UWSFBattleFieldAsset> Asset(Source);
		auto Validate = [Draft, Asset, bResize](FString& Error, FString* Summary)
		{
			if (!bResize) { return Draft->Validate(Error); }
			if (!Asset.IsValid()) { Error = TEXT("原场地已不可用，请关闭窗口并重新选择场地。"); return false; }
			return CheckResize(*Asset.Get(), *Draft, Error, Summary);
		};
		auto CanApply = [Draft, Original, bResize, Validate]()
		{
			FString Error;
			return Validate(Error, nullptr) && (!bResize || Draft->Width != Original.Width
				|| Draft->Height != Original.Height || Draft->CellSize != Original.CellSize);
		};
		auto Describe = [Draft, Original, bResize, Validate]()
		{
			FString Error, Layers;
			if (!Validate(Error, &Layers))
			{
				return FText::FromString(Error);
			}
			const double Meters = double(Draft->CellSize) / 100;
			FString Message = FString::Printf(TEXT("%.2f × %.2f 米，共 %d 格"),
				Draft->Width * Meters, Draft->Height * Meters, Draft->Width * Draft->Height);
			if (bResize)
			{
				const int32 Kept = FMath::Min(Original.Width, Draft->Width) * FMath::Min(Original.Height, Draft->Height);
				const int32 Removed = Original.Width * Original.Height - Kept;
				const int32 Added = Draft->Width * Draft->Height - Kept;
				if (Removed > 0)
				{
					Message += FString::Printf(TEXT("\n将裁去右侧或上方共 %d 格。"), Removed);
				}
				if (Added > 0)
				{
					Message += FString::Printf(TEXT("\n新增 %d 格，高度为 0，使用地表 0。"), Added);
				}
				if (Draft->CellSize != Original.CellSize)
				{
					Message += TEXT("\n格长改变后，保留格号的世界位置会变化。");
				}
			}
			return FText::FromString(Message + Layers);
		};

		using FButton = SCustomDialog::FButton;
		using ERole = SCustomDialog::EButtonRole;
		TArray<FButton> Buttons;
		Buttons.Add(FButton(FText::FromString(bResize ? TEXT("应用尺寸") : TEXT("下一步")))
			.SetButtonRole(ERole::Confirm).SetPrimary(true).SetIsEnabled(TAttribute<bool>::CreateLambda(CanApply)));
		Buttons.Add(FButton(FText::FromString(TEXT("取消"))).SetButtonRole(ERole::Cancel));

		auto Dialog = SNew(SCustomDialog)
			.Title(FText::FromString(bResize ? TEXT("调整场地尺寸") : TEXT("新建平地")))
			.Buttons(Buttons).UseScrollBox(false).RootPadding(FMargin(18))
			.Content()
			[
				SNew(SBox).WidthOverride(360)
				[
					SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 10)
					[
						SNew(STextBlock).WrapTextAt(360)
						.Text(FText::FromString(bResize
							? TEXT("固定左下角，保留重叠区域的高度和地表。场景对象不会自动移动，请检查关联剧本。")
							: TEXT("以世界原点为中心创建平地。下一步选择场地资产的保存位置。")))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						DimensionRow(TEXT("宽度 X（格）"), FString::FromInt(Original.Width),
							FOnTextChanged::CreateLambda([Draft](const FText& Text) { Draft->Width = ParseCellCount(Text); }))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						DimensionRow(TEXT("高度 Y（格）"), FString::FromInt(Original.Height),
							FOnTextChanged::CreateLambda([Draft](const FText& Text) { Draft->Height = ParseCellCount(Text); }))
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
					[
						DimensionRow(TEXT("格长（cm）"), FString::SanitizeFloat(Original.CellSize),
							FOnTextChanged::CreateLambda([Draft](const FText& Text)
							{
								const FString Number = Text.ToString().TrimStartAndEnd();
								Draft->CellSize = Number.IsNumeric() ? FCString::Atof(*Number) : 0.f;
							}))
					]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(SCheckBox)
						.Visibility(bPlaceInLevel && !bResize ? EVisibility::Visible : EVisibility::Collapsed)
						.Padding(FMargin(4, 8, 0, 0))
						.IsChecked(*Place ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
						.OnCheckStateChanged_Lambda([Place](ECheckBoxState State) { *Place = State == ECheckBoxState::Checked; })
						.ToolTipText(FText::FromString(TEXT("关卡保存地形实例，场地资产单独保存。取消勾选仅创建资产。")))
						[SNew(STextBlock).Text(FText::FromString(TEXT("在当前关卡创建 WSF 地形 Actor")))]
					]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 12)[SNew(SSeparator)]
					+ SVerticalBox::Slot().AutoHeight()
					[
						SNew(STextBlock).WrapTextAt(360).Text_Lambda(Describe)
					]
				]
			];
		if (Dialog->ShowModal() != 0 || !CanApply())
		{
			return false;
		}
		Size = *Draft;
		if (bPlaceInLevel) { *bPlaceInLevel = *Place; }
		return true;
	}
}

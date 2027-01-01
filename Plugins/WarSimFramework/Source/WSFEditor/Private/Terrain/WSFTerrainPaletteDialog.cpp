// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainPaletteDialog.h"

#include "AssetRegistry/AssetData.h"
#include "Battle/WSFScenarioAssets.h"
#include "Dialog/SCustomDialog.h"
#include "Dom/JsonObject.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/MessageDialog.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFTerrainEditor
{
	namespace PaletteDialog
	{
		/** 下拉菜单只保留文本与稳定标识。窗口打开期间切换场地或重载原库都不访问失效对象。 */
		struct FMapping
		{
			TArray<FName> Ids;
			TMap<FName, FText> Titles;

			TSharedRef<SWidget> Menu(int32 Slot, TSharedRef<FMapping> Self)
			{
				FMenuBuilder MenuBuilder(true, nullptr);
				for (const auto& Pair : Titles)
				{
					const FName Id = Pair.Key;
					MenuBuilder.AddMenuEntry(Pair.Value, FText::FromName(Id), FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([Self, Slot, Id]()
						{
							const int32 Other = Self->Ids.IndexOfByKey(Id);
							if (Other != INDEX_NONE) { Self->Ids.Swap(Slot, Other); }
							else { Self->Ids[Slot] = Id; }
						})));
				}
				return MenuBuilder.MakeWidget();
			}
		};

		static FString Name(const UWSFTerrainProfile& Profile)
		{
			return Profile.DisplayName.IsEmpty() ? Profile.GetName() : Profile.DisplayName.ToString();
		}

		static bool Choose(const UWSFBattleFieldAsset& Asset, const UWSFTerrainPalette& Library, TArray<FName>& Ids)
		{
			auto Mapping = MakeShared<FMapping>();
			Mapping->Ids = Ids;
			for (const auto& Entry : Library.Entries)
			{
				Mapping->Titles.Add(Entry.Id, FText::FromString(FString::Printf(TEXT("%s  ·  %s"),
					*Name(*Entry.Profile), *Entry.Id.ToString())));
			}
			int32 Counts[256] = {};
			for (const auto& Cell : Asset.Field.Cells) { ++Counts[Cell.VisualBase()]; }
			auto Rows = SNew(SScrollBox);
			const int32 Num = FMath::Max(Ids.Num(), Asset.Palette.Num());
			for (int32 Slot = 0; Slot < Num; ++Slot)
			{
				const FString Old = Asset.Palette.IsValidIndex(Slot) ? Name(*Asset.Palette[Slot]) : TEXT("新增");
				const FText Left = FText::FromString(FString::Printf(TEXT("%d   %s   ·   %d 格"), Slot, *Old, Counts[Slot]));
				Rows->AddSlot().Padding(0, 3)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(.45f).VAlign(VAlign_Center)
					[SNew(STextBlock).Text(Left).ToolTipText(Left).OverflowPolicy(ETextOverflowPolicy::Ellipsis)]
					+ SHorizontalBox::Slot().FillWidth(.55f)
					[
						SNew(SComboButton).IsEnabled(Ids.IsValidIndex(Slot))
						.OnGetMenuContent_Lambda([Mapping, Slot]() { return Mapping->Menu(Slot, Mapping); })
						.ButtonContent()
						[
							SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
							.Text_Lambda([Mapping, Slot]()
							{
								return Mapping->Ids.IsValidIndex(Slot) ? Mapping->Titles.FindChecked(Mapping->Ids[Slot])
									: FText::FromString(TEXT("库中无此编号，将移除空槽"));
							})
						]
					]
				];
			}
			using FButton = SCustomDialog::FButton;
			TArray<FButton> Buttons;
			Buttons.Add(FButton(FText::FromString(TEXT("确认绑定"))).SetButtonRole(SCustomDialog::EButtonRole::Confirm));
			Buttons.Add(FButton(FText::FromString(TEXT("取消"))).SetButtonRole(SCustomDialog::EButtonRole::Cancel));
			auto Dialog = SNew(SCustomDialog).Title(FText::FromString(TEXT("首次绑定共享地表库")))
				.Buttons(Buttons).RootPadding(FMargin(16)).UseScrollBox(false)
				.Content()
				[
					SNew(SBox).WidthOverride(540)
					[
						SNew(SVerticalBox)
						+ SVerticalBox::Slot().AutoHeight()
						[
							SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).WrapTextAt(540)
							.Text(FText::FromString(FString::Printf(TEXT("%s    →    %s"), *Asset.GetName(), *Library.GetName())))
						]
						+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)
						[
							SNew(STextBlock).WrapTextAt(540)
							.Text(FText::FromString(TEXT("左侧是原地表和用作底色的格数，绘制层不计入格数。右侧是对应的新地表和标识。底色和权重保持原位，选择已占用的地表会交换两行。确认后可用 Ctrl + Z 撤销。")))
						]
						+ SVerticalBox::Slot().AutoHeight()[SNew(SBox).MaxDesiredHeight(350)[Rows]]
					]
				];
			if (Dialog->ShowModal() != 0) { return false; }
			Ids = MoveTemp(Mapping->Ids);
			return true;
		}
	}

	void ConfirmFirstPalette(TWeakObjectPtr<UWSFTerrainEdMode> Mode, const FAssetData& Item)
	{
		if (!Mode.IsValid() || !Mode->IsReady()) { return; }
		TWeakObjectPtr<UWSFBattleFieldAsset> Source = Mode->GetField();
		TWeakObjectPtr<UWSFTerrainPalette> Library = Cast<UWSFTerrainPalette>(Item.GetAsset());
		if (!Library.IsValid() || !Source.IsValid()) { return; }

		TArray<FName> Ids;
		TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
		TArray<FLinearColor> Colors;
		FString Error;
		auto Args = MakeShared<FJsonObject>();
		FJsonObject Before;
		if (Library->Resolve(Ids, true, Profiles, Colors, Error)
			&& ExecuteTerrainCommand(*Source.Get(), TEXT("describe"), Args, Error, &Before))
		{
			if (!Source->Layers.Validate(Ids.Num(), Error))
			{
				FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
				return;
			}
			for (const auto& Cell : Source->Field.Cells)
			{
				if (!Ids.IsValidIndex(Cell.VisualBase()))
				{
					Error = FString::Printf(TEXT("地表库缺少底色编号 %d，请先补齐库。"), int32(Cell.VisualBase()));
					FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
					return;
				}
			}
			if (!PaletteDialog::Choose(*Source.Get(), *Library.Get(), Ids)) { return; }
			if (!Source.IsValid() || !Library.IsValid() || !Mode.IsValid() || !Mode->IsReady()
				|| !Mode->CanCommitField(Source.Get()) || Library->GetPathName() != Item.GetObjectPathString())
			{
				Error = TEXT("场地或地表库已变化，请重新选择地表库。");
			}
			else
			{
				Args->SetStringField(TEXT("palette"), Library->GetPathName());
				Args->SetStringField(TEXT("revision"), Before.GetStringField(TEXT("revision")));
				if (ExecuteTerrainCommand(*Source.Get(), TEXT("apply_palette"), Args, Error, nullptr, &Ids)) { return; }
			}
		}
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
	}
}

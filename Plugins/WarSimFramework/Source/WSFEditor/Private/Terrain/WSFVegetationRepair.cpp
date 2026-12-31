// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationRepair.h"

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Misc/MessageDialog.h"
#include "ScopedTransaction.h"
#include "Styling/StyleColors.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFVegetation.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFTerrainEditor
{
	bool RepairMissingPlant(UWSFBattleFieldAsset& Asset, FName OldId, FName NewId, FString& Error)
	{
		Error.Reset();
		if (!IsInGameThread() || !GEditor || GEditor->PlayWorld || GEditor->IsTransactionActive() || GIsTransacting || IsGarbageCollecting())
		{
			Error = TEXT("请在编辑器空闲时进行修复。");
			return false;
		}
		auto& Data = Asset.Vegetation;
		const auto* Library = Data.Library.Get();
		const int32 Index = Data.Layers.IndexOfByPredicate([OldId](const auto& Layer) { return Layer.TypeId == OldId; });
		if (Index == INDEX_NONE || (IsValid(Library) && Library->Find(OldId)))
		{
			Error = TEXT("缺失层已变化，请重新检查。");
			return false;
		}
		if (!NewId.IsNone())
		{
			const auto* Type = IsValid(Library) ? Library->Find(NewId) : nullptr;
			if (!Type || Data.FindLayer(NewId) || !Asset.Field.IsValidGrid()
				|| Data.Layers[Index].Density.Num() != Asset.Field.Cells.Num())
			{
				Error = TEXT("目标类型不存在、已有同名层，或原密度尺寸与场地不匹配。未改动任何层。");
				return false;
			}
			if (!Type->Validate(Error)) { return false; }
		}
		// 其他层也可能失去标识。只检查本次替换的前置条件，不以全场地有效为前提。
		const FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "RepairMissingPlant", "修复缺失的植被类型"));
		Asset.SetFlags(RF_Transactional);
		Asset.Modify();
		if (NewId.IsNone()) { Data.Layers.RemoveAt(Index); }
		else { Data.Layers[Index].TypeId = NewId; }
		Asset.PostEditChange();
		return true;
	}

	namespace RepairPanel
	{
		using FMode = TWeakObjectPtr<UWSFTerrainEdMode>;

		static const FWSFVegetationLayer* Missing(FMode Mode)
		{
			const auto* Asset = Mode.IsValid() ? Mode->GetField() : nullptr;
			if (!IsValid(Asset)) { return nullptr; }
			const auto& Data = Asset->Vegetation;
			return Data.Layers.FindByPredicate([&Data](const auto& Layer)
			{
				return !IsValid(Data.Library) || !Data.Library->Find(Layer.TypeId);
			});
		}

		static void Confirm(FMode Mode, TWeakObjectPtr<UWSFBattleFieldAsset> Original, FName OldId, FName NewId)
		{
			auto Matches = [Mode, Original, OldId]()
			{
				const auto* Layer = Missing(Mode);
				return Layer && Layer->TypeId == OldId && Original.IsValid() && Original.Get() == Mode->GetField()
					&& Mode->CanAutoSave();
			};
			if (!Matches()) { return; }
			const FString Action = NewId.IsNone() ? TEXT("删除整张密度图")
				: FString::Printf(TEXT("改绑到「%s」，保留密度图"), *NewId.ToString());
			const auto Prompt = FText::FromString(FString::Printf(TEXT("场地「%s」的「%s」已缺少类型。是否%s？\n其他层将保留，可用 Ctrl + Z 撤销。"),
				*Original->GetName(), *OldId.ToString(), *Action));
			if (FMessageDialog::Open(EAppMsgType::YesNo, Prompt) != EAppReturnType::Yes || !Matches()) { return; }
			FString Error;
			if (!RepairMissingPlant(*Original.Get(), OldId, NewId, Error))
			{
				FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
			}
		}

		static TSharedRef<SWidget> Menu(FMode Mode)
		{
			FMenuBuilder Choices(true, nullptr);
			if (const auto* Layer = Missing(Mode))
			{
				const FName OldId = Layer->TypeId;
				const TWeakObjectPtr<UWSFBattleFieldAsset> Original(Mode->GetField());
				const auto& Data = Original->Vegetation;
				if (IsValid(Data.Library))
				{
					for (const auto& Type : Data.Library->Types)
					{
						if (!IsValid(Type) || Type->Id.IsNone() || Data.FindLayer(Type->Id)) { continue; }
						const FName NewId = Type->Id;
						Choices.AddMenuEntry(FText::FromName(NewId), FText::FromString(TEXT("保留原图并改用此类型")), FSlateIcon(),
							FUIAction(FExecuteAction::CreateLambda([Mode, Original, OldId, NewId]()
							{
								Confirm(Mode, Original, OldId, NewId);
							})));
					}
				}
			}
			return Choices.MakeWidget();
		}
	}

	TSharedRef<SWidget> VegetationRepairTools(TWeakObjectPtr<UWSFTerrainEdMode> Mode)
	{
		using namespace RepairPanel;
		return SNew(SVerticalBox)
			.Visibility_Lambda([Mode]() { return Missing(Mode) ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->CanAutoSave() && GEditor && !GEditor->PlayWorld; })
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::Warning)
				.Text_Lambda([Mode]()
				{
					const auto* Layer = Missing(Mode);
					return Layer ? FText::FromString(FString::Printf(TEXT("「%s」缺少类型。可在原库恢复此标识，或改绑到未绘制的类型。"), *Layer->TypeId.ToString()))
						: FText::GetEmpty();
				})
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 12)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SComboButton)
					.IsEnabled_Lambda([Mode]()
					{
						if (!Missing(Mode)) { return false; }
						const auto& Data = Mode->GetField()->Vegetation;
						return IsValid(Data.Library) && Data.Library->Types.ContainsByPredicate([&Data](const auto& Type)
						{
							return IsValid(Type) && !Type->Id.IsNone() && !Data.FindLayer(Type->Id);
						});
					})
					.OnGetMenuContent_Lambda([Mode]() { return Menu(Mode); })
					.ButtonContent()[SNew(STextBlock).Text(FText::FromString(TEXT("改绑并保留密度")))]
				]
				+ SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Right)
				[
					SNew(SButton).Text(FText::FromString(TEXT("删除失效层…")))
					.OnClicked_Lambda([Mode]()
					{
						if (const auto* Layer = Missing(Mode)) { Confirm(Mode, Mode->GetField(), Layer->TypeId, NAME_None); }
						return FReply::Handled();
					})
				]
			];
	}
}

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationTypeDialog.h"

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "IDetailsView.h"
#include "Misc/MessageDialog.h"
#include "PropertyEditorModule.h"
#include "ScopedTransaction.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFVegetation.h"
#include "UObject/StrongObjectPtr.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/SWindow.h"
#include "Widgets/Text/STextBlock.h"

namespace WSFTerrainEditor::Plants
{
	bool ApplyTypeSettings(UWSFVegetationType& Type, const UWSFVegetationType& Draft, FString& Error)
	{
		if (Type.Id != Draft.Id || Type.GetClass() != Draft.GetClass())
		{
			Error = TEXT("不能通过参数面板更改已绘制类型的标识或类别。");
			return false;
		}
		if (!Draft.Validate(Error)) { return false; }

		// 只复制有变化的可编辑字段。数组与资源引用由属性系统复制，保留原有对象路径、Outer 和所有引用。
		TArray<const FProperty*, TInlineAllocator<24>> Changed;
		for (TFieldIterator<FProperty> It(Type.GetClass()); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Edit) && !It->HasAnyPropertyFlags(CPF_Transient | CPF_EditConst)
				&& !It->Identical_InContainer(&Type, &Draft))
			{
				Changed.Add(*It);
			}
		}
		if (Changed.IsEmpty()) { return true; }
		const FScopedTransaction Transaction(NSLOCTEXT("WSFTerrain", "EditPlantType", "调整植被类型"));
		Type.SetFlags(RF_Transactional);
		Type.Modify();
		Type.PreEditChange(nullptr);
		for (const FProperty* Property : Changed) { Property->CopyCompleteValue_InContainer(&Type, &Draft); }
		Type.PostEditChange();
		return true;
	}

	void ShowTypeSettings(UWSFTerrainEdMode& Mode)
	{
		auto* Asset = Mode.GetField();
		if (!GEditor || !IsValid(Asset) || !Mode.IsReady() || !Mode.CanAutoSave() || !IsValid(Asset->Vegetation.Library)) { return; }
		auto* Selected = Asset->Vegetation.Library->Find(Mode.GetVegetationId());
		if (!IsValid(Selected)) { return; }

		// 属性面板采用独立草稿，让美术可以同时调整范围的两端，取消或中途出现非法组合均不影响预览。
		TStrongObjectPtr<UWSFVegetationType> Draft(DuplicateObject<UWSFVegetationType>(Selected, GetTransientPackage()));
		Draft->ClearFlags(RF_Transactional | RF_Public | RF_Standalone);
		const bool bLocal = Selected->IsIn(Asset);
		const FText Notice = FText::FromString(bLocal ? TEXT("只影响当前关卡。应用后可撤销，保存关卡时一同写盘。")
			: FString::Printf(TEXT("修改会影响所有引用此类型的场地。应用后需另存共享资产「%s」。"),
				*Selected->GetOutermost()->GetName()));
		auto& Properties = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(TEXT("PropertyEditor"));
		FDetailsViewArgs Options;
		Options.NameAreaSettings = FDetailsViewArgs::HideNameArea;
		Options.bAllowSearch = false;
		Options.bShowOptions = false;
		Options.bShowPropertyMatrixButton = false;
		Options.bHideSelectionTip = true;
		const TSharedRef<IDetailsView> Details = Properties.CreateDetailView(Options);
		Details->SetIsPropertyVisibleDelegate(FIsPropertyVisible::CreateLambda([](const FPropertyAndParent& Row)
		{
			return Row.Property.GetFName() != GET_MEMBER_NAME_CHECKED(UWSFVegetationType, Id);
		}));
		Details->SetObject(Draft.Get());
		// 默认展开展示数值和模型槽。玩法字段由类型用途控制，避免把区域参数混入树干配置。
		Details->SetRootExpansionStates(true, false);

		auto Window = SNew(SWindow)
			.Title(FText::FromString(FString::Printf(TEXT("植被类型 · %s"), *Selected->Id.ToString())))
			.ClientSize(FVector2D(560, 700)).SupportsMinimize(false).SupportsMaximize(false);
		const TWeakPtr<SWindow> WeakWindow = Window;
		const TWeakObjectPtr<UWSFTerrainEdMode> WeakMode(&Mode);
		const TWeakObjectPtr<UWSFVegetationType> Source(Selected);
		const TWeakObjectPtr<UWSFBattleFieldAsset> Original(Asset);
		auto Close = [WeakWindow]()
		{
			if (const auto Dialog = WeakWindow.Pin()) { Dialog->RequestDestroyWindow(); }
			return FReply::Handled();
		};
		Window->SetContent(SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(14, 10)
			[SNew(STextBlock).AutoWrapText(true).Text(Notice)]
			+ SVerticalBox::Slot().AutoHeight().Padding(14, 0, 14, 8)
			[
				SNew(STextBlock).AutoWrapText(true)
				.Text_Lambda([Draft]()
				{
					switch (Draft->Kind)
					{
					case EWSFVegetationKind::Solid:
						return FText::FromString(TEXT("实体逐株生成阻挡，模型留空时使用内置乔木。树干尺寸随缩放变化。"));
					case EWSFVegetationKind::Area:
						return FText::FromString(TEXT("区域按密度提供掩护和燃料，模型留空时使用内置灌木。"));
					default:
						return FText::FromString(TEXT("纯表现只改变画面，模型留空时使用内置草丛。"));
					}
				})
			]
			+ SVerticalBox::Slot().FillHeight(1).Padding(10, 0)[Details]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Right).Padding(10)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 8, 0)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(FText::FromString(bLocal ? TEXT("应用") : TEXT("应用到共享资产")))
					.OnClicked_Lambda([WeakMode, Source, Original, Draft, Close]()
					{
						if (!WeakMode.IsValid() || !Original.IsValid() || !Source.IsValid() || !WeakMode->IsReady()
							|| !WeakMode->CanCommitField(Original.Get()) || !IsValid(Original->Vegetation.Library)
							|| Source.Get() != Original->Vegetation.Library->Find(WeakMode->GetVegetationId()))
						{
							FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("编辑目标已变化，请重新打开类型设置。")));
							return Close();
						}
						FString Error;
						if (!ApplyTypeSettings(*Source.Get(), *Draft.Get(), Error))
						{
							FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
							return FReply::Handled();
						}
						return Close();
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[SNew(SButton).Text(FText::FromString(TEXT("取消"))).OnClicked_Lambda(Close)]
			]);
		GEditor->EditorAddModalWindow(Window);
	}
}

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "Engine/StaticMesh.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "Materials/MaterialInterface.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationTypeDialog.h"
#include "ThumbnailRendering/ThumbnailManager.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

FName UWSFTerrainEdMode::GetVegetationId() const
{
	const auto* Library = IsValid(Target) ? Target->Vegetation.Library.Get() : nullptr;
	if (!IsValid(Library)) { return NAME_None; }
	if (!Brush.VegetationId.IsNone() && IsValid(Library->Find(Brush.VegetationId))) { return Brush.VegetationId; }
	for (const auto& Type : Library->Types)
	{
		if (IsValid(Type) && !Type->Id.IsNone()) { return Type->Id; }
	}
	return NAME_None;
}

namespace WSFVegetationPanel
{
	using FMode = TWeakObjectPtr<UWSFTerrainEdMode>;

	static UWSFBattleFieldAsset* Field(FMode Mode)
	{
		return Mode.IsValid() && IsValid(Mode->GetField()) ? Mode->GetField() : nullptr;
	}

	static const UWSFVegetationLibrary* Library(FMode Mode)
	{
		auto* Asset = Field(Mode);
		return Asset && IsValid(Asset->Vegetation.Library) ? Asset->Vegetation.Library.Get() : nullptr;
	}

	static const UWSFVegetationType* TypeAt(FMode Mode, int32 Index)
	{
		const auto* Source = Library(Mode);
		return Source && Source->Types.IsValidIndex(Index) && IsValid(Source->Types[Index]) ? Source->Types[Index].Get() : nullptr;
	}

	static const TCHAR* Purpose(EWSFVegetationKind Kind)
	{
		switch (Kind)
		{
		case EWSFVegetationKind::Decorative: return TEXT("纯表现");
		case EWSFVegetationKind::Area: return TEXT("区域");
		case EWSFVegetationKind::Solid: return TEXT("实体");
		}
		return TEXT("");
	}

	static FText TypeName(const UWSFVegetationType* Type)
	{
		if (!IsValid(Type)) { return FText::GetEmpty(); }
		if (Type->Id == TEXT("Grass")) { return FText::FromString(TEXT("草丛")); }
		if (Type->Id == TEXT("Shrub")) { return FText::FromString(TEXT("灌木")); }
		if (Type->Id == TEXT("Tree")) { return FText::FromString(TEXT("乔木")); }
		return FText::FromName(Type->Id);
	}

	/** 只在原场地仍然可编辑时提交。改库、重排和清除复用 MCP 的事务及完整性检查。 */
	static void Submit(FMode Mode, UWSFBattleFieldAsset* Asset, const TSharedRef<FJsonObject>& Args,
		const TCHAR* Command = TEXT("vegetation_setup"))
	{
		if (!Asset || Asset != Field(Mode) || !Mode->IsReady() || !Mode->CanAutoSave()) { return; }
		FString Error;
		if (!WSFTerrainEditor::ExecuteTerrainCommand(*Asset, Command, Args, Error))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
			return;
		}
		// PostEditChange 已通知模式下帧刷新。切换库后按标识保留选择，避免重排导致误画。
		if (Field(Mode) == Asset) { Mode->Brush.VegetationId = Mode->GetVegetationId(); }
	}

	static void SetSeed(FMode Mode, int32 Seed)
	{
		auto* Asset = Field(Mode);
		if (!Asset || Seed == Asset->Vegetation.Seed) { return; }
		auto Args = MakeShared<FJsonObject>();
		Args->SetNumberField(TEXT("seed"), Seed);
		Submit(Mode, Asset, Args);
	}

	static FReply Clear(FMode Mode)
	{
		const TWeakObjectPtr<UWSFBattleFieldAsset> Asset = Field(Mode);
		if (Asset.IsValid() && Mode->IsReady() && !Mode->IsBrushLayerLocked())
		{
			const FName Id = Mode->GetVegetationId();
			const FText Prompt = FText::FromString(FString::Printf(TEXT("清除「%s」中所有 %s 密度？其他类型将保留，可用 Ctrl + Z 撤销。"),
				*Asset->GetName(), *Id.ToString()));
			if (FMessageDialog::Open(EAppMsgType::YesNo, Prompt) == EAppReturnType::Yes
				&& Asset.IsValid() && Asset.Get() == Field(Mode) && Id == Mode->GetVegetationId() && !Mode->IsBrushLayerLocked())
			{
				auto Args = MakeShared<FJsonObject>();
				Args->SetStringField(TEXT("type"), Id.ToString());
				Submit(Mode, Asset.Get(), Args, TEXT("vegetation_clear"));
			}
		}
		return FReply::Handled();
	}

	/** 小型库直接平铺。按钮只记展示位置，每次读取当前场地的实际类型，不留存旧库对象。 */
	static TSharedRef<SWidget> TypeButton(FMode Mode, int32 Index)
	{
		return SNew(SCheckBox).Style(FAppStyle::Get(), "PaletteToolBar.Tab")
			.HAlign(HAlign_Center).Padding(FMargin(4, 6))
			.Visibility_Lambda([Mode, Index]() { return TypeAt(Mode, Index) ? EVisibility::Visible : EVisibility::Collapsed; })
			.IsChecked_Lambda([Mode, Index]()
			{
				const auto* Type = TypeAt(Mode, Index);
				return Type && Mode->GetVegetationId() == Type->Id ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Mode, Index](ECheckBoxState State)
			{
				const auto* Type = TypeAt(Mode, Index);
				if (Type && State == ECheckBoxState::Checked) { Mode->Brush.VegetationId = Type->Id; }
			})
			.ToolTipText_Lambda([Mode, Index]()
			{
				const auto* Type = TypeAt(Mode, Index);
				return Type ? FText::FromName(Type->Id) : FText::GetEmpty();
			})
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center)
				[
					SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([Mode, Index]() { return TypeName(TypeAt(Mode, Index)); })
				]
				+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Center).Padding(0, 2, 0, 0)
				[
					SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont"))
					.Text_Lambda([Mode, Index]()
					{
						const auto* Type = TypeAt(Mode, Index);
						return Type ? FText::FromString(Purpose(Type->Kind)) : FText::GetEmpty();
					})
				]
			];
	}

	static TSharedRef<SWidget> TypeMenu(FMode Mode)
	{
		FMenuBuilder Menu(true, nullptr);
		const TWeakObjectPtr<UWSFBattleFieldAsset> Asset = Field(Mode);
		if (const auto* Source = Library(Mode))
		{
			for (const auto& Type : Source->Types)
			{
				if (!IsValid(Type)) { continue; }
				const FName Id = Type->Id;
				Menu.AddMenuEntry(FText::FromString(FString::Printf(TEXT("%s　·　%s"), *TypeName(Type).ToString(), Purpose(Type->Kind))),
					FText::FromName(Id), FSlateIcon(), FUIAction(FExecuteAction::CreateLambda([Mode, Asset, Id]()
					{
						const auto* Current = Library(Mode);
						if (Current && Asset.Get() == Field(Mode) && Current->Find(Id)) { Mode->Brush.VegetationId = Id; }
					})));
			}
		}
		return Menu.MakeWidget();
	}

	/** 缩略图只供查看和定位。所有写入继续走「类型设置」草稿，防止拖放直接改动共享对象。 */
	static TSharedRef<SWidget> Appearance(FMode Mode, bool bMesh)
	{
		auto Asset = [Mode, bMesh]() -> UObject*
		{
			const auto* Source = Library(Mode);
			const auto* Type = Source ? Source->Find(Mode->GetVegetationId()) : nullptr;
			if (!Type) { return nullptr; }
			if (bMesh) { return Type->Mesh.Get(); }
			return Type->Material.Get();
		};
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont"))
				.Text(FText::FromString(bMesh ? TEXT("模型") : TEXT("覆盖材质")))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SObjectPropertyEntryBox)
				.AllowedClass(bMesh ? UStaticMesh::StaticClass() : UMaterialInterface::StaticClass())
				.ThumbnailPool(UThumbnailManager::Get().GetSharedThumbnailPool()).ThumbnailSizeOverride(FIntPoint(36, 36))
				.EnableContentPicker(false).DisplayUseSelected(false).AllowClear(false).AllowCreate(false)
				.OnShouldSetAsset_Lambda([](const FAssetData&) { return false; })
				.ObjectPath_Lambda([Asset]() { return GetPathNameSafe(Asset()); })
				.Visibility_Lambda([Asset]() { return Asset() ? EVisibility::Visible : EVisibility::Collapsed; })
			]
			+ SVerticalBox::Slot().AutoHeight().VAlign(VAlign_Center)
			[
				SNew(STextBlock).AutoWrapText(true)
				.Visibility_Lambda([Asset]() { return Asset() ? EVisibility::Collapsed : EVisibility::Visible; })
				.Text_Lambda([Mode, bMesh]()
				{
					const auto* Source = Library(Mode);
					const auto* Type = Source ? Source->Find(Mode->GetVegetationId()) : nullptr;
					if (!Type) { return FText::GetEmpty(); }
					if (!bMesh) { return FText::FromString(TEXT("沿用模型材质")); }
					return FText::FromString(Type->Kind == EWSFVegetationKind::Solid ? TEXT("内置乔木")
						: Type->Kind == EWSFVegetationKind::Area ? TEXT("内置灌木") : TEXT("内置草丛"));
				})
			];
	}
}

TSharedRef<SWidget> WSFTerrainEditor::VegetationTools(TWeakObjectPtr<UWSFTerrainEdMode> Mode)
{
	using namespace WSFVegetationPanel;
	auto Embedded = [Mode]() { return Library(Mode) && Library(Mode)->GetOuter() == Field(Mode); };
	auto Selected = [Mode]() -> const UWSFVegetationType*
	{
		const auto* Source = Library(Mode);
		return Source ? Source->Find(Mode->GetVegetationId()) : nullptr;
	};
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont"))
				.Text_Lambda([Embedded]() { return FText::FromString(Embedded() ? TEXT("植被库　·　内置") : TEXT("植被库")); })
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(FText::FromString(TEXT("使用默认植被")))
				.IsEnabled_Lambda([Embedded]() { return !Embedded(); })
				.ToolTipText(FText::FromString(TEXT("在当前场地内创建草丛、灌木和乔木。切换库时保留同名密度层。")))
				.OnClicked_Lambda([Mode]()
				{
					auto Args = MakeShared<FJsonObject>();
					Args->SetBoolField(TEXT("defaults"), true);
					Submit(Mode, Field(Mode), Args);
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
			[SNew(STextBlock).Text(FText::FromString(TEXT("共享库")))]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SObjectPropertyEntryBox).AllowedClass(UWSFVegetationLibrary::StaticClass())
				.AllowClear(false).AllowCreate(false).DisplayThumbnail(false)
				.ObjectPath_Lambda([Mode, Embedded]() { return Embedded() ? FString() : GetPathNameSafe(Library(Mode)); })
				.OnObjectChanged_Lambda([Mode](const FAssetData& Item)
				{
					if (!Item.IsValid() || Item.GetObjectPathString() == GetPathNameSafe(Library(Mode))) { return; }
					auto Args = MakeShared<FJsonObject>();
					Args->SetStringField(TEXT("library"), Item.GetObjectPathString());
					Submit(Mode, Field(Mode), Args);
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			.Visibility_Lambda([Selected]() { return Selected() ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 8, 0)
			[SNew(STextBlock).Text(FText::FromString(TEXT("全场种子")))]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SNumericEntryBox<int32>).AllowSpin(false)
				.ToolTipText(FText::FromString(TEXT("回车应用新种子。所有类型将重新分布，保留已画的密度。")))
				.Value_Lambda([Mode]() -> TOptional<int32> { return Field(Mode) ? Field(Mode)->Vegetation.Seed : 0; })
				.OnValueCommitted_Lambda([Mode](int32 Value, ETextCommit::Type How)
				{
					if (How == ETextCommit::OnEnter) { SetSeed(Mode, Value); }
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0, 0, 0)
			[
				SNew(SButton).Text(FText::FromString(TEXT("下一种子")))
				.ToolTipText(FText::FromString(TEXT("让所有类型按下一个种子重新分布，保留密度图。实体阻挡位置也会改变。")))
				.OnClicked_Lambda([Mode]()
				{
					if (auto* Target = Field(Mode))
					{
						const int32 Seed = Target->Vegetation.Seed;
						SetSeed(Mode, Seed == MAX_int32 ? MIN_int32 : Seed + 1);
					}
					return FReply::Handled();
				})
			]
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SVerticalBox)
			.Visibility_Lambda([Selected]() { return Selected() ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 10, 0, 2)[SNew(SSeparator)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([Mode]() { return Library(Mode) && Library(Mode)->Types.Num() <= 3 ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SHorizontalBox::Slot().FillWidth(1)[TypeButton(Mode, 0)]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0)[TypeButton(Mode, 1)]
				+ SHorizontalBox::Slot().FillWidth(1)[TypeButton(Mode, 2)]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton)
				.Visibility_Lambda([Mode]() { return Library(Mode) && Library(Mode)->Types.Num() > 3 ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnGetMenuContent_Lambda([Mode]() { return TypeMenu(Mode); })
				.ButtonContent()[SNew(STextBlock).Text_Lambda([Selected]() { return TypeName(Selected()); })]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 4, 0)[Appearance(Mode, true)]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)[Appearance(Mode, false)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text_Lambda([Selected]()
					{
						const auto* Type = Selected();
						if (!IsValid(Type)) { return FText::GetEmpty(); }
						return FText::FromString(FString::Printf(TEXT("满密度 %g 株/格　·　最大坡度 %g°"),
							Type->DensityPerCell, Type->MaxSlopeDegrees));
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 2)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text_Lambda([Selected, Mode]()
					{
						const auto* Type = Selected();
						return FText::FromString(Type && Field(Mode) && !Type->IsIn(Field(Mode)) ? TEXT("共享类型设置…") : TEXT("类型设置…"));
					})
					.ToolTipText(FText::FromString(TEXT("设置模型与分布条件。按逻辑高程和地表筛选，视觉权重不影响分布。")))
					.OnClicked_Lambda([Mode]()
					{
						if (Mode.IsValid()) { Plants::ShowTypeSettings(*Mode.Get()); }
						return FReply::Handled();
					})
				]
				+ SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Right)
				[
					SNew(SButton).Text(FText::FromString(TEXT("清空当前层…")))
					.IsEnabled_Lambda([Mode]() { return Field(Mode) && !Mode->IsBrushLayerLocked() && Field(Mode)->Vegetation.FindLayer(Mode->GetVegetationId()); })
					.ToolTipText(FText::FromString(TEXT("移除当前场地中所选类型的整张密度图，可撤销。")))
					.OnClicked_Lambda([Mode]() { return Clear(Mode); })
				]
			]
		];
}

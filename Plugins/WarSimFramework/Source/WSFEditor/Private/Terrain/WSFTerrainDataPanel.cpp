// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "AssetToolsModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "DesktopPlatformModule.h"
#include "Dialog/SCustomDialog.h"
#include "Dom/JsonObject.h"
#include "Engine/Level.h"
#include "Factories/DataAssetFactory.h"
#include "FileHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "IDesktopPlatform.h"
#include "Materials/MaterialInterface.h"
#include "Misc/PackageName.h"
#include "Misc/MessageDialog.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFTerrainSwatches.h"
#include "Terrain/WSFTerrainLibrary.h"
#include "Terrain/WSFTerrainLevel.h"
#include "Terrain/WSFTerrainPaletteDialog.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file WSFTerrainDataPanel.cpp
 * @brief 对话框只编辑命令参数，确认后才调用统一服务。弹窗期间可能发生切图，
 *        所有回调都需要重新检查弱引用和用户最初选中的目标。
 */
namespace WSFTerrainPanel
{
	using FMode = TWeakObjectPtr<UWSFTerrainEdMode>;
	using FArgs = TSharedRef<FJsonObject>;

	static FText Caption(const TCHAR* Text) { return FText::FromString(Text); }

	static bool Submit(FMode Mode, UWSFBattleFieldAsset* Asset, const TCHAR* Command, FArgs Args)
	{
		if (!Mode.IsValid() || !Mode->IsReady() || !Mode->CanCommitField(Asset)) { return false; }
		FString Error;
		if (!WSFTerrainEditor::ExecuteTerrainCommand(*Asset, Command, Args, Error))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
			return false;
		}
		return true;
	}

	static bool Confirm(const TCHAR* Title, const TCHAR* Action, TSharedRef<SVerticalBox> Body)
	{
		using FButton = SCustomDialog::FButton;
		TArray<FButton> Buttons;
		Buttons.Add(FButton(Caption(Action)).SetButtonRole(SCustomDialog::EButtonRole::Confirm).SetPrimary(true));
		Buttons.Add(FButton(Caption(TEXT("取消"))).SetButtonRole(SCustomDialog::EButtonRole::Cancel));
		const auto Dialog = SNew(SCustomDialog).Title(Caption(Title)).Buttons(Buttons).RootPadding(FMargin(16))
			.Content()[SNew(SBox).WidthOverride(380)[Body]];
		return Dialog->ShowModal() == 0;
	}

	template<typename T>
	static void Number(TSharedRef<SVerticalBox> Body, FArgs Args, const TCHAR* Key, const TCHAR* Name, T Initial, T Min, T Max)
	{
		Args->SetNumberField(Key, Initial);
		Body->AddSlot().AutoHeight().Padding(0, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)[SNew(STextBlock).Text(Caption(Name))]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SSpinBox<T>).Value(Initial).MinValue(Min).MaxValue(Max)
				.OnValueChanged_Lambda([Args, Key](T Value) { Args->SetNumberField(Key, Value); })
			]
		];
	}

	static void Check(TSharedRef<SVerticalBox> Body, FArgs Args, const TCHAR* Key, const TCHAR* Title, bool Initial)
	{
		Args->SetBoolField(Key, Initial);
		Body->AddSlot().AutoHeight().Padding(0, 4)
		[
			SNew(SCheckBox).IsChecked(Initial ? ECheckBoxState::Checked : ECheckBoxState::Unchecked)
			.OnCheckStateChanged_Lambda([Args, Key](ECheckBoxState State) { Args->SetBoolField(Key, State == ECheckBoxState::Checked); })
			[SNew(STextBlock).Text(Caption(Title))]
		];
	}

	static void Hint(TSharedRef<SVerticalBox> Body, const FString& Text)
	{
		Body->AddSlot().AutoHeight().Padding(0, 4)[SNew(STextBlock).WrapTextAt(380).Text(FText::FromString(Text))];
	}

	/** 单层按美术名称选择。仅当同一地表有多个来源时附加图层次序，避免误选旧图的重复层。 */
	static FText LayerName(const UWSFTerrainEdMode& Mode, int32 Channel)
	{
		const auto& Layers = Mode.GetField()->Layers;
		const int32 Slot = Layers.Slot(Channel);
		const FText Name = SurfaceLabel(Mode, Slot);
		if (Name.IsEmpty()) { return FText::FromString(TEXT("未使用")); }
		int32 Count = 0, Order = 1;
		for (int32 K = 0; K < 8; ++K)
		{
			if (Layers.Slot(K) != Slot) { continue; }
			++Count;
			if (K < Channel) { ++Order; }
		}
		return Count > 1 ? FText::FromString(FString::Printf(TEXT("%s · 第 %d 层"), *Name.ToString(), Order)) : Name;
	}

	static void Transfer(FMode Mode, bool bExport, const FString& Key, const FString& Only, int32 Channel = INDEX_NONE)
	{
		auto* Platform = FDesktopPlatformModule::Get();
		if (!Platform || !Mode.IsValid() || !Mode->IsReady()) { return; }
		auto* Level = WSFTerrainEditor::CurrentTerrainLevel();
		if (!IsValid(Level)) { return; }
		const FString LevelName = FPackageName::GetShortName(Level->GetPackage());
		auto* Asset = Mode->GetField();
		const bool bSet = Key == TEXT("manifest");
		const bool bHeight = Key == TEXT("height");
		const bool bSingle = Key == TEXT("mask");
		const auto Slots = Asset->Layers.LayerSlots;
		const TCHAR* Types = bSet ? TEXT("地形描述 (*.json)|*.json")
			: bHeight ? TEXT("16 位灰度 PNG (*.png)|*.png|小端 R16 (*.r16)|*.r16") : TEXT("PNG (*.png)|*.png");
		const FString Root = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("WSFTerrain"));
		IFileManager::Get().MakeDirectory(*Root, true);
		TArray<FString> Files;
		const void* Parent = FSlateApplication::Get().FindBestParentWindowHandleForDialogs(nullptr);
		const bool Picked = bExport
			? Platform->SaveFileDialog(Parent, TEXT("导出地形数据"), Root, LevelName + (bSet ? TEXT(".json") : TEXT(".png")), Types, 0, Files)
			: Platform->OpenFileDialog(Parent, TEXT("导入到当前关卡地形"), Root, FString(), Types, 0, Files);
		if (!Picked || Files.IsEmpty() || !Mode.IsValid() || !Mode->IsReady() || Asset != Mode->GetField()) { return; }
		auto Args = MakeShared<FJsonObject>();
		Args->SetStringField(Key, FPaths::ConvertRelativePathToFull(Files[0]));
		if (!Only.IsEmpty()) { Args->SetStringField(TEXT("only"), Only); }

		auto Body = SNew(SVerticalBox);
		Hint(Body, Files[0]);
		if (bExport)
		{
			if (bSet) { Hint(Body, TEXT("整套文件包含高度、地表底色和权重。请将配套图像与 JSON 放在一起。")); }
			if (bHeight) { Hint(Body, TEXT("单张高度图会按当前高程范围量化。若需保留高度比例与朝向，请选择整套 JSON。")); }
			Check(Body, Args, TEXT("overwrite"), TEXT("允许替换同名输出文件（含配套图像）"), false);
		}
		else
		{
			Hint(Body, FString::Printf(TEXT("导入到 %s，保持 %d × %d 格。应用后可整体撤销。"),
				*LevelName, Asset->Field.GridWidth, Asset->Field.GridHeight));
			if (bHeight || (bSet && (Only.IsEmpty() || Only == TEXT("height"))))
			{
				Hint(Body, TEXT("高度图会缩放至当前地形尺寸，请另行保留原图。"));
				if (!Asset->Layers.DetailCm.IsEmpty())
				{
					Hint(Body, TEXT("此地形含旧版高度细节。建议先导出高度图，重导高度将同时清除旧细节。"));
					Check(Body, Args, TEXT("replaceLegacyDetail"), TEXT("允许用新高度替换旧版高度细节"), false);
				}
			}
			if (bHeight)
			{
				Number(Body, Args, TEXT("minCm"), TEXT("黑点高度 (cm)"), 0.f, -1.e7f, 1.e7f);
				Number(Body, Args, TEXT("maxCm"), TEXT("白点高度 (cm)"), 1000.f, -1.e7f, 1.e7f);
				if (Files[0].EndsWith(TEXT(".r16")))
				{
					Number(Body, Args, TEXT("width"), TEXT("源图宽度 (px)"), Asset->Field.GridWidth, 1, 16384);
					Number(Body, Args, TEXT("heightPixels"), TEXT("源图高度 (px)"), Asset->Field.GridHeight, 1, 16384);
				}
			}
			if (!bSet)
			{
				Check(Body, Args, TEXT("flipY"), TEXT("图像顶部对应地形上方（+Y）"), true);
				Check(Body, Args, TEXT("flipX"), TEXT("水平翻转"), false);
			}
			if (Key == TEXT("indices") || Only == TEXT("indices"))
			{
				Hint(Body, TEXT("仅替换地表底色，保留已绘制的权重。请确认底色图来自相同的地表库。"));
			}
			else if (bSet && Only.IsEmpty())
			{
				Hint(Body, TEXT("完整地形将替换高度、地表底色和权重。请先核对使用的地表库。"));
			}
		}
		if (bSingle)
		{
			Args->SetNumberField(TEXT("channel"), Channel);
			Hint(Body, FString::Printf(TEXT("单层权重   ·   %s"), *LayerName(*Mode.Get(), Channel).ToString()));
		}
		else if (Key == TEXT("mask0") || Key == TEXT("mask1"))
		{
			// 仅在交换四通道图像时显示文件所需的通道顺序，未绑定的颜色通道必须为零。
			const int32 Start = Key == TEXT("mask0") ? 0 : 4;
			TArray<FString> Names;
			for (int32 K = Start; K < Start + 4; ++K) { Names.Add(LayerName(*Mode.Get(), K).ToString()); }
			Hint(Body, TEXT("RGBA 顺序   ·   ") + FString::Join(Names, TEXT("、")));
			if (!bExport) { Hint(Body, TEXT("透明度也表示权重，未使用的通道请填 0。")); }
		}
		if (!Confirm(bExport ? TEXT("导出地形") : TEXT("导入地形"), bExport ? TEXT("导出") : TEXT("应用"), Body)) { return; }
		if (!Mode.IsValid() || !Mode->IsReady() || Asset != Mode->GetField()) { return; }
		if (Key.StartsWith(TEXT("mask")) && Slots != Asset->Layers.LayerSlots)
		{
			FMessageDialog::Open(EAppMsgType::Ok, Caption(TEXT("地表图层已变化，请重新选择。")));
			return;
		}
		if (Submit(Mode, Asset, bExport ? TEXT("export") : TEXT("import"), Args) && bExport)
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(TEXT("地形数据已导出至 ") + Files[0]));
		}
	}

	static TSharedRef<SWidget> TransferMenu(FMode Mode, bool bExport)
	{
		FMenuBuilder Menu(true, nullptr);
		auto Item = [&](const TCHAR* Label, FString Key, FString Only = FString())
		{
			Menu.AddMenuEntry(Caption(Label), FText::GetEmpty(), FSlateIcon(), FUIAction(
				FExecuteAction::CreateLambda([Mode, bExport, Key, Only]() { Transfer(Mode, bExport, Key, Only); })));
		};
		Item(TEXT("整套地形 · JSON"), TEXT("manifest"));
		Item(TEXT("高度图 · PNG16 / R16"), TEXT("height"));
		Item(TEXT("地表底色图 · PNG8"), TEXT("indices"));
		Menu.AddSubMenu(Caption(TEXT("单层权重 · PNG8")), Caption(TEXT("选择需要交换的地表层。")),
			FNewMenuDelegate::CreateLambda([Mode, bExport](FMenuBuilder& Layers)
			{
				if (!Mode.IsValid() || !Mode->IsReady()) { return; }
				const TWeakObjectPtr<UWSFBattleFieldAsset> Target = Mode->GetField();
				for (int32 K = 0; K < 8; ++K)
				{
					const int32 Slot = Target->Layers.Slot(K);
					if (!Mode->GetProfiles().IsValidIndex(Slot)) { continue; }
					Layers.AddMenuEntry(LayerName(*Mode.Get(), K), FText::GetEmpty(), FSlateIcon(),
						FUIAction(FExecuteAction::CreateLambda([Mode, bExport, Target, K, Slot]()
						{
							if (Mode.IsValid() && Mode->IsReady() && Target.IsValid()
								&& Target.Get() == Mode->GetField() && Target->Layers.Slot(K) == Slot)
							{
								Transfer(Mode, bExport, TEXT("mask"), FString(), K);
							}
						})));
				}
			}));
		Item(TEXT("第一组权重 · RGBA"), TEXT("mask0"));
		Item(TEXT("第二组权重 · RGBA"), TEXT("mask1"));
		if (!bExport)
		{
			Menu.AddMenuSeparator();
			Item(TEXT("从 JSON 只重导高度"), TEXT("manifest"), TEXT("height"));
			Item(TEXT("从 JSON 只重导底色"), TEXT("manifest"), TEXT("indices"));
			Item(TEXT("从 JSON 只重导权重"), TEXT("manifest"), TEXT("weights"));
		}
		return Menu.MakeWidget();
	}

	/** 从当前场地生成地表库。内嵌配置复制到新库，避免共享库反向强引用源场地。 */
	static FReply NewLibrary(FMode Mode)
	{
		if (!Mode.IsValid() || !Mode->IsReady()) { return FReply::Handled(); }
		auto* Level = WSFTerrainEditor::CurrentTerrainLevel();
		if (!IsValid(Level)) { return FReply::Handled(); }
		auto* Asset = Mode->GetField();
		auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		auto* Factory = NewObject<UDataAssetFactory>();
		Factory->DataAssetClass = UWSFTerrainPalette::StaticClass();
		FString Folder, Name;
		WSFTerrainEditor::SuggestTerrainAsset(FPackageName::GetLongPackagePath(Level->GetPackage()->GetName()),
			TEXT("DA_TerrainPalette"), Folder, Name);
		auto* Library = Cast<UWSFTerrainPalette>(Tools.CreateAssetWithDialog(Name, Folder,
			UWSFTerrainPalette::StaticClass(), Factory, NAME_None, false));
		if (!Library || !Mode.IsValid() || !Mode->IsReady() || !Mode->CanCommitField(Asset)) { return FReply::Handled(); }
		FString Error;
		if (!WSFTerrainEditor::CopyFieldLibrary(*Asset, *Library, Error))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
			return FReply::Handled();
		}
		Library->MarkPackageDirty();
		Library->PostEditChange();
		if (!UEditorLoadingAndSavingUtils::SavePackages({ Library->GetOutermost() }, true))
		{
			FMessageDialog::Open(EAppMsgType::Ok, Caption(TEXT("新库未能保存，当前关卡仍使用原配置。")));
			return FReply::Handled();
		}
		auto Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("palette"), Library->GetPathName());
		Submit(Mode, Asset, TEXT("apply_palette"), Args);
		return FReply::Handled();
	}
}

TSharedRef<SWidget> WSFTerrainEditor::TerrainDataPanel(TWeakObjectPtr<UWSFTerrainEdMode> Mode)
{
	using namespace WSFTerrainPanel;
	auto Ready = [Mode]() { return Mode.IsValid() && Mode->IsReady(); };
	return SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[SNew(STextBlock).Text(Caption(TEXT("共享地表库"))).Font(FAppStyle::GetFontStyle("BoldFont"))]
			+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
			[
				SNew(SButton).Text(Caption(TEXT("同步")))
				.IsEnabled_Lambda([Mode, Ready]() { return Ready() && Mode->GetField()->PaletteLibrary != nullptr; })
				.ToolTipText(Caption(TEXT("将库中新增的地表加入绘制色板，保留已有地表。")))
				.OnClicked_Lambda([Mode, Ready]()
				{
					if (Ready() && Mode->GetField()->PaletteLibrary)
					{
						auto* Target = Mode->GetField();
						auto Args = MakeShared<FJsonObject>();
						Args->SetStringField(TEXT("palette"), Target->PaletteLibrary->GetPathName());
						Submit(Mode, Target, TEXT("apply_palette"), Args);
					}
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton).Text(Caption(TEXT("从地形创建"))).IsEnabled_Lambda(Ready)
				.ToolTipText(Caption(TEXT("复制当前地表配置并保存新库，成功后绑定到当前地形。绑定关系随关卡保存。")))
				.OnClicked_Lambda([Mode]() { return NewLibrary(Mode); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
		[
			// 新库通过「从地形创建」复制地表配置，避免下拉菜单直接生成空库。
			SNew(SObjectPropertyEntryBox).AllowedClass(UWSFTerrainPalette::StaticClass()).AllowClear(false).AllowCreate(false)
			.IsEnabled_Lambda(Ready)
			.ObjectPath_Lambda([Mode, Ready]() { return Ready() ? GetPathNameSafe(Mode->GetField()->PaletteLibrary.Get()) : FString(); })
			.OnObjectChanged_Lambda([Mode, Ready](const FAssetData& Item)
			{
				if (!Ready()) { return; }
				auto* Target = Mode->GetField();
				if (!Target->PaletteLibrary && Target->PaletteIds.IsEmpty())
				{
					ConfirmFirstPalette(Mode, Item);
					return;
				}
				auto Args = MakeShared<FJsonObject>();
				Args->SetStringField(TEXT("palette"), Item.GetObjectPathString());
				Submit(Mode, Target, TEXT("apply_palette"), Args);
			})
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)[SNew(SSeparator)]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
		[
			SNew(STextBlock).Text(Caption(TEXT("地形数据"))).Font(FAppStyle::GetFontStyle("BoldFont"))
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)
		[
			SNew(SHorizontalBox).IsEnabled_Lambda(Ready)
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SComboButton).HAlign(HAlign_Center)
				.OnGetMenuContent_Lambda([Mode]() { return TransferMenu(Mode, false); })
				.ButtonContent()[SNew(STextBlock).Text(Caption(TEXT("导入")))]
			]
			+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)
			[
				SNew(SComboButton).HAlign(HAlign_Center)
				.OnGetMenuContent_Lambda([Mode]() { return TransferMenu(Mode, true); })
				.ButtonContent()[SNew(STextBlock).Text(Caption(TEXT("导出")))]
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 5)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text_Lambda([Mode, Ready]()
			{
				if (!Ready()) { return FText::GetEmpty(); }
				const auto& L = Mode->GetField()->Layers;
				return FText::FromString(FString::Printf(TEXT("已加载 %d 种地表%s"), Mode->GetProfiles().Num(),
					L.DetailCm.IsEmpty() ? TEXT("") : TEXT("    ·    含旧版高度细节")));
			})
		];
}

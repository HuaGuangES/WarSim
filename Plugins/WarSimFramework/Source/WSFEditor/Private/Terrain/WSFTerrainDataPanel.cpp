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

	static void Transfer(FMode Mode, bool bExport, const FString& Key, const FString& Only)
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
			if (bSet) { Hint(Body, TEXT("整套文件包含高度、权重、地表编号、底色及手动覆盖状态。配套图像与 JSON 使用相同的文件名前缀。")); }
			if (bHeight) { Hint(Body, TEXT("单张高度图会按当前高程范围量化。若需保留高度比例与朝向，请选择整套 JSON。")); }
			Check(Body, Args, TEXT("overwrite"), TEXT("允许替换同名输出文件（含配套图像）"), false);
		}
		else
		{
			Hint(Body, FString::Printf(TEXT("导入到 %s，保持 %d × %d 逻辑格。应用后可整体撤销。"),
				*LevelName, Asset->Field.GridWidth, Asset->Field.GridHeight));
			if (bHeight || (bSet && (Only.IsEmpty() || Only == TEXT("height"))))
			{
				Hint(Body, TEXT("高度按格心重采样，高分辨率源图请另行保留。"));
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
				Check(Body, Args, TEXT("flipY"), TEXT("图像顶部对应场地 +Y"), true);
				Check(Body, Args, TEXT("flipX"), TEXT("水平翻转"), false);
			}
			if (Key.StartsWith(TEXT("mask")) || Only == TEXT("weights"))
			{
				Hint(Body, TEXT("默认按权重自动计算地表属性，保留手动覆盖。通道 0～7 默认对应同编号地表，未绑定通道须为零，含 Alpha。JSON 可用 slots 指定映射。"));
			}
			else if (Key == TEXT("indices") || Only == TEXT("indices"))
			{
				Hint(Body, TEXT("全图使用导入的编号覆盖地表规则，保留原有外观。之后可在绘制页解除覆盖。"));
			}
			else if (bSet && Only.IsEmpty())
			{
				Hint(Body, TEXT("整套导入会恢复原图的底色和覆盖状态。旧清单带地表编号时保留原规则，仅有权重时默认自动计算。"));
			}
		}
		if (bSingle) { Number(Body, Args, TEXT("channel"), TEXT("权重通道"), 0, 0, 7); }
		if (!Confirm(bExport ? TEXT("导出地形") : TEXT("导入地形"), bExport ? TEXT("导出") : TEXT("应用"), Body)) { return; }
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
		Item(bExport ? TEXT("地表编号 · PNG8") : TEXT("手动覆盖地表编号 · PNG8"), TEXT("indices"));
		Item(TEXT("权重 0～3 · RGBA"), TEXT("mask0"));
		Item(TEXT("权重 4～7 · RGBA"), TEXT("mask1"));
		Item(TEXT("单通道权重 · PNG8"), TEXT("mask"));
		if (!bExport)
		{
			Menu.AddMenuSeparator();
			Item(TEXT("从 JSON 只重导高度"), TEXT("manifest"), TEXT("height"));
			Item(TEXT("从 JSON 只重导地表编号"), TEXT("manifest"), TEXT("indices"));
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
				.ToolTipText(Caption(TEXT("按稳定标识保留原编号，将新增的地表类型追加到本地列表。")))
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
				const FString Weights = L.MaskWidth > 0
					? FString::Printf(TEXT("权重 %d×%d"), L.MaskWidth, L.MaskHeight) : TEXT("未绘制权重");
				const TCHAR* Display = Mode->ShowsLogicOnly() ? TEXT("逻辑预览") : TEXT("自动 LOD");
				return FText::FromString(FString::Printf(TEXT("地表 %d 种    %s    %s%s"),
					Mode->GetProfiles().Num(), *Weights, Display, L.DetailCm.IsEmpty() ? TEXT("") : TEXT("    含旧版高度细节")));
			})
		];
}

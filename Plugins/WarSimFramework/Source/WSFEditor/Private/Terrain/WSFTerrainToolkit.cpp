// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "AssetToolsModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "ContentBrowserModule.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Level.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "IContentBrowserSingleton.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainLevel.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Toolkits/BaseToolkit.h"
#include "Widgets/Colors/SColorBlock.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SComboButton.h"
#include "Widgets/Input/SSegmentedControl.h"
#include "Widgets/Input/SSpinBox.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/Layout/SExpandableArea.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file WSFTerrainToolkit.cpp
 * @brief 关卡编辑器左侧面板。控件只弱引用模式，模式退出或关卡切换后，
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

	void SuggestTerrainAsset(const FString& Directory, const FString& BaseName, FString& OutFolder, FString& OutName)
	{
		// UE 5.9 将内容根目录直接转成包路径时可能保留结尾的分隔符，触发资产视图的路径检查。
		// 先转换完整的候选包名，最后才取父目录。无效目录或已卸载的挂载点回退到宿主内容根。
		FString Candidate;
		if (Directory.IsEmpty() || !FPackageName::TryConvertFilenameToLongPackageName(Directory / BaseName, Candidate)
			|| !FPackageName::IsValidLongPackageName(Candidate))
		{
			Candidate = FPackageName::FilenameToLongPackageName(FPaths::ProjectContentDir() / BaseName);
		}
		FString PackageName;
		auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		Tools.CreateUniqueAssetName(Candidate, TEXT(""), PackageName, OutName);
		OutFolder = FPackageName::GetLongPackagePath(PackageName);
	}

	/** 弹窗关闭时再次核对原关卡和 Actor，防止等待期间收到外部创建或切图请求。 */
	static FReply InitializeTerrain(FModeRef Mode, bool bImport)
	{
		if (!Mode.IsValid() || !Mode->CanInitializeTerrain()) { return FReply::Handled(); }
		const TWeakObjectPtr<ULevel> Level = CurrentTerrainLevel();
		const TWeakObjectPtr<AWSFTerrainActor> Original = Mode->GetLevelTerrain();
		FFieldSize Size;
		UWSFBattleFieldAsset* Source = nullptr;
		if (bImport)
		{
			FOpenAssetDialogConfig Dialog;
			Dialog.DialogTitleOverride = Label(TEXT("选择地形模板并复制到当前关卡"));
			Dialog.AssetClassNames.Add(UWSFBattleFieldAsset::StaticClass()->GetClassPathName());
			auto& Browser = FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get();
			const auto Selection = Browser.CreateModalOpenAssetDialog(Dialog);
			if (Selection.Num() != 1) { return FReply::Handled(); }
			Source = Cast<UWSFBattleFieldAsset>(Selection[0].GetAsset());
			if (!IsValid(Source))
			{
				FMessageDialog::Open(EAppMsgType::Ok, Label(TEXT("无法加载所选地形模板。")));
				return FReply::Handled();
			}
		}
		else if (!ChooseFieldSize(Size, false)) { return FReply::Handled(); }

		FString Error;
		if (!Level.IsValid() || Level.Get() != CurrentTerrainLevel() || !Mode.IsValid() || !Mode->CanInitializeTerrain()
			|| Original.IsStale() || Original.Get() != Mode->GetLevelTerrain())
		{
			Error = TEXT("当前关卡或地形已变化，请重新操作。");
		}
		else if (Source ? ImportLevelTerrain(*Source, Error) : CreateLevelTerrain(Size, Error))
		{
			if (Mode.IsValid())
			{
				Mode->RefreshLevelTerrain();
				Mode->FocusField();
			}
			return FReply::Handled();
		}
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
		return FReply::Handled();
	}

	static FReply MigrateTerrain(FModeRef Mode)
	{
		if (!Mode.IsValid() || !Mode->CanMigrateTerrain()) { return FReply::Handled(); }
		FString Error;
		if (!MigrateLevelTerrain(*Mode->GetLevelTerrain(), Error))
		{
			FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
		}
		else if (Mode.IsValid()) { Mode->RefreshLevelTerrain(); }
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
		if (!ChooseFieldSize(Size, true, Asset.Get()))
		{
			return FReply::Handled();
		}
		if ((Size.Width < Before.Width || Size.Height < Before.Height)
			&& FMessageDialog::Open(EAppMsgType::YesNo,
				Label(TEXT("超出新边界的格子将被裁掉。可用 Ctrl+Z 撤销。本次调整是否继续？"))) != EAppReturnType::Yes)
		{
			return FReply::Handled();
		}
		FString Error;
		if (!Mode.IsValid() || !Mode->IsReady() || !Mode->CanCommitField(Asset.Get())
			|| Asset->Field.GridWidth != Before.Width || Asset->Field.GridHeight != Before.Height || Asset->Field.CellSize != Before.CellSize)
		{
			Error = TEXT("编辑目标或原尺寸已变化，请重新打开调整尺寸窗口。");
		}
		else if (CheckResize(*Asset.Get(), Size, Error) && ResizeField(*Asset.Get(), Size))
		{
			Mode->RefreshLevelTerrain();
			Mode->FocusField();
			return FReply::Handled();
		}
		if (Error.IsEmpty()) { Error = TEXT("调整未完成。请检查场地和附加图层是否有效。"); }
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
		return FReply::Handled();
	}

	static FText Hint(ETool Tool, FModeRef Mode)
	{
		switch (Tool)
		{
		case ETool::Sculpt: return Label(TEXT("左键抬升　·　Alt + 左键下压　·　Shift + 左键平滑"));
		case ETool::Flatten: return Label(TEXT("在目标高度按下左键，拖过需要平整的区域。"));
		case ETool::Smooth: return Label(TEXT("拖动左键，柔化地形起伏。强度越高，平滑越明显。"));
		case ETool::Paint:
			if (Mode.IsValid() && Mode->IsReady())
			{
				if (Mode->bPickSurface) { return Label(TEXT("吸管已开启。左键选取地表，Esc 取消。")); }
				if (Mode->Brush.SurfacePaint == WSFTerrainBrush::ESurfacePaint::Override)
				{
					return Label(TEXT("手动覆盖   ·   左键固定玩法地表，外观保持不变。"));
				}
				if (Mode->Brush.SurfacePaint == WSFTerrainBrush::ESurfacePaint::ClearOverride)
				{
					return Label(TEXT("解除覆盖   ·   左键恢复按权重计算地表属性。"));
				}
				if (WSFTerrainBrush::PaintChannel(*Mode->GetField(), Mode->Brush.PaletteIndex) == INDEX_NONE)
				{
					return Label(TEXT("所选地表未映射至 8 个权重通道，请换一个地表或调整图层映射。"));
				}
			}
			return Label(TEXT("左键混入　·　Alt 擦除　·　Shift 平滑\n按权重自动计算地表属性，保留手动覆盖。"));
		case ETool::Vegetation:
			return Mode.IsValid() && !Mode->GetVegetationId().IsNone()
				? Label(TEXT("左键喷刷　·　Alt + 左键擦除　·　Shift + 左键平滑密度"))
				: Label(TEXT("请选择共享植被库，或点击「使用默认植被」添加草丛、灌木和乔木。"));
		}
		return FText::GetEmpty();
	}

	/** 复用关卡编辑器工具栏的页签样式。激活页由模式统一决定，收笔前不能提前切换高亮。 */
	static TSharedRef<SWidget> TabButton(FModeRef Mode, EPanelTab Tab, const TCHAR* Text, FName Icon)
	{
		return SNew(SCheckBox)
			.Style(FAppStyle::Get(), "PaletteToolBar.Tab")
			.HAlign(HAlign_Center)
			.Padding(FMargin(4, 8))
			.IsChecked_Lambda([Mode, Tab]()
			{
				return Mode.IsValid() && Mode->GetPanelTab() == Tab ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
			})
			.OnCheckStateChanged_Lambda([Mode, Tab](ECheckBoxState State)
			{
				if (Mode.IsValid() && State == ECheckBoxState::Checked) { Mode->SetPanelTab(Tab); }
			})
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(0, 0, 6, 0)
				[
					SNew(SImage).Image(FAppStyle::GetBrush(Icon)).ColorAndOpacity(FSlateColor::UseForeground())
					.DesiredSizeOverride(FVector2D(18, 18))
				]
				+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(Label(Text)).Font(FAppStyle::GetFontStyle("EditorModesPanel.CategoryFontStyle"))
				]
			];
	}

	/** 只列出当前场地实际引用且尚未保存的共享配置，每次仅保存点选的一个包。 */
	static TSharedRef<SWidget> SaveMenu(FModeRef Mode)
	{
		FMenuBuilder Menu(true, nullptr);
		if (!Mode.IsValid()) { return Menu.MakeWidget(); }
		const TWeakObjectPtr<UWSFBattleFieldAsset> Target(Mode->GetField());
		for (UPackage* Package : Mode->DirtyDependencies())
		{
			const TWeakObjectPtr<UPackage> Pending(Package);
			Menu.AddMenuEntry(FText::FromString(FString::Printf(TEXT("保存 %s"), *Package->GetName())),
				Label(TEXT("仅保存这个共享配置包。所有引用它的场地都将使用修改后的配置。")), FSlateIcon(),
				FUIAction(FExecuteAction::CreateLambda([Mode, Target, Pending]()
				{
					if (Mode.IsValid() && Target.IsValid() && Target.Get() == Mode->GetField() && Pending.IsValid())
					{
						Mode->SaveDependency(Pending.Get());
					}
				})));
		}
		return Menu.MakeWidget();
	}

	/** 关卡标题只读。无地形、旧版引用、可编辑地形三种状态各自只提供适用的操作。 */
	static TSharedRef<SWidget> LevelHeader(FModeRef Mode)
	{
		auto Editable = [Mode]() { return Mode.IsValid() && Mode->GetField() ? EVisibility::Visible : EVisibility::Collapsed; };
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont")).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
					.Text_Lambda([]()
					{
						auto* Level = CurrentTerrainLevel();
						return Level ? FText::FromString(FPackageName::GetShortName(Level->GetPackage())) : Label(TEXT("当前关卡"));
					})
					.ToolTipText_Lambda([Mode]()
					{
						auto* Level = CurrentTerrainLevel();
						auto* Terrain = Mode.IsValid() ? Mode->GetLevelTerrain() : nullptr;
						FString Text = Level ? Level->GetPackage()->GetName() : FString();
						if (Terrain) { Text += TEXT("\n") + Terrain->GetActorLabel(); }
						return FText::FromString(Text);
					})
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(Label(TEXT("聚焦"))).Visibility_Lambda(Editable)
					.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady() && Mode->CanAutoSave(); })
					.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->FocusField(); } return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0, 0, 0)
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(Label(TEXT("保存关卡")))
					.Visibility_Lambda(Editable).IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->CanAutoSave(); })
					.ToolTipText(Label(TEXT("保存当前关卡及其中的地形。共享配置可在下方单独保存。")))
					.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->SaveLevel(); } return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
			[
				SNew(STextBlock).AutoWrapText(true)
				.Text_Lambda([Mode]() { return Mode.IsValid() ? Mode->GetStatus() : FText::GetEmpty(); })
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true).ColorAndOpacity(FStyleColors::Warning)
				.Visibility_Lambda([Mode]() { return Mode.IsValid() && !Mode->GetWarning().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
				.Text_Lambda([Mode]() { return Mode.IsValid() ? Mode->GetWarning() : FText::GetEmpty(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
			[
				SNew(SHorizontalBox)
				.Visibility_Lambda([Mode]() { return Mode.IsValid() && Mode->CanInitializeTerrain() ? EVisibility::Visible : EVisibility::Collapsed; })
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SButton).HAlign(HAlign_Center).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(Label(TEXT("新建平地")))
					.OnClicked_Lambda([Mode]() { return InitializeTerrain(Mode, false); })
				]
				+ SHorizontalBox::Slot().FillWidth(1).Padding(6, 0, 0, 0)
				[
					SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("从模板导入")))
					.ToolTipText(Label(TEXT("复制模板到当前关卡。后续修改只影响本关卡。")))
					.OnClicked_Lambda([Mode]() { return InitializeTerrain(Mode, true); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
			[
				SNew(SButton).HAlign(HAlign_Center).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(Label(TEXT("迁移到当前关卡")))
				.Visibility_Lambda([Mode]() { return Mode.IsValid() && Mode->CanMigrateTerrain() ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnClicked_Lambda([Mode]() { return MigrateTerrain(Mode); })
			]
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
			[
				SNew(SComboButton).IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady() && Mode->CanAutoSave(); })
				.Visibility_Lambda([Mode]() { return Mode.IsValid() && Mode->GetField() && !Mode->DirtyDependencies().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnGetMenuContent_Lambda([Mode]() { return SaveMenu(Mode); })
				.ButtonContent()
				[
					SNew(STextBlock).ColorAndOpacity(FStyleColors::Warning)
					.Text_Lambda([Mode]()
					{
						return Mode.IsValid() ? FText::FromString(FString::Printf(TEXT("共享配置未保存 (%d)   ·   选择保存"), Mode->DirtyDependencies().Num())) : FText::GetEmpty();
					})
				]
			];
	}

	static TSharedRef<SWidget> ConfigPanel(FModeRef Mode)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("调整尺寸")))
				.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady() && Mode->CanAutoSave(); })
				.OnClicked_Lambda([Mode]() { return ChangeSize(Mode); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12)[SNew(SSeparator)]
			+ SVerticalBox::Slot().AutoHeight()[TerrainDataPanel(Mode)];
	}

	static TSharedRef<SWidget> SculptTools(FModeRef Mode)
	{
		return SNew(SSegmentedControl<ETool>)
			.Value_Lambda([Mode]() { return Mode.IsValid() ? Mode->Brush.Tool : ETool::Sculpt; })
			.UniformPadding(FMargin(5, 6))
			.OnValueChanged_Lambda([Mode](ETool Tool)
			{
				if (Mode.IsValid() && Mode->GetPanelTab() == EPanelTab::Sculpt) { Mode->Brush.Tool = Tool; }
			})
			+ SSegmentedControl<ETool>::Slot(ETool::Sculpt).Text(Label(TEXT("法线雕刻")))
			+ SSegmentedControl<ETool>::Slot(ETool::Flatten).Text(Label(TEXT("平整")))
			+ SSegmentedControl<ETool>::Slot(ETool::Smooth).Text(Label(TEXT("平滑")));
	}

	static TSharedRef<SWidget> PaintTools(FModeRef Mode)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SComboButton)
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
						SNew(STextBlock).OverflowPolicy(ETextOverflowPolicy::Ellipsis)
						.Text_Lambda([Mode]() { return SurfaceName(Mode, Mode.IsValid() ? Mode->Brush.PaletteIndex : 0); })
					]
				]
			];
	}

	/** 整图重算可让旧图一次性采用权重。与笔刷和 MCP 共用相同的烘焙与撤销入口。 */
	static FReply BakeAllSurfaces(FModeRef Mode)
	{
		if (!Mode.IsValid() || !Mode->IsReady() || !Mode->CanAutoSave()) { return FReply::Handled(); }
		const TWeakObjectPtr<UWSFBattleFieldAsset> Target = Mode->GetField();
		if (FMessageDialog::Open(EAppMsgType::YesNo, Label(TEXT("按当前外观重新计算全图的主地表和混合属性？原有格子将启用自动计算，保留手动覆盖。此操作可撤销。"))) != EAppReturnType::Yes)
		{
			return FReply::Handled();
		}
		FString Error;
		if (!Mode.IsValid() || !Target.IsValid() || !Mode->CanAutoSave() || !Mode->CanCommitField(Target.Get()))
		{
			Error = TEXT("地形编辑目标已变化，请重新操作。");
		}
		else if (ExecuteTerrainCommand(*Target.Get(), TEXT("bake_surfaces"), MakeShared<FJsonObject>(), Error))
		{
			if (Mode.IsValid()) { Mode->RefreshLevelTerrain(); }
			return FReply::Handled();
		}
		FMessageDialog::Open(EAppMsgType::Ok, FText::FromString(Error));
		return FReply::Handled();
	}

	static TSharedRef<SWidget> SurfacePreviewTools(FModeRef Mode)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 6)
			[
				SNew(STextBlock).Text(Label(TEXT("地表预览"))).Font(FAppStyle::GetFontStyle("BoldFont"))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SSegmentedControl<ESurfacePreview>)
				.UniformPadding(FMargin(5, 5))
				.Value_Lambda([Mode]() { return Mode.IsValid() ? Mode->GetSurfacePreview() : ESurfacePreview::Appearance; })
				.OnValueChanged_Lambda([Mode](ESurfacePreview Value)
				{
					if (Mode.IsValid()) { Mode->SetSurfacePreview(Value); }
				})
				+ SSegmentedControl<ESurfacePreview>::Slot(ESurfacePreview::Appearance).Text(Label(TEXT("外观")))
				+ SSegmentedControl<ESurfacePreview>::Slot(ESurfacePreview::Dominant).Text(Label(TEXT("主地表")))
				+ SSegmentedControl<ESurfacePreview>::Slot(ESurfacePreview::Cost).Text(Label(TEXT("通行代价")))
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SVerticalBox)
				.Visibility_Lambda([Mode]()
				{
					return Mode.IsValid() && Mode->GetSurfacePreview() == ESurfacePreview::Cost
						? EVisibility::Visible : EVisibility::Collapsed;
				})
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
				[
					SNew(SSegmentedControl<ETravelMode>)
					.UniformPadding(FMargin(3, 4))
					.Value_Lambda([Mode]() { return Mode.IsValid() ? Mode->TravelMode : ETravelMode::Infantry; })
					.OnValueChanged_Lambda([Mode](ETravelMode Travel)
					{
						if (Mode.IsValid())
						{
							Mode->TravelMode = Travel;
							GEditor->RedrawLevelEditingViewports();
						}
					})
					+ SSegmentedControl<ETravelMode>::Slot(ETravelMode::Infantry).Text(Label(TEXT("步兵")))
					+ SSegmentedControl<ETravelMode>::Slot(ETravelMode::Cavalry).Text(Label(TEXT("骑兵")))
					+ SSegmentedControl<ETravelMode>::Slot(ETravelMode::Aquatic).Text(Label(TEXT("水军")))
					+ SSegmentedControl<ETravelMode>::Slot(ETravelMode::Siege).Text(Label(TEXT("攻城")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
				[
					SNew(STextBlock).AutoWrapText(true)
					.Text(Label(TEXT("光标周围 33 × 33 格   ·   蓝低  绿标准  橙高  红禁行")))
					.ToolTipText(Label(TEXT("显示地表库配置的静态通行代价，不包含坡度、临时障碍和战时水火。未配置的代价为 1。")))
				]
			];
	}

	static TSharedRef<SWidget> SurfaceAdvanced(FModeRef Mode)
	{
		using WSFTerrainBrush::ESurfacePaint;
		return SNew(SExpandableArea)
			.InitiallyCollapsed(true)
			.HeaderPadding(FMargin(6, 5))
			.Padding(FMargin(6))
			.AreaTitle(Label(TEXT("高级设置")))
			.OnAreaExpansionChanged_Lambda([Mode](bool bExpanded)
			{
				// 收起后退出手动工具，避免在看不到选项的情况下写入玩法例外。
				if (!bExpanded && Mode.IsValid()) { Mode->SetSurfacePaint(ESurfacePaint::Auto); }
			})
			.BodyContent()
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SSegmentedControl<ESurfacePaint>)
					.UniformPadding(FMargin(4, 5))
					.Value_Lambda([Mode]() { return Mode.IsValid() ? Mode->Brush.SurfacePaint : ESurfacePaint::Auto; })
					.OnValueChanged_Lambda([Mode](ESurfacePaint Value)
					{
						if (Mode.IsValid()) { Mode->SetSurfacePaint(Value); }
					})
					+ SSegmentedControl<ESurfacePaint>::Slot(ESurfacePaint::Auto).Text(Label(TEXT("自动")))
					+ SSegmentedControl<ESurfacePaint>::Slot(ESurfacePaint::Override).Text(Label(TEXT("手动覆盖")))
					+ SSegmentedControl<ESurfacePaint>::Slot(ESurfacePaint::ClearOverride).Text(Label(TEXT("解除覆盖")))
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 6, 0, 0)
				[
					SNew(SButton).HAlign(HAlign_Center)
					.Text(Label(TEXT("重新烘焙全图地表属性")))
					.ToolTipText(Label(TEXT("保留已有的手动覆盖，按当前权重和底色重算其他格子的地表。")))
					.OnClicked_Lambda([Mode]() { return BakeAllSurfaces(Mode); })
				]
			];
	}

	static TSharedRef<SWidget> BrushPanel(FModeRef Mode, EPanelTab Tab)
	{
		const bool bPaint = Tab == EPanelTab::Paint;
		const bool bPlants = Tab == EPanelTab::Vegetation;
		return SNew(SVerticalBox)
			.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady() && Mode->CanAutoSave(); })
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
			[
				SNew(STextBlock).Font(FAppStyle::GetFontStyle("BoldFont"))
				.Visibility(bPlants ? EVisibility::Collapsed : EVisibility::Visible)
				.Text(Label(bPaint ? TEXT("绘制地表") : TEXT("雕刻工具")))
			]
			+ SVerticalBox::Slot().AutoHeight()[bPlants ? VegetationTools(Mode) : bPaint ? PaintTools(Mode) : SculptTools(Mode)]
			+ SVerticalBox::Slot().AutoHeight()[BrushLayerTools(Mode, Tab)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
			[
				SNew(STextBlock).AutoWrapText(true)
				.Text_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady() ? Hint(Mode->Brush.Tool, Mode) : FText::GetEmpty(); })
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 12)[SNew(SSeparator)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 4)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(STextBlock).Text(Label(TEXT("笔刷"))).Font(FAppStyle::GetFontStyle("BoldFont"))
					.ToolTipText(Label(TEXT("每笔可用 Ctrl + Z 单独撤销。")))
				]
				+ SHorizontalBox::Slot().FillWidth(1).HAlign(HAlign_Right).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(Label(TEXT("[ ] 半径　·　Shift + [ ] 强度")))
					.Font(FAppStyle::GetFontStyle("SmallFont"))
					.ToolTipText(Label(TEXT("在关卡视口用左、右方括号缩放半径，按住 Shift 改为调整强度。")))
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("半径 (cm)"), &FSettings::Radius)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SBox).Visibility(bPlants ? EVisibility::Visible : EVisibility::Collapsed).Padding(0, 4)
				.ToolTipText(Label(TEXT("反复喷刷时向目标密度靠近。已经画得更密的区域不会变稀，擦除请按 Alt。")))
				[Number(Mode, TEXT("喷刷密度上限"), &FSettings::VegetationDensity)]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("强度"), &FSettings::Strength)]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("衰减"), &FSettings::Falloff)]
			+ SVerticalBox::Slot().AutoHeight()
			[
				bPaint ? SNew(SVerticalBox)
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)[SNew(SSeparator)]
					+ SVerticalBox::Slot().AutoHeight()[SurfacePreviewTools(Mode)]
					+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[SurfaceAdvanced(Mode)]
					: SNullWidget::NullWidget
			];
	}

	/** 页签和场地操作常驻，各个页面独立滚动。预览开关共享模式状态，随时可核对地表编号。 */
	static TSharedRef<SWidget> Page(FModeRef Mode, EPanelTab Tab)
	{
		auto Ready = [Mode]() { return Mode.IsValid() && Mode->IsReady(); };
		return SNew(SScrollBox)
			+ SScrollBox::Slot()
			[
				Tab == EPanelTab::Vegetation ? VegetationRepairTools(Mode) : SNullWidget::NullWidget
			]
			+ SScrollBox::Slot()
			[
				Tab == EPanelTab::Config ? ConfigPanel(Mode) : BrushPanel(Mode, Tab)
			]
			+ SScrollBox::Slot().Padding(0, 10, 0, 4)
			[
				SNew(SCheckBox).Visibility(Tab == EPanelTab::Paint ? EVisibility::Collapsed : EVisibility::Visible).IsEnabled_Lambda(Ready)
				.IsChecked_Lambda([Mode]() { return Mode.IsValid() && Mode->ShowsLogicOnly() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Mode](ECheckBoxState State)
				{
					if (Mode.IsValid()) { Mode->ShowLogicOnly(State == ECheckBoxState::Checked); }
				})
				.ToolTipText(Label(TEXT("隐藏权重、材质和旧版高度细节，方便检查实际地表编号与高度。")))
				[SNew(STextBlock).Text(Label(TEXT("仅预览逻辑地形")))]
			];
	}

	class FTerrainToolkit final : public FModeToolkit
	{
	public:
		virtual FName GetToolkitFName() const override { return TEXT("WSFTerrain"); }
		virtual FText GetBaseToolkitName() const override { return Label(TEXT("WSF 地形编辑")); }
		virtual TSharedPtr<SWidget> GetInlineContent() const override { return Panel; }

		explicit FTerrainToolkit(FModeRef Mode)
		{
			auto ShowTools = [Mode]() { return Mode.IsValid() && Mode->GetField() ? EVisibility::Visible : EVisibility::Collapsed; };
			Panel = SNew(SBox).Padding(10)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()[LevelHeader(Mode)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)
				[
					SNew(SHorizontalBox).Visibility_Lambda(ShowTools)
					+ SHorizontalBox::Slot().FillWidth(1)[TabButton(Mode, EPanelTab::Config, TEXT("配置"), "Icons.Settings")]
					+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0)[TabButton(Mode, EPanelTab::Sculpt, TEXT("雕刻"), "LandscapeEditor.SculptTool")]
					+ SHorizontalBox::Slot().FillWidth(1)[TabButton(Mode, EPanelTab::Paint, TEXT("绘制"), "LandscapeEditor.PaintTool")]
					+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)[TabButton(Mode, EPanelTab::Vegetation, TEXT("植被"), "LevelEditor.FoliageMode")]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
				[
					SNew(STextBlock).AutoWrapText(true).Font(FAppStyle::GetFontStyle("SmallFont"))
					.ToolTipText(Label(TEXT("高程采用光标位置的逻辑采样，坡度取本格与四邻格的最大高差。密度按原值显示，权重按格心合并同地表通道和底色。")))
					.Visibility_Lambda([Mode]()
					{
						return Mode.IsValid() && Mode->IsReady() && Mode->GetPanelTab() != EPanelTab::Config
							? EVisibility::Visible : EVisibility::Collapsed;
					})
					.Text_Lambda([Mode]() { return Mode.IsValid() ? Mode->GetHoverText() : FText::GetEmpty(); })
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)[SNew(SSeparator)]
				+ SVerticalBox::Slot().FillHeight(1)
				[
					SNew(SWidgetSwitcher).Visibility_Lambda(ShowTools)
					.WidgetIndex_Lambda([Mode]() { return Mode.IsValid() ? static_cast<int32>(Mode->GetPanelTab()) : 0; })
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Config)]
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Sculpt)]
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Paint)]
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Vegetation)]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 2)
				[
					SNew(STextBlock).Font(FAppStyle::GetFontStyle("SmallFont")).AutoWrapText(true)
					.Text_Lambda([]()
					{
						if (IsTerrainMCPEnabled()) { return Label(TEXT("本地 MCP 已就绪 · 当前关卡")); }
						return GEditor && GEditor->PlayWorld ? Label(TEXT("运行期间暂停本地 MCP"))
							: Label(TEXT("本地 MCP 未启动，请检查其他编辑器会话和 Saved 目录权限"));
					})
					.ToolTipText(Label(TEXT("进入地形模式时允许本机客户端编辑当前关卡，退出模式时自动停止。")))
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

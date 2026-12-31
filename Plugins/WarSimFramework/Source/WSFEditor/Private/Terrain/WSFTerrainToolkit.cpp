// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Assets/WSFAssetDefinitions.h"
#include "AssetToolsModule.h"
#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "EditorDirectories.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "IAssetTools.h"
#include "Misc/MessageDialog.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PropertyCustomizationHelpers.h"
#include "Styling/AppStyle.h"
#include "Styling/StyleColors.h"
#include "Terrain/WSFTerrainActorFactory.h"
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
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSeparator.h"
#include "Widgets/Layout/SWidgetSwitcher.h"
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

	static FReply NewField(FModeRef Mode)
	{
		FFieldSize Size;
		bool bPlaceInLevel = true;
		if (!Mode.IsValid() || GEditor->PlayWorld || !ChooseFieldSize(Size, false, &bPlaceInLevel))
		{
			return FReply::Handled();
		}
		auto& Tools = FModuleManager::LoadModuleChecked<FAssetToolsModule>("AssetTools").Get();
		auto* Factory = NewObject<UWSFBattleFieldFactory>();
		Factory->InitialSize = Size;
		UClass* AssetClass = UWSFBattleFieldAsset::StaticClass();
		const FString BaseName = Tools.GetDefaultAssetNameForClass(AssetClass, Factory).Get(Factory->GetDefaultNewAssetName());
		FString Folder, Name;
		SuggestTerrainAsset(FEditorDirectories::Get().GetLastDirectory(ELastDirectory::NEW_ASSET), BaseName, Folder, Name);
		auto* Asset = Cast<UWSFBattleFieldAsset>(Tools.CreateAssetWithDialog(Name, Folder, AssetClass, Factory));
		if (Asset && Mode.IsValid())
		{
			// 资产保存对话框确认后才修改关卡。单独撤销放置不会删除刚创建的场地。
			UWorld* World = Mode->GetWorld();
			if (bPlaceInLevel && (!World || !PlaceTerrainActor(*World, *Asset)))
			{
				FMessageDialog::Open(EAppMsgType::Ok, Label(TEXT("场地已创建，但当前关卡无法放置地形。可在可编辑的关卡中从内容浏览器拖入该战术场地。")));
			}
			if (!Mode.IsValid()) { return FReply::Handled(); }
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
		if (!ChooseFieldSize(Size, true, nullptr, Asset.Get()))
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
		if (!Mode.IsValid() || !Mode->IsReady() || Mode->GetField() != Asset.Get()
			|| Asset->Field.GridWidth != Before.Width || Asset->Field.GridHeight != Before.Height || Asset->Field.CellSize != Before.CellSize)
		{
			Error = TEXT("编辑目标或原尺寸已变化，请重新打开调整尺寸窗口。");
		}
		else if (CheckResize(*Asset.Get(), Size, Error) && ResizeField(*Asset.Get(), Size))
		{
			const int32 Selected = Mode->Brush.PaletteIndex;
			const FName Type = Mode->GetVegetationId();
			Mode->SetField(Asset.Get());
			Mode->Brush.PaletteIndex = Selected;
			Mode->Brush.VegetationId = Type;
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
				if (!Mode->Brush.bPaintWeights)
				{
					return Label(TEXT("逐格改写地表编号，保留视觉权重。勾选「仅预览逻辑地形」查看底色。"));
				}
				if (WSFTerrainBrush::PaintChannel(*Mode->GetField(), Mode->Brush.PaletteIndex) == INDEX_NONE)
				{
					return Label(TEXT("所选地表未映射至 8 个权重通道，请换一个地表或调整图层映射。"));
				}
				if (Mode->ShowsLogicOnly())
				{
					return Label(TEXT("当前隐藏了视觉权重，请取消「仅预览逻辑地形」查看涂绘结果。"));
				}
			}
			return Label(TEXT("左键混入　·　Alt + 左键擦除　·　Shift + 左键平滑过渡"));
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

	/** 切换标签页也能看到跟随状态。锁定只固定编辑目标，不停止本地服务。 */
	static TSharedRef<SWidget> FollowNotice(FModeRef Mode)
	{
		return SNew(SVerticalBox)
			.Visibility_Lambda([]() { return IsTerrainMCPEnabled() ? EVisibility::Visible : EVisibility::Collapsed; })
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4, 0, 0)
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).ColorAndOpacity(FStyleColors::AccentBlue)
					.Text_Lambda([Mode]() { return Label(Mode.IsValid() && Mode->bLockMCPField ? TEXT("MCP 已连接服务 · 场地锁定") : TEXT("MCP 自动跟随")); })
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(4, 0)
				[
					SNew(SCheckBox)
					.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->GetField() && Mode->CanAutoSave(); })
					.IsChecked_Lambda([Mode]() { return Mode.IsValid() && Mode->bLockMCPField ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
					.OnCheckStateChanged_Lambda([Mode](ECheckBoxState State) { if (Mode.IsValid()) { Mode->bLockMCPField = State == ECheckBoxState::Checked; } })
					.ToolTipText(Label(TEXT("不跟随其他场地的更新，同图修改仍会同步。锁定不限制外部读写。")))
					[SNew(STextBlock).Text(Label(TEXT("锁定场地")))]
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).Text(Label(TEXT("返回并锁定")))
					.Visibility_Lambda([Mode]() { return Mode.IsValid() && Mode->CanReturnFromMCP() ? EVisibility::Visible : EVisibility::Collapsed; })
					.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->ReturnFromMCP(); } return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(STextBlock).AutoWrapText(true)
				.Visibility_Lambda([Mode]() { return Mode.IsValid() && !Mode->GetMCPNotice().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
				.Text_Lambda([Mode]() { return Mode.IsValid() ? FText::FromString(Mode->GetMCPNotice()) : FText::GetEmpty(); })
			];
	}

	/** 各页共用一个场地选择器。MCP 切换目标后，选择器、保存状态与笔刷都读取同一场地。 */
	static TSharedRef<SWidget> FieldHeader(FModeRef Mode)
	{
		auto Ready = [Mode]() { return Mode.IsValid() && Mode->IsReady(); };
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
				[
					SNew(STextBlock).Text(Label(TEXT("当前场地"))).Font(FAppStyle::GetFontStyle("BoldFont"))
				]
				+ SHorizontalBox::Slot().AutoWidth().Padding(0, 0, 4, 0)
				[
					SNew(SButton).Text(Label(TEXT("聚焦"))).IsEnabled_Lambda(Ready)
					.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->FocusField(); } return FReply::Handled(); })
				]
				+ SHorizontalBox::Slot().AutoWidth()
				[
					SNew(SButton).ButtonStyle(FAppStyle::Get(), "PrimaryButton").Text(Label(TEXT("保存场地"))).IsEnabled_Lambda(Ready)
					.ToolTipText(Label(TEXT("保存场地资产会影响所有引用它的剧本。新增或删除地形实例后请另行保存关卡。")))
					.OnClicked_Lambda([Mode]() { if (Mode.IsValid()) { Mode->SaveField(); } return FReply::Handled(); })
				]
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 6)
			[
				// 通用工厂入口会绕过尺寸选择、平地初始化和目录规范化。这里只接收已有场地。
				SNew(SObjectPropertyEntryBox).AllowedClass(UWSFBattleFieldAsset::StaticClass()).AllowCreate(false)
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
			+ SVerticalBox::Slot().AutoHeight()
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
			+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left)
			[
				SNew(SComboButton).IsEnabled_Lambda(Ready)
				.Visibility_Lambda([Mode]() { return Mode.IsValid() && !Mode->DirtyDependencies().IsEmpty() ? EVisibility::Visible : EVisibility::Collapsed; })
				.OnGetMenuContent_Lambda([Mode]() { return SaveMenu(Mode); })
				.ButtonContent()
				[
					SNew(STextBlock).ColorAndOpacity(FStyleColors::Warning)
					.Text_Lambda([Mode]()
					{
						return Mode.IsValid() ? FText::FromString(FString::Printf(TEXT("共享配置未保存 (%d)   ·   选择保存"), Mode->DirtyDependencies().Num())) : FText::GetEmpty();
					})
				]
			]
			+ SVerticalBox::Slot().AutoHeight()[FollowNotice(Mode)];
	}

	static TSharedRef<SWidget> ConfigPanel(FModeRef Mode)
	{
		return SNew(SVerticalBox)
			+ SVerticalBox::Slot().AutoHeight()
			[
				SNew(SHorizontalBox)
				+ SHorizontalBox::Slot().FillWidth(1).Padding(0, 0, 4, 0)
				[
					SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("新建平地")))
					.OnClicked_Lambda([Mode]() { return NewField(Mode); })
				]
				+ SHorizontalBox::Slot().FillWidth(1)
				[
					SNew(SButton).HAlign(HAlign_Center).Text(Label(TEXT("调整尺寸")))
					.IsEnabled_Lambda([Mode]() { return Mode.IsValid() && Mode->IsReady(); })
					.OnClicked_Lambda([Mode]() { return ChangeSize(Mode); })
				]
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
				SNew(SSegmentedControl<bool>)
				.UniformPadding(FMargin(5, 6))
				.Value_Lambda([Mode]() { return Mode.IsValid() && Mode->Brush.bPaintWeights; })
				.OnValueChanged_Lambda([Mode](bool bWeights) { if (Mode.IsValid()) { Mode->Brush.bPaintWeights = bWeights; } })
				+ SSegmentedControl<bool>::Slot(true).Text(Label(TEXT("视觉权重")))
				+ SSegmentedControl<bool>::Slot(false).Text(Label(TEXT("逻辑地表")))
			]
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 8, 0, 0)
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
			+ SVerticalBox::Slot().AutoHeight().Padding(0, 4)[Number(Mode, TEXT("衰减"), &FSettings::Falloff)];
	}

	/** 页签和场地操作常驻，各个页面独立滚动。预览开关共享模式状态，随时可核对逻辑底色。 */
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
				SNew(SCheckBox).IsEnabled_Lambda(Ready)
				.IsChecked_Lambda([Mode]() { return Mode.IsValid() && Mode->ShowsLogicOnly() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked; })
				.OnCheckStateChanged_Lambda([Mode](ECheckBoxState State)
				{
					if (Mode.IsValid()) { Mode->ShowLogicOnly(State == ECheckBoxState::Checked); }
				})
				.ToolTipText(Label(TEXT("仅在视口隐藏权重、材质和细节，方便检查实际地表编号与高度。")))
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
			Panel = SNew(SBox).Padding(10)
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot().AutoHeight()
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot().FillWidth(1)[TabButton(Mode, EPanelTab::Config, TEXT("配置"), "Icons.Settings")]
					+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0)[TabButton(Mode, EPanelTab::Sculpt, TEXT("雕刻"), "LandscapeEditor.SculptTool")]
					+ SHorizontalBox::Slot().FillWidth(1)[TabButton(Mode, EPanelTab::Paint, TEXT("绘制"), "LandscapeEditor.PaintTool")]
					+ SHorizontalBox::Slot().FillWidth(1).Padding(4, 0, 0, 0)[TabButton(Mode, EPanelTab::Vegetation, TEXT("植被"), "LevelEditor.FoliageMode")]
				]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 12, 0, 0)[FieldHeader(Mode)]
				+ SVerticalBox::Slot().AutoHeight().Padding(0, 5, 0, 0)
				[
					SNew(STextBlock).AutoWrapText(true).Font(FAppStyle::GetFontStyle("SmallFont"))
					.ToolTipText(Label(TEXT("高程采用光标位置的逻辑采样，坡度取本格与四邻格的最大高差。密度和权重均显示原始值。")))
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
					SNew(SWidgetSwitcher)
					.WidgetIndex_Lambda([Mode]() { return Mode.IsValid() ? static_cast<int32>(Mode->GetPanelTab()) : 0; })
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Config)]
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Sculpt)]
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Paint)]
					+ SWidgetSwitcher::Slot()[Page(Mode, EPanelTab::Vegetation)]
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

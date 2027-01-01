// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFValidationPanel.h"

#include "ContentBrowserModule.h"
#include "Battle/WSFBattleScenario.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Editor.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "IContentBrowserSingleton.h"
#include "WSFBattleContracts.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "UObject/StrongObjectPtr.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFValidationPanel.cpp
 * @brief 从内容浏览器获取一次选择快照，按路径排序并以虚拟列表展示可定位的诊断。
 */

void SWSFValidationPanel::Construct(const FArguments& Args)
{
	ChildSlot
	.Padding(12.0f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text(FText::FromString(TEXT("可校验当前场景，或从内容浏览器选择战术地形模板、剧本、战术编组、行为模式、阵型、技能、战斗规则、武将表、兵种表、表现资产。一起选择规则和技能或武将表可检查施放阶段。双击问题定位来源。")))
		]
		+ SVerticalBox::Slot().AutoHeight().HAlign(HAlign_Left).Padding(0, 10)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("校验选中资产")))
				.OnClicked(this, &SWSFValidationPanel::CheckSelection)
			]
			+ SHorizontalBox::Slot().AutoWidth().Padding(8, 0)
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("校验当前地形")))
				.ToolTipText(FText::FromString(TEXT("检查当前关卡的地形、地表和植被，适用于没有战术入口的城市地图。")))
				.OnClicked_Lambda([this]()
				{
					if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
					{
						ShowReport(WSFAssetValidation::CheckLevelTerrain(*World));
					}
					return FReply::Handled();
				})
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SButton)
				.Text(FText::FromString(TEXT("校验当前战术场景")))
				.OnClicked(this, &SWSFValidationPanel::CheckLevel)
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 0, 0, 8)
		[
			SAssignNew(Summary, STextBlock).Text(FText::FromString(TEXT("等待校验")))
		]
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SAssignNew(List, SListView<FItem>)
			.ListItemsSource(&Items)
			.OnGenerateRow(this, &SWSFValidationPanel::MakeRow)
			.OnMouseButtonDoubleClick(this, &SWSFValidationPanel::OpenSource)
		]
	];
}

FReply SWSFValidationPanel::CheckLevel()
{
	if (UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr)
	{
		ShowReport(WSFAssetValidation::CheckScenario(*World));
	}
	return FReply::Handled();
}

FReply SWSFValidationPanel::CheckSelection()
{
	TArray<FAssetData> Selection;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>(TEXT("ContentBrowser")).Get().GetSelectedAssets(Selection);
	Selection.Sort([](const FAssetData& A, const FAssetData& B)
	{
		return A.GetSoftObjectPath().LexicalLess(B.GetSoftObjectPath());
	});

	// 先按注册表类型过滤，避免混选时加载关卡等无关资产。数据表的行结构交由共用校验器判定。
	// 同步加载下一项时，前面加载的资产未必仍由内容浏览器持有。只在本批校验期间保护引用。
	TArray<TStrongObjectPtr<UObject>> Loaded;
	TArray<UObject*> Assets;
	TArray<FSoftObjectPath> Failed;
	for (const FAssetData& Entry : Selection)
	{
		if (!Entry.IsInstanceOf<UDataTable>() && !Entry.IsInstanceOf<UWSFSkillDataAsset>()
			&& !Entry.IsInstanceOf<UWSFBattleRuleConfig>() && !Entry.IsInstanceOf<UWSFHeroVisualAsset>()
			&& !Entry.IsInstanceOf<UWSFTroopVisualAsset>() && !Entry.IsInstanceOf<UWSFBattleFieldAsset>()
			&& !Entry.IsInstanceOf<UWSFBattleScenarioAsset>() && !Entry.IsInstanceOf<UWSFGroupDefinition>()
			&& !Entry.IsInstanceOf<UWSFBehaviorProfile>() && !Entry.IsInstanceOf<UWSFFormationProfile>())
		{
			continue;
		}
		if (UObject* Asset = Entry.GetAsset())
		{
			Loaded.Emplace(Asset);
			Assets.Add(Asset);
		}
		else
		{
			Failed.Add(Entry.GetSoftObjectPath());
		}
	}
	FWSFAssetReport Report = WSFAssetValidation::Check(Assets);
	for (const FSoftObjectPath& Path : Failed)
	{
		Report.Issues.Add({ Path, FString(), TEXT("无法加载选中资产"), true });
		++Report.NumErrors;
	}
	ShowReport(MoveTemp(Report));
	return FReply::Handled();
}

void SWSFValidationPanel::ShowReport(FWSFAssetReport Report)
{
	Items.Reset();
	for (FWSFAssetIssue& Issue : Report.Issues)
	{
		Items.Add(MakeShared<FWSFAssetIssue>(MoveTemp(Issue)));
	}
	List->RequestListRefresh();
	Summary->SetText(FText::FromString(Report.NumChecked == 0 && Items.IsEmpty()
		? FString(TEXT("未选中支持的配置资产"))
		: FString::Printf(TEXT("已检查 %d 项    错误 %d    警告 %d"), Report.NumChecked, Report.NumErrors, Items.Num() - Report.NumErrors)));
}

TSharedRef<ITableRow> SWSFValidationPanel::MakeRow(FItem Item, const TSharedRef<STableViewBase>& Owner)
{
	return SNew(STableRow<FItem>, Owner)
		.Padding(6.0f)
		[
			SNew(STextBlock).AutoWrapText(true)
			.ColorAndOpacity(Item->bError ? FLinearColor(1, 0.32f, 0.25f) : FLinearColor(1, 0.76f, 0.25f))
			.Text(FText::FromString((Item->bError ? TEXT("错误  ") : TEXT("警告  ")) + Item->Format().ToString()))
		];
}

void SWSFValidationPanel::OpenSource(FItem Item)
{
	if (GEditor && Item.IsValid())
	{
		// 场景和地形问题直接选中来源。关卡切换后禁止从旧诊断中重新加载地图。
		if (Item->bInWorld)
		{
			auto* World = GEditor->GetEditorWorldContext().World();
			if (auto* Entry = Cast<AActor>(Item->Source.ResolveObject());
				World && IsValid(Entry) && Entry->GetWorld() == World && Entry->GetLevel() == World->GetCurrentLevel())
			{
				GEditor->SelectNone(false, true);
				GEditor->SelectActor(Entry, true, true);
			}
			return;
		}
		if (UObject* Asset = Item->Source.TryLoad())
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Asset);
			return;
		}
		Summary->SetText(FText::FromString(TEXT("无法打开来源资产，请重新选择并校验")));
	}
}

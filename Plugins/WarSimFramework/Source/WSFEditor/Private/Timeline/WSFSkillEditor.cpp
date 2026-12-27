// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/WSFSkillEditor.h"

#include "AssetDefinition.h"
#include "IDetailsView.h"
#include "PropertyEditorModule.h"
#include "PropertyPath.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Timeline/SWSFSkillTimeline.h"
#include "Timeline/SWSFSkillPreview.h"
#include "Editor.h"
#include "Framework/Commands/GenericCommands.h"
#include "Widgets/Docking/SDockTab.h"
#include "Widgets/Layout/SScrollBox.h"
#include "Widgets/Layout/SSplitter.h"

/**
 * @file WSFSkillEditor.cpp
 * @brief 左侧时间轴和右侧属性面板编辑同一个对象，不额外维护可写的技能副本。
 */

namespace WSFSkillEditor
{
	static const FName TimelineTab(TEXT("WSFSkillTimeline"));
}

void FWSFSkillEditor::Open(UWSFSkillDataAsset& Skill, const FAssetOpenArgs& Args)
{
	Skill.SetFlags(RF_Transactional);
	const FGenericCommands& Commands = FGenericCommands::Get();
	GetToolkitCommands()->MapAction(Commands.Undo, FExecuteAction::CreateLambda([] { GEditor->UndoTransaction(); }));
	GetToolkitCommands()->MapAction(Commands.Redo, FExecuteAction::CreateLambda([] { GEditor->RedoTransaction(); }));
	const TSharedRef<FTabManager::FLayout> Layout = FTabManager::NewLayout("WSFSkillEditor_Layout_v1")
		->AddArea(FTabManager::NewPrimaryArea()
			->Split(FTabManager::NewStack()
				->AddTab(WSFSkillEditor::TimelineTab, ETabState::OpenedTab)
				->SetHideTabWell(true)));
	InitAssetEditor(Args.GetToolkitMode(), Args.ToolkitHost, GetToolkitFName(), Layout, true, true, &Skill);
}

void FWSFSkillEditor::RegisterTabSpawners(const TSharedRef<FTabManager>& Manager)
{
	FAssetEditorToolkit::RegisterTabSpawners(Manager);
	Manager->RegisterTabSpawner(WSFSkillEditor::TimelineTab, FOnSpawnTab::CreateSP(this, &FWSFSkillEditor::SpawnTimeline))
		.SetDisplayName(NSLOCTEXT("WSFEditor", "Timeline", "技能时间轴"));
}

void FWSFSkillEditor::UnregisterTabSpawners(const TSharedRef<FTabManager>& Manager)
{
	Manager->UnregisterTabSpawner(WSFSkillEditor::TimelineTab);
	FAssetEditorToolkit::UnregisterTabSpawners(Manager);
}

TSharedRef<SDockTab> FWSFSkillEditor::SpawnTimeline(const FSpawnTabArgs& Args)
{
	auto* Skill = CastChecked<UWSFSkillDataAsset>(GetEditingObject());
	FDetailsViewArgs Options;
	Options.NameAreaSettings = FDetailsViewArgs::HideNameArea;
	Options.bAllowSearch = true;
	Options.bLockable = false;
	Options.bUpdatesFromSelection = false;
	const TSharedRef<IDetailsView> Details = FModuleManager::LoadModuleChecked<FPropertyEditorModule>(
		TEXT("PropertyEditor")).CreateDetailView(Options);
	Details->SetObject(Skill);
	// 初次打开只展开时长字段的祖先节点，避免一次展开所有轨道和载荷。
	FPropertyPath Timing;
	Timing.AddProperty(FPropertyInfo(FindFProperty<FProperty>(Skill->GetClass(),
		GET_MEMBER_NAME_CHECKED(UWSFSkillDataAsset, TotalDuration))));
	Details->ScrollPropertyIntoView(Timing, true);
	const auto Panel = SNew(SWSFSkillTimeline).Skill(Skill).Details(Details);
	Timeline = Panel;
	return SNew(SDockTab)
		[
			SNew(SSplitter)
			+ SSplitter::Slot().Value(0.62f)
			[
				SNew(SSplitter).Orientation(Orient_Vertical)
				+ SSplitter::Slot().Value(0.62f)
				[
					SNew(SWSFSkillPreview).Skill(Skill).Ruler(Panel->GetRuler())
				]
				+ SSplitter::Slot().Value(0.38f)
				[
					SNew(SScrollBox)
					+ SScrollBox::Slot()[ Panel ]
				]
			]
			+ SSplitter::Slot().Value(0.38f)[ Details ]
		];
}

void FWSFSkillEditor::PostUndo(bool bSuccess)
{
	if (bSuccess)
	{
		if (const auto Panel = Timeline.Pin())
		{
			Panel->Refresh();
		}
	}
}

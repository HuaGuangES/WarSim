// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "EditorUndoClient.h"
#include "Toolkits/AssetEditorToolkit.h"

struct FAssetOpenArgs;
class SWSFSkillTimeline;
class UWSFSkillDataAsset;

/** 每个技能一个独立编辑会话。资产引用、保存、关闭与停靠由 UE 资产编辑器框架管理。 */
class FWSFSkillEditor final : public FAssetEditorToolkit, public FSelfRegisteringEditorUndoClient
{
public:
	void Open(UWSFSkillDataAsset& Skill, const FAssetOpenArgs& Args);

	virtual FName GetToolkitFName() const override { return TEXT("WSFSkillEditor"); }
	virtual FText GetBaseToolkitName() const override { return NSLOCTEXT("WSFEditor", "SkillEditor", "战场技能编辑器"); }
	virtual FString GetWorldCentricTabPrefix() const override { return TEXT("WSF "); }
	virtual FLinearColor GetWorldCentricTabColorScale() const override { return FLinearColor(0.05f, 0.38f, 0.54f); }
	virtual void RegisterTabSpawners(const TSharedRef<FTabManager>& Manager) override;
	virtual void UnregisterTabSpawners(const TSharedRef<FTabManager>& Manager) override;
	virtual void PostUndo(bool bSuccess) override;
	virtual void PostRedo(bool bSuccess) override { PostUndo(bSuccess); }

private:
	TSharedRef<SDockTab> SpawnTimeline(const FSpawnTabArgs& Args);
	TWeakPtr<SWSFSkillTimeline> Timeline;
};

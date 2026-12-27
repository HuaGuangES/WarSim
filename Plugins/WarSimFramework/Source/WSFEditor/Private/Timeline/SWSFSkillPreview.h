// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "SEditorViewport.h"
#include "Timeline/WSFSkillPreview.h"

class FWSFSkillViewportClient;
class SWSFSkillRuler;
class UAnimMontage;

/** 独立预览世界的 Slate 宿主。预览模型来源于所选蒙太奇，不写入技能资产。 */
class SWSFSkillViewport final : public SEditorViewport
{
public:
	SLATE_BEGIN_ARGS(SWSFSkillViewport) {}
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual TSharedRef<FEditorViewportClient> MakeEditorViewportClient() override;
	TSharedPtr<FWSFSkillViewportClient> GetPreviewClient() const;
};

/** 播放、逐帧和拖动共用时间轴游标。空闲时不推进世界，不依赖宿主场景与 PIE。 */
class SWSFSkillPreview final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFSkillPreview) {}
		SLATE_ARGUMENT(UWSFSkillDataAsset*, Skill)
		SLATE_ARGUMENT(TSharedPtr<SWSFSkillRuler>, Ruler)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	virtual void Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime) override;

private:
	void SetMontage(const FAssetData& Data);
	void Step(int32 Direction);
	void OnAssetChanged(UObject* Object, FPropertyChangedEvent& Event);
	FReply TogglePlayback();
	void UpdateSample();

	TWeakObjectPtr<UWSFSkillDataAsset> Skill;
	TSharedPtr<SWSFSkillRuler> Ruler;
	TSharedPtr<SWSFSkillViewport> ViewportWidget;
	TSharedPtr<STextBlock> Status;
	float LastTime = -1.0f;
	float Distance = 600.0f;
	float Speed = 1.0f;
	bool bPlaying = false;
	bool bLoop = false;
	bool bSimulate = false;
};

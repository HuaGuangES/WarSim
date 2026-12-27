// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "EditorViewportClient.h"
#include "PreviewScene.h"
#include "Timeline/WSFSkillPreview.h"
#include "Timeline/WSFSkillRehearsal.h"
#include "UObject/StrongObjectPtr.h"

class UAnimMontage;
class USkeletalMeshComponent;

/** 预览场景先于视口客户端创建，晚于客户端销毁，保证基类析构期间世界仍有效。 */
struct FWSFSkillPreviewWorld
{
	FPreviewScene Scene{ FPreviewScene::ConstructionValues().SetTransactional(false).SetCreatePhysicsScene(false).AllowAudioPlayback(false) };
};

class FWSFSkillViewportClient final : private FWSFSkillPreviewWorld, public FEditorViewportClient
{
public:
	explicit FWSFSkillViewportClient(const TSharedRef<SEditorViewport>& Widget);
	virtual void Draw(const FSceneView* View, FPrimitiveDrawInterface* PDI) override;
	void ResetCamera();
	void SetMontage(UAnimMontage* Asset);
	FString GetMontagePath() const;
	FString Update(UWSFSkillDataAsset& Skill, float Time, float Distance, bool bSimulate);
	void ResetBattle() { Rehearsal.Reset(); }
	bool IsCatchingUp() const;

private:
	TUniquePtr<FWSFSkillRehearsal> Rehearsal;
	int32 RequestedFrame = 0;
	FWSFSkillPreview Sample;
	TStrongObjectPtr<UAnimMontage> Montage;
	TStrongObjectPtr<USkeletalMeshComponent> Model;
};

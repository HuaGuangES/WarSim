// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Timeline/WSFSkillTimeline.h"
#include "Widgets/SCompoundWidget.h"
#include "Widgets/SLeafWidget.h"

class IDetailsView;

/** 时间尺与四个轨道共用一套坐标映射，拖动期间只改变游标，松开后才写资产。 */
class SWSFSkillRuler final : public SLeafWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFSkillRuler) {}
		SLATE_ARGUMENT(UWSFSkillDataAsset*, Skill)
		SLATE_EVENT(FSimpleDelegate, OnSelected)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	void Refresh();
	bool Apply(EWSFKeyEdit Operation);
	void Seek(float Seconds);
	void SelectNext(int32 Step);
	float GetTime() const { return Cursor; }
	float GetDuration() const;
	FWSFSkillKey GetSelection() const { return Selection; }

	virtual FVector2D ComputeDesiredSize(float) const override;
	virtual int32 OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Cull,
		FSlateWindowElementList& Draw, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;
	virtual FReply OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual FReply OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event) override;
	virtual void OnMouseCaptureLost(const FCaptureLostEvent& Event) override;

private:
	float TimeAt(const FGeometry& Geometry, const FPointerEvent& Event) const;
	void ReadTracks();

	TWeakObjectPtr<UWSFSkillDataAsset> Skill;
	FSimpleDelegate OnSelected;
	TArray<float> Times[static_cast<int32>(EWSFSkillTrack::Count)];
	FWSFSkillKey Selection;
	float Cursor = 0.0f;
	float PressX = 0.0f;
	bool bPressedKey = false;
	bool bDragging = false;

#if WITH_DEV_AUTOMATION_TESTS
	friend class FWSFSkillRulerTest;
#endif
};

/** 将选中的轨道元素定位到资产详情。撤销、重做或外部属性变化时清除可能过期的下标。 */
class SWSFSkillTimeline final : public SCompoundWidget
{
public:
	SLATE_BEGIN_ARGS(SWSFSkillTimeline) {}
		SLATE_ARGUMENT(UWSFSkillDataAsset*, Skill)
		SLATE_ARGUMENT(TSharedPtr<IDetailsView>, Details)
	SLATE_END_ARGS()

	void Construct(const FArguments& Args);
	void Refresh();
	TSharedPtr<SWSFSkillRuler> GetRuler() const { return Ruler; }
	virtual bool SupportsKeyboardFocus() const override { return true; }
	virtual FReply OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event) override;

private:
	void FocusKey();
	void OnAssetChanged(UObject* Object, FPropertyChangedEvent& Event);
	TSharedRef<SWidget> MakeAction(const TCHAR* Label, EWSFKeyEdit Operation);

	TWeakObjectPtr<UWSFSkillDataAsset> Skill;
	TWeakPtr<IDetailsView> Details;
	TSharedPtr<SWSFSkillRuler> Ruler;
};

// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/SWSFSkillTimeline.h"

#include "Framework/Application/SlateApplication.h"
#include "IDetailsView.h"
#include "PropertyPath.h"
#include "Skills/WSFSkillDataAsset.h"
#include "UObject/UnrealType.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFSkillTimeline.cpp
 * @brief 游标与选中键独立。点击标尺可在保留选择的同时指定复制或移动的目标时间。
 */

void SWSFSkillTimeline::Construct(const FArguments& Args)
{
	Skill = Args._Skill;
	Details = Args._Details;
	SAssignNew(Ruler, SWSFSkillRuler)
		.Skill(Args._Skill)
		.OnSelected(this, &SWSFSkillTimeline::FocusKey);

	ChildSlot
	.Padding(12.0f)
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1).VAlign(VAlign_Center)
			[
				SNew(STextBlock)
				.Text_Lambda([this]
				{
					const FWSFSkillKey Key = Ruler->GetSelection();
					const FString Label = WSFSkillTimeline::GetLabel(Key.Track);
					return FText::FromString(Key.Index == INDEX_NONE ? Label + TEXT("轨")
						: FString::Printf(TEXT("%s轨  ·  第 %d 键"), *Label, Key.Index + 1));
				})
			]
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(6, 0)
			[
				SNew(STextBlock).Text(FText::FromString(TEXT("游标（秒）")))
			]
			+ SHorizontalBox::Slot().AutoWidth()
			[
				SNew(SNumericEntryBox<float>)
				.MinDesiredValueWidth(90)
				.MinValue(0.0f)
				.MaxValue_Lambda([this]() -> TOptional<float> { return Ruler->GetDuration(); })
				.Value_Lambda([this]() -> TOptional<float> { return Ruler->GetTime(); })
				.MaxFractionalDigits(5)
				.OnValueCommitted_Lambda([this](float Time, ETextCommit::Type) { Ruler->Seek(Time); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 8)
		[
			Ruler.ToSharedRef()
		]
		+ SVerticalBox::Slot().AutoHeight()
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 6))
			+ SWrapBox::Slot()[ MakeAction(TEXT("添加键"), EWSFKeyEdit::Add) ]
			+ SWrapBox::Slot()[ MakeAction(TEXT("移到游标"), EWSFKeyEdit::Move) ]
			+ SWrapBox::Slot()[ MakeAction(TEXT("复制到游标"), EWSFKeyEdit::Duplicate) ]
			+ SWrapBox::Slot()[ MakeAction(TEXT("同刻提前"), EWSFKeyEdit::Earlier) ]
			+ SWrapBox::Slot()[ MakeAction(TEXT("同刻延后"), EWSFKeyEdit::Later) ]
			+ SWrapBox::Slot()[ MakeAction(TEXT("删除键"), EWSFKeyEdit::Remove) ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(0, 10)
		[
			SNew(STextBlock).AutoWrapText(true)
			.Text(FText::FromString(TEXT("点击轨道选位置，拖动关键帧改时。点击上方标尺保留选中键。重复点击重叠键可轮换，左右键切换选择。红色键超出执行窗口或时间无效。")))
		]
	];

	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SWSFSkillTimeline::OnAssetChanged);
}

TSharedRef<SWidget> SWSFSkillTimeline::MakeAction(const TCHAR* Label, EWSFKeyEdit Operation)
{
	return SNew(SButton)
		.Text(FText::FromString(Label))
		.IsEnabled_Lambda([this, Operation]
		{
			return Skill.IsValid() && (Operation == EWSFKeyEdit::Add || Ruler->GetSelection().Index != INDEX_NONE);
		})
		.OnClicked_Lambda([this, Operation]
		{
			Ruler->Apply(Operation);
			return FReply::Handled();
		});
}

void SWSFSkillTimeline::Refresh()
{
	Ruler->Refresh();
}

void SWSFSkillTimeline::OnAssetChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (Object == Skill.Get())
	{
		Refresh();
	}
}

void SWSFSkillTimeline::FocusKey()
{
	FSlateApplication::Get().SetKeyboardFocus(SharedThis(this));
	const TSharedPtr<IDetailsView> View = Details.Pin();
	if (!View || !Skill.IsValid())
	{
		return;
	}
	const FWSFSkillKey Key = Ruler->GetSelection();
	FPropertyPath Path;
	if (Key.Index != INDEX_NONE)
	{
		const FName Name = WSFSkillTimeline::GetPropertyName(Key.Track);
		if (FArrayProperty* Array = FindFProperty<FArrayProperty>(Skill->GetClass(), Name))
		{
			Path.AddProperty(FPropertyInfo(Array));
			Path.AddProperty(FPropertyInfo(Array->Inner, Key.Index));
			View->ScrollPropertyIntoView(Path, true);
		}
	}
	View->HighlightProperty(Path);
}

FReply SWSFSkillTimeline::OnKeyDown(const FGeometry& Geometry, const FKeyEvent& Event)
{
	if (Event.GetKey() == EKeys::Left || Event.GetKey() == EKeys::Right)
	{
		Ruler->SelectNext(Event.GetKey() == EKeys::Left ? -1 : 1);
		return FReply::Handled();
	}
	if (Event.GetKey() == EKeys::Delete && Ruler->Apply(EWSFKeyEdit::Remove))
	{
		return FReply::Handled();
	}
	return SCompoundWidget::OnKeyDown(Geometry, Event);
}

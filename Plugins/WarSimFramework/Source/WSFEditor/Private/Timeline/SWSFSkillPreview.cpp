// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/SWSFSkillPreview.h"

#include "Animation/AnimMontage.h"
#include "PropertyCustomizationHelpers.h"
#include "Time/WSFFixedTickClock.h"
#include "Timeline/SWSFSkillTimeline.h"
#include "Timeline/WSFSkillViewportClient.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Input/SNumericEntryBox.h"
#include "Widgets/Layout/SWrapBox.h"
#include "Widgets/Text/STextBlock.h"

/**
 * @file SWSFSkillPreview.cpp
 * @brief 将游标时间映射为预览姿态。时间变化才重新取样，拖动或外部编辑时停止自动播放。
 */

void SWSFSkillViewport::Construct(const FArguments& Args)
{
	SEditorViewport::Construct(SEditorViewport::FArguments());
}

TSharedRef<FEditorViewportClient> SWSFSkillViewport::MakeEditorViewportClient()
{
	return MakeShared<FWSFSkillViewportClient>(SharedThis(this));
}

TSharedPtr<FWSFSkillViewportClient> SWSFSkillViewport::GetPreviewClient() const
{
	return StaticCastSharedPtr<FWSFSkillViewportClient>(GetViewportClient());
}

void SWSFSkillPreview::Construct(const FArguments& Args)
{
	Skill = Args._Skill;
	Ruler = Args._Ruler;
	ChildSlot
	[
		SNew(SVerticalBox)
		+ SVerticalBox::Slot().FillHeight(1.0f)
		[
			SAssignNew(ViewportWidget, SWSFSkillViewport)
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().FillWidth(1)[ SAssignNew(Status, STextBlock).AutoWrapText(true) ]
			+ SHorizontalBox::Slot().AutoWidth().Padding(6, 0)
			[ SNew(STextBlock).ColorAndOpacity(FLinearColor(1, 0.35f, 0.15f)).Text(FText::FromString(TEXT("■ 判定"))) ]
			+ SHorizontalBox::Slot().AutoWidth()
			[ SNew(STextBlock).ColorAndOpacity(FLinearColor(0.12f, 0.9f, 0.65f)).Text(FText::FromString(TEXT("■ 环境"))) ]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8, 4)
		[
			SNew(SWrapBox).UseAllottedSize(true).InnerSlotPadding(FVector2D(6, 4))
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text_Lambda([this] { return FText::FromString(bPlaying ? TEXT("暂停") : TEXT("播放")); })
				.OnClicked(this, &SWSFSkillPreview::TogglePlayback)
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text(FText::FromString(TEXT("上帧")))
				.OnClicked_Lambda([this] { Step(-1); return FReply::Handled(); })
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text(FText::FromString(TEXT("下帧")))
				.OnClicked_Lambda([this] { Step(1); return FReply::Handled(); })
			]
			+ SWrapBox::Slot()
			[
				SNew(SCheckBox).OnCheckStateChanged_Lambda([this](ECheckBoxState State) { bLoop = State == ECheckBoxState::Checked; })
				[ SNew(STextBlock).Text(FText::FromString(TEXT("循环"))) ]
			]
			+ SWrapBox::Slot()
			[
				SNew(SCheckBox)
				.ToolTipText(FText::FromString(TEXT("在独立平地战场试演，固定双方阵容，免除技能消耗。倒拖时从头重算。")))
				.OnCheckStateChanged_Lambda([this](ECheckBoxState State)
				{
					bSimulate = State == ECheckBoxState::Checked;
					UpdateSample();
				})
				[ SNew(STextBlock).Text(FText::FromString(TEXT("战场试演"))) ]
			]
			+ SWrapBox::Slot()
			[
				SNew(SNumericEntryBox<float>).MinDesiredValueWidth(48).MinValue(0.05f).MaxValue(4.0f)
				.Label()[ SNew(STextBlock).Text(FText::FromString(TEXT(" 倍速 "))) ]
				.Value_Lambda([this]() -> TOptional<float> { return Speed; })
				.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { Speed = Value; })
			]
			+ SWrapBox::Slot()
			[
				SNew(SNumericEntryBox<float>).MinDesiredValueWidth(66).MinValue(0.0f).MaxValue(100000.0f)
				.Label()[ SNew(STextBlock).Text(FText::FromString(TEXT(" 距离 cm "))) ]
				.Value_Lambda([this]() -> TOptional<float> { return Distance; })
				.OnValueCommitted_Lambda([this](float Value, ETextCommit::Type) { Distance = Value; ViewportWidget->GetPreviewClient()->ResetBattle(); UpdateSample(); })
			]
			+ SWrapBox::Slot()
			[
				SNew(SButton).Text(FText::FromString(TEXT("重置镜头")))
				.OnClicked_Lambda([this] { ViewportWidget->GetPreviewClient()->ResetCamera(); return FReply::Handled(); })
			]
		]
		+ SVerticalBox::Slot().AutoHeight().Padding(8, 4)
		[
			SNew(SHorizontalBox)
			+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center)
			[ SNew(STextBlock).Text(FText::FromString(TEXT("预览蒙太奇  "))) ]
			+ SHorizontalBox::Slot().FillWidth(1)
			[
				SNew(SObjectPropertyEntryBox).AllowedClass(UAnimMontage::StaticClass())
				.ObjectPath_Lambda([this] { return ViewportWidget->GetPreviewClient()->GetMontagePath(); })
				.OnObjectChanged(this, &SWSFSkillPreview::SetMontage)
			]
		]
	];
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddSP(this, &SWSFSkillPreview::OnAssetChanged);
	UpdateSample();
}

void SWSFSkillPreview::UpdateSample()
{
	if (Skill.IsValid())
	{
		LastTime = Ruler->GetTime();
		Status->SetText(FText::FromString(ViewportWidget->GetPreviewClient()->Update(*Skill.Get(), LastTime, Distance, bSimulate)));
	}
}

void SWSFSkillPreview::SetMontage(const FAssetData& Data)
{
	ViewportWidget->GetPreviewClient()->SetMontage(Cast<UAnimMontage>(Data.GetAsset()));
	UpdateSample();
}

void SWSFSkillPreview::OnAssetChanged(UObject* Object, FPropertyChangedEvent& Event)
{
	if (Object == Skill.Get())
	{
		bPlaying = false;
		ViewportWidget->GetPreviewClient()->ResetBattle();
		LastTime = -1.0f;
	}
}

void SWSFSkillPreview::Step(int32 Direction)
{
	bPlaying = false;
	const int32 Current = FWSFSkillRehearsal::FrameAt(Ruler->GetTime(), Direction < 0);
	const int64 Next = FMath::Max<int64>(0, static_cast<int64>(Current) + Direction);
	Ruler->Seek(FWSFFixedStepAccumulator().TicksToSeconds(Next));
	UpdateSample();
}

FReply SWSFSkillPreview::TogglePlayback()
{
	bPlaying = !bPlaying && Ruler->GetDuration() > 0.0f;
	if (bPlaying && Ruler->GetTime() >= Ruler->GetDuration())
	{
		Ruler->Seek(0.0f);
	}
	UpdateSample();
	return FReply::Handled();
}

void SWSFSkillPreview::Tick(const FGeometry& Geometry, double CurrentTime, float DeltaTime)
{
	SCompoundWidget::Tick(Geometry, CurrentTime, DeltaTime);
	if (LastTime != Ruler->GetTime() || Ruler->HasMouseCapture())
	{
		bPlaying = false;
		UpdateSample();
	}
	else if (ViewportWidget->GetPreviewClient()->IsCatchingUp())
	{
		UpdateSample();
	}
	else if (bPlaying)
	{
		const float Duration = Ruler->GetDuration();
		Ruler->Seek(FWSFSkillPreview::Advance(LastTime, DeltaTime * Speed, Duration, bLoop));
		bPlaying = Duration > 0.0f && (bLoop || Ruler->GetTime() < Duration);
		UpdateSample();
	}
}

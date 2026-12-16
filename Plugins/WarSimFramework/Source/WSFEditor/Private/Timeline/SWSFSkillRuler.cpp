// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/SWSFSkillTimeline.h"

#include "Rendering/DrawElements.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Styling/CoreStyle.h"

/**
 * @file SWSFSkillRuler.cpp
 * @brief 时间窗包含首尾两端。越界或非有限键以红色停靠边界，允许选中后修复或删除。
 */

namespace WSFSkillRuler
{
	constexpr float Left = 78.0f;
	constexpr float Row = 36.0f;
	constexpr int32 Tracks = static_cast<int32>(EWSFSkillTrack::Count);

	static float Span(const FGeometry& Geometry)
	{
		return FMath::Max(1.0f, static_cast<float>(Geometry.GetLocalSize().X) - Left - 28.0f);
	}

	static float Position(float Time, float Duration, float Width)
	{
		return Left + (Duration > 0.0f && FMath::IsFinite(Time) ? FMath::Clamp(Time / Duration, 0.0f, 1.0f) * Width : 0.0f);
	}
}

void SWSFSkillRuler::Construct(const FArguments& Args)
{
	Skill = Args._Skill;
	OnSelected = Args._OnSelected;
	Refresh();
}

void SWSFSkillRuler::ReadTracks()
{
	for (int32 Lane = 0; Lane < WSFSkillRuler::Tracks; ++Lane)
	{
		if (Skill.IsValid())
		{
			WSFSkillTimeline::ReadTimes(*Skill.Get(), static_cast<EWSFSkillTrack>(Lane), Times[Lane]);
		}
		else
		{
			Times[Lane].Reset();
		}
	}
	Invalidate(EInvalidateWidgetReason::Paint);
}

void SWSFSkillRuler::Refresh()
{
	Selection.Index = INDEX_NONE;
	bPressedKey = bDragging = false;
	Seek(Cursor);
	ReadTracks();
}

float SWSFSkillRuler::GetDuration() const
{
	return Skill.IsValid() && FMath::IsFinite(Skill->TotalDuration) ? FMath::Max(0.0f, Skill->TotalDuration) : 0.0f;
}

void SWSFSkillRuler::Seek(float Seconds)
{
	Cursor = FMath::IsFinite(Seconds) ? FMath::Clamp(Seconds, 0.0f, GetDuration()) : 0.0f;
	Invalidate(EInvalidateWidgetReason::Paint);
}

bool SWSFSkillRuler::Apply(EWSFKeyEdit Operation)
{
	// 属性通知会同步清除旧下标。以局部副本承接排序后返回的新下标。
	FWSFSkillKey Updated = Selection;
	if (!Skill.IsValid() || !WSFSkillTimeline::Edit(*Skill.Get(), Updated, Operation, Cursor))
	{
		return false;
	}
	Selection = Updated;
	ReadTracks();
	OnSelected.ExecuteIfBound();
	return true;
}

void SWSFSkillRuler::SelectNext(int32 Step)
{
	const auto& Keys = Times[static_cast<int32>(Selection.Track)];
	if (!Keys.IsEmpty())
	{
		const int32 Start = Selection.Index == INDEX_NONE ? (Step > 0 ? -1 : 0) : Selection.Index;
		Selection.Index = (Start + Step + Keys.Num()) % Keys.Num();
		Seek(Keys[Selection.Index]);
		OnSelected.ExecuteIfBound();
	}
}

FVector2D SWSFSkillRuler::ComputeDesiredSize(float) const
{
	return FVector2D(540, WSFSkillRuler::Row * (1 + WSFSkillRuler::Tracks));
}

int32 SWSFSkillRuler::OnPaint(const FPaintArgs& Args, const FGeometry& Geometry, const FSlateRect& Cull,
	FSlateWindowElementList& Draw, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
	using namespace WSFSkillRuler;
	const float Width = Span(Geometry);
	const float Duration = GetDuration();
	const float Height = Row * (1 + Tracks);
	const FSlateBrush* Brush = FCoreStyle::Get().GetBrush("WhiteBrush");
	const FSlateFontInfo Font = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	auto Box = [&](int32 Depth, float X, float Y, float W, float H, FLinearColor Color)
	{
		FSlateDrawElement::MakeBox(Draw, Layer + Depth, Geometry.ToPaintGeometry(FVector2f(W, H),
			FSlateLayoutTransform(FVector2f(X, Y))), Brush, ESlateDrawEffect::None, Color);
	};
	auto Text = [&](float X, float Y, const FString& Label)
	{
		FSlateDrawElement::MakeText(Draw, Layer + 4, Geometry.ToPaintGeometry(FVector2f(78, 20),
			FSlateLayoutTransform(FVector2f(X, Y))), Label, Font);
	};

	const int32 Active = static_cast<int32>(Selection.Track);
	for (int32 Lane = 0; Lane < Tracks; ++Lane)
	{
		const float Y = (Lane + 1) * Row;
		Box(0, 0, Y, Geometry.GetLocalSize().X, Row - 1, Lane == Active
			? FLinearColor(0.045f, 0.12f, 0.16f) : FLinearColor(0.035f, 0.04f, 0.05f));
		Text(6, Y + 9, FString::Printf(TEXT("%s · %d"), WSFSkillTimeline::GetLabel(static_cast<EWSFSkillTrack>(Lane)), Times[Lane].Num()));
		for (int32 Index = 0; Index < Times[Lane].Num(); ++Index)
		{
			const float Time = Times[Lane][Index];
			const bool bInvalid = !FMath::IsFinite(Time) || Time < 0 || Time > Duration;
			const bool bSelected = Lane == Active && Index == Selection.Index;
			const float X = Position(Time, Duration, Width);
			const float Size = bSelected ? 14.0f : 10.0f;
			Box(bSelected ? 3 : 2, X - Size / 2, Y + (Row - Size) / 2, Size, Size, bInvalid
				? FLinearColor(0.95f, 0.16f, 0.12f) : bSelected ? FLinearColor(1, 0.64f, 0.12f) : FLinearColor(0.08f, 0.66f, 0.81f));
		}
	}
	// 将刻度间隔向上取到 1、2、5 的十进制倍数，避免窗口宽度改变产生难读的小数。
	const int32 Limit = FMath::Clamp(FMath::FloorToInt(Width / 82.0f), 1, 40);
	const double Minimum = Duration > 0.0f ? static_cast<double>(Duration) / Limit : 1.0;
	const double Unit = FMath::Pow(10.0, FMath::FloorToDouble(FMath::LogX(10.0, Minimum)));
	const double Step = Unit * (Minimum <= Unit ? 1.0 : Minimum <= 2 * Unit ? 2.0 : Minimum <= 5 * Unit ? 5.0 : 10.0);
	auto DrawTick = [&](float X, float Time)
	{
		Box(1, X, Row - 6, 1, Height - Row + 6, FLinearColor(0.14f, 0.16f, 0.18f));
		Text(X - 14, 6, FString::Printf(TEXT("%.4g s"), Time));
	};
	DrawTick(Left, 0.0f);
	if (Duration > 0.0f)
	{
		for (int32 Tick = 1; Tick <= Limit; ++Tick)
		{
			const double Time = Tick * Step;
			if (Time >= Duration || Width * (1.0 - Time / Duration) < 58.0)
			{
				break;
			}
			DrawTick(Left + Width * (Time / Duration), Time);
		}
		DrawTick(Left + Width, Duration);
	}
	Box(5, Position(Cursor, Duration, Width) - 1, 25, 2, Height - 25, FLinearColor(1, 0.76f, 0.23f));
	return Layer + 5;
}

float SWSFSkillRuler::TimeAt(const FGeometry& Geometry, const FPointerEvent& Event) const
{
	const float X = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()).X;
	return GetDuration() * FMath::Clamp((X - WSFSkillRuler::Left) / WSFSkillRuler::Span(Geometry), 0.0f, 1.0f);
}

FReply SWSFSkillRuler::OnMouseButtonDown(const FGeometry& Geometry, const FPointerEvent& Event)
{
	using namespace WSFSkillRuler;
	if (Event.GetEffectingButton() != EKeys::LeftMouseButton)
	{
		return FReply::Unhandled();
	}
	const FVector2D Point = Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition());
	const int32 Lane = FMath::FloorToInt(Point.Y / Row) - 1;
	PressX = Point.X;
	bDragging = bPressedKey = false;
	if (Lane >= 0 && Lane < Tracks)
	{
		const auto Track = static_cast<EWSFSkillTrack>(Lane);
		const int32 Old = Track == Selection.Track ? Selection.Index : INDEX_NONE;
		Selection = { Track, INDEX_NONE };
		// 从原选择的下一项开始检测，连续点击可轮换同刻重叠的键。
		float Best = 9.0f;
		const auto& Keys = Times[Lane];
		for (int32 Offset = 1; Offset <= Keys.Num(); ++Offset)
		{
			const int32 Index = (Old + Offset) % Keys.Num();
			const float Distance = FMath::Abs(Position(Keys[Index], GetDuration(), Span(Geometry)) - PressX);
			if (Distance < Best)
			{
				Selection.Index = Index;
				Best = Distance;
			}
		}
		bPressedKey = Selection.Index != INDEX_NONE;
		Seek(bPressedKey ? Keys[Selection.Index] : TimeAt(Geometry, Event));
		OnSelected.ExecuteIfBound();
	}
	else
	{
		Seek(TimeAt(Geometry, Event));
	}
	return FReply::Handled().CaptureMouse(SharedThis(this));
}

FReply SWSFSkillRuler::OnMouseMove(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (!HasMouseCapture())
	{
		return FReply::Unhandled();
	}
	if (!bPressedKey || FMath::Abs(Geometry.AbsoluteToLocal(Event.GetScreenSpacePosition()).X - PressX) >= 3.0f)
	{
		bDragging = true;
		Seek(TimeAt(Geometry, Event));
	}
	return FReply::Handled();
}

FReply SWSFSkillRuler::OnMouseButtonUp(const FGeometry& Geometry, const FPointerEvent& Event)
{
	if (HasMouseCapture() && Event.GetEffectingButton() == EKeys::LeftMouseButton)
	{
		if (bPressedKey && bDragging)
		{
			Seek(TimeAt(Geometry, Event));
			Apply(EWSFKeyEdit::Move);
		}
		bDragging = bPressedKey = false;
		return FReply::Handled().ReleaseMouseCapture();
	}
	return FReply::Unhandled();
}

void SWSFSkillRuler::OnMouseCaptureLost(const FCaptureLostEvent& Event)
{
	bDragging = bPressedKey = false;
	SLeafWidget::OnMouseCaptureLost(Event);
}

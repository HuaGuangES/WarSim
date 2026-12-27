// Copyright WarSim Team. All Rights Reserved.

#include "Timeline/WSFSkillTimeline.h"

#include "ScopedTransaction.h"
#include "Skills/WSFSkillDataAsset.h"
#include "UObject/UnrealType.h"

/**
 * @file WSFSkillTimeline.cpp
 * @brief 四轨共享同一套事务、时间窗与稳定排序规则。仅重排正在编辑的轨道。
 */

namespace WSFSkillTimeline
{
	const TCHAR* GetLabel(EWSFSkillTrack Track)
	{
		switch (Track)
		{
		case EWSFSkillTrack::Animation: return TEXT("动画");
		case EWSFSkillTrack::Hitbox: return TEXT("判定");
		case EWSFSkillTrack::Environment: return TEXT("环境");
		case EWSFSkillTrack::Feel: return TEXT("演出");
		default: return TEXT("");
		}
	}

	FName GetPropertyName(EWSFSkillTrack Track)
	{
		switch (Track)
		{
		case EWSFSkillTrack::Animation: return GET_MEMBER_NAME_CHECKED(UWSFSkillDataAsset, AnimTrack);
		case EWSFSkillTrack::Hitbox: return GET_MEMBER_NAME_CHECKED(UWSFSkillDataAsset, HitboxTrack);
		case EWSFSkillTrack::Environment: return GET_MEMBER_NAME_CHECKED(UWSFSkillDataAsset, EnvironmentTrack);
		case EWSFSkillTrack::Feel: return GET_MEMBER_NAME_CHECKED(UWSFSkillDataAsset, FeelTrack);
		default: return NAME_None;
		}
	}

	/** 使用静态分派保留各轨独有的载荷类型，避免依赖结构体布局或手动复制字段。 */
	template<typename TAsset, typename TVisitor>
	static bool Visit(TAsset& Skill, EWSFSkillTrack Track, TVisitor&& Visitor)
	{
		switch (Track)
		{
		case EWSFSkillTrack::Animation: return Visitor(Skill.AnimTrack);
		case EWSFSkillTrack::Hitbox: return Visitor(Skill.HitboxTrack);
		case EWSFSkillTrack::Environment: return Visitor(Skill.EnvironmentTrack);
		case EWSFSkillTrack::Feel: return Visitor(Skill.FeelTrack);
		default: return false;
		}
	}

	void ReadTimes(const UWSFSkillDataAsset& Skill, EWSFSkillTrack Track, TArray<float>& OutTimes)
	{
		OutTimes.Reset();
		Visit(Skill, Track, [&](const auto& Keys)
		{
			OutTimes.Reserve(Keys.Num());
			for (const auto& Key : Keys)
			{
				OutTimes.Add(Key.TimeSeconds);
			}
			return true;
		});
	}

	bool Edit(UWSFSkillDataAsset& Skill, FWSFSkillKey& Selection, EWSFKeyEdit Operation, float TimeSeconds)
	{
		const bool bTimed = Operation == EWSFKeyEdit::Add || Operation == EWSFKeyEdit::Move || Operation == EWSFKeyEdit::Duplicate;
		if (Skill.IsTemplate() || (bTimed && (!FMath::IsFinite(TimeSeconds) || !FMath::IsFinite(Skill.TotalDuration)
			|| TimeSeconds < 0.0f || TimeSeconds > Skill.TotalDuration)))
		{
			return false;
		}
		FProperty* Property = Skill.GetClass()->FindPropertyByName(GetPropertyName(Selection.Track));
		if (!Property)
		{
			return false;
		}

		return Visit(Skill, Selection.Track, [&](auto& Keys)
		{
			int32 Index = Selection.Index;
			if (Operation != EWSFKeyEdit::Add && !Keys.IsValidIndex(Index))
			{
				return false;
			}
			EPropertyChangeType::Type Change = EPropertyChangeType::ValueSet;
			int32 Neighbor = INDEX_NONE;
			switch (Operation)
			{
			case EWSFKeyEdit::Add:
			case EWSFKeyEdit::Duplicate:
				Change = EPropertyChangeType::ArrayAdd;
				break;
			case EWSFKeyEdit::Remove:
				Change = EPropertyChangeType::ArrayRemove;
				break;
			case EWSFKeyEdit::Move:
				if (Keys[Index].TimeSeconds == TimeSeconds)
				{
					return false;
				}
				break;
			case EWSFKeyEdit::Earlier:
			case EWSFKeyEdit::Later:
				// 即使详情面板录入了乱序数据，仍只交换同刻的相邻执行项。
				{
					const int32 Step = Operation == EWSFKeyEdit::Earlier ? -1 : 1;
					Neighbor = Index + Step;
					while (Keys.IsValidIndex(Neighbor) && Keys[Neighbor].TimeSeconds != Keys[Index].TimeSeconds)
					{
						Neighbor += Step;
					}
					if (!Keys.IsValidIndex(Neighbor))
					{
						return false;
					}
					Change = EPropertyChangeType::ArrayMove;
				}
				break;
			default:
				return false;
			}

			const FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "EditKey", "编辑技能关键帧"));
			Skill.SetFlags(RF_Transactional);
			Skill.Modify();
			Skill.PreEditChange(Property);
			if (Operation == EWSFKeyEdit::Remove)
			{
				Keys.RemoveAt(Index);
				Index = INDEX_NONE;
			}
			else if (Neighbor != INDEX_NONE)
			{
				Keys.Swap(Index, Neighbor);
				Index = Neighbor;
			}
			else
			{
				if (Operation == EWSFKeyEdit::Add)
				{
					Index = Keys.AddDefaulted();
				}
				else if (Operation == EWSFKeyEdit::Duplicate)
				{
					const auto Copy = Keys[Index];
					Index = Keys.Add(Copy);
				}
				Keys[Index].TimeSeconds = TimeSeconds;

				// 以严格更早的项数加上同刻前驱数求稳定排序后的下标。损坏的时间移到末尾供修复。
				int32 Rank = 0;
				for (int32 Other = 0; Other < Keys.Num(); ++Other)
				{
					const float Time = Keys[Other].TimeSeconds;
					Rank += FMath::IsFinite(Time) && (Time < TimeSeconds || (Time == TimeSeconds && Other < Index)) ? 1 : 0;
				}
				Keys.StableSort([](const auto& A, const auto& B)
				{
					return FMath::IsFinite(A.TimeSeconds) && (!FMath::IsFinite(B.TimeSeconds) || A.TimeSeconds < B.TimeSeconds);
				});
				Index = Rank;
			}

			FPropertyChangedEvent Event(Property, Change);
			Skill.PostEditChangeProperty(Event);
			Selection.Index = Index;
			return true;
		});
	}
}

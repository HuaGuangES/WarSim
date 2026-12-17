// Copyright WarSim Team. All Rights Reserved.

#include "Organization/WSFGroupDefinition.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

/**
 * @file WSFGroupDefinition.cpp
 * @brief 编组与队形的静态检查。实际人数、阵营和身体半径待军团解析后由仿真复核。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool UWSFFormationProfile::Validate(FString& OutError) const
{
	OutError.Reset();
	if (Layout > EWSFSlotLayout::Custom || Columns < 1 || !FMath::IsFinite(Spacing) || Spacing < 1.0f
		|| !FMath::IsFinite(RowSpacing) || RowSpacing < 1.0f || !FMath::IsFinite(TurnRate) || TurnRate <= 0.0f)
	{
		OutError = TEXT("阵型类型、列数、间距或转向速率无效");
		return false;
	}
	if (Layout == EWSFSlotLayout::Custom && CustomSlots.IsEmpty())
	{
		OutError = TEXT("自定义阵型没有槽位");
		return false;
	}
	for (const FVector2D& Slot : CustomSlots)
	{
		if (Slot.ContainsNaN() || FVector2f(Slot).ContainsNaN())
		{
			OutError = TEXT("自定义槽位超出战场坐标范围");
			return false;
		}
	}
	return true;
}

bool UWSFFormationProfile::BuildSlots(int32 Count, int32 LeaderSlot, TArray<FVector2f>& OutSlots) const
{
	FString Error;
	const bool bHasLeader = LeaderSlot != INDEX_NONE;
	const int32 Followers = Count - (bHasLeader ? 1 : 0);
	if (Count < 1 || LeaderSlot < INDEX_NONE || LeaderSlot >= Count || !Validate(Error)
		|| (Layout == EWSFSlotLayout::Custom && CustomSlots.Num() < Followers))
	{
		return false;
	}

	// 环上相邻槽位的弦长不能小于指定间距。人数增加时扩大半径，避免将任意人数挤在固定圆周上。
	float Radius = Spacing;
	if (Layout == EWSFSlotLayout::Ring && Followers >= 3)
	{
		Radius = FMath::Max(Radius, Spacing / (2.0f * WSFFloatMath::SinRad(UE_PI / Followers)));
	}

	OutSlots.Reset(Count);
	int32 Rank = 0;
	for (int32 Index = 0; Index < Count; ++Index)
	{
		if (Index == LeaderSlot)
		{
			OutSlots.Add(FVector2f::ZeroVector);
			continue;
		}

		FVector2f Slot = FVector2f::ZeroVector;
		switch (Layout)
		{
		case EWSFSlotLayout::Ring:
			if (bHasLeader || Followers > 1)
			{
				float Sin, Cos;
				WSFFloatMath::SinCosRad((UE_TWO_PI * Rank) / Followers, Sin, Cos);
				Slot = FVector2f(Cos, Sin) * Radius;
			}
			break;
		case EWSFSlotLayout::Column:
			Slot.X = -RowSpacing * (bHasLeader ? Rank + 1 : Rank - 0.5f * (Followers - 1));
			break;
		case EWSFSlotLayout::Wedge:
		{
			// 第一位是楔尖，其余按左右交替沿两翼展开。领袖离任时由首名存活者补上尖端。
			const int32 Ordinal = Rank + (bHasLeader ? 1 : 0);
			const int32 Row = (Ordinal + 1) / 2;
			Slot = FVector2f(-Row * RowSpacing, (Ordinal % 2 ? -Row : Row) * Spacing);
			break;
		}
		case EWSFSlotLayout::Custom:
			Slot = FVector2f(CustomSlots[Rank]);
			break;
		default:
		{
			const int32 Row = Rank / Columns;
			const int32 Width = FMath::Min(Columns, Followers - Row * Columns);
			const int32 Rows = FMath::DivideAndRoundUp(Followers, Columns);
			const float Scale = Layout == EWSFSlotLayout::Loose ? 1.5f : 1.0f;
			Slot.X = -RowSpacing * (bHasLeader ? Row + 1 : Row - 0.5f * (Rows - 1));
			Slot.Y = Spacing * ((Rank % Columns) - 0.5f * (Width - 1));
			Slot *= Scale;
			break;
		}
		}
		if (Slot.ContainsNaN())
		{
			OutSlots.Reset();
			return false;
		}
		OutSlots.Add(Slot);
		++Rank;
	}
	return true;
}

bool UWSFGroupDefinition::Validate(FString& OutError) const
{
	OutError.Reset();
	if (Squads.IsEmpty() || LeaderSquadNumber < 0 || LeaderMember < 0 || (LeaderHero.IsValid() && LeaderSquadNumber > 0)
		|| !FMath::IsFinite(SeparationDistance) || !FMath::IsFinite(RegroupDistance)
		|| !FMath::IsFinite(GuardRadius) || GuardRadius < 0.0f
		|| RegroupDistance < 0.0f || SeparationDistance <= RegroupDistance)
	{
		OutError = TEXT("编组为空、领袖来源冲突或脱队、归队和警戒距离无效");
		return false;
	}
	TSet<int32> Seen;
	for (const auto& Member : Squads)
	{
		if (Member.SquadNumber <= 0 || Seen.Contains(Member.SquadNumber) || Member.Offset.ContainsNaN()
			|| FVector2f(Member.Offset).ContainsNaN() || !IsValid(Member.Formation))
		{
			OutError = FString::Printf(TEXT("军团 %d 编号或偏移无效、重复编入或缺少阵型"), Member.SquadNumber);
			return false;
		}
		if (!Member.Formation->Validate(OutError))
		{
			OutError = FString::Printf(TEXT("军团 %d 的配置无效，%s"), Member.SquadNumber, *OutError);
			return false;
		}
		Seen.Add(Member.SquadNumber);
	}
	if (LeaderSquadNumber > 0 && !Seen.Contains(LeaderSquadNumber))
	{
		OutError = TEXT("领袖所属军团未编入本队");
		return false;
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

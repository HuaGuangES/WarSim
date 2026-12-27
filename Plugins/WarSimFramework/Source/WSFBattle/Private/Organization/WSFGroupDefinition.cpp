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
	if (Layout == EWSFSlotLayout::Custom && !CustomFacingDegrees.IsEmpty()
		&& (CustomFacingDegrees.Num() != CustomSlots.Num() || CustomFacingDegrees.ContainsByPredicate([](float Angle)
		{
			return !FMath::IsFinite(Angle) || FMath::Abs(Angle) > 180.0f;
		})))
	{
		OutError = TEXT("自定义朝向须与槽位一一对应，偏角范围为 -180 至 180 度");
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

bool UWSFFormationProfile::BuildSlots(int32 Count, int32 LeaderSlot, TArray<FVector2f>& OutSlots, float UnitRadius) const
{
	FString Error;
	const bool bHasLeader = LeaderSlot != INDEX_NONE;
	const int32 Followers = Count - (bHasLeader ? 1 : 0);
	if (Count < 1 || LeaderSlot < INDEX_NONE || LeaderSlot >= Count || !Validate(Error)
		|| (Layout == EWSFSlotLayout::Custom && CustomSlots.Num() < Followers))
	{
		return false;
	}

	// 纵队维持纵深，楔阵逐排填实，环阵每多一层增加六个位置。三种阵型的跨度都随人数平方根增长。
	const float Clearance = bFitUnitRadius && UnitRadius > 0.0f ? UnitRadius * 2.0f + 8.0f : 0.0f;
	const float Lateral = FMath::Max(Spacing, Clearance);
	const float Depth = FMath::Max(RowSpacing, Clearance);
	const int32 Files = Count <= 6 ? 1 : FMath::CeilToInt(FMath::Sqrt(0.5f * Count));
	int32 Layer = 1;
	int32 First = 0;
	int32 RingCount = FMath::Min(6, Followers);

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
				if (Rank == First + RingCount)
				{
					First = Rank;
					++Layer;
					RingCount = FMath::Min(6 * Layer, Followers - First);
				}
				// 相邻圈的半径差至少为指定间距。每圈均匀排满，外圈错开半个角距。
				const float Phase = (Layer % 2 == 0 ? 0.5f : 0.0f);
				float Sin, Cos;
				WSFFloatMath::SinCosRad(UE_TWO_PI * (Rank - First + Phase) / RingCount, Sin, Cos);
				const float Inner = bFitUnitRadius ? FMath::Max(Lateral, Depth) : Lateral;
				const float Radius = Inner + (Layer - 1) * Lateral;
				Slot = FVector2f(Cos, Sin) * Radius;
			}
			break;
		case EWSFSlotLayout::Column:
		{
			// 奇数列让领袖占据首排中央，两侧对称排满。偶数列的首排少一人，避免半格错位。
			const int32 Front = bHasLeader ? (Files - 1) / 2 * 2 : 0;
			if (Rank < Front)
			{
				Slot.Y = Lateral * (Rank < Front / 2 ? Rank - Front / 2 : Rank - Front / 2 + 1);
				break;
			}
			const int32 Tail = Rank - Front;
			const int32 Row = Tail / Files;
			const int32 Width = FMath::Min(Files, Followers - Front - Row * Files);
			const int32 Rows = FMath::DivideAndRoundUp(Followers, Files);
			Slot.X = -Depth * (bHasLeader ? Row + 1 : Row - 0.5f * (Rows - 1));
			Slot.Y = Lateral * (Tail % Files - 0.5f * (Width - 1));
			break;
		}
		case EWSFSlotLayout::Wedge:
		{
			const int32 Ordinal = Rank + (bHasLeader ? 1 : 0);
			if (Ordinal == First + Layer)
			{
				First = Ordinal;
				++Layer;
			}
			const int32 Width = FMath::Min(Layer, Count - First);
			Slot = FVector2f(-(Layer - 1) * Depth, (Ordinal - First - 0.5f * (Width - 1)) * Lateral);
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
			Slot.X = -Depth * (bHasLeader ? Row + 1 : Row - 0.5f * (Rows - 1));
			Slot.Y = Lateral * ((Rank % Columns) - 0.5f * (Width - 1));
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

// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "WSFBattleResult.h"
#include "WSFCampaignBattleInternal.h"

/**
 * @file WSFCampaignBattle.cpp
 * @brief 只读取结算快照，先校验双方人数，再回写成长、撤退和本时段剩余行军。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaignBridge
{
	static const FWSFSquadBattleOutcome* GetOutcome(const FWSFBattleResult& Result, const FWSFCampaignArmy& Army)
	{
		const auto Id = SquadId(Army.Id);
		const auto* Outcome = Result.SquadOutcomes.FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
		if (!Outcome || Outcome->SurvivingCount < 0 || Outcome->KilledCount < 0 || Outcome->CapturedCount < 0
			|| static_cast<int64>(Outcome->SurvivingCount) + Outcome->KilledCount + Outcome->CapturedCount != Army.Soldiers)
		{
			return nullptr;
		}
		return Outcome;
	}
}

void FWSFCampaignSimulation::Retreat(FWSFCampaignArmy& Army)
{
	// 优先退回出发点，其次取最近的安全己方据点。同距离按据点句柄裁决。
	const FVector2f Position = GetMapPosition(Army);
	float Best = MAX_flt;
	FWSFSettlementId Safe;
	for (const auto& City : State.Cities)
	{
		const auto* Node = State.Graph.FindNode(City.Id.ToGraphNodeId());
		if (Node->OwnerGroupId != Army.Faction.Value || State.Armies.ContainsByPredicate([&](const auto& Other)
			{
				return Other.Soldiers > 0 && Other.Faction != Army.Faction && Other.EdgeId == INDEX_NONE && Other.Station == City.Id;
			}))
		{
			continue;
		}
		const auto Home = Army.ArrivalFrom.IsValid() ? Army.ArrivalFrom : Army.Station;
		const float Distance = City.Id == Home ? -1.0f : FVector2f::DistSquared(Node->MapPos2D, Position);
		if (Distance < Best)
		{
			Best = Distance;
			Safe = City.Id;
		}
	}
	if (Safe.IsValid())
	{
		Army.Station = Safe;
	}
	else
	{
		Army.Soldiers = 0;
	}
	Army.EdgeId = INDEX_NONE;
	Army.Progress = 0;
	Army.Next.Invalidate();
	Army.ArrivalFrom.Invalidate();
	Army.Destination.Invalidate();
}

bool FWSFCampaignSimulation::ResolveBattle(int64 Serial, const FWSFBattleResult& Result, const FWSFCityBattleChanges* Changes)
{
	if (!HasEncounter() || Serial != State.Encounter.Serial || Result.EndReason == EWSFBattleEndReason::None
		|| Result.SquadOutcomes.Num() != 2)
	{
		return false;
	}
	auto& Left = *State.Armies.FindByPredicate([this](const auto& Army) { return Army.Id == State.Encounter.Left; });
	auto& Right = *State.Armies.FindByPredicate([this](const auto& Army) { return Army.Id == State.Encounter.Right; });
	const auto* LeftOutcome = WSFCampaignBridge::GetOutcome(Result, Left);
	const auto* RightOutcome = WSFCampaignBridge::GetOutcome(Result, Right);
	const auto Winner = Result.WinnerFactionId;
	if (!LeftOutcome || !RightOutcome)
	{
		return false;
	}
	if (Winner.IsValid() && Winner != Left.Faction && Winner != Right.Faction)
	{
		return false;
	}

	if (Changes)
	{
		auto* Site = State.Cities.FindByPredicate([&](const auto& Item) { return Item.Id == Changes->City; });
		if (!Site || !Site->Ground.IsBound() || Changes->Layout != Site->Ground.Layout
			|| Left.EdgeId != INDEX_NONE || Right.EdgeId != INDEX_NONE || Left.Station != Site->Id || Right.Station != Site->Id)
		{
			return false;
		}
		// 先合并到局部集合。稳定标识只追加，重复报告不会把树种回去。
		if (!Changes->Removed.IsEmpty())
		{
			TSet<uint64> Unique;
			Unique.Append(Site->Ground.Removed);
			Unique.Append(Changes->Removed);
			Site->Ground.Removed = Unique.Array();
			Site->Ground.Removed.Sort();
		}
	}

	// 人数和胜方都经校验后才提交。续行不能重复领粮或推进生产，据点平局由下方的留守规则处理。
	Left.Soldiers = LeftOutcome->SurvivingCount;
	Right.Soldiers = RightOutcome->SurvivingCount;
	// 战后成长以战略配表为准。经验池可一次跨越多级，使用宽整数避免累计溢出。
	for (auto* Army : { &Left, &Right })
	{
		for (auto& Hero : Army->Heroes)
		{
			int64 Experience = static_cast<int64>(Hero.Experience) + State.BattleExperience;
			if (State.ExperiencePerLevel > 0 && State.BattleExperience > 0)
			{
				Hero.Level = static_cast<int32>(FMath::Min<int64>(MAX_int32, Hero.Level + Experience / State.ExperiencePerLevel));
				Experience %= State.ExperiencePerLevel;
			}
			Hero.Experience = static_cast<int32>(FMath::Min<int64>(MAX_int32, Experience));
		}
	}

	// 据点平局由原控制方留守，避免结果依赖左右两侧的处理顺序。
	const int32 Defender = !Winner.IsValid() && Left.EdgeId == INDEX_NONE
		? State.Graph.FindNode(Left.Station.ToGraphNodeId())->OwnerGroupId : INDEX_NONE;
	if ((Winner != Left.Faction && Defender != Left.Faction.Value) || Left.Soldiers == 0)
	{
		Retreat(Left);
	}
	if ((Winner != Right.Faction && Defender != Right.Faction.Value) || Right.Soldiers == 0)
	{
		Retreat(Right);
	}
	State.Encounter.Left.Invalidate();
	State.Encounter.Right.Invalidate();
	ContinuePhase();
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

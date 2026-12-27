// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "WSFBattleContracts.h"

/**
 * @file WSFCampaignBattle.cpp
 * @brief 战略遇敌、战术开局与战报回写。战斗层不持有战略对象地址。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaignBridge
{
	static FWSFSquadId SquadId(const FWSFCampaignArmy& Army)
	{
		return FWSFSquadId(Army.Id.Value, Army.Id.Generation);
	}

	static const FWSFSquadBattleOutcome* GetOutcome(const FWSFBattleResult& Result, const FWSFCampaignArmy& Army)
	{
		const auto Id = SquadId(Army);
		const auto* Outcome = Result.SquadOutcomes.FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
		if (!Outcome || Outcome->SurvivingCount < 0 || Outcome->KilledCount < 0 || Outcome->CapturedCount < 0
			|| static_cast<int64>(Outcome->SurvivingCount) + Outcome->KilledCount + Outcome->CapturedCount != Army.Soldiers)
		{
			return nullptr;
		}
		return Outcome;
	}
}

bool FWSFCampaignSimulation::PrepareBattle(FWSFBattleInitContext& Context) const
{
	if (!HasEncounter())
	{
		return false;
	}
	const auto& Left = *FindArmy(State.Encounter.Left);
	const auto& Right = *FindArmy(State.Encounter.Right);
	Context.LeftSideFactionId = Left.Faction;
	Context.RightSideFactionId = Right.Faction;
	Context.CampaignTick = State.Clock.TotalElapsedPhases;
	Context.Environment.FixedTimeOfDayNormalized = State.Clock.GetNormalizedTimeOfDay();
	Context.RandomSeed = static_cast<int32>(static_cast<uint32>(State.Seed) ^ static_cast<uint32>(State.Encounter.Serial));
	Context.ParticipatingHeroes = Left.Heroes;
	Context.ParticipatingHeroes.Append(Right.Heroes);
	Context.ParticipatingSquads.Reset(2);
	Context.ParticipatingSquads.Add({ WSFCampaignBridge::SquadId(Left), Left.Faction, Left.TroopRow,
		Left.Soldiers, FVector2f(-600, 0), 0.0f });
	Context.ParticipatingSquads.Add({ WSFCampaignBridge::SquadId(Right), Right.Faction, Right.TroopRow,
		Right.Soldiers, FVector2f(600, 0), 180.0f });
	return true;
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
		const float Distance = City.Id == Army.Station ? -1.0f : FVector2f::DistSquared(Node->MapPos2D, Position);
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
	Army.Destination.Invalidate();
}

bool FWSFCampaignSimulation::ResolveBattle(int64 Serial, const FWSFBattleResult& Result)
{
	if (!HasEncounter() || Serial != State.Encounter.Serial || Result.EndReason == EWSFBattleEndReason::None
		|| Result.SquadOutcomes.Num() != 2)
	{
		return false;
	}
	auto& Left = *State.Armies.FindByPredicate([this](const auto& Army) { return Army.Id == State.Encounter.Left; });
	auto& Right = *State.Armies.FindByPredicate([this](const auto& Army) { return Army.Id == State.Encounter.Right; });
	const auto* L = WSFCampaignBridge::GetOutcome(Result, Left);
	const auto* R = WSFCampaignBridge::GetOutcome(Result, Right);
	const auto Winner = Result.WinnerFactionId;
	if (!L || !R || (Winner.IsValid() && Winner != Left.Faction && Winner != Right.Faction))
	{
		return false;
	}

	// 校验完成后统一提交。胜方保留行军目标，平局时双方撤回；失败不能重复领粮或推进生产。
	Left.Soldiers = L->SurvivingCount;
	Right.Soldiers = R->SurvivingCount;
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

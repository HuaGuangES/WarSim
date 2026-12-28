// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "WSFBattleContracts.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFCampaignBattleInternal.h"

/** 将冻结的战略遭遇写入开局快照。只覆盖战略提供的字段，保留宿主预设的天气、规则与技能。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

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
	Context.ParticipatingSquads.Add({ WSFCampaignBridge::SquadId(Left.Id), Left.Faction, Left.TroopRow,
		Left.Soldiers, FVector2f(-600, 0), 0.0f });
	Context.ParticipatingSquads.Add({ WSFCampaignBridge::SquadId(Right.Id), Right.Faction, Right.TroopRow,
		Right.Soldiers, FVector2f(600, 0), 180.0f });
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

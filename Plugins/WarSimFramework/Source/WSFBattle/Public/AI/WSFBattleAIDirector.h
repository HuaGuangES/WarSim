// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"

class FWSFBattleSimulation;

/**
 * Pluggable tactical commander AI interface for non-player battle factions.
 * Decouples AI personality (e.g. Aggressive Charger, Defensive Phalanx, Fire-Stratagem Opportunist)
 * from the core 30Hz physics & combat simulation loop.
 */
class WSFBATTLE_API IWSFBattleAIDirector
{
public:
	virtual ~IWSFBattleAIDirector() = default;

	/** Evaluates battlefield state on a fixed simulation tick and issues macro commands or hero skills for ControlledFaction. */
	virtual void EvaluateAndIssueOrders(
		FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		float FixedDt) = 0;
};

/**
 * Default balanced historical-romance tactical AI director for opponent armies.
 */
class WSFBATTLE_API FWSFDefaultBattleAIDirector final : public IWSFBattleAIDirector
{
public:
	/** Minimum elapsed combat time before opponent heroes unleash high-impact active skills. */
	float InitialSkillWarmupSeconds = 12.0f;

	/** Minimum spacing between consecutive AI hero skill casts on the same side. */
	float MinSecondsBetweenAISkills = 8.0f;

	virtual void EvaluateAndIssueOrders(
		FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		float FixedDt) override;

private:
	float TimeSinceLastAISkill = 999.0f;
};

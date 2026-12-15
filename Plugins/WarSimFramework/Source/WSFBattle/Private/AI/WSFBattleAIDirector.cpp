// Copyright WarSim Team. All Rights Reserved.

#include "AI/WSFBattleAIDirector.h"
#include "Determinism/WSFFloatDeterminism.h"

#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


namespace WSFBattleAIInternal
{
	/** Computes minimum frontline distance squared and count of non-routing combat squads for ControlledFaction. */
	static void GatherFrontlineMetrics(
		const FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		FWSFFactionId OpposingFaction,
		int32& OutControlledActiveSquads,
		float& OutMinFrontlineDistSq)
	{
		OutControlledActiveSquads = 0;
		OutMinFrontlineDistSq = MAX_FLT;

		const TArray<FWSFSquadRuntime>& AllSquads = Simulation.GetSquads();
		for (const FWSFSquadRuntime& OwnSquad : AllSquads)
		{
			if (OwnSquad.FactionId != ControlledFaction || OwnSquad.AliveCount <= 0 || OwnSquad.bIsRouting)
			{
				continue;
			}

			++OutControlledActiveSquads;
			for (const FWSFSquadRuntime& EnemySquad : AllSquads)
			{
				if (EnemySquad.FactionId == OpposingFaction && EnemySquad.AliveCount > 0)
				{
					const float DistSq = FVector2f::DistSquared(OwnSquad.AnchorPos2D, EnemySquad.AnchorPos2D);
					OutMinFrontlineDistSq = FMath::Min(OutMinFrontlineDistSq, DistSq);
				}
			}
		}
	}

	/** Selects the desired macro drum command based on relative troop strength, battle elapsed time, and frontline distance. */
	static EWSFMacroCommandType ChooseDesiredMacroCommand(
		EWSFMacroCommandType CurrentCommand,
		float ElapsedCombatSeconds,
		int32 OwnAliveSoldiers,
		int32 EnemyAliveSoldiers,
		int32 OwnActiveSquads,
		float FrontlineDist)
	{
		if (ElapsedCombatSeconds < 14.0f
			&& OwnAliveSoldiers < FMath::RoundToInt(static_cast<float>(EnemyAliveSoldiers) * 0.82f)
			&& FrontlineDist > 420.0f)
		{
			return EWSFMacroCommandType::HoldAndBrace;
		}

		if (FrontlineDist < 550.0f
			&& OwnAliveSoldiers >= FMath::RoundToInt(static_cast<float>(EnemyAliveSoldiers) * 0.65f))
		{
			return EWSFMacroCommandType::AllOutCharge;
		}

		if (OwnActiveSquads >= 3
			&& FrontlineDist >= 550.0f
			&& FrontlineDist < 1350.0f
			&& ElapsedCombatSeconds > 8.0f)
		{
			return EWSFMacroCommandType::FlankManeuver;
		}

		if (FrontlineDist >= 550.0f
			&& CurrentCommand == EWSFMacroCommandType::HoldAndBrace
			&& ElapsedCombatSeconds >= 14.0f)
		{
			return EWSFMacroCommandType::AdvanceAndEngage;
		}

		return CurrentCommand;
	}

	/** 优先选择施法范围内人数最多的已暴露军团，无合格军团时才考虑敌方武将。 */
	static bool FindSkillTarget(
		const FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		FVector2f HeroPos,
		bool bInfiniteRange,
		float CastRangeSq,
		FVector2f& OutBestClusterPos)
	{
		OutBestClusterPos = HeroPos;
		int32 BestClusterWeight = 0;

		for (const FWSFSquadRuntime& EnemySquad : Simulation.GetSquads())
		{
			if (EnemySquad.FactionId == ControlledFaction
				|| EnemySquad.AliveCount < 12
				|| !EnemySquad.bVisibleToEnemy)
			{
				continue;
			}

			if (bInfiniteRange || FVector2f::DistSquared(HeroPos, EnemySquad.AnchorPos2D) <= CastRangeSq)
			{
				if (EnemySquad.AliveCount > BestClusterWeight)
				{
					BestClusterWeight = EnemySquad.AliveCount;
					OutBestClusterPos = EnemySquad.AnchorPos2D;
				}
			}
		}

		// 军团目标须达到人数门槛。残局武将独立判断，不将武将折算为虚构的士兵人数。
		if (BestClusterWeight == 0)
		{
			const FWSFUnitSoA& Units = Simulation.GetUnits();
			for (const FWSFHeroBattleRuntime& EnemyHero : Simulation.GetHeroes())
			{
				if (EnemyHero.FactionId != ControlledFaction
					&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
					&& Units.bAlive[EnemyHero.UnitSoAIndex])
				{
					const FVector2f EnemyHeroPos = Units.Pos2D[EnemyHero.UnitSoAIndex];
					if ((bInfiniteRange || FVector2f::DistSquared(HeroPos, EnemyHeroPos) <= CastRangeSq)
						&& Simulation.IsPositionVisibleToFaction(EnemyHeroPos, ControlledFaction))
					{
						OutBestClusterPos = EnemyHeroPos;
						return true;
					}
				}
			}
		}

		return BestClusterWeight > 0;
	}
}

void FWSFDefaultBattleAIDirector::EvaluateAndIssueOrders(
	FWSFBattleSimulation& Simulation,
	FWSFFactionId ControlledFaction,
	float FixedDt)
{
	if (FixedDt <= 0.0f
		|| Simulation.GetPhase() != EWSFBattlePhase::CombatActive
		|| !ControlledFaction.IsValid())
	{
		return;
	}

	const float ElapsedCombatSeconds = Simulation.GetElapsedCombatSeconds();
	if (ElapsedCombatSeconds <= FixedDt * 1.5f)
	{
		// Reset inter-skill pacing timer on fresh combat start
		TimeSinceLastAISkill = 999.0f;
	}
	else
	{
		TimeSinceLastAISkill += FixedDt;
	}

	const FWSFFactionId OpposingFaction = (ControlledFaction == Simulation.GetRightFactionId())
		? Simulation.GetLeftFactionId()
		: Simulation.GetRightFactionId();

	// 1. Macro Drum Command Decision (when faction command drum cooldown is ready)
	int32 OwnActiveSquads = 0;
	float MinFrontlineDistSq = MAX_FLT;
	WSFBattleAIInternal::GatherFrontlineMetrics(
		Simulation,
		ControlledFaction,
		OpposingFaction,
		OwnActiveSquads,
		MinFrontlineDistSq);

	if (Simulation.GetFactionCommandCooldown(ControlledFaction) <= 0.0f
		&& OwnActiveSquads > 0
		&& MinFrontlineDistSq < MAX_FLT)
	{
		const int32 OwnAlive = Simulation.GetTotalAliveSoldiers(ControlledFaction);
		const int32 EnemyAlive = Simulation.GetTotalAliveSoldiers(OpposingFaction);
		const float FrontlineDist = FMath::Sqrt(MinFrontlineDistSq);
		const EWSFMacroCommandType CurrentCmd = Simulation.GetFactionMacroCommand(ControlledFaction);

		const EWSFMacroCommandType DesiredCmd = WSFBattleAIInternal::ChooseDesiredMacroCommand(
			CurrentCmd,
			ElapsedCombatSeconds,
			OwnAlive,
			EnemyAlive,
			OwnActiveSquads,
			FrontlineDist);

		if (DesiredCmd != CurrentCmd)
		{
			Simulation.IssueMacroCommand(ControlledFaction, DesiredCmd, false);
		}
	}

	// 2. Opportunistic Hero Active Skill Casting (respecting InitialSkillWarmupSeconds & MinSecondsBetweenAISkills)
	if (ElapsedCombatSeconds < InitialSkillWarmupSeconds
		|| TimeSinceLastAISkill < MinSecondsBetweenAISkills
		|| !Simulation.GetActiveSkills().IsEmpty())
	{
		return;
	}

	const FWSFUnitSoA& Units = Simulation.GetUnits();
	for (const FWSFHeroBattleRuntime& Hero : Simulation.GetHeroes())
	{
		if (Hero.FactionId != ControlledFaction
			|| !Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
			|| !Units.bAlive[Hero.UnitSoAIndex])
		{
			continue;
		}

		const FVector2f HeroPos = Units.Pos2D[Hero.UnitSoAIndex];
		for (int32 SlotIdx = 0; SlotIdx < Hero.Skills.Num(); ++SlotIdx)
		{
			const UWSFSkillDataAsset* Skill = Hero.Skills[SlotIdx];
			if (Skill == nullptr || !Simulation.CanCastHeroSkill(Hero.HeroId, SlotIdx, nullptr))
			{
				continue;
			}

			const float EffectiveCastRange = (Skill->CastRange > 10.0f) ? Skill->CastRange : 320.0f;
			const float CastRangeSq = EffectiveCastRange * EffectiveCastRange;

			FVector2f BestClusterPos = HeroPos;
			const bool bFoundTarget = WSFBattleAIInternal::FindSkillTarget(
				Simulation,
				ControlledFaction,
				HeroPos,
				Skill->bInfiniteCastRange,
				CastRangeSq,
				BestClusterPos);

			if (bFoundTarget)
			{
				if (Simulation.TryCastHeroSkill(Hero.HeroId, SlotIdx, BestClusterPos, nullptr))
				{
					TimeSinceLastAISkill = 0.0f;
					return;
				}
			}
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

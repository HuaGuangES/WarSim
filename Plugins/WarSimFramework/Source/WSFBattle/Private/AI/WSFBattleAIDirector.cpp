// Copyright WarSim Team. All Rights Reserved.

#include "AI/WSFBattleAIDirector.h"

#include "Determinism/WSFFloatDeterminism.h"

#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Skills/WSFSkillDataAsset.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleAIInternal
{
	/** 前线距离和敌方兵力共用军团可见性快照。无接触时保持当前指令。 */
	static void GatherFrontlineMetrics(
		const FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		FWSFFactionId OpposingFaction,
		int32& OutControlledActiveSquads,
		int32& OutControlledFighters,
		int32& OutVisibleEnemies,
		float& OutMinFrontlineDistSq)
	{
		OutControlledActiveSquads = 0;
		OutControlledFighters = 0;
		OutVisibleEnemies = 0;
		OutMinFrontlineDistSq = MAX_FLT;

		const TArray<FWSFSquadRuntime>& AllSquads = Simulation.GetSquads();
		// 先独立汇总，避免同一敌队被多个己方观察者重复计数。
		for (const FWSFSquadRuntime& Enemy : AllSquads)
		{
			if (Enemy.FactionId == OpposingFaction && Enemy.bVisibleToEnemy && !Enemy.bIsRouting)
			{
				OutVisibleEnemies += Enemy.AliveCount;
			}
		}
		if (OutVisibleEnemies == 0)
		{
			return;
		}
		for (const FWSFSquadRuntime& OwnSquad : AllSquads)
		{
			if (OwnSquad.FactionId != ControlledFaction || OwnSquad.AliveCount <= 0 || OwnSquad.bIsRouting)
			{
				continue;
			}

			++OutControlledActiveSquads;
			OutControlledFighters += OwnSquad.AliveCount;
			for (const FWSFSquadRuntime& EnemySquad : AllSquads)
			{
				if (EnemySquad.FactionId == OpposingFaction && EnemySquad.AliveCount > 0
					&& EnemySquad.bVisibleToEnemy && !EnemySquad.bIsRouting)
				{
					const float DistSq = FVector2f::DistSquared(OwnSquad.AnchorPos2D, EnemySquad.AnchorPos2D);
					OutMinFrontlineDistSq = FMath::Min(OutMinFrontlineDistSq, DistSq);
				}
			}
		}
	}

	/** 根据可见兵力对比、交战时间和前线距离选择全军指令。 */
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

		// 迂回要求有中军和两翼。战线拉开或一翼崩溃后，旧指令不能继续把残部带向场边。
		if (CurrentCommand == EWSFMacroCommandType::FlankManeuver)
		{
			return EWSFMacroCommandType::AdvanceAndEngage;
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
		const UWSFSkillDataAsset& Skill,
		float FacingRad,
		FVector2f& OutBestClusterPos)
	{
		OutBestClusterPos = HeroPos;
		int32 BestClusterWeight = 0;

		// 有限距离按执行器实际允许的落点选敌。零射程技能固定在自身，须按当前朝向验证判定区。
		const auto CanReach = [&Skill, HeroPos, FacingRad](FVector2f Target)
		{
			if (Skill.bInfiniteCastRange)
			{
				return true;
			}
			if (Skill.CastRange > KINDA_SMALL_NUMBER)
			{
				return FVector2f::DistSquared(HeroPos, Target) <= FMath::Square(Skill.CastRange);
			}

			float SinFacing = 0.0f;
			float CosFacing = 1.0f;
			WSFFloatMath::SinCosRad(FacingRad, SinFacing, CosFacing);
			const FVector2f Forward(CosFacing, SinFacing);
			for (const FWSFSkillHitboxTrackKey& Key : Skill.HitboxTrack)
			{
				if (Key.TimeSeconds < 0.0f || Key.TimeSeconds > Skill.TotalDuration)
				{
					continue;
				}
				const FVector2f Center = HeroPos + WSFBattleSimInternal::RotateVector2D(Key.LocalOffset2D, CosFacing, SinFacing);
				if (WSFBattleSimInternal::IsPointInSkillShape25D(Target, Center, Forward, Key.Shape, Key.BoxExtentsOrRadiusAngle))
				{
					return true;
				}
			}
			return false;
		};

		for (const FWSFSquadRuntime& EnemySquad : Simulation.GetSquads())
		{
			if (EnemySquad.FactionId == ControlledFaction
				|| EnemySquad.AliveCount < 12
				|| !EnemySquad.bVisibleToEnemy)
			{
				continue;
			}

			if (CanReach(EnemySquad.AnchorPos2D))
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
					if (CanReach(EnemyHeroPos)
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
		// 开战时清空上一场的施法间隔。
		TimeSinceLastAISkill = 999.0f;
	}
	else
	{
		TimeSinceLastAISkill += FixedDt;
	}

	// 军令冷却期间跳过军团两两距离计算，施法计时和选敌照常进行。
	if (Simulation.GetFactionCommandCooldown(ControlledFaction) <= 0.0f)
	{
		const FWSFFactionId OpposingFaction = (ControlledFaction == Simulation.GetRightFactionId())
			? Simulation.GetLeftFactionId()
			: Simulation.GetRightFactionId();

		int32 OwnActiveSquads = 0;
		int32 OwnAlive = 0;
		int32 VisibleEnemies = 0;
		float MinFrontlineDistSq = MAX_FLT;
		WSFBattleAIInternal::GatherFrontlineMetrics(
			Simulation,
			ControlledFaction,
			OpposingFaction,
			OwnActiveSquads,
			OwnAlive,
			VisibleEnemies,
			MinFrontlineDistSq);

		if (OwnActiveSquads > 0 && MinFrontlineDistSq < MAX_FLT)
		{
			const float FrontlineDist = FMath::Sqrt(MinFrontlineDistSq);
			const EWSFMacroCommandType CurrentCmd = Simulation.GetFactionMacroCommand(ControlledFaction);

			const EWSFMacroCommandType DesiredCmd = WSFBattleAIInternal::ChooseDesiredMacroCommand(
				CurrentCmd,
				ElapsedCombatSeconds,
				OwnAlive,
				VisibleEnemies,
				OwnActiveSquads,
				FrontlineDist);

			if (DesiredCmd != CurrentCmd)
			{
				Simulation.IssueMacroCommand(ControlledFaction, DesiredCmd, false);
			}
		}
	}

	// 施法节奏仅约束本方，敌方持续技能不能占用本方的施放机会。
	if (ElapsedCombatSeconds < InitialSkillWarmupSeconds
		|| TimeSinceLastAISkill < MinSecondsBetweenAISkills
		|| Simulation.GetActiveSkills().ContainsByPredicate([ControlledFaction](const FWSFActiveSkillExecution& Exec)
		{
			return !Exec.bFinished && Exec.CasterFactionId == ControlledFaction;
		}))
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

			FVector2f BestClusterPos = HeroPos;
			const bool bFoundTarget = WSFBattleAIInternal::FindSkillTarget(
				Simulation,
				ControlledFaction,
				HeroPos,
				*Skill,
				Units.FacingRad[Hero.UnitSoAIndex],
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

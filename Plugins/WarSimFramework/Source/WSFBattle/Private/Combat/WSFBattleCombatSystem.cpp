// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


void FWSFBattleSimulation::StepUnitCombatAndProjectiles(float FixedDt)
{
	const float HighGroundRangePerCliff = ActiveRuleConfig ? ActiveRuleConfig->HighGroundRangeBonusPerCliff : 0.15f;
	const float HighGroundDmgPerCliff = ActiveRuleConfig ? ActiveRuleConfig->HighGroundDamageBonusPerCliff : 0.12f;
	const float LowToHighAccPenalty = ActiveRuleConfig ? ActiveRuleConfig->LowToHighAccuracyPenalty : 0.25f;
	const float FlankShockMult = ActiveRuleConfig ? ActiveRuleConfig->FlankMoraleShockMultiplier : 1.5f;
	const float RearShockMult = ActiveRuleConfig ? ActiveRuleConfig->RearMoraleShockMultiplier : 2.2f;
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;
	const float SurroundStaggerMax = ActiveRuleConfig ? ActiveRuleConfig->SurroundStaggerVulnerabilityMax : 1.75f;
	const float DownwindArcBonus = ActiveRuleConfig ? ActiveRuleConfig->DownwindArcRangeBonus : 0.15f;

	const bool bNightBattle = Environment.IsNightBattle();
	const FVector2f WindVector = Environment.GetWindVector();
	const FVector2f WindDirNorm = (Environment.WindStrength > KINDA_SMALL_NUMBER && !Environment.WindDirection.IsNearlyZero())
		? Environment.WindDirection.GetSafeNormal()
		: FVector2f::ZeroVector;

	auto GrantCombatRage = [this](FWSFFactionId SideFaction, float RageAmount)
	{
		if (RageAmount <= 0.0f)
		{
			return;
		}
		for (FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == SideFaction
				&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
				&& Units.bAlive[Hero.UnitSoAIndex])
			{
				Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageAmount);
			}
		}
	};

	auto ApplyCombatDamageToUnit = [this, FlankShockMult, RearShockMult, HeroFallenShock, SurroundStaggerMax, &GrantCombatRage](
		int32 AttackerIdx,
		FWSFFactionId AttackerFaction,
		FVector2f AttackSourcePos,
		int32 TargetIdx,
		float RawDamage,
		bool bIsRangedHit)
	{
		if (!Units.bAlive[TargetIdx] || RawDamage <= 0.0f)
		{
			return;
		}

		float DefenseMult = 1.0f;
		const FIntPoint TargetCellCoord = BattleField.WorldToCell(Units.Pos2D[TargetIdx]);
		if (!bIsRangedHit && BattleField.IsValidCell(TargetCellCoord))
		{
			const FWSFBattleCell& TargetCell = BattleField.GetCell(TargetCellCoord);
			if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex) && TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
			{
				DefenseMult = FMath::Max(0.25f, TerrainPalette[TargetCell.TerrainPaletteIndex]->MeleeDefenseMultiplier);
			}
		}

		// Directional flank / rear check
		float DirectionalDmgMult = 1.0f;
		float MoraleShockMult = 1.0f;
		const FVector2f AttackDir = (Units.Pos2D[TargetIdx] - AttackSourcePos).GetSafeNormal();
		if (!AttackDir.IsNearlyZero())
		{
			const int32 TargetSq = Units.SquadIndex[TargetIdx];
			const float RefFacing = Squads.IsValidIndex(TargetSq) ? Squads[TargetSq].FacingRad : Units.FacingRad[TargetIdx];
			const FVector2f TargetFacingVec(WSFFloatMath::CosRad(RefFacing), WSFFloatMath::SinRad(RefFacing));
			const float DirDot = FVector2f::DotProduct(AttackDir, TargetFacingVec);
			if (DirDot > 0.65f)
			{
				// True Rear strike (> ~130 deg behind facing)
				DirectionalDmgMult = 1.25f;
				MoraleShockMult = RearShockMult;
			}
			else if (DirDot > 0.25f)
			{
				// True Flank strike (> ~104 deg off frontal arc)
				DirectionalDmgMult = 1.12f;
				MoraleShockMult = FlankShockMult;
			}
		}

		// Hero surround stagger/pressure vulnerability
		if (Units.bIsHero[TargetIdx] != 0 && Heroes.IsValidIndex(Units.HeroRuntimeIndex[TargetIdx]))
		{
			const FWSFHeroBattleRuntime& TargetHero = Heroes[Units.HeroRuntimeIndex[TargetIdx]];
			if (TargetHero.SurroundingEnemyCount >= TargetHero.SurroundPenaltyThreshold)
			{
				const float EncircleAlpha = FMath::Clamp(
					static_cast<float>(TargetHero.SurroundingEnemyCount - TargetHero.SurroundPenaltyThreshold + 2) / 10.0f,
					0.0f,
					1.0f);
				const float VulnMult = FMath::Lerp(1.1f, SurroundStaggerMax, EncircleAlpha);
				DirectionalDmgMult *= FMath::Lerp(1.0f, VulnMult, 0.45f);
				if (!bIsRangedHit && Units.StaggerTimer[TargetIdx] <= 0.0f && RandomStream.NextFloat01() < (0.14f * VulnMult))
				{
					Units.StaggerTimer[TargetIdx] = 0.22f;
				}
			}
		}

		const float EffectiveArmor = FMath::Max(0.0f, Units.Armor[TargetIdx] * DefenseMult);
		const float ArmorMitigation = 100.0f / (100.0f + EffectiveArmor * 2.0f);
		const float FinalDamage = RawDamage * DirectionalDmgMult * ArmorMitigation;

		Units.Health[TargetIdx] -= FinalDamage;
		Units.HitFlashTimer[TargetIdx] = 0.15f;

		const float AttackerRageGain = (AttackerIdx != INDEX_NONE && Units.bIsHero[AttackerIdx] != 0)
			? (FinalDamage * 0.06f + 1.5f)
			: (FinalDamage * 0.022f);
		const float VictimRageGain = (Units.bIsHero[TargetIdx] != 0)
			? (FinalDamage * 0.08f + 1.2f)
			: (FinalDamage * 0.025f);

		GrantCombatRage(AttackerFaction, AttackerRageGain);
		GrantCombatRage(Units.FactionId[TargetIdx], VictimRageGain);

		const int32 TargetSqIdx = Units.SquadIndex[TargetIdx];
		if (!bIsRangedHit && Squads.IsValidIndex(TargetSqIdx) && MoraleShockMult > 1.05f)
		{
			const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[TargetSqIdx].InitialCount));
			Squads[TargetSqIdx].CurrentMorale = FMath::Max(0.0f, Squads[TargetSqIdx].CurrentMorale - 5.5f * MoraleShockMult * InvInitialSize);
		}

		if (Units.Health[TargetIdx] <= 0.0f)
		{
			Units.Health[TargetIdx] = 0.0f;
			Units.bAlive[TargetIdx] = 0;
			Units.Vel2D[TargetIdx] = FVector2f::ZeroVector;
			Units.AnimState[TargetIdx] = EWSFUnitAnimState::Dead;
			Units.LastTargetUnitIndex[TargetIdx] = INDEX_NONE;

			if (AttackerIdx != INDEX_NONE)
			{
				const int32 AttackerSqIdx = Units.SquadIndex[AttackerIdx];
				if (Squads.IsValidIndex(AttackerSqIdx))
				{
					Squads[AttackerSqIdx].KillCount += 1;
				}
			}

			if (Squads.IsValidIndex(TargetSqIdx))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[TargetSqIdx].InitialCount));
				Squads[TargetSqIdx].AliveCount = FMath::Max(0, Squads[TargetSqIdx].AliveCount - 1);
				Squads[TargetSqIdx].CurrentMorale = FMath::Max(0.0f, Squads[TargetSqIdx].CurrentMorale - 58.0f * MoraleShockMult * InvInitialSize);
			}
			else if (Units.bIsHero[TargetIdx] != 0)
			{
				const FWSFFactionId FallenFaction = Units.FactionId[TargetIdx];
				for (FWSFSquadRuntime& AlliedSquad : Squads)
				{
					if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
					{
						AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
					}
				}
			}
		}
	};

	// 夜间先检查视距和照明。即使目标已被照亮，昼夜均不能隔着浓烟锁定或维持锁定。
	auto CanSeeRangedTarget = [this, bNightBattle](int32 AttackerIdx, int32 TargetIdx, float DistSq)
	{
		const FVector2f Target = Units.Pos2D[TargetIdx];
		if (bNightBattle && !IsWorldPosIlluminated(Target))
		{
			const float Vision = GetNightVisionRadius(Squads[Units.SquadIndex[AttackerIdx]]);
			if (DistSq > FMath::Square(Vision))
			{
				return false;
			}
		}
		return !FWSFWeatherSystem::IsSightBlockedBySmoke(
			BattleField, EnvironmentSimulator.GetElementCells(), Units.Pos2D[AttackerIdx], Target);
	};

	// 1. Melee strikes, Ranged projectile launches & F4 live target tracking
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
			continue;
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		if (Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bIsRouting)
		{
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
			continue;
		}

		const FVector2f AttackerPos = Units.Pos2D[UnitIdx];
		const FIntPoint AttackerCellCoord = BattleField.WorldToCell(AttackerPos);
		const FWSFBattleCell AttackerCell = BattleField.IsValidCell(AttackerCellCoord)
			? BattleField.GetCell(AttackerCellCoord)
			: FWSFBattleCell();

		const EWSFProjectileTrajectory Trajectory = (Units.bIsHero[UnitIdx] == 0 && Squads.IsValidIndex(SqIdx))
			? Squads[SqIdx].TrajectoryType
			: EWSFProjectileTrajectory::None;

		// While cycling AttackCooldown / StaggerTimer, keep LastTargetUnitIndex valid only if still alive and in range
		if (Units.StaggerTimer[UnitIdx] > 0.0f || Units.AttackCooldown[UnitIdx] > 0.0f)
		{
			const int32 TrackedTarget = Units.LastTargetUnitIndex[UnitIdx];
			if (TrackedTarget != INDEX_NONE)
			{
				if (!Units.bAlive.IsValidIndex(TrackedTarget) || !Units.bAlive[TrackedTarget])
				{
					Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
				}
				else
				{
					const float MaxPotentialElevTiers = FMath::Clamp(AttackerCell.BaseHeight / WSFBattleSimInternal::HighGroundElevationUnitCm, 0.0f, 3.0f);
					const float MaxKeepRange = (Trajectory == EWSFProjectileTrajectory::None)
						? (Units.AttackRange[UnitIdx] + Units.Radius[UnitIdx] + Units.Radius[TrackedTarget] + 40.0f)
						: (Units.AttackRange[UnitIdx] * (1.0f + MaxPotentialElevTiers * HighGroundRangePerCliff) * (1.0f + Environment.WindStrength * DownwindArcBonus) + 40.0f);
					const float TrackedDistSq = FVector2f::DistSquared(AttackerPos, Units.Pos2D[TrackedTarget]);
					if (TrackedDistSq > FMath::Square(MaxKeepRange)
						|| (Trajectory != EWSFProjectileTrajectory::None && !CanSeeRangedTarget(UnitIdx, TrackedTarget, TrackedDistSq)))
					{
						Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
					}
				}
			}
			continue;
		}

		const FWSFFactionId AttackerFaction = Units.FactionId[UnitIdx];

		if (Trajectory == EWSFProjectileTrajectory::None)
		{
			// --- Melee Combat ---
			const float BaseReach = Units.AttackRange[UnitIdx];
			const float QueryReach = BaseReach + Units.Radius[UnitIdx];

			QueryNeighborScratch.Reset();
			SpatialHash.QueryOverlappingDiscs(AttackerPos, QueryReach, Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitIdx);

			int32 PrimaryTarget = INDEX_NONE;
			float PrimaryDistSq = MAX_FLT;

			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					continue;
				}

				const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
				const float DistSq = FVector2f::DistSquared(AttackerPos, Units.Pos2D[CandidateIdx]);
				if (DistSq > (MaxStrikeDist * MaxStrikeDist)
					|| !ObstacleField.CanInteractLocally(BattleField, AttackerPos, Units.Pos2D[CandidateIdx]))
				{
					continue;
				}

				const FIntPoint TargetCellCoord = BattleField.WorldToCell(Units.Pos2D[CandidateIdx]);
				if (BattleField.IsValidCell(TargetCellCoord))
				{
					const FWSFBattleCell& TargetCell = BattleField.GetCell(TargetCellCoord);
					if (FMath::Abs(AttackerCell.BaseHeight - TargetCell.BaseHeight) > WSFBattleSimInternal::DefaultMaxClimbDelta)
					{
						continue;
					}
				}

				if (DistSq < PrimaryDistSq)
				{
					PrimaryDistSq = DistSq;
					PrimaryTarget = CandidateIdx;
				}
			}

			Units.LastTargetUnitIndex[UnitIdx] = PrimaryTarget;

			if (PrimaryTarget != INDEX_NONE)
			{
				const FVector2f ToPrimary = (Units.Pos2D[PrimaryTarget] - AttackerPos).GetSafeNormal();
				if (!ToPrimary.IsNearlyZero())
				{
					Units.FacingRad[UnitIdx] = WSFFloatMath::Atan2Rad(ToPrimary.Y, ToPrimary.X);
				}
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
				Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

				auto ComputeMeleeDamageAgainst = [&](int32 VictimIdx, float CleaveScale) -> float
				{
					float Dmg = Units.AttackDamage[UnitIdx] * CleaveScale;

					const FIntPoint VictimCellCoord = BattleField.WorldToCell(Units.Pos2D[VictimIdx]);
					if (BattleField.IsValidCell(VictimCellCoord))
					{
						const float ElevAdvTiers = FMath::Clamp(
							(AttackerCell.BaseHeight - BattleField.GetCell(VictimCellCoord).BaseHeight) / WSFBattleSimInternal::HighGroundElevationUnitCm,
							0.0f,
							3.0f);
						if (ElevAdvTiers > 0.0f)
						{
							Dmg *= (1.0f + ElevAdvTiers * HighGroundDmgPerCliff);
						}
					}

					const int32 VictimSq = Units.SquadIndex[VictimIdx];
					if (Squads.IsValidIndex(SqIdx) && Squads.IsValidIndex(VictimSq))
					{
						const FGameplayTag& VictimCat = Squads[VictimSq].TroopCategoryTag;
						if (VictimCat.IsValid() && Squads[SqIdx].CounterBonusTargets.HasTag(VictimCat))
						{
							Dmg *= 1.35f;
						}
					}
					return Dmg;
				};

				ApplyCombatDamageToUnit(UnitIdx, AttackerFaction, AttackerPos, PrimaryTarget, ComputeMeleeDamageAgainst(PrimaryTarget, 1.0f), false);
				if (!Units.bAlive[PrimaryTarget])
				{
					Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
				}

				// Hero melee cleave hits up to 2 additional enemies in frontal weapon arc
				if (Units.bIsHero[UnitIdx] != 0 && !ToPrimary.IsNearlyZero())
				{
					int32 ExtraCleaved = 0;
					for (int32 CandidateIdx : QueryNeighborScratch)
					{
						if (CandidateIdx == PrimaryTarget || !Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
						{
							continue;
						}
						const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
						if (FVector2f::DistSquared(AttackerPos, Units.Pos2D[CandidateIdx]) <= (MaxStrikeDist * MaxStrikeDist))
						{
							const FVector2f ToExtra = (Units.Pos2D[CandidateIdx] - AttackerPos).GetSafeNormal();
							if (FVector2f::DotProduct(ToPrimary, ToExtra) >= 0.45f
							&& ObstacleField.CanInteractLocally(BattleField, AttackerPos, Units.Pos2D[CandidateIdx]))
							{
								ApplyCombatDamageToUnit(UnitIdx, AttackerFaction, AttackerPos, CandidateIdx, ComputeMeleeDamageAgainst(CandidateIdx, 0.72f), false);
								if (++ExtraCleaved >= 2)
								{
									break;
								}
							}
						}
					}
				}
			}
		}
		else
		{
			// --- Ranged Combat (DirectFlat vs ParabolicArc) ---
			const FWSFSquadRuntime& AttackerSquad = Squads[SqIdx];
			const float BaseRange = Units.AttackRange[UnitIdx];

			// Continuous high-ground range bonus + downwind parabolic arc range bonus
			const float MaxPotentialElevTiers = FMath::Clamp(
				(AttackerCell.BaseHeight + 100.0f) / WSFBattleSimInternal::HighGroundElevationUnitCm,
				0.0f,
				3.0f);
			const float MaxPotentialCliffBoost = 1.0f + MaxPotentialElevTiers * HighGroundRangePerCliff;
			const float MaxSearchRange = BaseRange * MaxPotentialCliffBoost * (1.0f + Environment.WindStrength * DownwindArcBonus);

			int32 ChosenTarget = INDEX_NONE;
			float ChosenTargetDistSq = MAX_FLT;

			auto TryAcceptRangedCandidate = [&](int32 CandidateIdx)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					return;
				}

				const FVector2f CandidatePos = Units.Pos2D[CandidateIdx];
				const float DistSq = FVector2f::DistSquared(AttackerPos, CandidatePos);
				if (DistSq > (MaxSearchRange * MaxSearchRange) || DistSq < 100.0f)
				{
					return;
				}

				const FIntPoint TargetCellCoord = BattleField.WorldToCell(CandidatePos);
				const float TargetBaseHeight = BattleField.IsValidCell(TargetCellCoord)
					? BattleField.GetCell(TargetCellCoord).BaseHeight
					: 0.0f;
				const float ElevDeltaTiers = FMath::Clamp(
					(AttackerCell.BaseHeight - TargetBaseHeight) / WSFBattleSimInternal::HighGroundElevationUnitCm,
					0.0f,
					3.0f);

				float EffectiveRange = BaseRange * (1.0f + ElevDeltaTiers * HighGroundRangePerCliff);
				if (Trajectory == EWSFProjectileTrajectory::ParabolicArc && Environment.WindStrength > KINDA_SMALL_NUMBER)
				{
					const FVector2f AimDir = (CandidatePos - AttackerPos).GetSafeNormal();
					const float WindAlign = FMath::Max(0.0f, FVector2f::DotProduct(AimDir, WindDirNorm));
					EffectiveRange *= (1.0f + WindAlign * Environment.WindStrength * DownwindArcBonus);
				}

				if (DistSq <= (EffectiveRange * EffectiveRange) && DistSq < ChosenTargetDistSq
					&& CanSeeRangedTarget(UnitIdx, CandidateIdx, DistSq))
				{
					ChosenTargetDistSq = DistSq;
					ChosenTarget = CandidateIdx;
				}
			};

			// Fast squad-guided target acquisition (O(NumSquads + NumHeroes))
			auto SampleSquadForTarget = [&](const FWSFSquadRuntime& EnemySquad)
			{
				if (EnemySquad.AliveCount <= 0 || EnemySquad.MemberUnitIndices.IsEmpty())
				{
					return;
				}
				const int32 NumMembers = EnemySquad.MemberUnitIndices.Num();
				const int32 StartOffset = RandomStream.RandRangeInt32(0, NumMembers - 1);
				const int32 MaxChecks = FMath::Min(8, NumMembers);
				for (int32 Check = 0; Check < MaxChecks; ++Check)
				{
					const int32 CandidateUnit = EnemySquad.MemberUnitIndices[(StartOffset + Check * 3) % NumMembers];
					if (Units.bAlive[CandidateUnit])
					{
						TryAcceptRangedCandidate(CandidateUnit);
						if (ChosenTarget != INDEX_NONE)
						{
							return;
						}
					}
				}
			};

			if (Squads.IsValidIndex(AttackerSquad.TargetEnemySquadIndex))
			{
				SampleSquadForTarget(Squads[AttackerSquad.TargetEnemySquadIndex]);
			}

			if (ChosenTarget == INDEX_NONE)
			{
				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId != AttackerFaction && EnemySquad.AliveCount > 0)
					{
						const float AnchorDistSq = FVector2f::DistSquared(AttackerPos, EnemySquad.AnchorPos2D);
						if (AnchorDistSq <= FMath::Square(MaxSearchRange + 450.0f))
						{
							SampleSquadForTarget(EnemySquad);
						}
					}
				}
			}

			for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
			{
				if (EnemyHero.FactionId != AttackerFaction
					&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
					&& Units.bAlive[EnemyHero.UnitSoAIndex])
				{
					TryAcceptRangedCandidate(EnemyHero.UnitSoAIndex);
				}
			}

			Units.LastTargetUnitIndex[UnitIdx] = ChosenTarget;

			if (ChosenTarget != INDEX_NONE)
			{
				const FVector2f TargetPos = Units.Pos2D[ChosenTarget];
				const FIntPoint TargetCellCoord = BattleField.WorldToCell(TargetPos);
				const FWSFBattleCell TargetCell = BattleField.IsValidCell(TargetCellCoord)
					? BattleField.GetCell(TargetCellCoord)
					: FWSFBattleCell();

				const float ElevDeltaTiers = FMath::Clamp(
					(AttackerCell.BaseHeight - TargetCell.BaseHeight) / WSFBattleSimInternal::HighGroundElevationUnitCm,
					-2.0f,
					3.0f);
				const float ElevDmgBonus = 1.0f + FMath::Max(0.0f, ElevDeltaTiers) * HighGroundDmgPerCliff;

				// 浓烟已在索敌阶段拦截，仍可见的燃烧格保留原有散射惩罚。
				float AccuracyPenalty = 0.0f;
				if (ElevDeltaTiers < 0.0f)
				{
					AccuracyPenalty += LowToHighAccPenalty * (-ElevDeltaTiers);
				}

				const FIntPoint MidCellCoord = BattleField.WorldToCell((AttackerPos + TargetPos) * 0.5f);
				const bool bSmokeOccluded = (BattleField.IsValidCell(AttackerCellCoord) && GetCellElement(AttackerCellCoord).bObscuredBySmoke != 0)
					|| (BattleField.IsValidCell(TargetCellCoord) && GetCellElement(TargetCellCoord).bObscuredBySmoke != 0)
					|| (BattleField.IsValidCell(MidCellCoord) && GetCellElement(MidCellCoord).bObscuredBySmoke != 0);
				if (bSmokeOccluded)
				{
					AccuracyPenalty += 0.35f;
				}

				if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex) && TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
				{
					AccuracyPenalty += TerrainPalette[TargetCell.TerrainPaletteIndex]->RangedEvasionBonus;
				}

				AccuracyPenalty = FMath::Clamp(AccuracyPenalty, 0.0f, 0.85f);

				// Lead moving target slightly & apply scatter proportional to AccuracyPenalty
				FVector2f AimedXY = TargetPos + Units.Vel2D[ChosenTarget] * 0.25f;
				if (AccuracyPenalty > 0.01f && RandomStream.NextFloat01() < AccuracyPenalty)
				{
					const float ScatterAngle = RandomStream.RandRangeFloat(0.0f, UE_TWO_PI);
					const float ScatterRadius = RandomStream.RandRangeFloat(95.0f, 160.0f + 220.0f * AccuracyPenalty);
					AimedXY += FVector2f(WSFFloatMath::CosRad(ScatterAngle), WSFFloatMath::SinRad(ScatterAngle)) * ScatterRadius;
				}

				const FVector2f AimDir2D = (AimedXY - AttackerPos).GetSafeNormal();
				if (!AimDir2D.IsNearlyZero())
				{
					Units.FacingRad[UnitIdx] = WSFFloatMath::Atan2Rad(AimDir2D.Y, AimDir2D.X);
				}
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
				Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

				const float StartZ = SampleSurfaceHeight(AttackerPos) + 95.0f;
				const float TargetZ = SampleSurfaceHeight(AimedXY) + ((Trajectory == EWSFProjectileTrajectory::DirectFlat) ? 68.0f : 15.0f);

				float ProjDamage = Units.AttackDamage[UnitIdx] * ElevDmgBonus;
				const int32 ChosenSq = Units.SquadIndex[ChosenTarget];
				if (Squads.IsValidIndex(ChosenSq)
					&& Squads[ChosenSq].TroopCategoryTag.IsValid()
					&& AttackerSquad.CounterBonusTargets.HasTag(Squads[ChosenSq].TroopCategoryTag))
				{
					ProjDamage *= 1.30f;
				}

				FWSFProjectileInstance Proj;
				Proj.PrevPos3D = FVector3f(AttackerPos.X, AttackerPos.Y, StartZ);
				Proj.Pos3D = Proj.PrevPos3D;
				Proj.SourceFactionId = AttackerFaction;
				Proj.SourceUnitIndex = UnitIdx;
				Proj.TrajectoryType = Trajectory;
				Proj.Damage = ProjDamage;
				Proj.bActive = true;

				const float ProjSpeed = FMath::Max(300.0f, AttackerSquad.ProjectileSpeed);
				if (Trajectory == EWSFProjectileTrajectory::DirectFlat)
				{
					const FVector3f Delta3D(AimedXY.X - AttackerPos.X, AimedXY.Y - AttackerPos.Y, TargetZ - StartZ);
					Proj.Vel3D = Delta3D.GetSafeNormal() * ProjSpeed;
					Proj.SplashRadius = 0.0f;
					Proj.KnockbackImpulse = 40.0f;
					Proj.bBreaksFrozenIce = false;
					Proj.RemainingLifetime = FMath::Clamp(MaxSearchRange / ProjSpeed + 0.5f, 0.8f, 3.5f);
				}
				else // EWSFProjectileTrajectory::ParabolicArc
				{
					const FVector2f DeltaXY = AimedXY - AttackerPos;
					const float HorizDist = FMath::Max(60.0f, DeltaXY.Size());
					const float HorizSpeed = ProjSpeed * 0.82f;
					const float FlightTime = FMath::Clamp(HorizDist / HorizSpeed, 0.30f, 3.8f);

					const FVector2f VelXY = DeltaXY / FlightTime;
					const float VelZ = ((TargetZ - StartZ) + 0.5f * WSFBattleSimInternal::ProjectileGravityZ * FlightTime * FlightTime) / FlightTime;

					Proj.Vel3D = FVector3f(VelXY.X, VelXY.Y, VelZ);

					const bool bHeavySiegeShot = WSFBattleSimInternal::IsSiegeSquad(AttackerSquad) || Units.AttackDamage[UnitIdx] >= 45.0f;
					Proj.SplashRadius = bHeavySiegeShot ? 190.0f : 0.0f;
					Proj.KnockbackImpulse = bHeavySiegeShot ? 340.0f : 0.0f;
					Proj.bBreaksFrozenIce = bHeavySiegeShot;
					Proj.RemainingLifetime = FlightTime + 1.2f;
				}

				Projectiles.Add(Proj);
			}
		}
	}

	// 2. Step Active 3D Dual-Track Projectiles
	if (Projectiles.IsEmpty())
	{
		return;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D - FVector2f(200.0f, 200.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth + 200.0f, WorldHeight + 200.0f);

	TArray<FIntPoint> ShatteredIceCellsScratch;
	ShatteredIceCellsScratch.Reserve(32);

	for (FWSFProjectileInstance& Proj : Projectiles)
	{
		if (!Proj.bActive)
		{
			continue;
		}

		Proj.PrevPos3D = Proj.Pos3D;
		Proj.RemainingLifetime -= FixedDt;
		if (Proj.RemainingLifetime <= 0.0f)
		{
			Proj.bActive = false;
			continue;
		}

		if (Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat)
		{
			// --- DirectFlat: blocked by terrain ridges, StaticBlock/DynamicBlock walls/gates, or first frontline enemy ---
			Proj.Pos3D += Proj.Vel3D * FixedDt;
			const FVector2f PrevXY(Proj.PrevPos3D.X, Proj.PrevPos3D.Y);
			const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);

			if (CurXY.X < FieldMin.X || CurXY.X > FieldMax.X || CurXY.Y < FieldMin.Y || CurXY.Y > FieldMax.Y)
			{
				Proj.bActive = false;
				continue;
			}

			FWSFSpatialRayHit3D RayHit;
			bool bBlockedByTerrainOrObstacle = ObstacleField.RaycastBattleFieldAndShapes3D(
				BattleField,
				Proj.PrevPos3D,
				Proj.Pos3D,
				20.0f,
				WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile),
				RayHit);
			float BlockedFraction = RayHit.HitFraction;

			// Also check TerrainPalette bBlocksDirectProjectiles along the ray up to BlockedFraction
			if (BattleField.IsValidGrid() && !TerrainPalette.IsEmpty())
			{
				const float StepLen2D = FVector2f::Distance(PrevXY, CurXY);
				const int32 SubSamples = FMath::Clamp(FMath::CeilToInt(StepLen2D / FMath::Max(25.0f, BattleField.CellSize * 0.45f)), 1, 8);
				for (int32 SampleIdx = 1; SampleIdx <= SubSamples; ++SampleIdx)
				{
					const float Alpha = static_cast<float>(SampleIdx) / static_cast<float>(SubSamples);
					if (Alpha >= BlockedFraction)
					{
						break;
					}

					const FVector2f SampleXY = FMath::Lerp(PrevXY, CurXY, Alpha);
					const FIntPoint SampleCellCoord = BattleField.WorldToCell(SampleXY);
					if (BattleField.IsValidCell(SampleCellCoord))
					{
						const FWSFBattleCell& Cell = BattleField.GetCell(SampleCellCoord);
						if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
							&& TerrainPalette[Cell.TerrainPaletteIndex] != nullptr
							&& TerrainPalette[Cell.TerrainPaletteIndex]->bBlocksDirectProjectiles)
						{
							bBlockedByTerrainOrObstacle = true;
							BlockedFraction = Alpha;
							break;
						}
					}
				}
			}

			const FVector2f EffectiveEndXY = FMath::Lerp(PrevXY, CurXY, BlockedFraction);
			const FVector2f MidXY = (PrevXY + EffectiveEndXY) * 0.5f;
			const float HalfSeg = FVector2f::Distance(PrevXY, EffectiveEndXY) * 0.5f;

			QueryNeighborScratch.Reset();
			SpatialHash.QueryRadius(MidXY, HalfSeg + 75.0f, Units.Pos2D, QueryNeighborScratch);

			int32 HitEnemyIdx = INDEX_NONE;
			float ClosestAlongRaySq = MAX_FLT;

			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
				{
					continue;
				}

				const FVector2f UnitPos = Units.Pos2D[CandidateIdx];
				const float HitRadius = Units.Radius[CandidateIdx] + 10.0f;
				if (WSFBattleSimInternal::PointToSegmentDistSq2D(UnitPos, PrevXY, EffectiveEndXY) > (HitRadius * HitRadius))
				{
					continue;
				}

				// Verify vertical height alignment with soldier body
				const float UnitBaseZ = SampleSurfaceHeight(UnitPos);
				const float ProjMidZ = (Proj.PrevPos3D.Z + Proj.Pos3D.Z) * 0.5f;
				if (ProjMidZ < (UnitBaseZ - 15.0f) || ProjMidZ > (UnitBaseZ + 165.0f))
				{
					continue;
				}

				const float DistFromStartSq = FVector2f::DistSquared(PrevXY, UnitPos);
				if (DistFromStartSq < ClosestAlongRaySq)
				{
					ClosestAlongRaySq = DistFromStartSq;
					HitEnemyIdx = CandidateIdx;
				}
			}

			if (HitEnemyIdx != INDEX_NONE)
			{
				float FlatBoltDamage = Proj.Damage;
				const int32 HitSq = Units.SquadIndex[HitEnemyIdx];
				const bool bHitUnitBracing = Squads.IsValidIndex(HitSq) && Squads[HitSq].bIsBracing && !Squads[HitSq].bIsRouting;
				if (bHitUnitBracing)
				{
					// Braced units with raised shields/formations take 40% less flat bolt damage
					FlatBoltDamage *= 0.60f;
				}

				const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
				const FVector2f BoltFlightDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
				const FVector2f TrueAttackOrigin = Units.Pos2D[HitEnemyIdx] - BoltFlightDir * 250.0f;
				ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, TrueAttackOrigin, HitEnemyIdx, FlatBoltDamage, true);

				if (Proj.ApplyElementIndex != 0)
				{
					ApplySurfaceElementCircle(
						Units.Pos2D[HitEnemyIdx],
						BattleField.CellSize * 0.7f,
						static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
						45);
				}

				Proj.bActive = false;
			}
			else if (bBlockedByTerrainOrObstacle)
			{
				Proj.bActive = false;
			}
		}
		else // EWSFProjectileTrajectory::ParabolicArc
		{
			// --- ParabolicArc: true ballistic arc clearing frontlines, drifted by wind, AoE / ice-shattering on impact ---
			Proj.Vel3D.X += WindVector.X * (320.0f * DownwindArcBonus) * FixedDt;
			Proj.Vel3D.Y += WindVector.Y * (320.0f * DownwindArcBonus) * FixedDt;
			Proj.Vel3D.Z -= WSFBattleSimInternal::ProjectileGravityZ * FixedDt;
			Proj.Pos3D += Proj.Vel3D * FixedDt;

			const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);
			if (CurXY.X < FieldMin.X || CurXY.X > FieldMax.X || CurXY.Y < FieldMin.Y || CurXY.Y > FieldMax.Y)
			{
				Proj.bActive = false;
				continue;
			}

			const float SurfaceZ = SampleSurfaceHeight(CurXY);
			bool bImpacted = (Proj.Pos3D.Z <= SurfaceZ);
			int32 DirectHitUnit = INDEX_NONE;

			// Descending arrows/boulders can strike an enemy unit's torso before touching ground
			if (!bImpacted && Proj.Vel3D.Z < 0.0f && Proj.Pos3D.Z <= (SurfaceZ + 135.0f))
			{
				QueryNeighborScratch.Reset();
				SpatialHash.QueryRadius(CurXY, 75.0f, Units.Pos2D, QueryNeighborScratch);
				float ClosestSq = MAX_FLT;
				for (int32 CandidateIdx : QueryNeighborScratch)
				{
					if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
					{
						continue;
					}
					const float HitRad = Units.Radius[CandidateIdx] + 12.0f;
					const float DSq = FVector2f::DistSquared(CurXY, Units.Pos2D[CandidateIdx]);
					if (DSq <= (HitRad * HitRad) && DSq < ClosestSq)
					{
						ClosestSq = DSq;
						DirectHitUnit = CandidateIdx;
					}
				}
				if (DirectHitUnit != INDEX_NONE)
				{
					bImpacted = true;
				}
			}

			if (bImpacted)
			{
				const FVector2f ImpactXY = (DirectHitUnit != INDEX_NONE) ? Units.Pos2D[DirectHitUnit] : CurXY;
				const FVector2f ArcHorizDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
				const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
				const FVector2f SourcePrevXY = !ArcHorizDir.IsNearlyZero()
					? (ImpactXY - ArcHorizDir * 300.0f)
					: ((ValidAttacker != INDEX_NONE) ? Units.Pos2D[ValidAttacker] : FVector2f(Proj.PrevPos3D.X, Proj.PrevPos3D.Y));

				// 1. Frozen river ice-shattering boulder / firebomb mechanic (executed before element splat melts bFrozenSurface)
				if ((Proj.bBreaksFrozenIce || Proj.ApplyElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					&& BattleField.IsValidGrid()
					&& EnvironmentSimulator.Toggles.bEnableHydrology)
				{
					const float ShatterRadius = FMath::Max(BattleField.CellSize * 0.85f, Proj.SplashRadius);
					const float MinShatterDepth = EnvironmentSimulator.HydrologyConfig.IceShatterMinWaterDepth + KINDA_SMALL_NUMBER;

					EnvironmentSimulator.EnsureSized(BattleField.GetNumCells());
					if (EnvironmentSimulator.HydrologySolver.ShatterFrozenIceCircle(
						BattleField,
						EnvironmentSimulator.GetWaterDepthCells(),
						EnvironmentSimulator.GetElementCellsMutable(),
						ImpactXY,
						ShatterRadius,
						MinShatterDepth,
						ShatteredIceCellsScratch))
					{
						for (const FIntPoint& CellCoord : ShatteredIceCellsScratch)
						{
							const float ShatteredDepth = EnvironmentSimulator.GetWaterDepth(BattleField, CellCoord.X, CellCoord.Y);
							const FVector2f ShatteredCenter = BattleField.CellToWorldCenter(CellCoord);

							QueryNeighborScratch.Reset();
							SpatialHash.QueryRadius(ShatteredCenter, BattleField.CellSize * 0.85f, Units.Pos2D, QueryNeighborScratch);
							for (int32 PlungedUnit : QueryNeighborScratch)
							{
								if (Units.bAlive[PlungedUnit] && BattleField.WorldToCell(Units.Pos2D[PlungedUnit]) == CellCoord)
								{
									const float DrownDmg = (ShatteredDepth >= WSFBattleSimInternal::DeepWaterImpassableDepth)
										? (Units.MaxHealth[PlungedUnit] * 2.0f)
										: 95.0f;
									ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, ImpactXY, PlungedUnit, DrownDmg, true);
								}
							}
						}

						EnvironmentSimulator.RefreshHazardCosts(BattleField, WSFBattleSimInternal::DeepWaterImpassableDepth, 1.0f, false);
						++TerrainRenderRevision;
						bFlowFieldsDirty = true;
					}
				}

				// 2. Apply surface element payload on impact
				if (Proj.ApplyElementIndex != 0)
				{
					ApplySurfaceElementCircle(
						ImpactXY,
						FMath::Max(BattleField.CellSize * 0.8f, Proj.SplashRadius),
						static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
						50);
				}

				// 3. Apply AoE splash or single-arrow impact damage
				if (Proj.SplashRadius > 1.0f)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryRadius(ImpactXY, Proj.SplashRadius + 45.0f, Units.Pos2D, QueryNeighborScratch);
					for (int32 HitIdx : QueryNeighborScratch)
					{
						if (!Units.bAlive[HitIdx] || Units.FactionId[HitIdx] == Proj.SourceFactionId)
						{
							continue;
						}
						const float Dist = FVector2f::Distance(ImpactXY, Units.Pos2D[HitIdx]);
						if (Dist <= (Proj.SplashRadius + Units.Radius[HitIdx]))
						{
							const float Falloff = FMath::Clamp(1.0f - (Dist / (Proj.SplashRadius + Units.Radius[HitIdx])) * 0.55f, 0.35f, 1.0f);
							ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, SourcePrevXY, HitIdx, Proj.Damage * Falloff, true);

							if (Proj.KnockbackImpulse > 0.0f && Units.bAlive[HitIdx])
							{
								const FVector2f PushDir = (Units.Pos2D[HitIdx] - ImpactXY).GetSafeNormal();
								Units.Vel2D[HitIdx] += (PushDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : PushDir) * (Proj.KnockbackImpulse * Falloff);
								Units.StaggerTimer[HitIdx] = FMath::Max(Units.StaggerTimer[HitIdx], 0.30f);
							}
						}
					}
				}
				else
				{
					int32 VictimIdx = DirectHitUnit;
					if (VictimIdx == INDEX_NONE)
					{
						QueryNeighborScratch.Reset();
						SpatialHash.QueryRadius(ImpactXY, 70.0f, Units.Pos2D, QueryNeighborScratch);
						float ClosestSq = MAX_FLT;
						for (int32 CandidateIdx : QueryNeighborScratch)
						{
							if (Units.bAlive[CandidateIdx] && Units.FactionId[CandidateIdx] != Proj.SourceFactionId)
							{
								const float MaxArrowHit = Units.Radius[CandidateIdx] + 18.0f;
								const float DSq = FVector2f::DistSquared(ImpactXY, Units.Pos2D[CandidateIdx]);
								if (DSq <= (MaxArrowHit * MaxArrowHit) && DSq < ClosestSq)
								{
									ClosestSq = DSq;
									VictimIdx = CandidateIdx;
								}
							}
						}
					}

					if (VictimIdx != INDEX_NONE)
					{
						ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, SourcePrevXY, VictimIdx, Proj.Damage, true);
					}
				}

				Proj.bActive = false;
			}
		}
	}

	Projectiles.RemoveAllSwap([](const FWSFProjectileInstance& Item)
	{
		return !Item.bActive;
	}, EAllowShrinking::No);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

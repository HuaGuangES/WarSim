// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleSimInternal
{
	/** 高差加成的封顶档数。粗筛只用这个上界，不能假定战场最低点在某个固定海拔。 */
	static constexpr float MaxRangeElevationTiers = 3.0f;

	/** 索敌与只读查询共用相对高差和顺风投影。批量索敌时复用已归一化的风向。 */
	static float EvaluateRangedDistance(
		float BaseRange,
		EWSFProjectileTrajectory Trajectory,
		float ElevationDelta,
		FVector2f TargetDelta,
		float HighGroundBonus,
		FVector2f WindDir,
		float WindStrength,
		float DownwindBonus)
	{
		const float Tiers = FMath::Clamp(ElevationDelta / HighGroundElevationUnitCm, 0.0f, MaxRangeElevationTiers);
		float Range = BaseRange * (1.0f + Tiers * HighGroundBonus);
		if (Trajectory == EWSFProjectileTrajectory::ParabolicArc && WindStrength > KINDA_SMALL_NUMBER)
		{
			const float Alignment = FMath::Clamp(FVector2f::DotProduct(TargetDelta.GetSafeNormal(), WindDir), 0.0f, 1.0f);
			Range *= (1.0f + Alignment * WindStrength * DownwindBonus);
		}
		return Range;
	}
}

float FWSFBattleSimulation::GetAttackRangeAgainst(int32 UnitIndex, int32 TargetIndex) const
{
	if (!Units.bAlive.IsValidIndex(UnitIndex) || !Units.bAlive[UnitIndex]
		|| !Units.bAlive.IsValidIndex(TargetIndex) || !Units.bAlive[TargetIndex])
	{
		return 0.0f;
	}
	return EffectiveWeaponRange(UnitIndex, TargetIndex, Units.AttackRange[UnitIndex], UnitTrajectory(UnitIndex));
}

// 尚未切换的候选方式也使用同一份风向、高差与弹道参数。
float FWSFBattleSimulation::EffectiveWeaponRange(int32 UnitIndex, int32 TargetIndex, float BaseRange, EWSFProjectileTrajectory Trajectory) const
{
	const int32 SquadIndex = Units.SquadIndex[UnitIndex];
	if (Units.bIsHero[UnitIndex] || !Squads.IsValidIndex(SquadIndex)
		|| Trajectory == EWSFProjectileTrajectory::None)
	{
		return BaseRange;
	}

	// 索敌按所在格的基础高程判断，不能用平滑插值高度或水面高度代替。
	const auto HeightAt = [this](FVector2f Position)
	{
		const FIntPoint Cell = BattleField.WorldToCell(Position);
		return BattleField.IsValidCell(Cell) ? BattleField.GetCell(Cell).BaseHeight : 0.0f;
	};
	const FVector2f From = Units.Pos2D[UnitIndex];
	const FVector2f To = Units.Pos2D[TargetIndex];
	return WSFBattleSimInternal::EvaluateRangedDistance(
		BaseRange, Trajectory, HeightAt(From) - HeightAt(To), To - From,
		ActiveRuleConfig ? ActiveRuleConfig->HighGroundRangeBonusPerCliff : 0.15f,
		Environment.WindDirection.IsNearlyZero() ? FVector2f::ZeroVector : Environment.WindDirection.GetSafeNormal(),
		Environment.WindStrength, ActiveRuleConfig ? ActiveRuleConfig->DownwindArcRangeBonus : 0.15f);
}

void FWSFBattleSimulation::StepUnitCombatAndProjectiles(float FixedDt)
{
	const float HighGroundRangePerCliff = ActiveRuleConfig ? ActiveRuleConfig->HighGroundRangeBonusPerCliff : 0.15f;
	const float HighGroundDmgPerCliff = ActiveRuleConfig ? ActiveRuleConfig->HighGroundDamageBonusPerCliff : 0.12f;
	const float LowToHighAccPenalty = ActiveRuleConfig ? ActiveRuleConfig->LowToHighAccuracyPenalty : 0.25f;
	// 规则资产可在局内调整，按步读取一次。未独立配表的兵种和独立武将使用这些值。
	const auto RuleValue = [](float Value, float Minimum, float Fallback)
	{
		return FMath::IsFinite(Value) ? FMath::Max(Minimum, Value) : Fallback;
	};
	const float FlankDamage = ActiveRuleConfig ? RuleValue(ActiveRuleConfig->FlankDamageMultiplier, 1.0f, 1.12f) : 1.12f;
	const float RearDamage = ActiveRuleConfig ? RuleValue(ActiveRuleConfig->RearDamageMultiplier, 1.0f, 1.25f) : 1.25f;
	const float FlankShock = ActiveRuleConfig ? RuleValue(ActiveRuleConfig->FlankMoraleShockMultiplier, 0.0f, 1.5f) : 1.5f;
	const float RearShock = ActiveRuleConfig ? RuleValue(ActiveRuleConfig->RearMoraleShockMultiplier, 0.0f, 2.2f) : 2.2f;
	const float SurroundStaggerMax = ActiveRuleConfig ? ActiveRuleConfig->SurroundStaggerVulnerabilityMax : 1.75f;
	const float DownwindArcBonus = ActiveRuleConfig ? ActiveRuleConfig->DownwindArcRangeBonus : 0.15f;

	const bool bNightBattle = Environment.IsNightBattle();
	const FVector2f WindVector = Environment.GetWindVector();
	const FVector2f WindDirNorm = (Environment.WindStrength > KINDA_SMALL_NUMBER
		&& !Environment.WindDirection.IsNearlyZero())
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

	auto ApplyCombatDamageToUnit =
		[this, FlankDamage, RearDamage, FlankShock, RearShock, SurroundStaggerMax, &GrantCombatRage](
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
			if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex)
				&& TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
			{
				DefenseMult = FMath::Max(0.25f, TerrainPalette[TargetCell.TerrainPaletteIndex]->MeleeDefenseMultiplier);
			}
		}

		// 从受击者指向攻击来源，与本步身体正前方做平面点积。两点重合时没有有效来向，不计侧背惩罚。
		const int32 TargetSqIdx = Units.SquadIndex[TargetIdx];
		if (bIsRangedHit && AttackerFaction != Units.FactionId[TargetIdx] && Squads.IsValidIndex(TargetSqIdx))
		{
			Squads[TargetSqIdx].LastFireFrame = TacticalFrame;
		}
		const auto* Defense = Squads.IsValidIndex(TargetSqIdx) ? &Squads[TargetSqIdx].SoldierDefaults : nullptr;
		float DirectionalDmgMult = 1.0f;
		float MoraleShockMult = 0.0f;
		const FVector2f ToSource = (AttackSourcePos - Units.Pos2D[TargetIdx]).GetSafeNormal();
		if (!ToSource.IsNearlyZero())
		{
			// 来向分别投影到正前方与正后方。两区以外自然落入左右侧翼，独立武将保留各 120 度。
			// 边线计入对应防区。两区恰好铺满整圆时，共用边线优先算正面，盾牌与伤害判定一致。
			float Sin, Cos;
			WSFFloatMath::SinCosRad(Units.FacingRad[TargetIdx], Sin, Cos);
			const float Dot = FVector2f::DotProduct(ToSource, FVector2f(Cos, Sin));
			constexpr float ProjectionTolerance = 0.000001f;
			const float FrontCos = Defense ? Defense->FrontDefenseCos : 0.5f;
			const float RearCos = Defense ? Defense->RearDefenseCos : 0.5f;
			if (Dot >= FrontCos - ProjectionTolerance)
			{
				// 盾牌只遮护正面，不能借举盾获得长柄武器的冲锋反制。
				if (IsUnitShielding(TargetIdx))
				{
					const float Scale = ActiveRuleConfig ? ActiveRuleConfig->ShieldFrontDamageScale : 0.6f;
					DirectionalDmgMult = FMath::IsFinite(Scale) ? FMath::Clamp(Scale, 0.0f, 1.0f) : 0.6f;
				}
			}
			else if (-Dot >= RearCos - ProjectionTolerance)
			{
				DirectionalDmgMult = Defense && Defense->RearDamageMultiplier >= 1.0f ? Defense->RearDamageMultiplier : RearDamage;
				MoraleShockMult = Defense && Defense->RearMoraleShockMultiplier >= 0.0f ? Defense->RearMoraleShockMultiplier : RearShock;
			}
			else
			{
				DirectionalDmgMult = Defense && Defense->FlankDamageMultiplier >= 1.0f ? Defense->FlankDamageMultiplier : FlankDamage;
				MoraleShockMult = Defense && Defense->FlankMoraleShockMultiplier >= 0.0f ? Defense->FlankMoraleShockMultiplier : FlankShock;
			}
		}

		// 武将受围时按当前压制程度修正易伤倍率。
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
		// 怒气只按实际扣除的生命值计算，溢出伤害不参与折算。武将固定加成独立保留。
		const float FinalDamage = FMath::Min(Units.Health[TargetIdx], RawDamage * DirectionalDmgMult * ArmorMitigation);
		const bool bEnemyHit = AttackerFaction != Units.FactionId[TargetIdx];

		Units.Health[TargetIdx] -= FinalDamage;
		Units.HitFlashTimer[TargetIdx] = 0.15f;

		const float AttackerRageGain = (AttackerIdx != INDEX_NONE && Units.bIsHero[AttackerIdx] != 0)
			? (FinalDamage * 0.06f + 1.5f)
			: (FinalDamage * 0.022f);
		const float VictimRageGain = (Units.bIsHero[TargetIdx] != 0)
			? (FinalDamage * 0.08f + 1.2f)
			: (FinalDamage * 0.025f);

		// 破冰可能波及己方。落水照常扣血并产生受击怒气，但不能奖励己方进攻怒气或击杀。
		if (bEnemyHit)
		{
			GrantCombatRage(AttackerFaction, AttackerRageGain);
		}
		GrantCombatRage(Units.FactionId[TargetIdx], VictimRageGain);

		// 只在近战侧击或背击追加士气损失。小于一倍仍有意义，零才表示免除此项冲击。
		if (!bIsRangedHit && Defense && MoraleShockMult > 0.0f)
		{
			const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[TargetSqIdx].InitialCount));
			Squads[TargetSqIdx].CurrentMorale = FMath::Max(
				0.0f, Squads[TargetSqIdx].CurrentMorale - 5.5f * MoraleShockMult * InvInitialSize);
		}

		if (Units.Health[TargetIdx] <= 0.0f)
		{
			// 防区可以免除额外冲击，阵亡本身仍按至少一倍的基础损失结算。
			ResolveUnitDeath(TargetIdx, FMath::Max(1.0f, MoraleShockMult));
			if (bEnemyHit && AttackerIdx != INDEX_NONE)
			{
				const int32 AttackerSqIdx = Units.SquadIndex[AttackerIdx];
				if (Squads.IsValidIndex(AttackerSqIdx))
				{
					Squads[AttackerSqIdx].KillCount += 1;
				}
			}
		}
	};

	// 白昼天气限制直接作用于观察者，夜间允许光源补充视野。两者均不能穿过浓烟维持锁定。
	auto CanSeeRangedTarget = [this, bNightBattle](int32 AttackerIdx, int32 TargetIdx, float DistSq)
	{
		const FVector2f Target = Units.Pos2D[TargetIdx];
		if (IsDayVisionLimited() && DistSq > FMath::Square(GetDayVisionRadius()))
		{
			return false;
		}
		if (bNightBattle && !IsWorldPosIlluminated(Target))
		{
			const float Vision = GetNightVisionRadius(Squads[Units.SquadIndex[AttackerIdx]]);
			if (Vision <= 0.0f || DistSq > FMath::Square(Vision))
			{
				return false;
			}
		}
		return !FWSFWeatherSystem::IsSightBlockedBySmoke(
			BattleField, EnvironmentSimulator.GetElementCells(), Units.Pos2D[AttackerIdx], Target);
	};

	// 1. 处理近战、远程发射与 F4 实时目标追踪。
	const float MaxReach = TacticalGroups.IsEmpty() && WeaponClocks.IsEmpty() ? 0.0f : MaxMeleeReach();
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
			continue;
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		if ((Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bIsRouting) || !CanUnitAttack(UnitIdx))
		{
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
			continue;
		}

		const int32 Preferred = IsTacticalUnit(UnitIdx) ? TacticalUnits[UnitIdx].Target : INDEX_NONE;
		const FVector2f AttackerPos = Units.Pos2D[UnitIdx];
		const FIntPoint AttackerCellCoord = BattleField.WorldToCell(AttackerPos);
		const FWSFBattleCell AttackerCell = BattleField.IsValidCell(AttackerCellCoord)
			? BattleField.GetCell(AttackerCellCoord)
			: FWSFBattleCell();

		const auto* Mode = ActiveWeapon(UnitIdx);
		const auto Trajectory = UnitTrajectory(UnitIdx);

		// 攻击冷却或硬直期间，仅保留仍存活且在有效范围内的目标。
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
					// 近战保留接触容差。远程已有明确目标，按双方实际高差与风向复核。
					const float MaxKeepRange = Trajectory == EWSFProjectileTrajectory::None
						? Units.AttackRange[UnitIdx] + Units.Radius[UnitIdx] + Units.Radius[TrackedTarget] + 40.0f
						: GetAttackRangeAgainst(UnitIdx, TrackedTarget);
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

		// 目标过了距离与遮挡检查才需要展开身体方向。每名攻击者每步最多计算一次，扇区边缘允许出手。
		// 角度只限制出手，不限制索敌。保留扇区外的目标供下一步转向，等待期间不扣冷却或消耗弹药。
		FVector2f Forward = FVector2f::ZeroVector;
		const auto InAttackArc = [&](FVector2f Direction)
		{
			if (Forward.IsNearlyZero())
			{
				WSFFloatMath::SinCosRad(Units.FacingRad[UnitIdx], Forward.Y, Forward.X);
			}
			return FVector2f::DotProduct(Forward, Direction) + 0.000001f >= Units.AttackArcCos[UnitIdx];
		};

		const FWSFFactionId AttackerFaction = Units.FactionId[UnitIdx];

		if (Trajectory == EWSFProjectileTrajectory::None)
		{
			// 近战按接触范围检索相邻单位。
			const float BaseReach = Units.AttackRange[UnitIdx];
			const float QueryReach = BaseReach + Units.Radius[UnitIdx];

			QueryNeighborScratch.Reset();
			SpatialHash.QueryOverlappingDiscs(AttackerPos, QueryReach, Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitIdx);

			int32 PrimaryTarget = INDEX_NONE;
			float PrimaryDistSq = MAX_FLT;
			bool bPrimaryInArc = false;

			// 近邻查询只提供候选。可打击角度、原目标、距离、稳定编号依次裁决。
			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					continue;
				}

				const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
				const float DistSq = FVector2f::DistSquared(AttackerPos, Units.Pos2D[CandidateIdx]);
				if (DistSq > (MaxStrikeDist * MaxStrikeDist)
					|| (Mode && Mode->MinimumRange > 0 && DistSq < FMath::Square(Mode->MinimumRange + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx]))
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

				// 更近的身后目标留给转向系统跟踪。已有合法正面目标时，不能仅因首选目标在身后就空过出手机会。
				const bool bInArc = InAttackArc((Units.Pos2D[CandidateIdx] - AttackerPos).GetSafeNormal());
				const bool bNearer = DistSq < PrimaryDistSq || (DistSq == PrimaryDistSq && CandidateIdx < PrimaryTarget);
				const bool bPrefer = CandidateIdx == Preferred || (PrimaryTarget != Preferred && bNearer);
				if (PrimaryTarget == INDEX_NONE || (bInArc != bPrimaryInArc ? bInArc : bPrefer))
				{
					PrimaryDistSq = DistSq;
					PrimaryTarget = CandidateIdx;
					bPrimaryInArc = bInArc;
				}
			}

			Units.LastTargetUnitIndex[UnitIdx] = PrimaryTarget;

			if (PrimaryTarget != INDEX_NONE)
			{
				const FVector2f ToPrimary = (Units.Pos2D[PrimaryTarget] - AttackerPos).GetSafeNormal();
				if (!bPrimaryInArc || !FinishPreparation(UnitIdx, PrimaryTarget, Mode))
				{
					continue;
				}
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
				Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

				// 只在实际出手时记录主目标。即使目标随后阵亡，调试快照也能解释本步攻击。
				if (IsTacticalUnit(UnitIdx))
				{
					auto& Execution = TacticalUnits[UnitIdx].Execution;
					Execution.Attack = EWSFBehaviorAttack::Melee;
					Execution.Target = PrimaryTarget;
				}

				// 每个命中目标分别计算高差与兵种克制，避免相邻单位沿用主目标的修正。
				auto ComputeMeleeDamageAgainst = [&](int32 VictimIdx, float CleaveScale) -> float
				{
					float Dmg = Units.AttackDamage[UnitIdx] * CleaveScale;

					const FIntPoint VictimCellCoord = BattleField.WorldToCell(Units.Pos2D[VictimIdx]);
					if (BattleField.IsValidCell(VictimCellCoord))
					{
						const float ElevAdvTiers = FMath::Clamp(
							(AttackerCell.BaseHeight - BattleField.GetCell(VictimCellCoord).BaseHeight)
								/ WSFBattleSimInternal::HighGroundElevationUnitCm,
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

				ApplyCombatDamageToUnit(
					UnitIdx, AttackerFaction, AttackerPos, PrimaryTarget, ComputeMeleeDamageAgainst(PrimaryTarget, 1.0f), false);
				if (!Units.bAlive[PrimaryTarget])
				{
					Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
				}

				// 武将正面扇区内最多额外命中两个敌方单位。
				if (Units.bIsHero[UnitIdx] != 0 && !ToPrimary.IsNearlyZero())
				{
					int32 ExtraCleaved = 0;
					for (int32 CandidateIdx : QueryNeighborScratch)
					{
						if (CandidateIdx == PrimaryTarget
							|| !Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
						{
							continue;
						}
						const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
						if (FVector2f::DistSquared(AttackerPos, Units.Pos2D[CandidateIdx]) <= (MaxStrikeDist * MaxStrikeDist))
						{
							const FVector2f ToExtra = (Units.Pos2D[CandidateIdx] - AttackerPos).GetSafeNormal();
							if (FVector2f::DotProduct(ToPrimary, ToExtra) >= 0.45f && InAttackArc(ToExtra)
								&& ObstacleField.CanInteractLocally(BattleField, AttackerPos, Units.Pos2D[CandidateIdx]))
							{
								ApplyCombatDamageToUnit(
									UnitIdx, AttackerFaction, AttackerPos, CandidateIdx, ComputeMeleeDamageAgainst(CandidateIdx, 0.72f), false);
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
			// 远程分为平射与抛射两条轨迹。
			const FWSFSquadRuntime& AttackerSquad = Squads[SqIdx];
			if (MaxReach > 0 && (Mode || IsTacticalUnit(UnitIdx)) && !HasFiringSpace(UnitIdx, MaxReach, Mode))
			{
				continue;
			}
			const float BaseRange = Units.AttackRange[UnitIdx];

			// 候选位置尚未确定时取可能的最大正向加成。整体抬升或下沉地图不能改变候选集。
			const float MaxElevationScale = 1.0f + WSFBattleSimInternal::MaxRangeElevationTiers
				* FMath::Max(0.0f, HighGroundRangePerCliff);
			const float MaxWindScale = Trajectory == EWSFProjectileTrajectory::ParabolicArc
				? 1.0f + FMath::Max(0.0f, Environment.WindStrength * DownwindArcBonus)
				: 1.0f;
			const float MaxSearchRange = BaseRange * MaxElevationScale * MaxWindScale;

			int32 ChosenTarget = INDEX_NONE;
			float ChosenRange = 0.0f;
			float ChosenTargetDistSq = MAX_FLT;

			auto TryAcceptRangedCandidate = [&](int32 CandidateIdx)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					return;
				}

				const FVector2f CandidatePos = Units.Pos2D[CandidateIdx];
				const float DistSq = FVector2f::DistSquared(AttackerPos, CandidatePos);
				if (DistSq > (MaxSearchRange * MaxSearchRange) || DistSq < 100.0f
					|| (Mode && DistSq < FMath::Square(Mode->MinimumRange)))
				{
					return;
				}

				const FIntPoint TargetCellCoord = BattleField.WorldToCell(CandidatePos);
				const float TargetBaseHeight = BattleField.IsValidCell(TargetCellCoord)
					? BattleField.GetCell(TargetCellCoord).BaseHeight
					: 0.0f;
				const float EffectiveRange = WSFBattleSimInternal::EvaluateRangedDistance(
					BaseRange, Trajectory, AttackerCell.BaseHeight - TargetBaseHeight, CandidatePos - AttackerPos,
					HighGroundRangePerCliff, WindDirNorm, Environment.WindStrength, DownwindArcBonus);

				if (DistSq <= (EffectiveRange * EffectiveRange) && (ChosenTarget == INDEX_NONE || (ChosenTarget != Preferred && DistSq < ChosenTargetDistSq))
					&& CanSeeRangedTarget(UnitIdx, CandidateIdx, DistSq))
				{
					ChosenTargetDistSq = DistSq;
					ChosenTarget = CandidateIdx;
					ChosenRange = EffectiveRange;
				}
			};

			// 以军团为单位筛选目标，候选数量随军团和武将数量线性增长。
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

			if (Preferred != INDEX_NONE)
			{
				TryAcceptRangedCandidate(Preferred);
			}
			// 随机抽样只用来寻找新目标。转身尚未结束时先复核原目标，避免混战中每帧改瞄另一侧。
			if (ChosenTarget == INDEX_NONE && Units.LastTargetUnitIndex[UnitIdx] != INDEX_NONE)
			{
				TryAcceptRangedCandidate(Units.LastTargetUnitIndex[UnitIdx]);
			}
			if (ChosenTarget == INDEX_NONE && Squads.IsValidIndex(AttackerSquad.TargetEnemySquadIndex))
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
				// 先检查真实目标，再计算提前量与散布。瞄准误差不能改变身体朝向或触发重复抽样。
				if (!InAttackArc((TargetPos - AttackerPos).GetSafeNormal()) || !FinishPreparation(UnitIdx, ChosenTarget, Mode))
				{
					continue;
				}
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
				const bool bSmokeOccluded = (BattleField.IsValidCell(AttackerCellCoord)
					&& GetCellElement(AttackerCellCoord).IsSmokeObscured())
					|| (BattleField.IsValidCell(TargetCellCoord) && GetCellElement(TargetCellCoord).IsSmokeObscured())
					|| (BattleField.IsValidCell(MidCellCoord) && GetCellElement(MidCellCoord).IsSmokeObscured());
				if (bSmokeOccluded)
				{
					AccuracyPenalty += 0.35f;
				}

				if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex)
					&& TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
				{
					AccuracyPenalty += TerrainPalette[TargetCell.TerrainPaletteIndex]->RangedEvasionBonus;
				}

				AccuracyPenalty = FMath::Clamp(AccuracyPenalty, 0.0f, 0.85f);

				// 根据目标运动估算提前量，再按精度惩罚计算散布。
				FVector2f AimedXY = TargetPos + Units.Vel2D[ChosenTarget] * 0.25f;
				if (AccuracyPenalty > 0.01f && RandomStream.NextFloat01() < AccuracyPenalty)
				{
					const float ScatterAngle = RandomStream.RandRangeFloat(0.0f, UE_TWO_PI);
					const float ScatterRadius = RandomStream.RandRangeFloat(95.0f, 160.0f + 220.0f * AccuracyPenalty);
					AimedXY += FVector2f(WSFFloatMath::CosRad(ScatterAngle), WSFFloatMath::SinRad(ScatterAngle)) * ScatterRadius;
				}

				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
				Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

				const float StartZ = SampleSurfaceHeight(AttackerPos) + 95.0f;
				const float TargetZ = SampleSurfaceHeight(AimedXY)
					+ ((Trajectory == EWSFProjectileTrajectory::DirectFlat) ? 68.0f : 15.0f);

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

				const float ProjSpeed = Mode ? Mode->ProjectileSpeed : AttackerSquad.ProjectileSpeed;
				if (Trajectory == EWSFProjectileTrajectory::DirectFlat)
				{
					const FVector3f Delta3D(AimedXY.X - AttackerPos.X, AimedXY.Y - AttackerPos.Y, TargetZ - StartZ);
					Proj.Vel3D = Delta3D.GetSafeNormal() * ProjSpeed;
					Proj.SplashRadius = 0.0f;
					Proj.KnockbackImpulse = 40.0f;
					Proj.bBreaksFrozenIce = false;
					Proj.RemainingLifetime = FMath::Clamp(ChosenRange / ProjSpeed + 0.5f, 0.8f, 3.5f);
				}
				else // 抛射轨迹
				{
					const FVector2f DeltaXY = AimedXY - AttackerPos;
					const float HorizDist = FMath::Max(60.0f, DeltaXY.Size());
					const float HorizSpeed = ProjSpeed * 0.82f;
					const float FlightTime = FMath::Clamp(HorizDist / HorizSpeed, 0.30f, 3.8f);

					const FVector2f VelXY = DeltaXY / FlightTime;
					const float VelZ = ((TargetZ - StartZ) + 0.5f
						* WSFBattleSimInternal::ProjectileGravityZ * FlightTime * FlightTime) / FlightTime;

					Proj.Vel3D = FVector3f(VelXY.X, VelXY.Y, VelZ);

					const bool bHeavySiegeShot = WSFBattleSimInternal::IsSiegeSquad(AttackerSquad)
						|| Units.AttackDamage[UnitIdx] >= 45.0f;
					Proj.SplashRadius = Mode ? Mode->SplashRadius : bHeavySiegeShot ? 190.0f : 0.0f;
					Proj.KnockbackImpulse = Mode ? Mode->KnockbackImpulse : bHeavySiegeShot ? 340.0f : 0.0f;
					Proj.bBreaksFrozenIce = Mode ? Mode->bBreaksFrozenIce : bHeavySiegeShot;
					Proj.RemainingLifetime = FlightTime + 1.2f;
				}

				Projectiles.Add(Proj);
				if (IsTacticalUnit(UnitIdx))
				{
					auto& Execution = TacticalUnits[UnitIdx].Execution;
					Execution.Attack = EWSFBehaviorAttack::Ranged;
					Execution.Target = ChosenTarget;
				}
			}
		}
	}

	// 2. 推进双轨投射物。粗筛只传入投射物自身的水平包络，空间哈希逐个叠加目标圆盘半径。
	// 同一分支的粗筛与精判共用接触余量，避免大体型单位在精判前被固定搜索半径排除。
	constexpr float FlatContactMargin = 10.0f;
	constexpr float DescendingContactMargin = 12.0f;
	constexpr float GroundContactMargin = 18.0f;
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
			// 平射先按地形和形状截短线段，再从未遮挡的部分选取命中目标。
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

			// 在已知遮挡点之前补查调色板中单独配置的平射阻挡。
			if (BattleField.IsValidGrid() && !TerrainPalette.IsEmpty())
			{
				const float StepLen2D = FVector2f::Distance(PrevXY, CurXY);
				const int32 SubSamples = FMath::Clamp(
					FMath::CeilToInt(StepLen2D / FMath::Max(25.0f, BattleField.CellSize * 0.45f)), 1, 8);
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
			// 以线段中点为圆心，半段长加余量可完整包住扫掠区域。端点附近的候选仍须通过点到线段距离判定。
			SpatialHash.QueryOverlappingDiscs(MidXY, HalfSeg + FlatContactMargin, Units.Pos2D, Units.Radius, QueryNeighborScratch);

			int32 HitEnemyIdx = INDEX_NONE;
			float ClosestAlongRaySq = MAX_FLT;

			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
				{
					continue;
				}

				const FVector2f UnitPos = Units.Pos2D[CandidateIdx];
				const float HitRadius = Units.Radius[CandidateIdx] + FlatContactMargin;
				if (WSFBattleSimInternal::PointToSegmentDistSq2D(UnitPos, PrevXY, EffectiveEndXY) > (HitRadius * HitRadius))
				{
					continue;
				}

				// 水平命中后再核对投射物高度与单位躯干区间。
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
				const bool bHitUnitBracing = IsUnitBracing(HitEnemyIdx);
				if (bHitUnitBracing)
				{
					// 驻定结阵时减免四成平射伤害。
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
		else // 抛射轨迹
		{
			// 抛射受风场和重力影响，落点触发范围效果及破冰结算。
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

			// 下落阶段可在接地前触及敌方躯干。
			if (!bImpacted && Proj.Vel3D.Z < 0.0f && Proj.Pos3D.Z <= (SurfaceZ + 135.0f))
			{
				QueryNeighborScratch.Reset();
				SpatialHash.QueryOverlappingDiscs(CurXY, DescendingContactMargin, Units.Pos2D, Units.Radius, QueryNeighborScratch);
				float ClosestSq = MAX_FLT;
				for (int32 CandidateIdx : QueryNeighborScratch)
				{
					if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
					{
						continue;
					}
					const float HitRad = Units.Radius[CandidateIdx] + DescendingContactMargin;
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

				// 1. 先结算破冰，避免后续元素覆盖提前清除冰面标记。
				if ((Proj.bBreaksFrozenIce || Proj.ApplyElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					&& BattleField.IsValidGrid()
					&& EnvironmentSimulator.Toggles.bEnableHydrology)
				{
					const float ShatterRadius = FMath::Max(BattleField.CellSize * 0.85f, Proj.SplashRadius);
					const float MinShatterDepth = EnvironmentSimulator.HydrologyConfig.IceShatterMinWaterDepth;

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
									const float DrownDmg = (ShatteredDepth >= EnvironmentSimulator.DefaultDeepWaterThreshold)
										? (Units.MaxHealth[PlungedUnit] * 2.0f)
										: 95.0f;
									ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, ImpactXY, PlungedUnit, DrownDmg, true);
								}
							}
						}

						EnvironmentSimulator.RefreshHazardCosts(BattleField);
						++TerrainRenderRevision;
						bFlowFieldsDirty = true;
					}
				}

				// 2. 在落点注入地表元素。
				if (Proj.ApplyElementIndex != 0)
				{
					ApplySurfaceElementCircle(
						ImpactXY,
						FMath::Max(BattleField.CellSize * 0.8f, Proj.SplashRadius),
						static_cast<EWSFBuiltinElementType>(Proj.ApplyElementIndex),
						50);
				}

				// 3. 分别处理范围伤害和单体命中。
				if (Proj.SplashRadius > 1.0f)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryOverlappingDiscs(ImpactXY, Proj.SplashRadius, Units.Pos2D, Units.Radius, QueryNeighborScratch);
					for (int32 HitIdx : QueryNeighborScratch)
					{
						if (!Units.bAlive[HitIdx] || Units.FactionId[HitIdx] == Proj.SourceFactionId)
						{
							continue;
						}
						const float Dist = FVector2f::Distance(ImpactXY, Units.Pos2D[HitIdx]);
						if (Dist <= (Proj.SplashRadius + Units.Radius[HitIdx]))
						{
							const float Falloff = FMath::Clamp(
								1.0f - (Dist / (Proj.SplashRadius + Units.Radius[HitIdx])) * 0.55f, 0.35f, 1.0f);
							ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, SourcePrevXY, HitIdx, Proj.Damage * Falloff, true);

							if (Proj.KnockbackImpulse > 0.0f && Units.bAlive[HitIdx])
							{
								const FVector2f PushDir = (Units.Pos2D[HitIdx] - ImpactXY).GetSafeNormal();
								Units.Vel2D[HitIdx] += (PushDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : PushDir)
									* (Proj.KnockbackImpulse * Falloff);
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
						SpatialHash.QueryOverlappingDiscs(ImpactXY, GroundContactMargin, Units.Pos2D, Units.Radius, QueryNeighborScratch);
						float ClosestSq = MAX_FLT;
						for (int32 CandidateIdx : QueryNeighborScratch)
						{
							if (Units.bAlive[CandidateIdx] && Units.FactionId[CandidateIdx] != Proj.SourceFactionId)
							{
								const float MaxArrowHit = Units.Radius[CandidateIdx] + GroundContactMargin;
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

// Copyright WarSim Team. All Rights Reserved.

// 单步攻击调度、近身出手与实际伤害结算。远程索敌和在途弹丸分别独立实现。
#include "Combat/WSFCombatStep.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

FWSFBattleSimulation::FCombatStep::FCombatStep(const FWSFBattleSimulation& Sim, float InFixedDt)
	: FixedDt(InFixedDt)
{
	HighGroundRangePerCliff = Sim.ActiveRuleConfig ? Sim.ActiveRuleConfig->HighGroundRangeBonusPerCliff : 0.15f;
	HighGroundDmgPerCliff = Sim.ActiveRuleConfig ? Sim.ActiveRuleConfig->HighGroundDamageBonusPerCliff : 0.12f;
	LowToHighAccPenalty = Sim.ActiveRuleConfig ? Sim.ActiveRuleConfig->LowToHighAccuracyPenalty : 0.25f;
	// 规则资产可在局内调整，按步读取一次。未独立配表的兵种和独立武将使用这些值。
	const auto RuleValue = [](float Value, float Minimum, float Fallback)
	{
		return FMath::IsFinite(Value) ? FMath::Max(Minimum, Value) : Fallback;
	};
	FlankDamage = Sim.ActiveRuleConfig ? RuleValue(Sim.ActiveRuleConfig->FlankDamageMultiplier, 1.0f, 1.12f) : 1.12f;
	RearDamage = Sim.ActiveRuleConfig ? RuleValue(Sim.ActiveRuleConfig->RearDamageMultiplier, 1.0f, 1.25f) : 1.25f;
	FlankShock = Sim.ActiveRuleConfig ? RuleValue(Sim.ActiveRuleConfig->FlankMoraleShockMultiplier, 0.0f, 1.5f) : 1.5f;
	RearShock = Sim.ActiveRuleConfig ? RuleValue(Sim.ActiveRuleConfig->RearMoraleShockMultiplier, 0.0f, 2.2f) : 2.2f;
	SurroundStaggerMax = Sim.ActiveRuleConfig ? Sim.ActiveRuleConfig->SurroundStaggerVulnerabilityMax : 1.75f;
	DownwindArcBonus = Sim.ActiveRuleConfig ? Sim.ActiveRuleConfig->DownwindArcRangeBonus : 0.15f;

	WindVector = Sim.Environment.GetWindVector();
	WindDirNorm = (Sim.Environment.WindStrength > KINDA_SMALL_NUMBER
		&& !Sim.Environment.WindDirection.IsNearlyZero())
		? Sim.Environment.WindDirection.GetSafeNormal()
		: FVector2f::ZeroVector;
	MaxReach = Sim.TacticalGroups.IsEmpty() && Sim.WeaponClocks.IsEmpty() ? 0.0f : Sim.MaxMeleeReach();
}

void FWSFBattleSimulation::StepUnitCombatAndProjectiles(float FixedDt)
{
#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasureCombat(TestProbe.CombatSeconds);
#endif
	const FCombatStep Step(*this, FixedDt);
	// 每名单位出手后立即提交近战伤害或发射弹丸。分批执行会改变后手存活状态与随机序列。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		StepUnitAttack(UnitIdx, Step);
	}
	StepProjectiles(Step);
}

void FWSFBattleSimulation::StepUnitAttack(int32 UnitIdx, const FCombatStep& Step)
{
	using ECheck = FWSFCombatTrace::ECheck;
	const bool bWatching = UnitIdx == CombatTrace.Source;
	if (!Units.bAlive[UnitIdx])
	{
		if (bWatching)
		{
			CombatTrace.Check = ECheck::Inactive;
		}
		Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
		return;
	}

	const int32 SqIdx = Units.SquadIndex[UnitIdx];
	const bool bRouting = Squads.IsValidIndex(SqIdx) && Squads[SqIdx].bIsRouting;
	if (bRouting || !CanUnitAttack(UnitIdx, bWatching ? &CombatTrace.Check : nullptr))
	{
		if (bWatching && bRouting)
		{
			CombatTrace.Check = ECheck::Routing;
		}
		Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
		return;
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
		if (bWatching)
		{
			CombatTrace.Check = Units.StaggerTimer[UnitIdx] > 0 ? ECheck::Stagger : ECheck::Cooling;
		}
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
					|| (Trajectory != EWSFProjectileTrajectory::None && !HasUnitSight(UnitIdx, TrackedTarget)))
				{
					Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
				}
			}
		}
		return;
	}

	const FWSFFactionId AttackerFaction = Units.FactionId[UnitIdx];
	if (bWatching)
	{
		CombatTrace.Check = ECheck::NoTarget;
	}

	const FAttackSource Source{UnitIdx, SqIdx, Preferred, AttackerPos, AttackerCellCoord, AttackerCell,
		Mode, Trajectory, AttackerFaction, bWatching};
	if (Trajectory == EWSFProjectileTrajectory::None)
	{
		TryMeleeAttack(Source, Step);
	}
	else
	{
		TryRangedAttack(Source, Step);
	}
}

void FWSFBattleSimulation::TryMeleeAttack(const FAttackSource& Source, const FCombatStep& Step)
{
	using ECheck = FWSFCombatTrace::ECheck;
	const int32 UnitIdx = Source.UnitIdx;
	// 目标过了距离与遮挡检查才需要展开身体方向。每名攻击者每步最多计算一次，扇区边缘允许出手。
	// 角度只限制出手，不限制索敌。保留扇区外的目标供下一步转向，等待期间不扣冷却或消耗弹药。
	FVector2f Forward = FVector2f::ZeroVector;
	// 近战按接触范围检索相邻单位。
	const float BaseReach = Units.AttackRange[UnitIdx];
	const float QueryReach = BaseReach + Units.Radius[UnitIdx];

	QueryNeighborScratch.Reset();
	SpatialHash.QueryOverlappingDiscs(Source.Position, QueryReach, Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitIdx);

	int32 PrimaryTarget = INDEX_NONE;
	float PrimaryDistSq = MAX_FLT;
	bool bPrimaryInArc = false;

	// 近邻查询只提供候选。可打击角度、原目标、距离、稳定编号依次裁决。
	for (int32 CandidateIdx : QueryNeighborScratch)
	{
		if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Source.Faction)
		{
			continue;
		}

		const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
		const float DistSq = FVector2f::DistSquared(Source.Position, Units.Pos2D[CandidateIdx]);
		if (DistSq > (MaxStrikeDist * MaxStrikeDist)
			|| (Source.Mode && Source.Mode->MinimumRange > 0 && DistSq < FMath::Square(Source.Mode->MinimumRange + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx]))
			|| !ObstacleField.CanInteractLocally(BattleField, Source.Position, Units.Pos2D[CandidateIdx]))
		{
			continue;
		}

		const FIntPoint TargetCellCoord = BattleField.WorldToCell(Units.Pos2D[CandidateIdx]);
		if (BattleField.IsValidCell(TargetCellCoord))
		{
			const FWSFBattleCell& TargetCell = BattleField.GetCell(TargetCellCoord);
			if (FMath::Abs(Source.Cell.BaseHeight - TargetCell.BaseHeight) > WSFBattleSimInternal::DefaultMaxClimbDelta)
			{
				continue;
			}
		}

		// 更近的身后目标留给转向系统跟踪。已有合法正面目标时，不能仅因首选目标在身后就空过出手机会。
		const bool bInArc = Source.InAttackArc(Units, Forward, (Units.Pos2D[CandidateIdx] - Source.Position).GetSafeNormal());
		const bool bNearer = DistSq < PrimaryDistSq || (DistSq == PrimaryDistSq && CandidateIdx < PrimaryTarget);
		const bool bPrefer = CandidateIdx == Source.Preferred || (PrimaryTarget != Source.Preferred && bNearer);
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
		const FVector2f ToPrimary = (Units.Pos2D[PrimaryTarget] - Source.Position).GetSafeNormal();
		if (!bPrimaryInArc || !FinishPreparation(UnitIdx, PrimaryTarget, Source.Mode))
		{
			if (Source.bWatching)
			{
				CombatTrace.Check = !bPrimaryInArc ? ECheck::Turning : ECheck::Preparing;
			}
			return;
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
					(Source.Cell.BaseHeight - BattleField.GetCell(VictimCellCoord).BaseHeight)
						/ WSFBattleSimInternal::HighGroundElevationUnitCm,
					0.0f,
					3.0f);
				if (ElevAdvTiers > 0.0f)
				{
					Dmg *= (1.0f + ElevAdvTiers * Step.HighGroundDmgPerCliff);
				}
			}

			const int32 VictimSq = Units.SquadIndex[VictimIdx];
			if (Squads.IsValidIndex(Source.SqIdx) && Squads.IsValidIndex(VictimSq))
			{
				const FGameplayTag& VictimCat = Squads[VictimSq].TroopCategoryTag;
				if (VictimCat.IsValid() && Squads[Source.SqIdx].CounterBonusTargets.HasTag(VictimCat))
				{
					Dmg *= 1.35f;
				}
			}
			return Dmg;
		};

		if (UnitIdx == CombatTrace.Source)
		{
			CombatTrace.Begin(PrimaryTarget, ObservationFrame, 0);
			CombatTrace.Check = ECheck::Released;
			CombatTrace.HitUnit = PrimaryTarget;
			CombatTrace.End = ObservationFrame;
		}
		ApplyCombatDamageToUnit(Step,
			UnitIdx, Source.Faction, Source.Position, PrimaryTarget, ComputeMeleeDamageAgainst(PrimaryTarget, 1.0f), false);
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
					|| !Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Source.Faction)
				{
					continue;
				}
				const float MaxStrikeDist = BaseReach + Units.Radius[UnitIdx] + Units.Radius[CandidateIdx];
				if (FVector2f::DistSquared(Source.Position, Units.Pos2D[CandidateIdx]) <= (MaxStrikeDist * MaxStrikeDist))
				{
					const FVector2f ToExtra = (Units.Pos2D[CandidateIdx] - Source.Position).GetSafeNormal();
					if (FVector2f::DotProduct(ToPrimary, ToExtra) >= 0.45f && Source.InAttackArc(Units, Forward, ToExtra)
						&& ObstacleField.CanInteractLocally(BattleField, Source.Position, Units.Pos2D[CandidateIdx]))
					{
						ApplyCombatDamageToUnit(Step,
							UnitIdx, Source.Faction, Source.Position, CandidateIdx, ComputeMeleeDamageAgainst(CandidateIdx, 0.72f), false);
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

void FWSFBattleSimulation::ApplyCombatDamageToUnit(
	const FCombatStep& Step, int32 AttackerIdx, FWSFFactionId AttackerFaction, FVector2f AttackSourcePos,
	int32 TargetIdx, float RawDamage, bool bIsRangedHit, bool bObservedImpact)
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
		if (const auto* Mixed = MixedProperties(BattleField.GetCellIndex(TargetCellCoord)))
		{
			DefenseMult = FMath::Max(.25f, Mixed->Defense);
		}
		else if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex)
			&& TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
		{
			DefenseMult = FMath::Max(0.25f, TerrainPalette[TargetCell.TerrainPaletteIndex]->MeleeDefenseMultiplier);
		}
	}

	// 从受击者指向攻击来源，与本步身体正前方做平面点积。两点重合时没有有效来向，不计侧背惩罚。
	const int32 TargetSqIdx = Units.SquadIndex[TargetIdx];
	using ESide = FWSFCombatTrace::ESide;
	ESide Direction = ESide::Unknown;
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
			Direction = ESide::Front;
			// 盾牌只遮护正面，不能借举盾获得长柄武器的冲锋反制。
			if (IsUnitShielding(TargetIdx))
			{
				const float Scale = ActiveRuleConfig ? ActiveRuleConfig->ShieldFrontDamageScale : 0.6f;
				DirectionalDmgMult = FMath::IsFinite(Scale) ? FMath::Clamp(Scale, 0.0f, 1.0f) : 0.6f;
			}
		}
		else if (-Dot >= RearCos - ProjectionTolerance)
		{
			Direction = ESide::Rear;
			DirectionalDmgMult = Defense && Defense->RearDamageMultiplier >= 1.0f ? Defense->RearDamageMultiplier : Step.RearDamage;
			MoraleShockMult = Defense && Defense->RearMoraleShockMultiplier >= 0.0f ? Defense->RearMoraleShockMultiplier : Step.RearShock;
		}
		else
		{
			Direction = ESide::Flank;
			DirectionalDmgMult = Defense && Defense->FlankDamageMultiplier >= 1.0f ? Defense->FlankDamageMultiplier : Step.FlankDamage;
			MoraleShockMult = Defense && Defense->FlankMoraleShockMultiplier >= 0.0f ? Defense->FlankMoraleShockMultiplier : Step.FlankShock;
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
			const float VulnMult = FMath::Lerp(1.1f, Step.SurroundStaggerMax, EncircleAlpha);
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

	const float Before = Defense ? Squads[TargetSqIdx].CurrentMorale : 0.0f;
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
		const int32 CreditedSquad = bEnemyHit && AttackerIdx != INDEX_NONE ? Units.SquadIndex[AttackerIdx] : INDEX_NONE;
		ResolveUnitDeath(TargetIdx, FMath::Max(1.0f, MoraleShockMult), CreditedSquad);
	}
	if (CombatTrace.Source != INDEX_NONE && CombatTrace.Source == AttackerIdx
		&& (!bIsRangedHit || bObservedImpact) && CombatTrace.Victim == INDEX_NONE)
	{
		CombatTrace.Victim = TargetIdx;
		CombatTrace.Direction = Direction;
		CombatTrace.Multiplier = DirectionalDmgMult;
		CombatTrace.Damage = FinalDamage;
		CombatTrace.MoraleLoss = Defense ? Before - Squads[TargetSqIdx].CurrentMorale : 0.0f;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

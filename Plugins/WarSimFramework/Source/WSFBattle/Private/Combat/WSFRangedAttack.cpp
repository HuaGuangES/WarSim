// Copyright WarSim Team. All Rights Reserved.

// 远程射程、候选抽样与发射。命中前不结算伤害，弹体从本步起参与扫掠。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Combat/WSFCombatStep.h"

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

void FWSFBattleSimulation::TryRangedAttack(const FAttackSource& Source, const FCombatStep& Step)
{
	using ECheck = FWSFCombatTrace::ECheck;
	const int32 UnitIdx = Source.UnitIdx;
	// 远程分为平射与抛射两条轨迹。
	const FWSFSquadRuntime& AttackerSquad = Squads[Source.SqIdx];
	if (Step.MaxReach > 0 && (Source.Mode || IsTacticalUnit(UnitIdx)) && !HasFiringSpace(UnitIdx, Step.MaxReach, Source.Mode))
	{
		if (Source.bWatching)
		{
			CombatTrace.Check = ECheck::Space;
		}
		return;
	}
	const float BaseRange = Units.AttackRange[UnitIdx];

	// 候选位置尚未确定时取可能的最大正向加成。整体抬升或下沉地图不能改变候选集。
	const float MaxElevationScale = 1.0f + WSFBattleSimInternal::MaxRangeElevationTiers
		* FMath::Max(0.0f, Step.HighGroundRangePerCliff);
	const float MaxWindScale = Source.Trajectory == EWSFProjectileTrajectory::ParabolicArc
		? 1.0f + FMath::Max(0.0f, Environment.WindStrength * Step.DownwindArcBonus)
		: 1.0f;
	const float MaxSearchRange = BaseRange * MaxElevationScale * MaxWindScale;

	int32 ChosenTarget = INDEX_NONE;
	float ChosenRange = 0.0f;
	float ChosenTargetDistSq = MAX_FLT;

	const FTacticalEnemyKey AssignedEnemy = IsTacticalUnit(UnitIdx) ? TacticalUnits[UnitIdx].AssignedEnemy : FTacticalEnemyKey{};
	auto TryAcceptRangedCandidate = [&](int32 CandidateIdx)
	{
		if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Source.Faction)
		{
			return;
		}

		if (AssignedEnemy.IsSet() && TacticalEnemyKey(CandidateIdx) != AssignedEnemy)
		{
			return;
		}
		const FVector2f CandidatePos = Units.Pos2D[CandidateIdx];
		const float DistSq = FVector2f::DistSquared(Source.Position, CandidatePos);
		if (DistSq > (MaxSearchRange * MaxSearchRange) || DistSq < 100.0f
			|| (Source.Mode && DistSq < FMath::Square(Source.Mode->MinimumRange)))
		{
			return;
		}

		const FIntPoint TargetCellCoord = BattleField.WorldToCell(CandidatePos);
		const float TargetBaseHeight = BattleField.IsValidCell(TargetCellCoord)
			? BattleField.GetCell(TargetCellCoord).BaseHeight
			: 0.0f;
		const float EffectiveRange = WSFBattleSimInternal::EvaluateRangedDistance(
			BaseRange, Source.Trajectory, Source.Cell.BaseHeight - TargetBaseHeight, CandidatePos - Source.Position,
			Step.HighGroundRangePerCliff, Step.WindDirNorm, Environment.WindStrength, Step.DownwindArcBonus);

		// 首选目标一旦通过视野检查就锁定。其余同距目标保持首次采样顺序。
		if (DistSq <= (EffectiveRange * EffectiveRange)
			&& (ChosenTarget == INDEX_NONE || (ChosenTarget != Source.Preferred && DistSq < ChosenTargetDistSq))
			&& HasUnitSight(UnitIdx, CandidateIdx))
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

	if (Source.Preferred != INDEX_NONE)
	{
		TryAcceptRangedCandidate(Source.Preferred);
	}
	// 随机抽样只用来寻找新目标。转身尚未结束时先复核原目标，避免混战中每帧改瞄另一侧。
	if (ChosenTarget == INDEX_NONE && Units.LastTargetUnitIndex[UnitIdx] != INDEX_NONE)
	{
		TryAcceptRangedCandidate(Units.LastTargetUnitIndex[UnitIdx]);
	}
	// 已指派主敌时无需遍历其他军团，独立武将也不会与未指派混淆。
	if (ChosenTarget == INDEX_NONE && AssignedEnemy.IsSet())
	{
		if (AssignedEnemy.IsHero())
		{
			TryAcceptRangedCandidate(Heroes[AssignedEnemy.HeroIndex()].UnitSoAIndex);
		}
		else
		{
			SampleSquadForTarget(Squads[AssignedEnemy.SquadIndex()]);
		}
	}
	if (ChosenTarget == INDEX_NONE && !AssignedEnemy.IsSet() && Squads.IsValidIndex(AttackerSquad.TargetEnemySquadIndex))
	{
		SampleSquadForTarget(Squads[AttackerSquad.TargetEnemySquadIndex]);
	}

	if (ChosenTarget == INDEX_NONE && !AssignedEnemy.IsSet())
	{
		for (const FWSFSquadRuntime& EnemySquad : Squads)
		{
			if (EnemySquad.FactionId != Source.Faction && EnemySquad.AliveCount > 0)
			{
				const float AnchorDistSq = FVector2f::DistSquared(Source.Position, EnemySquad.AnchorPos2D);
				if (AnchorDistSq <= FMath::Square(MaxSearchRange + 450.0f))
				{
					SampleSquadForTarget(EnemySquad);
				}
			}
		}
	}

	if (!AssignedEnemy.IsSet())
	{
		for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
		{
			if (EnemyHero.FactionId != Source.Faction
				&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
				&& Units.bAlive[EnemyHero.UnitSoAIndex])
			{
				TryAcceptRangedCandidate(EnemyHero.UnitSoAIndex);
			}
		}
	}

	Units.LastTargetUnitIndex[UnitIdx] = ChosenTarget;

	if (ChosenTarget != INDEX_NONE)
	{
		FireAtTarget(Source, Step, ChosenTarget, ChosenRange);
	}
}

void FWSFBattleSimulation::FireAtTarget(
	const FAttackSource& Source, const FCombatStep& Step, int32 ChosenTarget, float ChosenRange)
{
	using ECheck = FWSFCombatTrace::ECheck;
	const int32 UnitIdx = Source.UnitIdx;
	const FWSFSquadRuntime& AttackerSquad = Squads[Source.SqIdx];
	FVector2f Forward = FVector2f::ZeroVector;
	const FVector2f TargetPos = Units.Pos2D[ChosenTarget];
	// 先检查真实目标，再计算提前量与散布。瞄准误差不能改变身体朝向或触发重复抽样。
	const bool bFacingTarget = Source.InAttackArc(Units, Forward, (TargetPos - Source.Position).GetSafeNormal());
	if (!bFacingTarget || !FinishPreparation(UnitIdx, ChosenTarget, Source.Mode))
	{
		if (Source.bWatching)
		{
			CombatTrace.Check = !bFacingTarget ? ECheck::Turning : ECheck::Preparing;
		}
		return;
	}
	const FIntPoint TargetCellCoord = BattleField.WorldToCell(TargetPos);
	const FWSFBattleCell TargetCell = BattleField.IsValidCell(TargetCellCoord)
		? BattleField.GetCell(TargetCellCoord)
		: FWSFBattleCell();

	const float ElevDeltaTiers = FMath::Clamp(
		(Source.Cell.BaseHeight - TargetCell.BaseHeight) / WSFBattleSimInternal::HighGroundElevationUnitCm,
		-2.0f,
		3.0f);
	const float ElevDmgBonus = 1.0f + FMath::Max(0.0f, ElevDeltaTiers) * Step.HighGroundDmgPerCliff;

	// 浓烟已在索敌阶段拦截，仍可见的燃烧格保留原有散射惩罚。
	float AccuracyPenalty = 0.0f;
	if (ElevDeltaTiers < 0.0f)
	{
		AccuracyPenalty += Step.LowToHighAccPenalty * (-ElevDeltaTiers);
	}

	const FIntPoint MidCellCoord = BattleField.WorldToCell((Source.Position + TargetPos) * 0.5f);
	const bool bSmokeOccluded = (BattleField.IsValidCell(Source.CellCoord)
		&& GetCellElement(Source.CellCoord).IsSmokeObscured())
		|| (BattleField.IsValidCell(TargetCellCoord) && GetCellElement(TargetCellCoord).IsSmokeObscured())
		|| (BattleField.IsValidCell(MidCellCoord) && GetCellElement(MidCellCoord).IsSmokeObscured());
	if (bSmokeOccluded)
	{
		AccuracyPenalty += 0.35f;
	}

	if (const auto* Mixed = BattleField.IsValidCell(TargetCellCoord)
		? MixedProperties(BattleField.GetCellIndex(TargetCellCoord)) : nullptr)
	{
		AccuracyPenalty += Mixed->Evasion;
	}
	else if (TerrainPalette.IsValidIndex(TargetCell.TerrainPaletteIndex)
		&& TerrainPalette[TargetCell.TerrainPaletteIndex] != nullptr)
	{
		AccuracyPenalty += TerrainPalette[TargetCell.TerrainPaletteIndex]->RangedEvasionBonus;
	}
	// 区域掩护影响瞄准散布；视线由原有的地形、障碍、照明与烟雾检测继续决定。
	if (BattleField.IsValidCell(TargetCellCoord))
	{
		const auto Cover = EnvironmentSimulator.GetGroundCover(BattleField.GetCellIndex(TargetCellCoord));
		if (Cover.Evasion) { AccuracyPenalty += float(Cover.Evasion) / 255.f; }
	}

	AccuracyPenalty = FMath::Clamp(AccuracyPenalty, 0.0f, 0.85f);

	// 根据目标运动估算提前量，再按精度惩罚计算散布。
	FVector2f AimedXY = TargetPos + Units.Vel2D[ChosenTarget] * 0.25f;
	if (!bDisableScatter && AccuracyPenalty > 0.01f && RandomStream.NextFloat01() < AccuracyPenalty)
	{
		const float ScatterAngle = RandomStream.RandRangeFloat(0.0f, UE_TWO_PI);
		const float ScatterRadius = RandomStream.RandRangeFloat(95.0f, 160.0f + 220.0f * AccuracyPenalty);
		AimedXY += FVector2f(WSFFloatMath::CosRad(ScatterAngle), WSFFloatMath::SinRad(ScatterAngle)) * ScatterRadius;
	}

	Units.AnimState[UnitIdx] = EWSFUnitAnimState::Attack;
	Units.AttackCooldown[UnitIdx] = Units.AttackInterval[UnitIdx];

	const float StartZ = SampleSurfaceHeight(Source.Position) + 95.0f;
	const float TargetZ = SampleSurfaceHeight(AimedXY)
		+ ((Source.Trajectory == EWSFProjectileTrajectory::DirectFlat) ? 68.0f : 15.0f);

	float ProjDamage = Units.AttackDamage[UnitIdx] * ElevDmgBonus;
	const int32 ChosenSq = Units.SquadIndex[ChosenTarget];
	if (Squads.IsValidIndex(ChosenSq)
		&& Squads[ChosenSq].TroopCategoryTag.IsValid()
		&& AttackerSquad.CounterBonusTargets.HasTag(Squads[ChosenSq].TroopCategoryTag))
	{
		ProjDamage *= 1.30f;
	}

	FWSFProjectileInstance Proj;
	Proj.PrevPos3D = FVector3f(Source.Position.X, Source.Position.Y, StartZ);
	Proj.Pos3D = Proj.PrevPos3D;
	Proj.SourceFactionId = Source.Faction;
	Proj.SourceUnitIndex = UnitIdx;
	Proj.TrajectoryType = Source.Trajectory;
	Proj.Damage = ProjDamage;
	Proj.bActive = true;

	const float ProjSpeed = Source.Mode ? Source.Mode->ProjectileSpeed : AttackerSquad.ProjectileSpeed;
	if (Source.Trajectory == EWSFProjectileTrajectory::DirectFlat)
	{
		const FVector3f Delta3D(AimedXY.X - Source.Position.X, AimedXY.Y - Source.Position.Y, TargetZ - StartZ);
		Proj.Vel3D = Delta3D.GetSafeNormal() * ProjSpeed;
		Proj.SplashRadius = 0.0f;
		Proj.KnockbackImpulse = 40.0f;
		Proj.bBreaksFrozenIce = false;
		Proj.RemainingLifetime = FMath::Clamp(ChosenRange / ProjSpeed + 0.5f, 0.8f, 3.5f);
	}
	else // 抛射轨迹
	{
		const FVector2f DeltaXY = AimedXY - Source.Position;
		const float HorizDist = FMath::Max(60.0f, DeltaXY.Size());
		const float HorizSpeed = ProjSpeed * 0.82f;
		const float FlightTime = FMath::Clamp(HorizDist / HorizSpeed, 0.30f, 3.8f);

		const FVector2f VelXY = DeltaXY / FlightTime;
		// 推进采用先扣重力再位移的固定步积分。第 n 步累计下降 g·dt²·n(n+1)/2，
		// 因此反解初速度时应补回半步重力，避免射程越远越早落地。技能自带的初速度不参与反解。
		const float VelZ = ((TargetZ - StartZ) + 0.5f
			* WSFBattleSimInternal::ProjectileGravityZ * FlightTime * (FlightTime + Step.FixedDt)) / FlightTime;

		Proj.Vel3D = FVector3f(VelXY.X, VelXY.Y, VelZ);

		const bool bHeavySiegeShot = WSFBattleSimInternal::IsSiegeSquad(AttackerSquad)
			|| Units.AttackDamage[UnitIdx] >= 45.0f;
		// 已配置的武器模式允许明确禁用溅射、击退或破冰。旧兵种沿用重击默认值。
		if (Source.Mode)
		{
			Proj.SplashRadius = Source.Mode->SplashRadius;
			Proj.KnockbackImpulse = Source.Mode->KnockbackImpulse;
			Proj.bBreaksFrozenIce = Source.Mode->bBreaksFrozenIce;
		}
		else
		{
			Proj.SplashRadius = bHeavySiegeShot ? 190.0f : 0.0f;
			Proj.KnockbackImpulse = bHeavySiegeShot ? 340.0f : 0.0f;
			Proj.bBreaksFrozenIce = bHeavySiegeShot;
		}
		Proj.RemainingLifetime = FlightTime + 1.2f;
	}

	if (UnitIdx == CombatTrace.Source)
	{
		Proj.Observation = ++ObservationSerial;
		CombatTrace.Begin(ChosenTarget, ObservationFrame, Proj.Observation);
		CombatTrace.Check = ECheck::Released;
		CombatTrace.Trajectory = Source.Trajectory;
		CombatTrace.Path.Add(Proj.Pos3D);
	}
	Projectiles.Add(Proj);
	if (IsTacticalUnit(UnitIdx))
	{
		auto& Execution = TacticalUnits[UnitIdx].Execution;
		Execution.Attack = EWSFBehaviorAttack::Ranged;
		Execution.Target = ChosenTarget;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

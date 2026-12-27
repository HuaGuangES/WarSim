// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleSimInternal
{
	/** 高差加成的封顶档数。粗筛只用这个上界，不能假定战场最低点在某个固定海拔。 */
	static constexpr float MaxRangeElevationTiers = 3.0f;

	/** 高度在格心之间按双线性插值，材质在格边切换。按半格分段后，沿射线的净空是二次函数。
	 *  每段只检查端点与可能的内部极小值，首次穿越时才细分。射速不受固定采样次数限制。
	 *  此处还需按弹道选择水面或陆地，并检查地表配置，不改变通用视线射线的端点约定。 */
	static void SweepProjectileSurface(const FWSFBattleSimulation& Sim, const FWSFProjectileInstance& Shot,
		bool bFlat, FWSFSpatialRayHit3D& Hit)
	{
		const auto& Field = Sim.GetBattleField();
		const auto& Palette = Sim.GetTerrainPalette();
		const FVector3f Start = Shot.PrevPos3D;
		const FVector3f End = Shot.Pos3D;
		const float Step = Field.CellSize * 0.5f;
		const float Limit = Hit.HitFraction;
		if (!Field.IsValidGrid() || Limit <= 0.0f)
		{
			return;
		}
		const auto Gap = [&](float T)
		{
			const FVector3f P = FMath::Lerp(Start, End, T);
			const FVector2f XY(P.X, P.Y);
			return P.Z - (bFlat ? Field.SampleGroundHeight(XY) + 20.0f : Sim.SampleSurfaceHeight(XY));
		};
		const auto Stop = [&](float T)
		{
			if (!Hit.bBlocked || T < Hit.HitFraction)
			{
				Hit.bBlocked = true;
				Hit.HitFraction = T;
				Hit.HitObstacleId = FWSFObstacleId::Invalid();
			}
		};

		// 只需穿越场内格线。场外地表采样钳制在最外一行或一列，仍可沿另一轴改变。
		struct FAxis
		{
			float Next = MAX_flt;
			float Stride = 0;
			int32 Remaining = 0;
			void Advance() { Next = --Remaining > 0 ? Next + Stride : MAX_flt; }
		};
		const auto Axis = [Step](float A, float B, float Origin, int32 Count)
		{
			FAxis Result;
			if (A != B)
			{
				const float U = (A - Origin) / Step;
				const int32 Line = B > A ? FMath::Max(0, FMath::FloorToInt(U) + 1)
					: FMath::Min(Count, FMath::CeilToInt(U) - 1);
				if (Line >= 0 && Line <= Count)
				{
					Result.Next = FMath::Max(0.0f, (Origin + Line * Step - A) / (B - A));
					Result.Stride = Step / FMath::Abs(B - A);
					Result.Remaining = B > A ? Count - Line + 1 : Line + 1;
				}
			}
			return Result;
		};
		auto X = Axis(Start.X, End.X, Field.Origin2D.X, 2 * Field.GridWidth);
		auto Y = Axis(Start.Y, End.Y, Field.Origin2D.Y, 2 * Field.GridHeight);
		float T0 = 0.0f;
		float G0 = Gap(T0);
		if (G0 <= 0.0f)
		{
			// 技能可能直接生成贴地的范围弹。沿用该步终点结算，前方实体仍优先拦截。
			if (Gap(Limit) <= 0.0f)
			{
				Stop(Limit);
				return;
			}
		}
		while (T0 < Limit)
		{
			const float T1 = FMath::Min(Limit, FMath::Min(X.Next, Y.Next));
			if (T1 == X.Next) { X.Advance(); }
			if (T1 == Y.Next) { Y.Advance(); }
			if (T1 <= T0)
			{
				continue;
			}
			const float Mid = (T0 + T1) * 0.5f;
			if (bFlat && !Palette.IsEmpty())
			{
				const FVector3f P = FMath::Lerp(Start, End, Mid);
				const FIntPoint Cell = Field.WorldToCell({P.X, P.Y});
				if (Field.IsValidCell(Cell))
				{
					const int32 Index = Field.GetCell(Cell).TerrainPaletteIndex;
					if (Palette.IsValidIndex(Index) && Palette[Index] && Palette[Index]->bBlocksDirectProjectiles)
					{
						Stop(T0);
						return;
					}
				}
			}
			const float G1 = Gap(T1);
			float Below = T1;
			bool bCrossed = G1 <= 0.0f;
			if (!bCrossed && G0 > 0.0f && Start.X != End.X && Start.Y != End.Y)
			{
				// 两端都在上方时仍可能掠过格内高点。用局部参数 u∈[0,1] 恢复净空 Au²+Bu+G0。
				const float A = 2.0f * (G0 + G1 - 2.0f * Gap(Mid));
				const float B = G1 - G0 - A;
				if (B < 0.0f && -B < 2.0f * A)
				{
					Below = FMath::Lerp(T0, T1, -B / (2.0f * A));
					bCrossed = Gap(Below) <= 0.0f;
				}
			}
			if (bCrossed && G0 > 0.0f)
			{
				float Above = T0;
				for (int32 I = 0; I < 10; ++I)
				{
					const float Probe = (Above + Below) * 0.5f;
					if (Gap(Probe) > 0.0f) { Above = Probe; }
					else { Below = Probe; }
				}
				Stop(Below);
				return;
			}
			T0 = T1;
			G0 = G1;
		}
	}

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

bool FWSFBattleSimulation::ShatterIceCircle(FVector2f Center, float Radius)
{
	if (CurrentPhase != EWSFBattlePhase::CombatActive || bInFixedTick || bDispatchingSkill
		|| !FMath::IsFinite(Radius) || Radius <= 0.0f || Center.ContainsNaN())
	{
		return false;
	}
	if (!ResolveIceImpact(Center, Radius, [this](int32 Unit, float Damage)
	{
		ApplyEnvironmentImpact(Unit, Damage, 0.0f);
	}))
	{
		return false;
	}
	RefreshVisibility();
	return true;
}

// 水文求解器返回达到落水风险线的破冰格。按格查询局部成员，位置归属格唯一，
// 不会因大圆盘横跨多个破口重复扣血。伤害归属交给调用方，保留弹体攻击者和阵营。
bool FWSFBattleSimulation::ResolveIceImpact(FVector2f ImpactXY, float ShatterRadius, TFunctionRef<void(int32, float)> OnFall)
{
	if (!BattleField.IsValidGrid() || !EnvironmentSimulator.Toggles.bEnableHydrology) { return false; }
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
					OnFall(PlungedUnit, DrownDmg);
				}
			}
		}

		EnvironmentSimulator.RefreshHazardCosts(BattleField);
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		return true;
	}
	return false;
}

void FWSFBattleSimulation::StepUnitCombatAndProjectiles(float FixedDt)
{
#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasureCombat(TestProbe.CombatSeconds);
#endif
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

	// 同一射手可同时有多枚在途投射物，只有当前观察序号的结算能写入记录。
	bool bObservedImpact = false;
	auto ApplyCombatDamageToUnit =
		[this, FlankDamage, RearDamage, FlankShock, RearShock, SurroundStaggerMax, &GrantCombatRage, &bObservedImpact](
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
				DirectionalDmgMult = Defense && Defense->RearDamageMultiplier >= 1.0f ? Defense->RearDamageMultiplier : RearDamage;
				MoraleShockMult = Defense && Defense->RearMoraleShockMultiplier >= 0.0f ? Defense->RearMoraleShockMultiplier : RearShock;
			}
			else
			{
				Direction = ESide::Flank;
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
		if (CombatTrace.Source != INDEX_NONE && CombatTrace.Source == AttackerIdx
			&& (!bIsRangedHit || bObservedImpact) && CombatTrace.Victim == INDEX_NONE)
		{
			CombatTrace.Victim = TargetIdx;
			CombatTrace.Direction = Direction;
			CombatTrace.Multiplier = DirectionalDmgMult;
			CombatTrace.Damage = FinalDamage;
			CombatTrace.MoraleLoss = Defense ? Before - Squads[TargetSqIdx].CurrentMorale : 0.0f;
		}
	};

	// 1. 处理近战、远程发射与 F4 实时目标追踪。
	const float MaxReach = TacticalGroups.IsEmpty() && WeaponClocks.IsEmpty() ? 0.0f : MaxMeleeReach();
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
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
			continue;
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
		if (bWatching)
		{
			CombatTrace.Check = ECheck::NoTarget;
		}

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
					if (bWatching)
					{
						CombatTrace.Check = !bPrimaryInArc ? ECheck::Turning : ECheck::Preparing;
					}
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

				if (UnitIdx == CombatTrace.Source)
				{
					CombatTrace.Begin(PrimaryTarget, ObservationFrame, 0);
					CombatTrace.Check = ECheck::Released;
					CombatTrace.HitUnit = PrimaryTarget;
					CombatTrace.End = ObservationFrame;
				}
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
				if (bWatching)
				{
					CombatTrace.Check = ECheck::Space;
				}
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

			const int32 AssignedEnemy = IsTacticalUnit(UnitIdx) ? TacticalUnits[UnitIdx].AssignedEnemy : INDEX_NONE;
			auto TryAcceptRangedCandidate = [&](int32 CandidateIdx)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == AttackerFaction)
				{
					return;
				}

				if (AssignedEnemy != INDEX_NONE && TacticalEnemyKey(CandidateIdx) != AssignedEnemy)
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

			if (Preferred != INDEX_NONE)
			{
				TryAcceptRangedCandidate(Preferred);
			}
			// 随机抽样只用来寻找新目标。转身尚未结束时先复核原目标，避免混战中每帧改瞄另一侧。
			if (ChosenTarget == INDEX_NONE && Units.LastTargetUnitIndex[UnitIdx] != INDEX_NONE)
			{
				TryAcceptRangedCandidate(Units.LastTargetUnitIndex[UnitIdx]);
			}
			// 已指派主敌时无需遍历其他军团，独立武将也不会与未指派混淆。
			if (ChosenTarget == INDEX_NONE && AssignedEnemy != INDEX_NONE)
			{
				if (AssignedEnemy >= 0) { SampleSquadForTarget(Squads[AssignedEnemy]); }
				else { TryAcceptRangedCandidate(Heroes[-2 - AssignedEnemy].UnitSoAIndex); }
			}
			if (ChosenTarget == INDEX_NONE && AssignedEnemy == INDEX_NONE && Squads.IsValidIndex(AttackerSquad.TargetEnemySquadIndex))
			{
				SampleSquadForTarget(Squads[AttackerSquad.TargetEnemySquadIndex]);
			}

			if (ChosenTarget == INDEX_NONE && AssignedEnemy == INDEX_NONE)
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

			if (AssignedEnemy == INDEX_NONE)
			{
				for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
				{
					if (EnemyHero.FactionId != AttackerFaction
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
				const FVector2f TargetPos = Units.Pos2D[ChosenTarget];
				// 先检查真实目标，再计算提前量与散布。瞄准误差不能改变身体朝向或触发重复抽样。
				const bool bFacingTarget = InAttackArc((TargetPos - AttackerPos).GetSafeNormal());
				if (!bFacingTarget || !FinishPreparation(UnitIdx, ChosenTarget, Mode))
				{
					if (bWatching)
					{
						CombatTrace.Check = !bFacingTarget ? ECheck::Turning : ECheck::Preparing;
					}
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
				if (!bDisableScatter && AccuracyPenalty > 0.01f && RandomStream.NextFloat01() < AccuracyPenalty)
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
					// 推进采用先扣重力再位移的固定步积分。第 n 步累计下降 g·dt²·n(n+1)/2，
					// 因此反解初速度时应补回半步重力，避免射程越远越早落地。技能自带的初速度不参与反解。
					const float VelZ = ((TargetZ - StartZ) + 0.5f
						* WSFBattleSimInternal::ProjectileGravityZ * FlightTime * (FlightTime + FixedDt)) / FlightTime;

					Proj.Vel3D = FVector3f(VelXY.X, VelXY.Y, VelZ);

					const bool bHeavySiegeShot = WSFBattleSimInternal::IsSiegeSquad(AttackerSquad)
						|| Units.AttackDamage[UnitIdx] >= 45.0f;
					Proj.SplashRadius = Mode ? Mode->SplashRadius : bHeavySiegeShot ? 190.0f : 0.0f;
					Proj.KnockbackImpulse = Mode ? Mode->KnockbackImpulse : bHeavySiegeShot ? 340.0f : 0.0f;
					Proj.bBreaksFrozenIce = Mode ? Mode->bBreaksFrozenIce : bHeavySiegeShot;
					Proj.RemainingLifetime = FlightTime + 1.2f;
				}

				if (UnitIdx == CombatTrace.Source)
				{
					Proj.Observation = ++ObservationSerial;
					CombatTrace.Begin(ChosenTarget, ObservationFrame, Proj.Observation);
					CombatTrace.Check = ECheck::Released;
					CombatTrace.Trajectory = Trajectory;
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


	// 接触余量允许擦边命中，但不提供穿透力。仅在命中点处于余量带时，
	// 检查从该点到真实圆盘最近边缘的短线段，避免薄墙背后的单位先于墙被判中。
	const auto IsMarginBlocked = [this](int32 Unit, const FVector3f& Point)
	{
		const uint8 Mask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile);
		if (!ObstacleField.HasActiveShapeLayers(Mask))
		{
			return false;
		}
		const FVector2f Center = Units.Pos2D[Unit];
		const FVector2f Delta = Center - FVector2f(Point.X, Point.Y);
		const float DistSq = Delta.SizeSquared();
		if (DistSq <= FMath::Square(Units.Radius[Unit]))
		{
			return false;
		}
		const FVector2f Nearest = Center - Delta * (Units.Radius[Unit] / FMath::Sqrt(DistSq));
		FWSFSpatialRayHit3D Hit;
		return ObstacleField.RaycastShapes3D(Point, FVector3f(Nearest.X, Nearest.Y, Point.Z), Mask, Hit);
	};

	for (FWSFProjectileInstance& Proj : Projectiles)
	{
		if (!Proj.bActive)
		{
			continue;
		}

		Proj.PrevPos3D = Proj.Pos3D;
		bObservedImpact = Proj.Observation != 0 && Proj.Observation == CombatTrace.Serial;
		Proj.RemainingLifetime -= FixedDt;
		if (Proj.RemainingLifetime <= 0.0f)
		{
			if (bObservedImpact)
			{
				CombatTrace.bExpired = true;
				CombatTrace.End = ObservationFrame;
			}
			Proj.bActive = false;
			continue;
		}

		const bool bFlat = Proj.TrajectoryType == EWSFProjectileTrajectory::DirectFlat;
		if (!bFlat)
		{
			// 保持原有半隐式积分及风偏。碰撞检查使用本逻辑步刚刚走过的线段，不重新瞄准。
			Proj.Vel3D.X += WindVector.X * (320.0f * DownwindArcBonus) * FixedDt;
			Proj.Vel3D.Y += WindVector.Y * (320.0f * DownwindArcBonus) * FixedDt;
			Proj.Vel3D.Z -= WSFBattleSimInternal::ProjectileGravityZ * FixedDt;
		}
		Proj.Pos3D += Proj.Vel3D * FixedDt;
		const FVector2f PrevXY(Proj.PrevPos3D.X, Proj.PrevPos3D.Y);
		const FVector2f CurXY(Proj.Pos3D.X, Proj.Pos3D.Y);
		const bool bOutside = CurXY.X < FieldMin.X || CurXY.X > FieldMax.X || CurXY.Y < FieldMin.Y || CurXY.Y > FieldMax.Y;

		// 两种弹道都按投射物通道扫掠全部高度。抛射上升段也可能撞墙或门楣。
		// 先确定最早遮挡的比例，再只从有效线段上选择敌人。不可先按终点越界丢弃高速弹。
		FWSFSpatialRayHit3D RayHit;
		ObstacleField.RaycastShapes3D(Proj.PrevPos3D, Proj.Pos3D, WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), RayHit);
		WSFBattleSimInternal::SweepProjectileSurface(*this, Proj, bFlat, RayHit);

		int32 HitEnemyIdx = INDEX_NONE;
		float FirstFraction = RayHit.HitFraction;
		if (bFlat || Proj.Vel3D.Z < 0.0f)
		{
			// 下落段和平射共用圆柱扫掠。水平粗筛仅访问短线段周围的两层空间哈希桶。
			// 余量、命中高度仍分别沿用两种弹道的取值，且用候选人脚下的实际高程。
			const float Margin = bFlat ? FlatContactMargin : DescendingContactMargin;
			const FVector2f EffectiveEndXY = FMath::Lerp(PrevXY, CurXY, FirstFraction);
			const FVector2f MidXY = (PrevXY + EffectiveEndXY) * 0.5f;
			const float HalfSeg = FVector2f::Distance(PrevXY, EffectiveEndXY) * 0.5f;
			QueryNeighborScratch.Reset();
			SpatialHash.QueryOverlappingDiscs(MidXY, HalfSeg + Margin, Units.Pos2D, Units.Radius, QueryNeighborScratch);

			const FVector2f Delta = CurXY - PrevXY;
			const float A = Delta.SizeSquared();
			const float DZ = Proj.Pos3D.Z - Proj.PrevPos3D.Z;
			for (int32 CandidateIdx : QueryNeighborScratch)
			{
				if (!Units.bAlive[CandidateIdx] || Units.FactionId[CandidateIdx] == Proj.SourceFactionId)
				{
					continue;
				}

				// 取水平圆盘和垂直躯干两个参数区间的交集。用入射时刻排序，大体型的近缘可能更早命中。
				const FVector2f UnitPos = Units.Pos2D[CandidateIdx];
				const FVector2f Offset = PrevXY - UnitPos;
				const float C = Offset.SizeSquared() - FMath::Square(Units.Radius[CandidateIdx] + Margin);
				float Enter = 0.0f;
				float Leave = FirstFraction;
				if (A > 1.0e-8f)
				{
					const float B = FVector2f::DotProduct(Offset, Delta);
					const float Disc = B * B - A * C;
					if (Disc < 0.0f)
					{
						continue;
					}
					const float Root = FMath::Sqrt(Disc);
					Enter = FMath::Max(Enter, (-B - Root) / A);
					Leave = FMath::Min(Leave, (-B + Root) / A);
					if (Enter > Leave)
					{
						continue;
					}
				}
				else if (C > 0.0f)
				{
					continue;
				}

				const float UnitBaseZ = SampleSurfaceHeight(UnitPos);
				const float Low = UnitBaseZ - (bFlat ? 15.0f : 0.0f);
				const float High = UnitBaseZ + (bFlat ? 165.0f : 135.0f);
				if (FMath::Abs(DZ) > 1.0e-7f)
				{
					const float T0 = (Low - Proj.PrevPos3D.Z) / DZ;
					const float T1 = (High - Proj.PrevPos3D.Z) / DZ;
					Enter = FMath::Max(Enter, FMath::Min(T0, T1));
					Leave = FMath::Min(Leave, FMath::Max(T0, T1));
				}
				else if (Proj.PrevPos3D.Z < Low || Proj.PrevPos3D.Z > High)
				{
					continue;
				}

				// 同时到达则优先实体遮挡，重叠敌人以稳定单位索引破同分。
				if (Enter <= Leave && (Enter < FirstFraction
					|| (Enter == FirstFraction && (HitEnemyIdx != INDEX_NONE ? CandidateIdx < HitEnemyIdx : !RayHit.bBlocked))))
				{
					if (IsMarginBlocked(CandidateIdx, FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, Enter)))
					{
						continue;
					}
					FirstFraction = Enter;
					HitEnemyIdx = CandidateIdx;
				}
			}
		}

		if (HitEnemyIdx == INDEX_NONE && !RayHit.bBlocked)
		{
			if (bObservedImpact)
			{
				CombatTrace.Path.Add(Proj.Pos3D);
				if (bOutside)
				{
					CombatTrace.End = ObservationFrame;
					CombatTrace.bExpired = true;
				}
			}
			Proj.bActive = !bOutside;
			continue;
		}
		Proj.Pos3D = FMath::Lerp(Proj.PrevPos3D, Proj.Pos3D, FirstFraction);
		if (bObservedImpact)
		{
			CombatTrace.End = ObservationFrame;
			CombatTrace.Path.Add(Proj.Pos3D);
			CombatTrace.HitUnit = HitEnemyIdx;
			if (HitEnemyIdx == INDEX_NONE)
			{
				CombatTrace.Obstacle = RayHit.HitObstacleId;
			}
		}
		if (HitEnemyIdx == INDEX_NONE && RayHit.HitObstacleId.IsValid())
		{
			// 实体截停弹丸。撞到墙面或悬空门楣不会在脚下的地表引爆、破冰或伤害墙后目标。
			Proj.bActive = false;
			continue;
		}

		if (bFlat)
		{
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
			}
		}
		else
		{
			const int32 DirectHitUnit = HitEnemyIdx;
			const FVector2f ImpactXY = (DirectHitUnit != INDEX_NONE)
				? Units.Pos2D[DirectHitUnit] : FVector2f(Proj.Pos3D.X, Proj.Pos3D.Y);
			const FVector2f ArcHorizDir = FVector2f(Proj.Vel3D.X, Proj.Vel3D.Y).GetSafeNormal();
			const int32 ValidAttacker = Units.bAlive.IsValidIndex(Proj.SourceUnitIndex) ? Proj.SourceUnitIndex : INDEX_NONE;
			const FVector2f SourcePrevXY = !ArcHorizDir.IsNearlyZero()
				? (ImpactXY - ArcHorizDir * 300.0f)
				: ((ValidAttacker != INDEX_NONE) ? Units.Pos2D[ValidAttacker] : FVector2f(Proj.PrevPos3D.X, Proj.PrevPos3D.Y));

			// 1. 先结算破冰，避免后续元素覆盖提前清除冰面标记。
			if (Proj.bBreaksFrozenIce || Proj.ApplyElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				const float Radius = FMath::Max(BattleField.CellSize * 0.85f, Proj.SplashRadius);
				ResolveIceImpact(ImpactXY, Radius, [&](int32 Unit, float Damage)
				{
					ApplyCombatDamageToUnit(ValidAttacker, Proj.SourceFactionId, ImpactXY, Unit, Damage, true);
				});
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
							if (DSq <= (MaxArrowHit * MaxArrowHit) && DSq < ClosestSq && !IsMarginBlocked(CandidateIdx, Proj.Pos3D))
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
		}
		Proj.bActive = false;
	}

	Projectiles.RemoveAllSwap([](const FWSFProjectileInstance& Item)
	{
		return !Item.bActive;
	}, EAllowShrinking::No);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

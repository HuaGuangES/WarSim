// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Terrain/WSFSurfaceBlend.h"

/** 双向推挤按稳定单位索引逐对提交。只有首轮敌对接触允许触发反制和冲锋，第二轮只分离圆盘。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 本次接触的几何和质量快照。推挤立即改变坐标，下一对必须重新取样地形与站位。 */
struct FWSFBattleSimulation::FUnitContact
{
	FVector2f Delta;
	FVector2f Normal;
	float Overlap;
	float EffMassI;
	float EffMassJ;
	float ChargeMultI;
	float ChargeMultJ;
	bool bBracingI;
	bool bBracingJ;
};

void FWSFBattleSimulation::ResolveUnitContacts(bool bDeployment)
{
	const float GlobalBracingScale = ActiveRuleConfig ? FMath::Max(0.25f, ActiveRuleConfig->GlobalBracingMassScale) : 1.0f;

	for (int32 Iter = 0; Iter < 2; ++Iter)
	{
		if (Iter > 0)
		{
			SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
		}

		for (int32 UnitI = 0; UnitI < Units.NumUnits; ++UnitI)
		{
			if (!Units.bAlive[UnitI])
			{
				continue;
			}

			const float RadiusI = Units.Radius[UnitI];
			// 按双方真实半径查询，不能假定后生成单位的半径不超过某个常量。

			QueryNeighborScratch.Reset();
#if WITH_DEV_AUTOMATION_TESTS
			const int32 OldCapacity = QueryNeighborScratch.Max();
#endif
			SpatialHash.QueryOverlappingDiscs(Units.Pos2D[UnitI], RadiusI, Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitI);
#if WITH_DEV_AUTOMATION_TESTS
			TestProbe.NeighborVisits += QueryNeighborScratch.Num();
			TestProbe.ScratchGrowth += QueryNeighborScratch.Max() > OldCapacity;
#endif

			for (int32 UnitJ : QueryNeighborScratch)
			{
				if (UnitJ <= UnitI || !Units.bAlive[UnitJ] || !Units.bAlive[UnitI])
				{
					continue;
				}

				const FVector2f PosI = Units.Pos2D[UnitI];
				const FVector2f PosJ = Units.Pos2D[UnitJ];
				const FVector2f Delta = PosJ - PosI;
				const float MinDist = RadiusI + Units.Radius[UnitJ];
				const float DistSq = Delta.SizeSquared();

				if (DistSq >= (MinDist * MinDist) || !ObstacleField.CanInteractLocally(BattleField, PosI, PosJ))
				{
					continue;
				}

				float Dist = 0.0f;
				FVector2f Normal(1.0f, 0.0f);
				if (DistSq > 1.0e-4f)
				{
					Dist = FMath::Sqrt(DistSq);
					Normal = Delta / Dist;
				}
				else
				{
					const float FallbackAngle = static_cast<float>((UnitI * 73 + UnitJ * 37) % 360) * (UE_PI / 180.0f);
					Normal = FVector2f(WSFFloatMath::CosRad(FallbackAngle), WSFFloatMath::SinRad(FallbackAngle));
				}

				const float Overlap = MinDist - Dist;

				bool bBracingI = false;
				bool bBracingJ = false;
				float ChargeMultI = 1.0f;
				float ChargeMultJ = 1.0f;
				const float EffMassI = ComputeUnitEffectiveMass(UnitI, GlobalBracingScale, bBracingI, ChargeMultI);
				const float EffMassJ = ComputeUnitEffectiveMass(UnitJ, GlobalBracingScale, bBracingJ, ChargeMultJ);
				const FUnitContact Contact{Delta, Normal, Overlap, EffMassI, EffMassJ, ChargeMultI, ChargeMultJ, bBracingI, bBracingJ};

				if (Units.FactionId[UnitI] == Units.FactionId[UnitJ])
				{
					SeparateFriendlyUnits(UnitI, UnitJ, Contact, bDeployment);
				}
				else
				{
					SeparateEnemyUnits(UnitI, UnitJ, Contact, !bDeployment && Iter == 0);
				}
			}
		}
	}
}

float FWSFBattleSimulation::ComputeUnitEffectiveMass(int32 Idx, float GlobalBracingScale,
	bool& bOutBracing, float& OutEffectiveChargeMult) const
{
	bOutBracing = false;
	OutEffectiveChargeMult = Units.ChargeBonusMult[Idx];
	float FormationMult = 1.0f;

	const int32 SqIdx = Units.SquadIndex[Idx];
	if (Squads.IsValidIndex(SqIdx))
	{
		const FWSFSquadRuntime& Squad = Squads[SqIdx];
		bOutBracing = IsUnitBracing(Idx);
		if (Squad.Formation == EWSFFormationType::CloseLine)
		{
			FormationMult = 1.2f;
		}
		else if (Squad.Formation == EWSFFormationType::LooseSkirmish)
		{
			FormationMult = 0.8f;
		}

		// 泥泞与地形阻力会削弱骑兵的冲锋动量。
		if (WSFBattleSimInternal::IsCavalrySquad(Squad))
		{
			const FIntPoint CellCoord = BattleField.WorldToCell(Units.Pos2D[Idx]);
			if (BattleField.IsValidCell(CellCoord))
			{
				const int32 CellIndex = BattleField.GetCellIndex(CellCoord);
				const FWSFBattleCell& Cell = BattleField.Cells[CellIndex];
				if (const auto* Mixed = MixedProperties(CellIndex))
				{
					OutEffectiveChargeMult *= Mixed->Charge;
				}
				else if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
				{
					OutEffectiveChargeMult *= TerrainPalette[Cell.TerrainPaletteIndex]->CavalryChargeMomentumMultiplier;
				}
				const FWSFCellElementState& CellElem = GetCellElement(CellCoord);
				if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog)
					|| EnvironmentSimulator.HasLiquidWater(CellIndex))
				{
					OutEffectiveChargeMult *= 0.45f;
				}
			}
		}
	}
	else if (Units.bIsHero[Idx] != 0)
	{
		const EWSFMacroCommandType Cmd = (Units.FactionId[Idx] == LeftFactionId) ? LeftMacroCommand : RightMacroCommand;
		bOutBracing = (Cmd == EWSFMacroCommandType::HoldAndBrace);
	}

	const float BracingMult = bOutBracing ? (Units.BracingMassMult[Idx] * GlobalBracingScale) : 1.0f;
	return Units.BaseMass[Idx] * BracingMult * FormationMult;
}

void FWSFBattleSimulation::SeparateFriendlyUnits(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, bool bDeployment)
{
	// 友军按架阵和移动状态分摊重叠距离，必要时沿行军方向的法线侧移。
	const bool bHeroI = (Units.bIsHero[UnitI] != 0);
	const bool bHeroJ = (Units.bIsHero[UnitJ] != 0);
	const bool bMovingI = bHeroI || (Units.Vel2D[UnitI].SizeSquared() > 2500.0f);
	const bool bMovingJ = bHeroJ || (Units.Vel2D[UnitJ].SizeSquared() > 2500.0f);

	float WeightI = 0.5f;
	float WeightJ = 0.5f;
	FVector2f LateralSlideJ = FVector2f::ZeroVector;
	FVector2f LateralSlideI = FVector2f::ZeroVector;

	// 已经接敌的友军在接触面上有自己的站位。后排绕行不能把正在交手的成员
	// 当作普通静止路人反复向两侧推开，双方仍按有效质量分摊真实重叠。
	const bool bFrontI = !bDeployment && Units.LastTargetUnitIndex[UnitI] != INDEX_NONE;
	const bool bFrontJ = !bDeployment && Units.LastTargetUnitIndex[UnitJ] != INDEX_NONE;
	if (Contact.bBracingI && !Contact.bBracingJ)
	{
		// 仅一方架阵时，架阵者只承担一成分离位移。
		WeightI = 0.10f;
		WeightJ = 0.90f;
	}
	else if (Contact.bBracingJ && !Contact.bBracingI)
	{
		WeightI = 0.90f;
		WeightJ = 0.10f;
	}
	else if (bMovingI && !bMovingJ && !Contact.bBracingJ && !bFrontJ)
	{
		// 未架阵的静止友军承担八成分离位移，并向行进路线外侧让行。
		WeightI = 0.20f;
		WeightJ = 0.80f;
		const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Contact.Normal : Units.Vel2D[UnitI].GetSafeNormal();
		FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
		if (FVector2f::DotProduct(Perp, Contact.Delta) < 0.0f)
		{
			Perp = -Perp;
		}
		LateralSlideJ = Perp * (Contact.Overlap * 0.35f);
	}
	else if (bMovingJ && !bMovingI && !Contact.bBracingI && !bFrontI)
	{
		WeightI = 0.80f;
		WeightJ = 0.20f;
		const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Contact.Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
		FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
		if (FVector2f::DotProduct(Perp, -Contact.Delta) < 0.0f)
		{
			Perp = -Perp;
		}
		LateralSlideI = Perp * (Contact.Overlap * 0.35f);
	}
	else
	{
		const float InvI = 1.0f / FMath::Max(1.0f, Contact.EffMassI);
		const float InvJ = 1.0f / FMath::Max(1.0f, Contact.EffMassJ);
		const float InvSum = InvI + InvJ;
		WeightI = InvI / InvSum;
		WeightJ = InvJ / InvSum;

		// 双方都在移动时，为武将或动量占优的友军保留侧向通道。
		const bool bIHeavyCharger = (bHeroI && !bHeroJ)
			|| (!Contact.bBracingJ
				&& Contact.EffMassI > Contact.EffMassJ * 1.35f && Units.Vel2D[UnitI].SizeSquared() > Units.Vel2D[UnitJ].SizeSquared() + 6400.0f);
		const bool bJHeavyCharger = (bHeroJ && !bHeroI)
			|| (!Contact.bBracingI
				&& Contact.EffMassJ > Contact.EffMassI * 1.35f && Units.Vel2D[UnitJ].SizeSquared() > Units.Vel2D[UnitI].SizeSquared() + 6400.0f);

		if (bIHeavyCharger && !Contact.bBracingJ)
		{
			WeightI = 0.15f;
			WeightJ = 0.85f;
			const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Contact.Normal : Units.Vel2D[UnitI].GetSafeNormal();
			FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
			if (FVector2f::DotProduct(Perp, Contact.Delta) < 0.0f)
			{
				Perp = -Perp;
			}
			LateralSlideJ = Perp * (Contact.Overlap * 0.45f);
		}
		else if (bJHeavyCharger && !Contact.bBracingI)
		{
			WeightI = 0.85f;
			WeightJ = 0.15f;
			const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Contact.Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
			FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
			if (FVector2f::DotProduct(Perp, -Contact.Delta) < 0.0f)
			{
				Perp = -Perp;
			}
			LateralSlideI = Perp * (Contact.Overlap * 0.45f);
		}
	}

	Units.Pos2D[UnitI] -= Contact.Normal * (Contact.Overlap * WeightI) - LateralSlideI;
	Units.Pos2D[UnitJ] += Contact.Normal * (Contact.Overlap * WeightJ) + LateralSlideJ;
}

void FWSFBattleSimulation::SeparateEnemyUnits(int32 UnitI, int32 UnitJ, const FUnitContact& Contact, bool bResolveImpact)
{
	// 敌对单位先解算接触面的分离位移，再根据架阵和冲锋状态处理速度变化。
	float EnemyYieldI = 0.5f;
	float EnemyYieldJ = 0.5f;
	if (Contact.bBracingI && !Contact.bBracingJ && Contact.EffMassI > Contact.EffMassJ * 1.25f)
	{
		// 单方架阵时，优先由未架阵一侧退让。
		EnemyYieldI = 0.05f;
		EnemyYieldJ = 0.95f;
	}
	else if (Contact.bBracingJ && !Contact.bBracingI && Contact.EffMassJ > Contact.EffMassI * 1.25f)
	{
		EnemyYieldI = 0.95f;
		EnemyYieldJ = 0.05f;
	}
	else
	{
		const float InvMassI = 1.0f / FMath::Max(1.0f, Contact.EffMassI);
		const float InvMassJ = 1.0f / FMath::Max(1.0f, Contact.EffMassJ);
		const float InvMassSum = InvMassI + InvMassJ;
		EnemyYieldI = InvMassI / InvMassSum;
		EnemyYieldJ = InvMassJ / InvMassSum;
	}

	Units.Pos2D[UnitI] -= Contact.Normal * (Contact.Overlap * EnemyYieldI);
	Units.Pos2D[UnitJ] += Contact.Normal * (Contact.Overlap * EnemyYieldJ);

	if (bResolveImpact)
	{
		ResolveEnemyImpact(UnitI, UnitJ, Contact, EnemyYieldI, EnemyYieldJ);
	}
}

void FWSFBattleSimulation::ResolveEnemyImpact(int32 UnitI, int32 UnitJ, const FUnitContact& Contact,
	float EnemyYieldI, float EnemyYieldJ)
{
	// 先保存双方入射时的冲势，再统一转入近战。反制、质量不足或对手仍在硬直也会消耗本次冲锋。
	const bool bChargedI = ChargeRuns[UnitI].Phase == FChargeRun::EPhase::Charging;
	const bool bChargedJ = ChargeRuns[UnitJ].Phase == FChargeRun::EPhase::Charging;
	ChargeRuns[UnitI].Engage(UnitJ);
	ChargeRuns[UnitJ].Engage(UnitI);
	const float ClosingSpeed = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Contact.Normal);
	if (ClosingSpeed > WSFBattleSimInternal::MinImpactSpeed)
	{
		const float InwardSpeedI = FVector2f::DotProduct(Units.Vel2D[UnitI], Contact.Normal);
		const float InwardSpeedJ = FVector2f::DotProduct(Units.Vel2D[UnitJ], -Contact.Normal);

		const bool bIAttacker = (InwardSpeedI >= InwardSpeedJ);
		const int32 Attacker = bIAttacker ? UnitI : UnitJ;
		const int32 Defender = bIAttacker ? UnitJ : UnitI;
		const FVector2f AttackNormal = bIAttacker ? Contact.Normal : (-Contact.Normal);
		const float EffMassAttacker = bIAttacker ? Contact.EffMassI : Contact.EffMassJ;
		const float EffMassDefender = bIAttacker ? Contact.EffMassJ : Contact.EffMassI;
		const float AttackerChargeMult = bIAttacker ? Contact.ChargeMultI : Contact.ChargeMultJ;
		const bool bDefenderBracing = bIAttacker ? Contact.bBracingJ : Contact.bBracingI;

		bool bDefenderCountersAttacker = false;
		const int32 AttackerSq = Units.SquadIndex[Attacker];
		const int32 DefenderSq = Units.SquadIndex[Defender];
		if (Squads.IsValidIndex(DefenderSq) && Squads.IsValidIndex(AttackerSq))
		{
			const FGameplayTag& AttackerCat = Squads[AttackerSq].TroopCategoryTag;
			if (AttackerCat.IsValid())
			{
				bDefenderCountersAttacker = Squads[DefenderSq].CounterBonusTargets.HasTag(AttackerCat);
			}
		}

		// 驻定质量仍参与分离。主动反制必须在碰撞瞬间以身体正面接住来袭者。
		bool bFacingImpact = false;
		if (bDefenderBracing && Squads.IsValidIndex(DefenderSq))
		{
			FVector2f Facing;
			WSFFloatMath::SinCosRad(Units.FacingRad[Defender], Facing.Y, Facing.X);
			bFacingImpact = FVector2f::DotProduct(Facing, -AttackNormal) + 0.000001f
				>= Squads[DefenderSq].SoldierDefaults.FrontDefenseCos;
		}
		if (bFacingImpact && (EffMassDefender > EffMassAttacker * 1.25f || bDefenderCountersAttacker))
		{
			// 先判定架阵反制，避免同一次接触继续触发冲锋击退。
			const float InwardVel = FVector2f::DotProduct(Units.Vel2D[Attacker], AttackNormal);
			if (InwardVel > 0.0f)
			{
				Units.Vel2D[Attacker] -= AttackNormal * InwardVel;
			}

			if (Units.StaggerTimer[Attacker] <= 0.05f)
			{
				Units.StaggerTimer[Attacker] = 0.30f;
				const float CounterMult = bDefenderCountersAttacker ? 1.35f : 0.85f;
				const float SpeedFactor = FMath::Clamp(ClosingSpeed / 260.0f, 0.8f, 1.8f);
				ApplyCollisionImpactDamage(Defender, Attacker, Units.AttackDamage[Defender] * CounterMult * SpeedFactor);
			}
		}
		else if ((bIAttacker ? bChargedI : bChargedJ) && Units.StaggerTimer[Defender] <= 0.0f
			&& EffMassAttacker * AttackerChargeMult > EffMassDefender * 1.45f)
		{
			// 本次冲击只施加一次击退与践踏。硬直期间的其他接触仍按普通质量分离。
			const float ImpulseSpeed = FMath::Clamp(ClosingSpeed * 1.35f, 300.0f, 620.0f);
			Units.Pos2D[Defender] += AttackNormal * FMath::Min(28.0f, Contact.Overlap * 0.65f + 10.0f);
			Units.Vel2D[Defender] = AttackNormal * ImpulseSpeed;
			Units.Vel2D[Attacker] *= 0.86f;
			Units.StaggerTimer[Defender] = 0.55f;

			const float TrampleDamage = Units.AttackDamage[Attacker] * 0.85f * AttackerChargeMult;
			ApplyCollisionImpactDamage(Attacker, Defender, TrampleDamage);

			if (Squads.IsValidIndex(DefenderSq))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[DefenderSq].InitialCount));
				Squads[DefenderSq].CurrentMorale = FMath::Max(0.0f, Squads[DefenderSq].CurrentMorale - 16.0f * InvInitialSize);
				// 前排被冲退时同步修正未架阵军团的目标位置，避免下一步立即拉回。
				const float InvSquadSize = 1.0f / static_cast<float>(FMath::Max(1, Squads[DefenderSq].AliveCount));
				Squads[DefenderSq].TargetAnchorPos2D += AttackNormal * (95.0f * InvSquadSize * 6.0f);
			}
		}
		else
		{
			// 普通接触按双方退让权重削减相向动量。
			const float RelVelAlongNormal = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Contact.Normal);
			if (RelVelAlongNormal > 0.0f)
			{
				Units.Vel2D[UnitI] -= Contact.Normal * (RelVelAlongNormal * EnemyYieldI);
				Units.Vel2D[UnitJ] += Contact.Normal * (RelVelAlongNormal * EnemyYieldJ);
			}
		}
	}
}

void FWSFBattleSimulation::ApplyCollisionImpactDamage(int32 AttackerIdx, int32 VictimIdx, float RawDamage)
{
	if (!Units.bAlive[VictimIdx] || RawDamage <= 0.0f)
	{
		return;
	}

	const float ArmorMit = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[VictimIdx]) * 1.8f);
	// 碰撞与普通攻击采用相同的生命值上限，避免反击或践踏从残血目标获得溢出怒气。
	const float FinalDmg = FMath::Min(Units.Health[VictimIdx], RawDamage * ArmorMit);
	Units.Health[VictimIdx] -= FinalDmg;
	Units.HitFlashTimer[VictimIdx] = 0.16f;

	// 冲撞仅在敌对单位间结算，沿用独立的攻守怒气系数。阵亡前仍可获得本次受击怒气。
	GrantCombatRage(Units.FactionId[AttackerIdx], FinalDmg * 0.03f);
	GrantCombatRage(Units.FactionId[VictimIdx], FinalDmg * 0.035f);

	if (Units.Health[VictimIdx] <= 0.0f)
	{
		ResolveUnitDeath(VictimIdx, 1.0f, Units.SquadIndex[AttackerIdx]);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

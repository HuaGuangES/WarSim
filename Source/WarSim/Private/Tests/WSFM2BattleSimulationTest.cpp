// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "WSFSimulationFixtures.h"
#include "NativeGameplayTags.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UObject/Package.h"
#include "WSFBattleContracts.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFEnvironmentTypes.h"

namespace WSFM2Tests
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_M2_Weather_Clear, "WarSimM2Test.Weather.Clear");

	static constexpr EAutomationTestFlags M2TestFlags =
		EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	static constexpr float FixedDt30Hz = 1.0f / 30.0f;

	static float ComputeSquadTotalHealth(const FWSFBattleSimulation& Sim, int32 SquadIndex)
	{
		const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();
		const FWSFUnitSoA& Units = Sim.GetUnits();
		if (!Squads.IsValidIndex(SquadIndex))
		{
			return 0.0f;
		}

		float SumHP = 0.0f;
		for (int32 UnitIdx : Squads[SquadIndex].MemberUnitIndices)
		{
			if (Units.bAlive[UnitIdx])
			{
				SumHP += FMath::Max(0.0f, Units.Health[UnitIdx]);
			}
		}
		return SumHP;
	}

	static FVector2f ComputeSquadMeanPos2D(const FWSFBattleSimulation& Sim, int32 SquadIndex)
	{
		const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();
		const FWSFUnitSoA& Units = Sim.GetUnits();
		if (!Squads.IsValidIndex(SquadIndex))
		{
			return FVector2f::ZeroVector;
		}

		FVector2f SumPos = FVector2f::ZeroVector;
		int32 Count = 0;
		for (int32 UnitIdx : Squads[SquadIndex].MemberUnitIndices)
		{
			if (Units.bAlive[UnitIdx])
			{
				SumPos += Units.Pos2D[UnitIdx];
				++Count;
			}
		}
		return (Count > 0) ? (SumPos / static_cast<float>(Count)) : Squads[SquadIndex].AnchorPos2D;
	}
}

// ============================================================================
// 1. WarSim.M2.SC2PushAndBracedSpearVsCavalry
// ============================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2SC2PushAndBracedSpearVsCavalryTest,
	"WarSim.M2.SC2PushAndBracedSpearVsCavalry",
	WSFM2Tests::M2TestFlags)

bool FWSFM2SC2PushAndBracedSpearVsCavalryTest::RunTest(const FString& Parameters)
{
	using namespace WSFM2Tests;

	const FWSFFactionId LeftFaction(1);
	const FWSFFactionId RightFaction(2);

	TMap<FName, FWSFTroopTableRow> TroopTable;
	WarSimFixtures::BuildTroops(TroopTable);
	TMap<FName, FWSFHeroTableRow> EmptyHeroTable;

	// --- Subtest A: Friendly moving Heavy Cavalry behind idle friendly ranks smoothly parts/passes through without deadlock ---
	{
		FWSFBattleField25D FlatField;
		FlatField.Initialize(48, 20, 100.0f, FVector2f(-2400.0f, -1000.0f));

		// Stationary non-bracing friendly garrison archetype (holds firing line at X=-250 while enemy sits within 0.82 * AttackRange)
		const FName Row_IdleFriendlyGarrison(TEXT("TestIdleGarrison"));
		FWSFTroopTableRow GarrisonRow = TroopTable.FindChecked(WarSimFixtures::Shield);
		GarrisonRow.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
		GarrisonRow.AttackRange = 1900.0f;
		GarrisonRow.AttackDamage = 0.0f;
		GarrisonRow.FormationSlotSpacing = 92.0f;
		TroopTable.Add(Row_IdleFriendlyGarrison, GarrisonRow);

		UWSFBattleRuleConfig* RuleCfg = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
		RuleCfg->MacroCommandGlobalCooldown = 60.0f;

		FWSFBattleInitContext Ctx;
		Ctx.RandomSeed = 10101;
		Ctx.LeftSideFactionId = LeftFaction;
		Ctx.RightSideFactionId = RightFaction;
		Ctx.RuleConfigOverride = RuleCfg;

		// Squad 0: Idle non-bracing friendly infantry block at (-250, 0)
		Ctx.ParticipatingSquads.Add({ FWSFSquadId(1), LeftFaction, Row_IdleFriendlyGarrison, 28, FVector2f(-250.0f, 0.0f), 0.0f });
		// Squad 1: Friendly Heavy Cavalry starting directly behind them at (-880, 0)
		Ctx.ParticipatingSquads.Add({ FWSFSquadId(2), LeftFaction, WarSimFixtures::Charge, 18, FVector2f(-880.0f, 0.0f), 0.0f });
		// Squad 2: Distant enemy anchor at (+1050, 0)
		Ctx.ParticipatingSquads.Add({ FWSFSquadId(3), RightFaction, WarSimFixtures::Heavy, 20, FVector2f(1050.0f, 0.0f), 180.0f });

		FWSFBattleSimulation Sim;
		Sim.InitializeBattle(Ctx, FlatField, TroopTable, EmptyHeroTable);
		TestTrue(TEXT("Subtest A: StartCombat succeeds"), Sim.StartCombat());

		// Lock enemy anchor at (+1050, 0) while Left Faction advances (garrison holds at -250, cavalry charges +X through garrison)
		Sim.IssueMacroCommand(RightFaction, EWSFMacroCommandType::HoldAndBrace, /*bIgnoreCooldown=*/false);

		const FVector2f InitialGarrisonMean = ComputeSquadMeanPos2D(Sim, 0);
		const FVector2f InitialCavalryMean = ComputeSquadMeanPos2D(Sim, 1);
		TestTrue(TEXT("Subtest A: Cavalry starts behind friendly garrison"), InitialCavalryMean.X < InitialGarrisonMean.X - 450.0f);

		for (int32 Tick = 0; Tick < 90; ++Tick)
		{
			Sim.StepFixedTick(FixedDt30Hz);
		}

		const FVector2f FinalGarrisonMean = ComputeSquadMeanPos2D(Sim, 0);
		const FVector2f FinalCavalryMean = ComputeSquadMeanPos2D(Sim, 1);

		TestEqual(TEXT("Subtest A: All 28 idle friendly infantry remain alive"), Sim.GetSquads()[0].AliveCount, 28);
		TestEqual(TEXT("Subtest A: All 18 passing friendly cavalry remain alive"), Sim.GetSquads()[1].AliveCount, 18);
		TestTrue(
			FString::Printf(TEXT("Subtest A: Friendly cavalry passed cleanly through friendly ranks (CavX=%.1f > GarrisonX=%.1f + 350)"),
				FinalCavalryMean.X, FinalGarrisonMean.X),
			FinalCavalryMean.X > FinalGarrisonMean.X + 350.0f);
	}

	// --- Subtest B: Enemy Heavy Cavalry charging Braced Heavy Spearmen vs Unbraced Loose Archers ---
	{
		auto RunCavalryChargeCase = [&](bool bBracedHeavySpearmen, float& OutDefenderDeltaX, float& OutDefenderHPLossRatio, float& OutDefenderMorale, float& OutCavalryHPLoss, int32& OutCavalryStaggerTicks)
		{
			FWSFBattleField25D ArenaField;
			ArenaField.Initialize(48, 24, 100.0f, FVector2f(-2400.0f, -1200.0f));

			TMap<FName, FWSFTroopTableRow> LocalTroopTable = TroopTable;
			// Zero out archer arrow damage so comparison purely measures frontline charge impact, knockback & melee clash
			LocalTroopTable.FindChecked(WarSimFixtures::Arc).AttackDamage = 1.0f;

			UWSFBattleRuleConfig* RuleCfg = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
			RuleCfg->MacroCommandGlobalCooldown = 60.0f;

			FWSFBattleInitContext Ctx;
			Ctx.RandomSeed = 20202;
			Ctx.LeftSideFactionId = LeftFaction;
			Ctx.RightSideFactionId = RightFaction;
			Ctx.RuleConfigOverride = RuleCfg;

			const FName DefenderRow = bBracedHeavySpearmen
				? WarSimFixtures::Heavy
				: WarSimFixtures::Arc;

			Ctx.ParticipatingSquads.Add({ FWSFSquadId(10), LeftFaction, DefenderRow, 42, FVector2f(0.0f, 0.0f), 0.0f });
			Ctx.ParticipatingSquads.Add({ FWSFSquadId(20), RightFaction, WarSimFixtures::Charge, 32, FVector2f(640.0f, 0.0f), 180.0f });

			FWSFBattleSimulation Sim;
			Sim.InitializeBattle(Ctx, ArenaField, LocalTroopTable, EmptyHeroTable);

			Sim.SetSquadFormation(
				FWSFSquadId(10),
				bBracedHeavySpearmen ? EWSFFormationType::CloseLine : EWSFFormationType::LooseSkirmish);
			Sim.SetSquadFormation(FWSFSquadId(20), EWSFFormationType::ChargeWedge);

			Sim.StartCombat();
			if (bBracedHeavySpearmen)
			{
				Sim.IssueMacroCommand(LeftFaction, EWSFMacroCommandType::HoldAndBrace, /*bIgnoreCooldown=*/false);
			}
			else
			{
				// AdvanceAndEngage keeps ranged LooseSkirmish archers unbraced (bIsBracing == false) at (0, 0)
				Sim.IssueMacroCommand(LeftFaction, EWSFMacroCommandType::AdvanceAndEngage, /*bIgnoreCooldown=*/false);
			}
			Sim.IssueMacroCommand(RightFaction, EWSFMacroCommandType::AllOutCharge, /*bIgnoreCooldown=*/false);

			const float InitialDefenderHP = FMath::Max(1.0f, ComputeSquadTotalHealth(Sim, 0));
			const float InitialCavalryHP = FMath::Max(1.0f, ComputeSquadTotalHealth(Sim, 1));
			TArray<float> InitialUnitPosX;
			InitialUnitPosX.SetNumZeroed(Sim.GetUnits().NumUnits);
			for (int32 UIdx = 0; UIdx < Sim.GetUnits().NumUnits; ++UIdx)
			{
				InitialUnitPosX[UIdx] = Sim.GetUnits().Pos2D[UIdx].X;
			}

			OutCavalryStaggerTicks = 0;
			for (int32 Tick = 0; Tick < 90; ++Tick)
			{
				Sim.StepFixedTick(FixedDt30Hz);
				for (int32 CavUnitIdx : Sim.GetSquads()[1].MemberUnitIndices)
				{
					if (Sim.GetUnits().bAlive[CavUnitIdx] && Sim.GetUnits().StaggerTimer[CavUnitIdx] > 0.0f)
					{
						++OutCavalryStaggerTicks;
					}
				}
			}

			const float FinalDefenderHP = ComputeSquadTotalHealth(Sim, 0);
			const float FinalCavalryHP = ComputeSquadTotalHealth(Sim, 1);

			float SumSurvivorDisplacementX = 0.0f;
			int32 SurvivingDefenders = 0;
			for (int32 DefUnitIdx : Sim.GetSquads()[0].MemberUnitIndices)
			{
				if (Sim.GetUnits().bAlive[DefUnitIdx])
				{
					SumSurvivorDisplacementX += (Sim.GetUnits().Pos2D[DefUnitIdx].X - InitialUnitPosX[DefUnitIdx]);
					++SurvivingDefenders;
				}
			}

			OutDefenderDeltaX = (SurvivingDefenders > 0) ? (SumSurvivorDisplacementX / static_cast<float>(SurvivingDefenders)) : -200.0f;
			OutDefenderHPLossRatio = (InitialDefenderHP - FinalDefenderHP) / InitialDefenderHP;
			OutDefenderMorale = Sim.GetSquads()[0].CurrentMorale;
			OutCavalryHPLoss = InitialCavalryHP - FinalCavalryHP;
		};

		float SpearDeltaX = 0.0f, SpearHPLossRatio = 0.0f, SpearMorale = 0.0f, CavHPLossVsSpear = 0.0f;
		int32 CavStaggerVsSpear = 0;
		RunCavalryChargeCase(true, SpearDeltaX, SpearHPLossRatio, SpearMorale, CavHPLossVsSpear, CavStaggerVsSpear);

		float ArcherDeltaX = 0.0f, ArcherHPLossRatio = 0.0f, ArcherMorale = 0.0f, CavHPLossVsArcher = 0.0f;
		int32 CavStaggerVsArcher = 0;
		RunCavalryChargeCase(false, ArcherDeltaX, ArcherHPLossRatio, ArcherMorale, CavHPLossVsArcher, CavStaggerVsArcher);

		TestTrue(
			FString::Printf(TEXT("Subtest B: Charging cavalry suffers counter-brace stagger against Braced Spearmen (StaggerTicks=%d > %d)"),
				CavStaggerVsSpear, CavStaggerVsArcher),
			CavStaggerVsSpear > CavStaggerVsArcher && CavStaggerVsSpear > 0);

		TestTrue(
			FString::Printf(TEXT("Subtest B: Charging cavalry takes heavier counter-damage vs Braced Spearmen (%.1f > %.1f)"),
				CavHPLossVsSpear, CavHPLossVsArcher),
			CavHPLossVsSpear > CavHPLossVsArcher);

		TestTrue(
			FString::Printf(TEXT("Subtest B: Unbraced Loose Archers suffer greater knockback displacement than Braced Spearmen (ArcherdX=%.1f < SpeardX=%.1f)"),
				ArcherDeltaX, SpearDeltaX),
			ArcherDeltaX < SpearDeltaX - 25.0f);

		TestTrue(
			FString::Printf(TEXT("Subtest B: Unbraced Loose Archers suffer heavier %%%% HP casualties than Braced Spearmen (%.2f > %.2f)"),
				ArcherHPLossRatio, SpearHPLossRatio),
			ArcherHPLossRatio > SpearHPLossRatio);

		TestTrue(
			FString::Printf(TEXT("Subtest B: Unbraced Loose Archers suffer heavier morale shock than Braced Spearmen (%.1f < %.1f)"),
				ArcherMorale, SpearMorale),
			ArcherMorale < SpearMorale);
	}

	return true;
}

// ============================================================================
// 2. WarSim.M2.WindFireScorchAndDamFloodQuench
// ============================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2WindFireScorchAndDamFloodQuenchTest,
	"WarSim.M2.WindFireScorchAndDamFloodQuench",
	WSFM2Tests::M2TestFlags)

bool FWSFM2WindFireScorchAndDamFloodQuenchTest::RunTest(const FString& Parameters)
{
	using namespace WSFM2Tests;

	const FWSFFactionId LeftFaction(1);
	const FWSFFactionId RightFaction(2);

	TArray<TObjectPtr<UWSFTerrainProfile>> Palette;
	WarSimFixtures::BuildPalette(Palette);
	// 为燃尽和焦土检查设定 16 个环境时段的燃料。
	Palette[1]->DefaultFuelTicks = 16;
	Palette[0]->bFlammable = false;

	FWSFBattleField25D EnvField;
	EnvField.Initialize(64, 28, 100.0f, FVector2f(-3200.0f, -1400.0f));

	// Lower strip (Cy 4..12, Cx 8..56): Flammable Pine Forest for East-Wind Fire Spread & Scorched Earth test
	for (int32 Cy = 4; Cy <= 12; ++Cy)
	{
		for (int32 Cx = 8; Cx <= 56; ++Cx)
		{
			EnvField.GetCellMutable(Cx, Cy).TerrainPaletteIndex = 1;
		}
	}

	// Upper channel (Cy 17..25): Enclosed upstream reservoir basin (Cx 4..11) + downstream channel (Cx 13..26)
	// Water depths, hydraulic retaining walls, and destructible water dam live in WSFEnvironmentSimulator!
	for (int32 Cy = 18; Cy <= 24; ++Cy)
	{
		for (int32 Cx = 4; Cx <= 11; ++Cx)
		{
			FWSFBattleCell& ResCell = EnvField.GetCellMutable(Cx, Cy);
			ResCell.BaseHeight = 45.0f;
			ResCell.TerrainPaletteIndex = 2;
		}
	}

	TMap<FName, FWSFTroopTableRow> TroopTable;
	WarSimFixtures::BuildTroops(TroopTable);
	TMap<FName, FWSFHeroTableRow> EmptyHeroTable;

	UWSFBattleRuleConfig* RuleCfg = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
	RuleCfg->MacroCommandGlobalCooldown = 120.0f;
	RuleCfg->DownwindFireSpreadBoost = 3.2f;

	FWSFBattleInitContext Ctx;
	Ctx.RandomSeed = 30303;
	Ctx.LeftSideFactionId = LeftFaction;
	Ctx.RightSideFactionId = RightFaction;
	Ctx.RuleConfigOverride = RuleCfg;
	Ctx.TerrainPalette = Palette;
	// Two small isolated sentry squads on non-flammable corners keep CombatActive alive
	Ctx.ParticipatingSquads.Add({ FWSFSquadId(1), LeftFaction, WarSimFixtures::Heavy, 6, FVector2f(-2950.0f, -1250.0f), 0.0f });
	Ctx.ParticipatingSquads.Add({ FWSFSquadId(2), RightFaction, WarSimFixtures::Heavy, 6, FVector2f(2950.0f, -1250.0f), 180.0f });

	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Ctx, EnvField, TroopTable, EmptyHeroTable);

	// Stamp upstream reservoir water depth (175cm), hydraulic walls & destructible dam in WSFEnvironmentSimulator
	{
		const FWSFBattleField25D& SimField = Sim.GetBattleField();
		FWSFEnvironmentSimulator& EnvSim = Sim.GetEnvironmentSimulator();
		for (int32 Cx = 3; Cx <= 27; ++Cx)
		{
			EnvSim.GetCellElementMutable(SimField.GetCellIndex(Cx, 17)).bHydraulicWall = 1;
			EnvSim.GetCellElementMutable(SimField.GetCellIndex(Cx, 25)).bHydraulicWall = 1;
		}
		for (int32 Cy = 17; Cy <= 25; ++Cy)
		{
			EnvSim.GetCellElementMutable(SimField.GetCellIndex(3, Cy)).bHydraulicWall = 1;
			EnvSim.GetCellElementMutable(SimField.GetCellIndex(27, Cy)).bHydraulicWall = 1;
		}
		for (int32 Cy = 18; Cy <= 24; ++Cy)
		{
			for (int32 Cx = 4; Cx <= 11; ++Cx)
			{
				EnvSim.SetWaterDepth(SimField, Cx, Cy, 175.0f);
			}
			EnvSim.GetCellElementMutable(SimField.GetCellIndex(12, Cy)).bWaterDamBarrier = 1;
		}
		EnvSim.RefreshHazardCosts(SimField);
	}
	Sim.StartCombat();
	Sim.IssueMacroCommand(LeftFaction, EWSFMacroCommandType::HoldAndBrace, false);
	Sim.IssueMacroCommand(RightFaction, EWSFMacroCommandType::HoldAndBrace, false);

	// 1. Strong +X East Wind fire spread asymmetry & burnout -> bScorchedInert refusal to re-ignite
	Sim.SandboxSetWeatherAndWind(Tag_M2_Weather_Clear.GetTag(), FVector2f(1.0f, 0.0f), /*WindStrength=*/1.0f, 0.0f, 0.0f);

	const FIntPoint FireOriginCell(22, 8);
	const FVector2f FireOriginWorld = Sim.GetBattleField().CellToWorldCenter(FireOriginCell);
	Sim.ApplySurfaceElementCircle(FireOriginWorld, 145.0f, EWSFBuiltinElementType::Fire, /*DurationTicks=*/15);

	TestEqual(
		TEXT("Origin cell (22,8) ignited to Fire"),
		Sim.GetCellElement(FireOriginCell).ElementIndex,
		static_cast<uint8>(EWSFBuiltinElementType::Fire));

	// Step 84 fixed ticks (2.8s = 14 environment steps @ 5Hz)
	for (int32 Tick = 0; Tick < 84; ++Tick)
	{
		Sim.StepFixedTick(FixedDt30Hz);
	}

	int32 DownwindAffected = 0;
	int32 UpwindAffected = 0;
	for (int32 Cy = 4; Cy <= 12; ++Cy)
	{
		for (int32 Cx = 8; Cx <= 56; ++Cx)
		{
			const FWSFCellElementState& Elem = Sim.GetCellElement(Cx, Cy);
			const bool bBurnedOrBurning = (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)) || (Elem.bScorchedInert != 0);
			if (!bBurnedOrBurning)
			{
				continue;
			}
			if (Cx >= FireOriginCell.X + 2)
			{
				++DownwindAffected;
			}
			else if (Cx <= FireOriginCell.X - 2)
			{
				++UpwindAffected;
			}
		}
	}

	TestTrue(
		FString::Printf(TEXT("Strong +X East Wind spreads fire significantly more cells downwind (+X: %d) than upwind (-X: %d)"),
			DownwindAffected, UpwindAffected),
		DownwindAffected >= UpwindAffected + 6 && DownwindAffected > UpwindAffected * 2);

	// Intact WaterDam must still hold back all reservoir water from downstream cell (14, 21)
	TestEqual(TEXT("Intact WaterDam prevents downstream flooding"), Sim.GetEnvironmentSimulator().GetWaterDepth(Sim.GetBattleField(), 14, 21), 0.0f, KINDA_SMALL_NUMBER);

	// Step 24 more fixed ticks (total 108 ticks = 18 env steps > 15 initial fuel ticks) so origin cell burns out
	for (int32 Tick = 0; Tick < 24; ++Tick)
	{
		Sim.StepFixedTick(FixedDt30Hz);
	}

	const FWSFCellElementState& BurnedOutOrigin = Sim.GetCellElement(FireOriginCell);
	TestTrue(TEXT("Burned-out origin cell transitions to bScorchedInert == 1"), BurnedOutOrigin.bScorchedInert != 0);
	TestFalse(TEXT("Burned-out origin cell has no active fire remaining"), BurnedOutOrigin.HasActiveElement());

	// Attempt to re-ignite scorched origin cell -> must refuse re-ignition!
	Sim.ApplySurfaceElementCircle(FireOriginWorld, 120.0f, EWSFBuiltinElementType::Fire, 45);
	TestNotEqual(
		TEXT("Scorched inert cell refuses re-ignition"),
		Sim.GetCellElement(FireOriginCell).ElementIndex,
		static_cast<uint8>(EWSFBuiltinElementType::Fire));

	// 2. Ignite active fire downstream of the WaterDam, breach the dam, and verify floodwater quenches Fire into DenseSmoke!
	const FVector2f DownstreamFireCenter = Sim.GetBattleField().CellToWorldCenter(15, 21);
	Sim.ApplySurfaceElementCircle(DownstreamFireCenter, 260.0f, EWSFBuiltinElementType::Fire, /*DurationTicks=*/140);
	TestEqual(
		TEXT("Downstream cell (15,21) is actively burning before dam breach"),
		Sim.GetCellElement(15, 21).ElementIndex,
		static_cast<uint8>(EWSFBuiltinElementType::Fire));

	const FVector2f DamMin = Sim.GetBattleField().CellToWorldCenter(12, 18) - FVector2f(80.0f, 80.0f);
	const FVector2f DamMax = Sim.GetBattleField().CellToWorldCenter(12, 24) + FVector2f(80.0f, 80.0f);
	Sim.BreachObstacleRect(DamMin, DamMax);

	// Step 90 fixed ticks (3.0s = 15 flood & quench steps @ 5Hz)
	int32 ObservedQuenchedSmokeCells = 0;
	for (int32 Tick = 0; Tick < 90; ++Tick)
	{
		Sim.StepFixedTick(FixedDt30Hz);

		int32 CurrentSmokeCount = 0;
		for (int32 Cy = 19; Cy <= 23; ++Cy)
		{
			for (int32 Cx = 13; Cx <= 17; ++Cx)
			{
				const float CellWaterDepth = Sim.GetEnvironmentSimulator().GetWaterDepth(Sim.GetBattleField(), Cx, Cy);
				const FWSFCellElementState& CElem = Sim.GetCellElement(Cx, Cy);
				if (CellWaterDepth > 25.0f
					&& CElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke)
					&& CElem.bObscuredBySmoke != 0)
				{
					++CurrentSmokeCount;
				}
			}
		}
		ObservedQuenchedSmokeCells = FMath::Max(ObservedQuenchedSmokeCells, CurrentSmokeCount);
	}

	TestTrue(TEXT("Breached WaterDam floods downstream cell (15,21) above 25cm"), Sim.GetEnvironmentSimulator().GetWaterDepth(Sim.GetBattleField(), 15, 21) > 25.0f);
	TestTrue(
		FString::Printf(TEXT("Floodwater quenches burning downstream cells into DenseSmoke (%d cells)"), ObservedQuenchedSmokeCells),
		ObservedQuenchedSmokeCells >= 6);

	return true;
}

// ============================================================================
// 3. WarSim.M2.DualTrajectoryAndMidnightIllumination
// ============================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2DualTrajectoryAndMidnightIlluminationTest,
	"WarSim.M2.DualTrajectoryAndMidnightIllumination",
	WSFM2Tests::M2TestFlags)

bool FWSFM2DualTrajectoryAndMidnightIlluminationTest::RunTest(const FString& Parameters)
{
	using namespace WSFM2Tests;

	const FWSFFactionId LeftFaction(1);
	const FWSFFactionId RightFaction(2);

	TMap<FName, FWSFTroopTableRow> TroopTable;
	WarSimFixtures::BuildTroops(TroopTable);
	TMap<FName, FWSFHeroTableRow> EmptyHeroTable;

	// --- Subtest A: DirectFlat Crossbow blocked by intervening cliff ridge vs ParabolicArc Longbow arcing over ridge ---
	{
		auto RunRidgeShootingCase = [&](const FName& ShooterRowName) -> float
		{
			FWSFBattleField25D RidgeField;
			RidgeField.Initialize(44, 20, 100.0f, FVector2f(-2200.0f, -1000.0f));

			// Raise an intervening ridge wall across X in [-200 .. +200] (Cx 20..23), BaseHeight = 190cm
			for (int32 Cy = 0; Cy < 20; ++Cy)
			{
				for (int32 Cx = 20; Cx <= 23; ++Cx)
				{
					RidgeField.GetCellMutable(Cx, Cy).BaseHeight = 190.0f;
				}
			}

			UWSFBattleRuleConfig* RuleCfg = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
			RuleCfg->MacroCommandGlobalCooldown = 60.0f;

			FWSFBattleInitContext Ctx;
			Ctx.RandomSeed = 40404;
			Ctx.LeftSideFactionId = LeftFaction;
			Ctx.RightSideFactionId = RightFaction;
			Ctx.RuleConfigOverride = RuleCfg;

			Ctx.ParticipatingSquads.Add({ FWSFSquadId(1), LeftFaction, ShooterRowName, 24, FVector2f(-750.0f, 0.0f), 0.0f });
			Ctx.ParticipatingSquads.Add({ FWSFSquadId(2), RightFaction, WarSimFixtures::Heavy, 24, FVector2f(750.0f, 0.0f), 180.0f });

			FWSFBattleSimulation Sim;
			Sim.InitializeBattle(Ctx, RidgeField, TroopTable, EmptyHeroTable);
			Sim.StartCombat();
			Sim.IssueMacroCommand(LeftFaction, EWSFMacroCommandType::HoldAndBrace, false);
			Sim.IssueMacroCommand(RightFaction, EWSFMacroCommandType::HoldAndBrace, false);

			const float InitialTargetHP = ComputeSquadTotalHealth(Sim, 1);
			for (int32 Tick = 0; Tick < 120; ++Tick)
			{
				Sim.StepFixedTick(FixedDt30Hz);
			}
			const float FinalTargetHP = ComputeSquadTotalHealth(Sim, 1);
			return InitialTargetHP - FinalTargetHP;
		};

		const float CrossbowDamageAcrossRidge = RunRidgeShootingCase(WarSimFixtures::Direct);
		const float LongbowDamageAcrossRidge = RunRidgeShootingCase(WarSimFixtures::Arc);

		TestEqual(
			TEXT("Subtest A: DirectFlat Crossbow bolts are completely blocked by intervening 190cm cliff ridge"),
			CrossbowDamageAcrossRidge,
			0.0f,
			KINDA_SMALL_NUMBER);

		TestTrue(
			FString::Printf(TEXT("Subtest A: ParabolicArc Longbow volleys arc over the 190cm ridge and damage target (Dmg=%.1f)"),
				LongbowDamageAcrossRidge),
			LongbowDamageAcrossRidge > 120.0f);
	}

	// --- Subtest B: EWSFTimeOfDay::Midnight — unlit distant enemy takes 0 ranged shots until illuminated by Fire / LightSource ---
	{
		FWSFBattleField25D NightField;
		NightField.Initialize(48, 20, 100.0f, FVector2f(-2400.0f, -1000.0f));

		TMap<FName, FWSFTroopTableRow> NightTroopTable = TroopTable;
		// Ensure target squad carries NO torches so it starts completely hidden in Midnight darkness
		NightTroopTable.FindChecked(WarSimFixtures::Heavy).bCarriesTorchAtNight = false;
		NightTroopTable.FindChecked(WarSimFixtures::Arc).bCarriesTorchAtNight = false;
		NightTroopTable.FindChecked(WarSimFixtures::Arc).NightVisionRadius = 800.0f;

		UWSFBattleRuleConfig* RuleCfg = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
		RuleCfg->MacroCommandGlobalCooldown = 60.0f;

		FWSFBattleInitContext Ctx;
		Ctx.RandomSeed = 50505;
		Ctx.LeftSideFactionId = LeftFaction;
		Ctx.RightSideFactionId = RightFaction;
		Ctx.RuleConfigOverride = RuleCfg;
		Ctx.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
		Ctx.Environment.GlobalVisionMultiplier = 0.45f; // Effective night vision = 800 * 0.45 = 360cm << 1500cm separation

		Ctx.ParticipatingSquads.Add({ FWSFSquadId(1), LeftFaction, WarSimFixtures::Arc, 24, FVector2f(-750.0f, 0.0f), 0.0f });
		Ctx.ParticipatingSquads.Add({ FWSFSquadId(2), RightFaction, WarSimFixtures::Heavy, 24, FVector2f(750.0f, 0.0f), 180.0f });

		FWSFBattleSimulation Sim;
		Sim.InitializeBattle(Ctx, NightField, NightTroopTable, EmptyHeroTable);
		Sim.StartCombat();
		Sim.IssueMacroCommand(LeftFaction, EWSFMacroCommandType::HoldAndBrace, false);
		Sim.IssueMacroCommand(RightFaction, EWSFMacroCommandType::HoldAndBrace, false);

		const float InitialTargetHP = ComputeSquadTotalHealth(Sim, 1);
		int32 ProjectilesSpawnedInDark = 0;

		for (int32 Tick = 0; Tick < 60; ++Tick)
		{
			Sim.StepFixedTick(FixedDt30Hz);
			ProjectilesSpawnedInDark += Sim.GetProjectiles().Num();
		}

		TestFalse(TEXT("Subtest B: Unlit distant enemy squad is hidden at Midnight (bVisibleToEnemy == false)"), Sim.GetSquads()[1].bVisibleToEnemy);
		TestEqual(TEXT("Subtest B: 0 ranged projectiles fired at unlit Midnight target"), ProjectilesSpawnedInDark, 0);
		TestEqual(TEXT("Subtest B: Unlit Midnight target squad takes 0 damage"), InitialTargetHP - ComputeSquadTotalHealth(Sim, 1), 0.0f, KINDA_SMALL_NUMBER);

		// Ignite a burning fire beacon 320cm beside the enemy squad (within 6-cell illumination radius, outside soldier footprint so 0 burn DoT)
		Sim.ApplySurfaceElementCircle(FVector2f(750.0f, 340.0f), 110.0f, EWSFBuiltinElementType::Fire, 180);

		int32 MaxProjectilesInFlightWhenLit = 0;
		for (int32 Tick = 0; Tick < 90; ++Tick)
		{
			Sim.StepFixedTick(FixedDt30Hz);
			MaxProjectilesInFlightWhenLit = FMath::Max(MaxProjectilesInFlightWhenLit, Sim.GetProjectiles().Num());
		}

		const float LitRangedDamageTaken = InitialTargetHP - ComputeSquadTotalHealth(Sim, 1);
		TestTrue(TEXT("Subtest B: Burning fire illuminates distant Midnight enemy squad (bVisibleToEnemy == true)"), Sim.GetSquads()[1].bVisibleToEnemy);
		TestTrue(TEXT("Subtest B: Archers immediately fire volleys once target is illuminated"), MaxProjectilesInFlightWhenLit > 0);
		TestTrue(
			FString::Printf(TEXT("Subtest B: Illuminated Midnight enemy squad takes ranged volley damage (Dmg=%.1f)"), LitRangedDamageTaken),
			LitRangedDamageTaken > 100.0f);
	}

	return true;
}

// ============================================================================
// 4. WarSim.M2.Environment4SubSolversToggleAndRay25D
// ============================================================================

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2Environment4SubSolversToggleAndRay25DTest,
	"WarSim.M2.Environment4SubSolversToggleAndRay25D",
	WSFM2Tests::M2TestFlags)

bool FWSFM2Environment4SubSolversToggleAndRay25DTest::RunTest(const FString& Parameters)
{
	// 1. Verify RaycastHeightField25D ridge and obstacle occlusion
	{
		FWSFBattleField25D Field;
		Field.Initialize(20, 10, 100.0f, FVector2f::ZeroVector);

		for (int32 Y = 0; Y < 10; ++Y)
		{
			Field.GetCellMutable(10, Y).BaseHeight = 260.0f;
		}

		float HitFrac = 1.0f;
		FIntPoint HitCell(INDEX_NONE, INDEX_NONE);
		const bool bBlockedLow = Field.RaycastHeightField25D(
			FVector3f(250.0f, 500.0f, 90.0f),
			FVector3f(1750.0f, 500.0f, 90.0f),
			20.0f,
			HitFrac,
			HitCell);
		TestTrue(TEXT("Low ray hits intervening 260cm ridge"), bBlockedLow);
		TestTrue(TEXT("Hit fraction lies near X=10 ridge"), HitFrac > 0.35f && HitFrac < 0.70f);

		const bool bBlockedHigh = Field.RaycastHeightField25D(
			FVector3f(250.0f, 500.0f, 340.0f),
			FVector3f(1750.0f, 500.0f, 340.0f),
			20.0f,
			HitFrac,
			HitCell);
		TestFalse(TEXT("Elevated ray clears 260cm ridge"), bBlockedHigh);
	}

	// 2. Verify WSFEnvironment 4-domain independent solver toggles & WeatherSystem illumination grid
	{
		FWSFBattleField25D Field;
		Field.Initialize(12, 8, 100.0f, FVector2f::ZeroVector);

		FWSFBattleEnvironmentState EnvState;
		EnvState.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
		FWSFWeatherSystem::ApplyWeatherTagTransition(EnvState, WSFTags::Weather::FreezingSnow);
		TestTrue(TEXT("Canonical WSFTags::Weather::FreezingSnow raises AmbientColdness >= 0.6"), EnvState.AmbientColdness >= 0.6f);

		FWSFDeterministicRng Rng(998877);
		FWSFEnvironmentSimulator EnvSim;
		EnvSim.ReserveBuffers(Field.GetNumCells());
		EnvSim.SetWaterDepth(Field, 3, 4, 120.0f);

		// Disable Hydrology -> water must NOT flood to neighbor (4,4) or freeze
		EnvSim.Toggles.bEnableHydrology = false;
		EnvSim.Step5Hz(Field, EnvState, {}, Rng, 2.5f);
		TestEqual(TEXT("Disabled Hydrology solver leaves neighbor dry"), EnvSim.GetWaterDepth(Field, 4, 4), 0.0f, KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Disabled Hydrology solver leaves water unfrozen"),
			static_cast<int32>(EnvSim.GetCellElement(Field.GetCellIndex(3, 4)).bFrozenSurface), 0);

		// Re-enable Hydrology -> water floods & shallow water freezes under coldness
		EnvSim.Toggles.bEnableHydrology = true;
		EnvSim.Step5Hz(Field, EnvState, {}, Rng, 2.5f);
		TestTrue(TEXT("Enabled Hydrology solver floods adjacent cell"), EnvSim.GetWaterDepth(Field, 4, 4) > 0.1f);

		// Illumination grid splatting at Midnight
		TArray<float> LightGrid;
		const FVector2f TorchPos = Field.CellToWorldCenter(8, 4);
		EnvSim.WeatherSystem.BuildIlluminationGrid(Field, EnvSim.GetElementCells(), EnvState, TConstArrayView<FVector2f>(&TorchPos, 1), 5.0f, 450.0f, LightGrid);
		TestEqual(TEXT("Illumination grid matches cell count"), LightGrid.Num(), Field.GetNumCells());
		TestTrue(TEXT("Cell at dynamic torch is brightly illuminated"), LightGrid[Field.GetCellIndex(8, 4)] > 0.85f);
		TestTrue(TEXT("Distant unlit corner cell stays dark at Midnight"), LightGrid[Field.GetCellIndex(0, 0)] < 0.05f);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

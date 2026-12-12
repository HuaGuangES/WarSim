// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "Containers/WSFGenerationalArena.h"
#include "Data/WSFHeroTypes.h"
#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Graph/WSFCampaignGraph.h"
#include "Grid/WSFCityGrid2D.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Math/RandomStream.h"
#include "NativeGameplayTags.h"
#include "Navigation/WSFFlowField25D.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"
#include "Time/WSFFixedTickClock.h"
#include "Types/WSFHandleTypes.h"
#include "Types/WSFTagValueMap.h"
#include "Weather/WSFWeatherSystem.h"
#include "WSFBattleContracts.h"
#include "WSFEnvironmentTypes.h"

namespace WSFM1Tests
{
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Resource_Gold, "WarSimTest.Resource.Gold");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Resource_Grain, "WarSimTest.Resource.Grain");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Command, "WarSimTest.Attr.Hero.Command");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Valor, "WarSimTest.Attr.Hero.Valor");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Source_Weapon, "WarSimTest.Source.Equipment.Weapon");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Source_Title, "WarSimTest.Source.Title.General");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Source_Formation, "WarSimTest.Source.Formation.Buff");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Source_Weather, "WarSimTest.Source.Weather.Rain");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Node_Capital, "WarSimTest.Settlement.Capital");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Node_Pass, "WarSimTest.Settlement.Pass");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Road_Highway, "WarSimTest.Road.Highway");

	static constexpr EAutomationTestFlags M1TestFlags =
		EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** Runs fixed-step simulation until TargetTicks are executed and returns deterministic integrated value. */
	static float SimulateFixedTicks(
		EWSFBattleSpeedPreset Preset,
		float RealFrameDelta,
		int32 MaxFrames,
		int32 TargetTicks,
		int32& OutFramesUsed,
		FWSFFixedStepAccumulator& OutAccumulator)
	{
		OutAccumulator.Reset(1.0f / 30.0f);
		OutAccumulator.SetSpeedPreset(Preset);

		float DeterministicPosition = 0.0f;
		constexpr float ConstantVelocity = 150.0f;
		OutFramesUsed = 0;

		for (int32 FrameIndex = 0; FrameIndex < MaxFrames && OutAccumulator.CurrentTickIndex < TargetTicks; ++FrameIndex)
		{
			++OutFramesUsed;
			const int32 Steps = OutAccumulator.ConsumeFrame(RealFrameDelta);
			for (int32 Step = 0; Step < Steps; ++Step)
			{
				DeterministicPosition += ConstantVelocity * OutAccumulator.FixedDeltaSeconds;
			}
		}

		return DeterministicPosition;
	}

	static double ComputeTotalWaterVolume(const FWSFBattleField25D& Field)
	{
		double TotalWater = 0.0;
		for (const FWSFBattleCell& Cell : Field.Cells)
		{
			TotalWater += static_cast<double>(Cell.WaterDepth);
		}
		return TotalWater;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1CoreClockAndAttributesTest,
	"WarSim.M1.CoreClockAndAttributes",
	WSFM1Tests::M1TestFlags)

bool FWSFM1CoreClockAndAttributesTest::RunTest(const FString& Parameters)
{
	using namespace WSFM1Tests;

	// 1. FWSFFixedStepAccumulator: Paused, 0.1x slow-mo, 1x, 4x determinism & substep cap
	{
		FWSFFixedStepAccumulator PausedAcc;
		PausedAcc.Reset(1.0f / 30.0f);
		PausedAcc.SetSpeedPreset(EWSFBattleSpeedPreset::Paused);
		TestTrue(TEXT("Paused preset reports IsPaused"), PausedAcc.IsPaused());
		TestEqual(TEXT("Paused ConsumeFrame executes 0 ticks"), PausedAcc.ConsumeFrame(1.0f), 0);
		TestEqual(TEXT("Paused CurrentTickIndex stays 0"), PausedAcc.CurrentTickIndex, static_cast<int64>(0));

		FWSFFixedStepAccumulator HitchAcc;
		HitchAcc.Reset(1.0f / 30.0f);
		HitchAcc.SetSpeedPreset(EWSFBattleSpeedPreset::Normal1x);
		const int32 HitchSteps = HitchAcc.ConsumeFrame(10.0f);
		TestEqual(TEXT("Large frame delta is capped by MaxSubStepsPerFrame"), HitchSteps, HitchAcc.MaxSubStepsPerFrame);

		// Compare 0.1x, 1x, and 4x reaching the exact same 90 logic ticks (3.0s of logic time)
		constexpr int32 TargetTicks = 90;
		int32 FramesSlowMo = 0;
		int32 Frames1x = 0;
		int32 Frames4x = 0;
		FWSFFixedStepAccumulator AccSlowMo;
		FWSFFixedStepAccumulator Acc1x;
		FWSFFixedStepAccumulator Acc4x;

		// Use 1/30s real dt for 0.1x (10 frames/tick) and 1/60s for 1x (2 frames/tick) and 4x (2 ticks/frame)
		const float PosSlowMo = SimulateFixedTicks(EWSFBattleSpeedPreset::TacticalSlowMo, 1.0f / 30.0f, 920, TargetTicks, FramesSlowMo, AccSlowMo);
		const float Pos1x = SimulateFixedTicks(EWSFBattleSpeedPreset::Normal1x, 1.0f / 60.0f, 200, TargetTicks, Frames1x, Acc1x);
		const float Pos4x = SimulateFixedTicks(EWSFBattleSpeedPreset::Fast4x, 1.0f / 60.0f, 60, TargetTicks, Frames4x, Acc4x);

		TestEqual(TEXT("0.1x reached exact 90 ticks"), AccSlowMo.CurrentTickIndex, static_cast<int64>(TargetTicks));
		TestEqual(TEXT("1x reached exact 90 ticks"), Acc1x.CurrentTickIndex, static_cast<int64>(TargetTicks));
		TestEqual(TEXT("4x reached exact 90 ticks"), Acc4x.CurrentTickIndex, static_cast<int64>(TargetTicks));

		TestTrue(TEXT("0.1x took ~900 frames at 30Hz"), FramesSlowMo >= 899 && FramesSlowMo <= 902);
		TestTrue(TEXT("1x took ~180 frames at 60Hz"), Frames1x >= 179 && Frames1x <= 181);
		TestEqual(TEXT("4x took 45 frames at 60Hz"), Frames4x, 45);

		TestEqual(TEXT("0.1x and 1x produce identical deterministic simulation result"), PosSlowMo, Pos1x, 0.0f);
		TestEqual(TEXT("4x and 1x produce identical deterministic simulation result"), Pos4x, Pos1x, 0.0f);
		TestEqual(TEXT("Elapsed logic seconds equals 3.0s"), Acc1x.GetElapsedLogicSeconds(), 3.0, 1e-4);

		const float Alpha = AccSlowMo.GetRenderInterpolationAlpha();
		TestTrue(TEXT("Render interpolation alpha is in [0, 1)"), Alpha >= 0.0f && Alpha < 1.0f);
	}

	// 2. FWSFCampaignClock: Dawn -> Day -> Dusk -> Midnight, day/month/year rollover
	{
		FWSFCampaignClock Clock;
		Clock.Year = 1;
		Clock.Month = 1;
		Clock.Day = 1;
		Clock.TimeOfDay = EWSFTimeOfDay::Dawn;
		Clock.SecondsPerPhase = 10.0f;
		Clock.DaysPerMonth = 30;
		Clock.MonthsPerYear = 12;

		bool bPhase = false, bDay = false, bMonth = false, bYear = false;

		Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
		TestTrue(TEXT("Dawn -> Day changed phase"), bPhase);
		TestFalse(TEXT("Dawn -> Day did not change day"), bDay);
		TestTrue(TEXT("TimeOfDay is Day"), Clock.TimeOfDay == EWSFTimeOfDay::Day);
		TestFalse(TEXT("Day is not night time"), Clock.IsNightTime());

		Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
		TestTrue(TEXT("Day -> Dusk changed phase"), bPhase);
		TestTrue(TEXT("TimeOfDay is Dusk"), Clock.TimeOfDay == EWSFTimeOfDay::Dusk);

		Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
		TestTrue(TEXT("Dusk -> Midnight changed phase"), bPhase);
		TestTrue(TEXT("TimeOfDay is Midnight"), Clock.TimeOfDay == EWSFTimeOfDay::Midnight);
		TestTrue(TEXT("Midnight reports IsNightTime"), Clock.IsNightTime());

		Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
		TestTrue(TEXT("Midnight -> Dawn changed phase"), bPhase);
		TestTrue(TEXT("Midnight -> Dawn rolled day"), bDay);
		TestFalse(TEXT("Day 1 -> 2 did not roll month"), bMonth);
		TestTrue(TEXT("TimeOfDay wrapped to Dawn"), Clock.TimeOfDay == EWSFTimeOfDay::Dawn);
		TestEqual(TEXT("Day incremented to 2"), Clock.Day, 2);

		// Advance 29 full days (29 * 4 phases) to roll Month 1 -> Month 2
		bool bObservedMonthRoll = false;
		for (int32 PhaseStep = 0; PhaseStep < 29 * 4; ++PhaseStep)
		{
			Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
			bObservedMonthRoll |= bMonth;
			TestFalse(TEXT("Year should not roll during Month 1 -> 2"), bYear);
		}
		TestTrue(TEXT("Month rollover flag triggered"), bObservedMonthRoll);
		TestEqual(TEXT("Month rolled to 2"), Clock.Month, 2);
		TestEqual(TEXT("Day wrapped to 1 on new month"), Clock.Day, 1);

		// Advance remaining 11 months to roll Year 1 -> Year 2
		bool bObservedYearRoll = false;
		for (int32 PhaseStep = 0; PhaseStep < 11 * 30 * 4; ++PhaseStep)
		{
			Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
			bObservedYearRoll |= bYear;
		}
		TestTrue(TEXT("Year rollover flag triggered"), bObservedYearRoll);
		TestEqual(TEXT("Year rolled to 2"), Clock.Year, 2);
		TestEqual(TEXT("Month wrapped to 1 on new year"), Clock.Month, 1);
		TestEqual(TEXT("Day wrapped to 1 on new year"), Clock.Day, 1);
	}

	// 3. FWSFResourceLedger: Set/Add/CanAfford/TrySpend/TrySpendAll
	{
		FWSFResourceLedger Ledger;
		Ledger.SetBalance(Tag_Resource_Gold.GetTag(), 500);
		Ledger.SetBalance(Tag_Resource_Grain.GetTag(), 200);

		TestEqual(TEXT("Gold balance is 500"), Ledger.GetBalance(Tag_Resource_Gold.GetTag()), static_cast<int64>(500));
		TestEqual(TEXT("AddBalance +150 Gold -> 650"), Ledger.AddBalance(Tag_Resource_Gold.GetTag(), 150), static_cast<int64>(650));

		TestTrue(TEXT("CanAfford 400 Gold"), Ledger.CanAfford(Tag_Resource_Gold.GetTag(), 400));
		TestFalse(TEXT("Cannot afford 700 Gold"), Ledger.CanAfford(Tag_Resource_Gold.GetTag(), 700));
		TestFalse(TEXT("TrySpend 700 Gold fails"), Ledger.TrySpend(Tag_Resource_Gold.GetTag(), 700));
		TestEqual(TEXT("Failed TrySpend leaves Gold unchanged"), Ledger.GetBalance(Tag_Resource_Gold.GetTag()), static_cast<int64>(650));

		TestTrue(TEXT("TrySpend 250 Gold succeeds"), Ledger.TrySpend(Tag_Resource_Gold.GetTag(), 250));
		TestEqual(TEXT("Gold after spend is 400"), Ledger.GetBalance(Tag_Resource_Gold.GetTag()), static_cast<int64>(400));

		FWSFResourceLedger ExpensiveBundle;
		ExpensiveBundle.SetBalance(Tag_Resource_Gold.GetTag(), 300);
		ExpensiveBundle.SetBalance(Tag_Resource_Grain.GetTag(), 250); // Exceeds 200 Grain
		TestFalse(TEXT("CanAffordAll rejects bundle when Grain is short"), Ledger.CanAffordAll(ExpensiveBundle));
		TestFalse(TEXT("TrySpendAll rejects bundle atomically"), Ledger.TrySpendAll(ExpensiveBundle));
		TestEqual(TEXT("Atomic failure leaves Gold intact"), Ledger.GetBalance(Tag_Resource_Gold.GetTag()), static_cast<int64>(400));
		TestEqual(TEXT("Atomic failure leaves Grain intact"), Ledger.GetBalance(Tag_Resource_Grain.GetTag()), static_cast<int64>(200));

		FWSFResourceLedger ValidBundle;
		ValidBundle.SetBalance(Tag_Resource_Gold.GetTag(), 300);
		ValidBundle.SetBalance(Tag_Resource_Grain.GetTag(), 150);
		TestTrue(TEXT("CanAffordAll accepts affordable bundle"), Ledger.CanAffordAll(ValidBundle));
		TestTrue(TEXT("TrySpendAll deducts bundle"), Ledger.TrySpendAll(ValidBundle));
		TestEqual(TEXT("Gold after bundle spend is 100"), Ledger.GetBalance(Tag_Resource_Gold.GetTag()), static_cast<int64>(100));
		TestEqual(TEXT("Grain after bundle spend is 50"), Ledger.GetBalance(Tag_Resource_Grain.GetTag()), static_cast<int64>(50));

		TestEqual(TEXT("Negative AddBalance with bClampZero=true clamps to 0"),
			Ledger.AddBalance(Tag_Resource_Grain.GetTag(), -500, true), static_cast<int64>(0));
	}

	// 4. FWSFHeroInstance::EvaluateHeroAttribute: level growth + FlatAdd / PercentAdd / FinalMultiply
	{
		FWSFHeroTableRow HeroRow;
		HeroRow.BaseAttributes.SetBaseValue(Tag_Attr_Command.GetTag(), 80.0f);
		HeroRow.BaseAttributes.SetBaseValue(Tag_Attr_Valor.GetTag(), 60.0f);
		HeroRow.AttributeGrowthPerLevel.Add(Tag_Attr_Command.GetTag(), 5.0f);

		FWSFHeroInstance Hero;
		Hero.HeroId = FWSFHeroId(1);
		Hero.FactionId = FWSFFactionId(1);
		Hero.Level = 1;

		TestEqual(TEXT("Level 1 Command equals base 80.0"),
			Hero.EvaluateHeroAttribute(Tag_Attr_Command.GetTag(), HeroRow), 80.0f, KINDA_SMALL_NUMBER);

		Hero.Level = 4; // Base 80 + (4 - 1) * 5 = 95
		Hero.ActiveModifiers.Add({ Tag_Source_Weapon.GetTag(), Tag_Attr_Command.GetTag(), EWSFModifierOp::FlatAdd, 15.0f });
		Hero.ActiveModifiers.Add({ Tag_Source_Title.GetTag(), Tag_Attr_Command.GetTag(), EWSFModifierOp::PercentAdd, 0.20f });
		Hero.ActiveModifiers.Add({ Tag_Source_Formation.GetTag(), Tag_Attr_Command.GetTag(), EWSFModifierOp::PercentAdd, 0.10f });
		Hero.ActiveModifiers.Add({ Tag_Source_Weather.GetTag(), Tag_Attr_Command.GetTag(), EWSFModifierOp::FinalMultiply, 0.75f });
		// Unrelated attribute modifier must be ignored for Command
		Hero.ActiveModifiers.Add({ Tag_Source_Weapon.GetTag(), Tag_Attr_Valor.GetTag(), EWSFModifierOp::FlatAdd, 50.0f });

		// Expected: (95 + 15) * (1.0 + 0.20 + 0.10) * 0.75 = 110 * 1.3 * 0.75 = 107.25
		const float EvaluatedCommand = Hero.EvaluateHeroAttribute(Tag_Attr_Command.GetTag(), HeroRow);
		TestEqual(TEXT("Level 4 Command with FlatAdd/PercentAdd/FinalMultiply equals 107.25"),
			EvaluatedCommand, 107.25f, 1e-3f);

		const float EvaluatedValor = Hero.EvaluateHeroAttribute(Tag_Attr_Valor.GetTag(), HeroRow);
		TestEqual(TEXT("Valor evaluates independently with its own +50 FlatAdd"),
			EvaluatedValor, 110.0f, 1e-3f);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1CoreDeterminismHandlesAndTagModifiersTest,
	"WarSim.M1.CoreDeterminismHandlesAndTagModifiers",
	WSFM1Tests::M1TestFlags)

bool FWSFM1CoreDeterminismHandlesAndTagModifiersTest::RunTest(const FString& Parameters)
{
	using namespace WSFM1Tests;

	// 1. FWSFDeterministicRng: repeatability, stream orthogonality, ForkStream, unbiased ranges & unit vectors
	{
		FWSFDeterministicRng RngA(20261212ULL, 7ULL);
		FWSFDeterministicRng RngB(20261212ULL, 7ULL);
		FWSFDeterministicRng RngOtherStream(20261212ULL, 8ULL);

		bool bDifferentStreamDiverged = false;
		for (int32 Step = 0; Step < 128; ++Step)
		{
			const uint32 ValA = RngA.NextUInt32();
			const uint32 ValB = RngB.NextUInt32();
			const uint32 ValOther = RngOtherStream.NextUInt32();
			TestEqual(TEXT("Identical seed+stream produces identical uint32"), ValA, ValB);
			bDifferentStreamDiverged |= (ValA != ValOther);

			const int32 RangeVal = RngA.RandRangeInt32(-17, 23);
			const int32 RangeValB = RngB.RandRangeInt32(-17, 23);
			TestEqual(TEXT("Identical RandRangeInt32"), RangeVal, RangeValB);
			TestTrue(TEXT("RandRangeInt32 stays within [-17, 23]"), RangeVal >= -17 && RangeVal <= 23);

			const FVector2f DirA = RngA.NextUnitVector2f();
			const FVector2f DirB = RngB.NextUnitVector2f();
			TestEqual(TEXT("NextUnitVector2f X matches bit-for-bit"), WSFFloatMath::ToCanonicalBits(DirA.X), WSFFloatMath::ToCanonicalBits(DirB.X));
			TestEqual(TEXT("NextUnitVector2f Y matches bit-for-bit"), WSFFloatMath::ToCanonicalBits(DirA.Y), WSFFloatMath::ToCanonicalBits(DirB.Y));
			TestEqual(TEXT("NextUnitVector2f has unit length"), DirA.Size(), 1.0f, 1e-4f);
		}
		TestTrue(TEXT("Different stream IDs produce orthogonal sequences"), bDifferentStreamDiverged);

		const FWSFDeterministicRng Fork1 = RngA.ForkStream(0xABCDULL);
		const FWSFDeterministicRng Fork2 = RngB.ForkStream(0xABCDULL);
		FWSFDeterministicRng Fork1Copy = Fork1;
		FWSFDeterministicRng Fork2Copy = Fork2;
		TestEqual(TEXT("Forked streams reproduce identical sequence"), Fork1Copy.NextUInt64(), Fork2Copy.NextUInt64());
	}

	// 2. FWSFChecksum: -0.0f/+0.0f canonicalization & insertion-order-independent ordered ledgers
	{
		FWSFChecksum HashPosZero;
		FWSFChecksum HashNegZero;
		const float NegZero = -0.0f;
		HashPosZero.AddFloat(+0.0f);
		HashNegZero.AddFloat(NegZero);
		TestEqual(TEXT("-0.0f and +0.0f produce identical FWSFChecksum"), HashPosZero.Finalize(), HashNegZero.Finalize());

		// Insert resources & base attributes in opposite orders -> lexical sorted storage must yield identical checksums
		FWSFResourceLedger Ledger1;
		Ledger1.SetBalance(Tag_Resource_Grain.GetTag(), 900);
		Ledger1.SetBalance(Tag_Resource_Gold.GetTag(), 450);

		FWSFResourceLedger Ledger2;
		Ledger2.SetBalance(Tag_Resource_Gold.GetTag(), 450);
		Ledger2.SetBalance(Tag_Resource_Grain.GetTag(), 900);

		FWSFChecksum ResHash1, ResHash2;
		Ledger1.AppendChecksum(ResHash1);
		Ledger2.AppendChecksum(ResHash2);
		TestEqual(TEXT("ResourceLedger checksum is independent of tag insertion order"), ResHash1.Finalize(), ResHash2.Finalize());

		// UTF-8 case-insensitive string hashing (Chinese + ASCII + framing boundary safety)
		FWSFChecksum StrHashUpper, StrHashLower, StrHashConcatA, StrHashConcatB;
		StrHashUpper.AddStringCaseInsensitive(TEXT("WSF.Squad.玄甲骑_Alpha"));
		StrHashLower.AddStringCaseInsensitive(TEXT("wsf.squad.玄甲骑_alpha"));
		TestEqual(TEXT("UTF-8 case-insensitive checksum matches mixed-case ASCII + CJK"), StrHashUpper.Finalize(), StrHashLower.Finalize());

		StrHashConcatA.AddStringCaseInsensitive(TEXT("AB"));
		StrHashConcatA.AddStringCaseInsensitive(TEXT("C"));
		StrHashConcatB.AddStringCaseInsensitive(TEXT("A"));
		StrHashConcatB.AddStringCaseInsensitive(TEXT("BC"));
		TestNotEqual(TEXT("Length-prefixed UTF-8 checksum prevents (AB,C) vs (A,BC) collision"), StrHashConcatA.Finalize(), StrHashConcatB.Finalize());

		// Cross-architecture pure-polynomial SinCosRad & Atan2Rad precision across [-6*Pi, +6*Pi]
		float MaxTrigErr = 0.0f;
		float MaxAtanErr = 0.0f;
		for (int32 Sample = -360; Sample <= 360; ++Sample)
		{
			const float Angle = static_cast<float>(Sample) * (WSFFloatMath::TwoPi / 120.0f);
			float DetSin = 0.0f;
			float DetCos = 1.0f;
			WSFFloatMath::SinCosRad(Angle, DetSin, DetCos);

			MaxTrigErr = FMath::Max(MaxTrigErr, FMath::Abs(DetSin - FMath::Sin(Angle)));
			MaxTrigErr = FMath::Max(MaxTrigErr, FMath::Abs(DetCos - FMath::Cos(Angle)));

			const float RecoveredAngle = WSFFloatMath::Atan2Rad(DetSin, DetCos);
			const float WrappedOriginal = WSFFloatMath::WrapAnglePi(Angle);
			float AngleDiff = FMath::Abs(RecoveredAngle - WrappedOriginal);
			if (AngleDiff > WSFFloatMath::Pi)
			{
				AngleDiff = FMath::Abs(WSFFloatMath::TwoPi - AngleDiff);
			}
			MaxAtanErr = FMath::Max(MaxAtanErr, AngleDiff);
		}
		TestTrue(FString::Printf(TEXT("Deterministic SinCosRad max error (%.8f) < 1e-4 across [-6Pi, 6Pi]"), MaxTrigErr), MaxTrigErr < 1e-4f);
		TestTrue(FString::Printf(TEXT("Deterministic Atan2Rad max roundtrip error (%.8f) < 1e-4 rad"), MaxAtanErr), MaxAtanErr < 1e-4f);
		TestEqual(TEXT("Atan2Rad(0, 0) safely returns +0.0f"), WSFFloatMath::ToCanonicalBits(WSFFloatMath::Atan2Rad(0.0f, 0.0f)), 0u);
	}

	// 3. Generational Handles + TWSFGenerationalArena: ABA protection & deterministic slot-ascending traversal
	{
		struct FTestObstacle
		{
			int32 Durability = 0;
		};

		TWSFGenerationalArena<FTestObstacle, FWSFObstacleId> Arena;
		Arena.Reserve(8);

		FTestObstacle* Ptr0 = nullptr;
		FTestObstacle* Ptr1 = nullptr;
		FTestObstacle* Ptr2 = nullptr;
		const FWSFObstacleId H0 = Arena.Allocate(&Ptr0);
		const FWSFObstacleId H1 = Arena.Allocate(&Ptr1);
		const FWSFObstacleId H2 = Arena.Allocate(&Ptr2);
		Ptr0->Durability = 100;
		Ptr1->Durability = 200;
		Ptr2->Durability = 300;

		TestEqual(TEXT("Arena has 3 alive obstacles"), Arena.NumAlive(), 3);
		TestEqual(TEXT("H1 index is 1, generation is 1"), H1.GetIndex(), 1);
		TestEqual(TEXT("H1 initial generation is 1"), H1.GetGeneration(), 1);

		// Destroy H1 (slot 1), then allocate H3 -> must deterministically reuse lowest free slot (1) with Generation 2
		TestTrue(TEXT("Release(H1) succeeds"), Arena.Release(H1));
		TestFalse(TEXT("Double Release(H1) safely fails"), Arena.Release(H1));
		TestFalse(TEXT("Stale handle H1 is immediately invalid"), Arena.IsValidHandle(H1));
		TestNull(TEXT("TryGet(stale H1) returns nullptr"), Arena.TryGet(H1));

		FTestObstacle* Ptr3 = nullptr;
		const FWSFObstacleId H3 = Arena.Allocate(&Ptr3);
		Ptr3->Durability = 999;

		TestEqual(TEXT("H3 reuses slot index 1"), H3.GetIndex(), 1);
		TestEqual(TEXT("H3 increments generation to 2"), H3.GetGeneration(), 2);
		TestTrue(TEXT("H1 != H3 despite sharing slot index 1"), H1 != H3);
		TestNull(TEXT("ABA check: stale H1 still returns nullptr after slot reuse"), Arena.TryGet(H1));
		TestEqual(TEXT("New H3 reads 999 durability"), Arena.GetChecked(H3).Durability, 999);

		TArray<int32> VisitedDurabilities;
		Arena.ForEachAlive([&VisitedDurabilities](FWSFObstacleId /*Handle*/, const FTestObstacle& Elem)
		{
			VisitedDurabilities.Add(Elem.Durability);
		});
		TestEqual(TEXT("ForEachAlive visits all 3 alive slots"), VisitedDurabilities.Num(), 3);
		TestEqual(TEXT("Slot 0 visited first"), VisitedDurabilities[0], 100);
		TestEqual(TEXT("Reused Slot 1 visited second in ascending slot order"), VisitedDurabilities[1], 999);
		TestEqual(TEXT("Slot 2 visited third"), VisitedDurabilities[2], 300);
	}

	// 4. Integer-Tick Clock Helpers, FWSFTagCountLedger ref-counting, and ExpireAtTick + Override Modifiers
	{
		FWSFFixedStepAccumulator Clock;
		Clock.Reset(1.0f / 30.0f);
		Clock.CurrentTickIndex = 100;

		TestEqual(TEXT("1.5s quantizes to 45 ticks at 30Hz"), Clock.SecondsToTicksRound(1.5f), 45);
		TestEqual(TEXT("0.005s ceil-quantizes to at least 1 tick"), Clock.SecondsToTicksCeil(0.005f), 1);
		TestEqual(TEXT("MakeExpireTick(2.0s) from tick 100 -> 160"), Clock.MakeExpireTick(2.0f), static_cast<int64>(160));
		TestTrue(TEXT("Tick 12 is periodic for 5Hz period=6"), FWSFFixedStepAccumulator::IsPeriodicTickAt(12, 6, 0));
		TestFalse(TEXT("Tick 13 is not periodic for period=6 offset=0"), FWSFFixedStepAccumulator::IsPeriodicTickAt(13, 6, 0));
		TestTrue(TEXT("Tick 13 is periodic for period=6 offset=5"), FWSFFixedStepAccumulator::IsPeriodicTickAt(13, 6, 5));

		// Ref-counted overlappingConcealed tag (Forest + Fog Stratagem)
		FWSFTagCountLedger TagLedger;
		TestEqual(TEXT("Enter forest -> Concealed count = 1"), TagLedger.AddTag(WSFTags::State::Concealed), 1);
		TestEqual(TEXT("Fog stratagem -> Concealed count = 2"), TagLedger.AddTag(WSFTags::State::Concealed), 2);
		TagLedger.AddTag(WSFTags::Element::Fire, 1);

		TestTrue(TEXT("HasTagExact(State::Concealed) is true"), TagLedger.HasTagExact(WSFTags::State::Concealed));
		TestEqual(TEXT("Leave forest -> Concealed count drops to 1 (still concealed!)"), TagLedger.RemoveTag(WSFTags::State::Concealed), 1);
		TestTrue(TEXT("Squad remains concealed while Fog stratagem lasts"), TagLedger.HasTagExact(WSFTags::State::Concealed));
		TestEqual(TEXT("Fog stratagem ends -> Concealed count drops to 0"), TagLedger.RemoveTag(WSFTags::State::Concealed), 0);
		TestFalse(TEXT("Concealed tag removed when count hits 0"), TagLedger.HasTagExact(WSFTags::State::Concealed));

		// 4-stage attribute modifiers with ExpireAtTick & Override priority
		FWSFAttributeSetData Attrs;
		Attrs.SetBaseValue(WSFTags::Attr::Hero::MoveSpeed, 400.0f);

		TArray<FWSFAttributeModifier> Mods;
		// Permanent +50 FlatAdd -> 450
		Mods.Add(FWSFAttributeModifier::MakeFlat(Tag_Source_Weapon.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 50.0f, -1, 10));
		// Timed +20% haste expiring at Tick 130 -> 450 * 1.2 = 540
		Mods.Add(FWSFAttributeModifier::MakePercentAdd(Tag_Source_Formation.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 0.20f, 130, 11));
		// Timed Freeze Override (= 0.0f, Priority 10) expiring at Tick 115
		Mods.Add(FWSFAttributeModifier::MakeOverride(Tag_Source_Weather.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 0.0f, 10, 115, 12));
		// Lower-priority Override (= 200.0f, Priority 5) expiring at Tick 115 -> must lose to Priority 10
		Mods.Add(FWSFAttributeModifier::MakeOverride(Tag_Source_Title.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 200.0f, 5, 115, 13));

		TestEqual(TEXT("At Tick 110, Priority-10 Freeze Override forces MoveSpeed to 0"),
			Attrs.EvaluateAttribute(WSFTags::Attr::Hero::MoveSpeed, Mods, 0.0f, 0.0f, 110), 0.0f, 1e-3f);

		TestEqual(TEXT("At Tick 115, both Overrides expire -> Haste active: (400+50)*1.2 = 540"),
			Attrs.EvaluateAttribute(WSFTags::Attr::Hero::MoveSpeed, Mods, 0.0f, 0.0f, 115), 540.0f, 1e-3f);

		TestEqual(TEXT("At Tick 130, Haste also expires -> permanent FlatAdd only: 450"),
			Attrs.EvaluateAttribute(WSFTags::Attr::Hero::MoveSpeed, Mods, 0.0f, 0.0f, 130), 450.0f, 1e-3f);

		const int32 PrunedCount = FWSFAttributeSetData::PruneExpiredModifiers(Mods, 130);
		TestEqual(TEXT("PruneExpiredModifiers at Tick 130 removes 3 expired modifiers"), PrunedCount, 3);
		TestEqual(TEXT("Only 1 permanent modifier remains"), Mods.Num(), 1);
		TestEqual(TEXT("Remaining modifier ID is 10"), Mods[0].ModifierId, 10);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1BattleField25DAndFlowFieldTest,
	"WarSim.M1.BattleField25DAndFlowField",
	WSFM1Tests::M1TestFlags)

bool FWSFM1BattleField25DAndFlowFieldTest::RunTest(const FString& Parameters)
{
	using namespace WSFM1Tests;

	// 1. Cliff plateau + narrow SC2-style bIsRamp choke + FWSFFlowField25D steering
	{
		FWSFBattleField25D Field;
		Field.Initialize(32, 16, 100.0f, FVector2f::ZeroVector);
		TestTrue(TEXT("BattleField25D is valid 32x16"), Field.IsValidGrid());
		TestEqual(TEXT("BattleField25D has 512 cells"), Field.GetNumCells(), 512);

		// Raise right half (X >= 16) to CliffLevel 1, BaseHeight = 200 cm
		for (int32 Y = 0; Y < 16; ++Y)
		{
			for (int32 X = 16; X < 32; ++X)
			{
				FWSFBattleCell& Cell = Field.GetCellMutable(X, Y);
				Cell.BaseHeight = 200.0f;
				Cell.CliffLevel = 1;
			}
		}

		// Carve a narrow ramp choke at Y = 12 bridging CliffLevel 0 -> CliffLevel 1
		{
			FWSFBattleCell& RampLow = Field.GetCellMutable(15, 12);
			RampLow.BaseHeight = 66.7f;
			RampLow.CliffLevel = 0;
			RampLow.bIsRamp = 1;

			FWSFBattleCell& RampHigh = Field.GetCellMutable(16, 12);
			RampHigh.BaseHeight = 133.3f;
			RampHigh.CliffLevel = 1;
			RampHigh.bIsRamp = 1;
		}

		constexpr float MaxClimb = 100.0f;
		TestFalse(TEXT("Direct cliff edge (15,4)->(16,4) is impassable"),
			Field.CanTraverseBetweenAdjacentCells(15, 4, 16, 4, MaxClimb));
		TestTrue(TEXT("Ramp choke (15,12)->(16,12) is traversable"),
			Field.CanTraverseBetweenAdjacentCells(15, 12, 16, 12, MaxClimb));
		TestTrue(TEXT("Ramp entry (14,12)->(15,12) is traversable"),
			Field.CanTraverseBetweenAdjacentCells(14, 12, 15, 12, MaxClimb));
		TestTrue(TEXT("Ramp exit (16,12)->(17,12) is traversable"),
			Field.CanTraverseBetweenAdjacentCells(16, 12, 17, 12, MaxClimb));

		FWSFFlowField25D FlowField;
		FlowField.ReserveForGrid(32, 16);

		FWSFFlowFieldCostParams CostParams;
		CostParams.MaxClimbHeightDelta = MaxClimb;

		const FIntPoint HighGroundGoal(24, 4);
		FlowField.GenerateFlowField(Field, TConstArrayView<FIntPoint>(&HighGroundGoal, 1), CostParams);

		TestTrue(TEXT("FlowField is valid for Field"), FlowField.IsValidForField(Field));
		TestTrue(TEXT("High ground goal is reachable"), FlowField.IsCellReachable(24, 4));
		TestTrue(TEXT("Low ground unit cell (12,4) is reachable via ramp"), FlowField.IsCellReachable(12, 4));
		TestTrue(TEXT("Low ground cliff-base cell (15,4) is reachable via ramp"), FlowField.IsCellReachable(15, 4));

		TestTrue(TEXT("Ramp entrance (15,12) has lower integration cost than cliff wall (15,4)"),
			FlowField.GetCellIntegrationCost(15, 12) < FlowField.GetCellIntegrationCost(15, 4));

		const FVector2f FlowAt12_4 = FlowField.GetCellFlowVector(12, 4);
		const FVector2f FlowAt15_4 = FlowField.GetCellFlowVector(15, 4);
		const FVector2f SampledFlow = FlowField.SampleFlowVector(Field, Field.CellToWorldCenter(12, 4));

		TestTrue(TEXT("Low-ground unit at (12,4) steers +Y toward ramp at Y=12"), FlowAt12_4.Y > 0.25f);
		TestTrue(TEXT("Cliff-wall cell (15,4) steers +Y along cliff rather than +X through cliff"),
			FlowAt15_4.Y > 0.5f && FlowAt15_4.X <= 0.15f);
		TestTrue(TEXT("Sampled flow vector at (12,4) is normalized and steers toward ramp"),
			SampledFlow.Size() > 0.9f && SampledFlow.Y > 0.25f);
	}

	// 2. DeformHeightCircle: crater depression & mound raising with CliffLevel update
	{
		FWSFBattleField25D DeformField;
		DeformField.Initialize(16, 16, 100.0f, FVector2f::ZeroVector);

		const FVector2f CraterCenter = DeformField.CellToWorldCenter(5, 5);
		DeformField.DeformHeightCircle(CraterCenter, 250.0f, -120.0f, 200.0f);

		const float CenterHeight = DeformField.GetCell(5, 5).BaseHeight;
		const float NeighborHeight = DeformField.GetCell(6, 5).BaseHeight;
		const float FarHeight = DeformField.GetCell(10, 5).BaseHeight;

		TestTrue(TEXT("Crater center depressed significantly"), CenterHeight < -100.0f);
		TestTrue(TEXT("Crater neighbor has smooth partial falloff"), NeighborHeight < 0.0f && NeighborHeight > CenterHeight);
		TestEqual(TEXT("Cell outside crater radius is untouched"), FarHeight, 0.0f, KINDA_SMALL_NUMBER);

		const FVector2f MoundCenter = DeformField.CellToWorldCenter(11, 11);
		DeformField.DeformHeightCircle(MoundCenter, 250.0f, 250.0f, 200.0f);

		TestTrue(TEXT("Mound center elevated >= 200 cm"), DeformField.GetCell(11, 11).BaseHeight >= 200.0f);
		TestEqual(TEXT("Mound center CliffLevel updated to 1"), static_cast<int32>(DeformField.GetCell(11, 11).CliffLevel), 1);
	}

	// 3. Water dam breach flooding via StepWaterFloodAutomata & total water volume conservation
	{
		FWSFBattleField25D FloodField;
		FloodField.Initialize(16, 8, 100.0f, FVector2f::ZeroVector);

		// Build enclosed reservoir on X in [1..5], Y in [1..6] with StaticBlock walls
		const uint8 StaticFlag = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock);
		const uint8 DamFlag = static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);

		FloodField.SetDynamicObstacleRect(FVector2f(0.0f, 0.0f), FVector2f(99.0f, 799.0f), StaticFlag, 0);     // X=0
		FloodField.SetDynamicObstacleRect(FVector2f(0.0f, 0.0f), FVector2f(699.0f, 99.0f), StaticFlag, 0);     // Y=0
		FloodField.SetDynamicObstacleRect(FVector2f(0.0f, 700.0f), FVector2f(699.0f, 799.0f), StaticFlag, 0);  // Y=7
		FloodField.SetDynamicObstacleRect(FVector2f(600.0f, 100.0f), FVector2f(699.0f, 299.0f), StaticFlag, 0); // X=6, Y=1..2
		FloodField.SetDynamicObstacleRect(FVector2f(600.0f, 500.0f), FVector2f(699.0f, 699.0f), StaticFlag, 0); // X=6, Y=5..6
		// WaterDam across X=6, Y=3..4
		FloodField.SetDynamicObstacleRect(FVector2f(600.0f, 300.0f), FVector2f(699.0f, 499.0f), DamFlag, 0);

		for (int32 Y = 1; Y <= 6; ++Y)
		{
			for (int32 X = 1; X <= 5; ++X)
			{
				FloodField.GetCellMutable(X, Y).WaterDepth = 100.0f;
			}
		}

		const double InitialVolume = ComputeTotalWaterVolume(FloodField);
		TestEqual(TEXT("Initial reservoir volume is 3000.0"), InitialVolume, 3000.0, 1e-3);

		TArray<float> ScratchWaterDelta;
		ScratchWaterDelta.SetNumZeroed(FloodField.GetNumCells());

		// Intact dam prevents downstream flooding
		for (int32 Step = 0; Step < 5; ++Step)
		{
			FWSFHydrologySolver::StepWaterFloodAutomata(FloodField, {}, ScratchWaterDelta, 0.25f);
		}
		TestEqual(TEXT("Intact dam blocks water from reaching downstream cell (8,3)"),
			FloodField.GetCell(8, 3).WaterDepth, 0.0f, KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Water volume conserved while dam intact"),
			ComputeTotalWaterVolume(FloodField), InitialVolume, 0.05);

		// Breach the dam
		FloodField.SetDynamicObstacleRect(FVector2f(600.0f, 300.0f), FVector2f(699.0f, 499.0f), 0, DamFlag);
		for (int32 Step = 0; Step < 25; ++Step)
		{
			FWSFHydrologySolver::StepWaterFloodAutomata(FloodField, {}, ScratchWaterDelta, 0.25f);
		}

		TestTrue(TEXT("Breached dam floods downstream cell (8,3)"), FloodField.GetCell(8, 3).WaterDepth > 0.1f);
		TestEqual(TEXT("Total water volume is conserved after dam breach flooding"),
			ComputeTotalWaterVolume(FloodField), InitialVolume, 0.05);
	}

	// 4. Night battle FWSFWeatherSystem::IsWorldPosIlluminated (dark vs LightSource vs active burning SoA element)
	{
		FWSFBattleField25D NightField;
		NightField.Initialize(20, 20, 100.0f, FVector2f::ZeroVector);
		TArray<FWSFCellElementState> NightElements;
		NightElements.SetNum(NightField.GetNumCells());

		const FVector2f TargetPos = NightField.CellToWorldCenter(10, 10);
		const FVector2f FarPos = NightField.CellToWorldCenter(1, 1);

		TestTrue(TEXT("Daytime battle is always illuminated"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, false, 6.0f));
		TestFalse(TEXT("Unlit night battle position is dark"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, true, 6.0f));

		// Place a torch / LightSource flag within radius (3 cells away)
		NightField.GetCellMutable(13, 10).ObstacleFlags |= static_cast<uint8>(EWSFCellObstacleFlags::LightSource);
		TestTrue(TEXT("Night battle position near LightSource cell is illuminated"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, true, 6.0f));
		TestFalse(TEXT("Distant night battle position beyond LightSourceRadiusCells stays dark"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, FarPos, true, 6.0f));

		// Clear LightSource and test active burning SoA element illumination
		NightField.GetCellMutable(13, 10).ObstacleFlags &= ~static_cast<uint8>(EWSFCellObstacleFlags::LightSource);
		TestFalse(TEXT("Clearing LightSource returns target to darkness"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, true, 6.0f));

		FWSFCellElementState& FireState = NightElements[NightField.GetCellIndex(10, 13)];
		FireState.ElementIndex = 2; // Non-luminous element (e.g. smoke/oil/mud)
		FireState.Intensity = 180;
		FireState.RemainingTicks = 40;
		FireState.bEmitsLight = 0;
		TestFalse(TEXT("Non-luminous active element (smoke/mud) does NOT illuminate night battle"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, true, 6.0f));

		FireState.ElementIndex = 1; // Burning fire element
		FireState.Intensity = 220;
		FireState.bEmitsLight = 1;
		TestTrue(TEXT("Night battle position near active burning element (bEmitsLight=1) is illuminated"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, true, 6.0f));
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1SpatialHash2000UnitsTest,
	"WarSim.M1.SpatialHash2000Units",
	WSFM1Tests::M1TestFlags)

bool FWSFM1SpatialHash2000UnitsTest::RunTest(const FString& Parameters)
{
	constexpr int32 NumAgents = 2000;
	const FVector2f Origin(-5000.0f, -5000.0f);
	constexpr float CellSize = 250.0f;
	constexpr int32 GridWidth = 40;
	constexpr int32 GridHeight = 40;

	TArray<FVector2f> AgentPositions;
	AgentPositions.Reserve(NumAgents);

	FRandomStream Rng(421337);
	for (int32 Index = 0; Index < NumAgents; ++Index)
	{
		// Include occasional boundary/out-of-bounds positions to verify clamping edge cases
		const float Range = (Index % 100 == 0) ? 5400.0f : 4900.0f;
		AgentPositions.Emplace(
			Rng.FRandRange(-Range, Range),
			Rng.FRandRange(-Range, Range));
	}

	FWSFSpatialHash2D SpatialHash;
	SpatialHash.Initialize(Origin, CellSize, GridWidth, GridHeight);
	SpatialHash.ReserveAgents(NumAgents);
	SpatialHash.Rebuild(AgentPositions);

	TestTrue(TEXT("SpatialHash is initialized"), SpatialHash.IsInitialized());
	TestEqual(TEXT("SpatialHash indexed all 2000 agents"), SpatialHash.GetIndexedAgentCount(), NumAgents);

	struct FQueryCase
	{
		FVector2f Center;
		float Radius;
		int32 IgnoreIndex;
	};

	TArray<FQueryCase> Queries;
	Queries.Add({ FVector2f(0.0f, 0.0f), 600.0f, INDEX_NONE });
	Queries.Add({ FVector2f(-4950.0f, 4950.0f), 850.0f, INDEX_NONE });
	Queries.Add({ FVector2f(5300.0f, -5250.0f), 900.0f, INDEX_NONE });
	for (int32 Q = 0; Q < 20; ++Q)
	{
		const int32 SelfIdx = Rng.RandRange(0, NumAgents - 1);
		const float Radius = Rng.FRandRange(120.0f, 950.0f);
		Queries.Add({ AgentPositions[SelfIdx], Radius, SelfIdx });
	}

	TArray<int32> HashResults;
	TArray<int32> BruteForceResults;

	for (int32 QueryIdx = 0; QueryIdx < Queries.Num(); ++QueryIdx)
	{
		const FQueryCase& Query = Queries[QueryIdx];
		HashResults.Reset();
		BruteForceResults.Reset();

		SpatialHash.QueryRadius(Query.Center, Query.Radius, AgentPositions, HashResults, Query.IgnoreIndex);

		const float RadiusSq = Query.Radius * Query.Radius;
		for (int32 AgentIdx = 0; AgentIdx < NumAgents; ++AgentIdx)
		{
			if (AgentIdx == Query.IgnoreIndex)
			{
				continue;
			}
			if (FVector2f::DistSquared(AgentPositions[AgentIdx], Query.Center) <= RadiusSq)
			{
				BruteForceResults.Add(AgentIdx);
			}
		}

		HashResults.Sort();
		BruteForceResults.Sort();

		const FString Label = FString::Printf(TEXT("Query %d matches brute-force count (%d)"), QueryIdx, BruteForceResults.Num());
		if (!TestEqual(Label, HashResults.Num(), BruteForceResults.Num()))
		{
			return false;
		}

		for (int32 i = 0; i < BruteForceResults.Num(); ++i)
		{
			if (!TestEqual(TEXT("SpatialHash neighbor index matches brute-force ground truth"), HashResults[i], BruteForceResults[i]))
			{
				return false;
			}
		}
	}

	// Also verify QueryRadius appends without clearing existing elements in OutNeighbors
	TArray<int32> AppendBuffer;
	AppendBuffer.Add(-999);
	SpatialHash.QueryRadius(FVector2f::ZeroVector, 400.0f, AgentPositions, AppendBuffer);
	TestEqual(TEXT("QueryRadius preserves pre-existing element at index 0"), AppendBuffer[0], -999);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1CityGridAndCampaignGraphTest,
	"WarSim.M1.CityGridAndCampaignGraph",
	WSFM1Tests::M1TestFlags)

bool FWSFM1CityGridAndCampaignGraphTest::RunTest(const FString& Parameters)
{
	using namespace WSFM1Tests;

	// 1. FWSFCityGrid2D: 2x3 rotated 90 deg -> 3x2, collision rejection, adjacency queries
	{
		FWSFCityGrid2D CityGrid;
		CityGrid.Initialize(10, 10, static_cast<uint8>(EWSFCityTerrainFlags::LandBuildable));
		TestTrue(TEXT("CityGrid is valid 10x10"), CityGrid.IsValidGrid());

		TestTrue(TEXT("2x3 rotated 90 degrees -> 3x2"),
			FWSFCityGrid2D::GetRotatedFootprintSize(FIntPoint(2, 3), 1) == FIntPoint(3, 2));

		// Place Building 101 (2x3 rotated 1 quarter-turn -> occupies X=[2..4], Y=[2..3])
		const bool bPlaced101 = CityGrid.PlaceBuilding(101, FIntPoint(2, 2), FIntPoint(2, 3), 1);
		TestTrue(TEXT("Placed rotated 2x3->3x2 building 101 at (2,2)"), bPlaced101);

		const FWSFCityPlacedFootprint* Footprint101 = CityGrid.FindPlacedBuilding(101);
		TestNotNull(TEXT("Found placed footprint for 101"), Footprint101);
		if (Footprint101)
		{
			TestTrue(TEXT("Stored rotated size is 3x2"), Footprint101->GetRotatedSize() == FIntPoint(3, 2));
		}

		TestEqual(TEXT("Cell (4,3) is occupied by rotated 101"), CityGrid.GetBuildingAtCell(4, 3), 101);
		TestEqual(TEXT("Cell (2,4) is empty (would be occupied if unrotated 2x3)"), CityGrid.GetBuildingAtCell(2, 4), INDEX_NONE);

		// Collision rejection: overlapping cell (4,3)
		TestFalse(TEXT("CanPlaceBuilding rejects overlapping footprint"),
			CityGrid.CanPlaceBuilding(FIntPoint(4, 3), FIntPoint(1, 2), 0));
		TestFalse(TEXT("PlaceBuilding rejects overlapping footprint"),
			CityGrid.PlaceBuilding(102, FIntPoint(4, 3), FIntPoint(1, 2), 0));
		TestEqual(TEXT("Failed placement preserves 101 at (4,3)"), CityGrid.GetBuildingAtCell(4, 3), 101);

		// Out-of-bounds & Unbuildable terrain rejection
		TestFalse(TEXT("PlaceBuilding rejects out-of-bounds footprint"),
			CityGrid.PlaceBuilding(102, FIntPoint(9, 9), FIntPoint(2, 2), 0));
		CityGrid.SetCellTerrainMask(0, 0, static_cast<uint8>(EWSFCityTerrainFlags::Unbuildable));
		TestFalse(TEXT("PlaceBuilding rejects Unbuildable terrain"),
			CityGrid.PlaceBuilding(102, FIntPoint(0, 0), FIntPoint(1, 1), 0));

		// Place orthogonal neighbor 102 (2x2 at (5,2)), diagonal neighbor 103 (1x1 at (1,1)), and Chebyshev distance-2 neighbor 104 (1x1 at (6,5): dx=6-4=2, dy=5-3=2)
		TestTrue(TEXT("Placed orthogonal neighbor 102"), CityGrid.PlaceBuilding(102, FIntPoint(5, 2), FIntPoint(2, 2), 0));
		TestTrue(TEXT("Placed diagonal neighbor 103"), CityGrid.PlaceBuilding(103, FIntPoint(1, 1), FIntPoint(1, 1), 0));
		TestTrue(TEXT("Placed distance-2 neighbor 104"), CityGrid.PlaceBuilding(104, FIntPoint(6, 5), FIntPoint(1, 1), 0));

		TArray<int32> Adj4Way;
		CityGrid.QueryAdjacentBuildings4Way(101, Adj4Way);
		Adj4Way.Sort();
		TestEqual(TEXT("4-way adjacency finds 1 building"), Adj4Way.Num(), 1);
		if (Adj4Way.Num() == 1)
		{
			TestEqual(TEXT("4-way neighbor is 102"), Adj4Way[0], 102);
		}

		TArray<int32> Adj8Way;
		CityGrid.QueryAdjacentBuildings8Way(101, Adj8Way);
		Adj8Way.Sort();
		TestEqual(TEXT("8-way adjacency finds 2 buildings"), Adj8Way.Num(), 2);
		if (Adj8Way.Num() == 2)
		{
			TestEqual(TEXT("8-way neighbor[0] is 102"), Adj8Way[0], 102);
			TestEqual(TEXT("8-way neighbor[1] is 103"), Adj8Way[1], 103);
		}

		TArray<int32> AdjChebyshev2;
		CityGrid.QueryAdjacentBuildingsChebyshev(101, 2, AdjChebyshev2);
		AdjChebyshev2.Sort();
		TestEqual(TEXT("Chebyshev radius-2 query finds 3 buildings"), AdjChebyshev2.Num(), 3);

		TestTrue(TEXT("RemoveBuilding(103) succeeds"), CityGrid.RemoveBuilding(103));
		TestEqual(TEXT("Removed cell (1,1) is empty"), CityGrid.GetBuildingAtCell(1, 1), INDEX_NONE);
		CityGrid.QueryAdjacentBuildings8Way(101, Adj8Way);
		TestEqual(TEXT("After removing 103, 8-way adjacency finds only 102"), Adj8Way.Num(), 1);
	}

	// 2. FWSFCampaignGraph: A* routing around enemy blocking pass, direct attack on pass, and edge collision
	{
		const FWSFFactionId FactionA(1);
		const FWSFFactionId FactionB(2);

		const FWSFSettlementId NodeStart(1);
		const FWSFSettlementId NodeEnemyPass(2);
		const FWSFSettlementId NodeDetour(3);
		const FWSFSettlementId NodeGoal(4);

		FWSFCampaignGraph Graph;
		Graph.AddOrUpdateNode({ NodeStart, FVector2f(0.0f, 0.0f), Tag_Node_Capital.GetTag(), FactionA, true });
		Graph.AddOrUpdateNode({ NodeEnemyPass, FVector2f(100.0f, 0.0f), Tag_Node_Pass.GetTag(), FactionB, true });
		Graph.AddOrUpdateNode({ NodeDetour, FVector2f(100.0f, 150.0f), Tag_Node_Capital.GetTag(), FactionA, false });
		Graph.AddOrUpdateNode({ NodeGoal, FVector2f(200.0f, 0.0f), Tag_Node_Capital.GetTag(), FactionB, true });

		Graph.AddOrUpdateEdge({ 1, NodeStart, NodeEnemyPass, 100.0f, Tag_Road_Highway.GetTag(), true });
		Graph.AddOrUpdateEdge({ 2, NodeEnemyPass, NodeGoal, 100.0f, Tag_Road_Highway.GetTag(), true });
		Graph.AddOrUpdateEdge({ 3, NodeStart, NodeDetour, 180.0f, Tag_Road_Highway.GetTag(), true });
		Graph.AddOrUpdateEdge({ 4, NodeDetour, NodeGoal, 180.0f, Tag_Road_Highway.GetTag(), true });

		TArray<FWSFSettlementId> NodePath;
		TArray<int32> EdgePath;

		// FactionA marching Start -> Goal must detour around enemy-held NodeEnemyPass (bBlocksEnemyTransit = true)
		const bool bFoundDetour = Graph.FindShortestPathAStar(NodeStart, NodeGoal, FactionA, NodePath, EdgePath);
		TestTrue(TEXT("A* finds detour path around blocking enemy pass"), bFoundDetour);
		TestEqual(TEXT("Detour NodePath has 3 nodes"), NodePath.Num(), 3);
		TestEqual(TEXT("Detour EdgePath has 2 edges"), EdgePath.Num(), 2);
		if (NodePath.Num() == 3 && EdgePath.Num() == 2)
		{
			TestTrue(TEXT("NodePath[0] == Start"), NodePath[0] == NodeStart);
			TestTrue(TEXT("NodePath[1] == Detour"), NodePath[1] == NodeDetour);
			TestTrue(TEXT("NodePath[2] == Goal"), NodePath[2] == NodeGoal);
			TestEqual(TEXT("EdgePath[0] == Edge 3"), EdgePath[0], 3);
			TestEqual(TEXT("EdgePath[1] == Edge 4"), EdgePath[1], 4);
		}

		// Targeting the enemy pass directly as GoalNode must still be allowed
		const bool bFoundDirectAttack = Graph.FindShortestPathAStar(NodeStart, NodeEnemyPass, FactionA, NodePath, EdgePath);
		TestTrue(TEXT("A* allows targeting enemy blocking pass directly"), bFoundDirectAttack);
		TestEqual(TEXT("Direct attack NodePath has 2 nodes"), NodePath.Num(), 2);
		if (NodePath.Num() == 2 && EdgePath.Num() == 1)
		{
			TestTrue(TEXT("Direct attack ends at NodeEnemyPass"), NodePath[1] == NodeEnemyPass);
			TestEqual(TEXT("Direct attack uses Edge 1"), EdgePath[0], 1);
		}

		// Once FactionA captures NodeEnemyPass, shortest path switches back to the pass
		TestTrue(TEXT("SetNodeOwner captures NodeEnemyPass for FactionA"), Graph.SetNodeOwner(NodeEnemyPass, FactionA));
		const bool bFoundPassRoute = Graph.FindShortestPathAStar(NodeStart, NodeGoal, FactionA, NodePath, EdgePath);
		TestTrue(TEXT("A* finds shorter route after pass capture"), bFoundPassRoute);
		if (NodePath.Num() == 3)
		{
			TestTrue(TEXT("Captured pass NodePath[1] == NodeEnemyPass"), NodePath[1] == NodeEnemyPass);
		}

		// Road interception checks
		TestTrue(TEXT("Armies within ContactRadius collide on edge"),
			Graph.AreArmiesCollidingOnEdge(48.0f, 52.0f, 5.0f));
		TestFalse(TEXT("Armies outside ContactRadius do not collide on edge"),
			Graph.AreArmiesCollidingOnEdge(40.0f, 52.0f, 5.0f));
		TestTrue(TEXT("Normalized edge progress collision within world radius"),
			Graph.AreArmiesCollidingOnEdgeNormalized(1, 0.48f, 0.52f, 5.0f));
		TestFalse(TEXT("Normalized edge progress outside world radius"),
			Graph.AreArmiesCollidingOnEdgeNormalized(1, 0.40f, 0.52f, 5.0f));
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Containers/WSFGenerationalArena.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Graph/WSFCampaignGraph.h"
#include "Grid/WSFCityGrid2D.h"
#include "HAL/FileManager.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Math/RandomStream.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Modules/ModuleManager.h"
#include "NativeGameplayTags.h"
#include "Navigation/WSFFlowField25D.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "SpatialHash/WSFSpatialHash2D.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"
#include "Time/WSFFixedTickClock.h"
#include "Types/WSFHandleTypes.h"
#include "Types/WSFTagValueMap.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"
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
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Road_Mountain, "WarSimTest.Road.MountainPath");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Road_Waterway, "WarSimTest.Road.Waterway");

	static constexpr EAutomationTestFlags M1TestFlags =
		EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 纯 C++ 零业务依赖测试句柄（用于验证 WSFCore 句柄生成宏与 TWSFGenerationalArena）。 */
	struct FTestArenaHandle
	{
		WSF_IMPLEMENT_RAW_ID_HANDLE_BODY(FTestArenaHandle)
	};

	/** 带精确构造/析构计数追踪与 FArchive 序列化的测试元素（验证 TTypeCompatibleBytes 原位生命周期与存读档）。 */
	struct FTestArenaItem
	{
		int32 Durability = 0;
		int32* LiveCounterPtr = nullptr;

		FTestArenaItem() = default;

		explicit FTestArenaItem(int32 InDurability, int32* InCounter = nullptr)
			: Durability(InDurability)
			, LiveCounterPtr(InCounter)
		{
			if (LiveCounterPtr)
			{
				++(*LiveCounterPtr);
			}
		}

		FTestArenaItem(const FTestArenaItem& Other)
			: Durability(Other.Durability)
			, LiveCounterPtr(Other.LiveCounterPtr)
		{
			if (LiveCounterPtr)
			{
				++(*LiveCounterPtr);
			}
		}

		FTestArenaItem(FTestArenaItem&& Other) noexcept
			: Durability(Other.Durability)
			, LiveCounterPtr(Other.LiveCounterPtr)
		{
			Other.LiveCounterPtr = nullptr;
		}

		FTestArenaItem& operator=(const FTestArenaItem& Other)
		{
			if (this != &Other)
			{
				if (LiveCounterPtr)
				{
					--(*LiveCounterPtr);
				}
				Durability = Other.Durability;
				LiveCounterPtr = Other.LiveCounterPtr;
				if (LiveCounterPtr)
				{
					++(*LiveCounterPtr);
				}
			}
			return *this;
		}

		FTestArenaItem& operator=(FTestArenaItem&& Other) noexcept
		{
			if (this != &Other)
			{
				if (LiveCounterPtr)
				{
					--(*LiveCounterPtr);
				}
				Durability = Other.Durability;
				LiveCounterPtr = Other.LiveCounterPtr;
				Other.LiveCounterPtr = nullptr;
			}
			return *this;
		}

		~FTestArenaItem()
		{
			if (LiveCounterPtr)
			{
				--(*LiveCounterPtr);
				LiveCounterPtr = nullptr;
			}
		}

		friend FArchive& operator<<(FArchive& Ar, FTestArenaItem& Item)
		{
			Ar << Item.Durability;
			return Ar;
		}
	};

	/** Runs fixed-step simulation at arbitrary float TimeScale until TargetTicks are executed and returns deterministic integrated value. */
	static float SimulateFixedTicks(
		float InTimeScale,
		float RealFrameDelta,
		int32 MaxFrames,
		int32 TargetTicks,
		int32& OutFramesUsed,
		FWSFFixedStepAccumulator& OutAccumulator)
	{
		OutAccumulator.Reset(1.0f / 30.0f);
		OutAccumulator.SetTimeScale(InTimeScale, /*bAutoUnpause=*/true);

		float DeterministicPosition = 0.0f;
		constexpr float ConstantVelocity = 150.0f;
		OutFramesUsed = 0;
		int32 ExecutedTargetSteps = 0;

		for (int32 FrameIndex = 0; FrameIndex < MaxFrames && ExecutedTargetSteps < TargetTicks; ++FrameIndex)
		{
			++OutFramesUsed;
			const int32 Steps = OutAccumulator.ConsumeFrame(RealFrameDelta);
			for (int32 Step = 0; Step < Steps && ExecutedTargetSteps < TargetTicks; ++Step)
			{
				DeterministicPosition += ConstantVelocity * OutAccumulator.FixedDeltaSeconds;
				++ExecutedTargetSteps;
			}
		}

		return DeterministicPosition;
	}

	static double ComputeTotalWaterVolume(TConstArrayView<float> WaterDepths)
	{
		double TotalWater = 0.0;
		for (float Depth : WaterDepths)
		{
			TotalWater += static_cast<double>(Depth);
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

	// 1. FWSFFixedStepAccumulator: Orthogonal bPaused + arbitrary float TimeScale determinism & substep cap
	{
		FWSFFixedStepAccumulator PausedAcc;
		PausedAcc.Reset(1.0f / 30.0f);
		PausedAcc.SetTimeScale(2.5f, /*bAutoUnpause=*/true);
		PausedAcc.SetPaused(true);
		TestTrue(TEXT("SetPaused(true) reports IsPaused"), PausedAcc.IsPaused());
		TestEqual(TEXT("Orthogonal pause preserves configured TimeScale (2.5x)"), PausedAcc.GetTimeScale(), 2.5f, 1e-4f);
		TestEqual(TEXT("EffectiveTimeScale while paused is 0.0"), PausedAcc.GetEffectiveTimeScale(), 0.0f, 1e-6f);
		TestEqual(TEXT("Paused ConsumeFrame executes 0 ticks"), PausedAcc.ConsumeFrame(1.0f), 0);
		TestEqual(TEXT("Paused CurrentTickIndex stays 0"), PausedAcc.CurrentTickIndex, static_cast<int64>(0));
		PausedAcc.SetPaused(false);
		TestEqual(TEXT("Unpausing restores exact 2.5x EffectiveTimeScale"), PausedAcc.GetEffectiveTimeScale(), 2.5f, 1e-4f);

		FWSFFixedStepAccumulator HitchAcc;
		HitchAcc.Reset(1.0f / 30.0f);
		HitchAcc.SetTimeScale(1.0f, /*bAutoUnpause=*/true);
		const int32 HitchSteps = HitchAcc.ConsumeFrame(10.0f);
		TestEqual(TEXT("Large frame delta is capped by MaxSubStepsPerFrame"), HitchSteps, HitchAcc.MaxSubStepsPerFrame);

		// Compare arbitrary float scales 0.1x, 1.0x, 2.5x, and 4.0x reaching the exact same 90 logic ticks (3.0s of logic time)
		constexpr int32 TargetTicks = 90;
		int32 FramesSlowMo = 0;
		int32 Frames1x = 0;
		int32 Frames2_5x = 0;
		int32 Frames4x = 0;
		FWSFFixedStepAccumulator AccSlowMo;
		FWSFFixedStepAccumulator Acc1x;
		FWSFFixedStepAccumulator Acc2_5x;
		FWSFFixedStepAccumulator Acc4x;

		const float PosSlowMo = SimulateFixedTicks(0.1f, 1.0f / 30.0f, 920, TargetTicks, FramesSlowMo, AccSlowMo);
		const float Pos1x = SimulateFixedTicks(1.0f, 1.0f / 60.0f, 200, TargetTicks, Frames1x, Acc1x);
		const float Pos2_5x = SimulateFixedTicks(2.5f, 1.0f / 60.0f, 100, TargetTicks, Frames2_5x, Acc2_5x);
		const float Pos4x = SimulateFixedTicks(4.0f, 1.0f / 60.0f, 60, TargetTicks, Frames4x, Acc4x);

		TestEqual(TEXT("0.1x reached exact 90 ticks"), AccSlowMo.CurrentTickIndex, static_cast<int64>(TargetTicks));
		TestEqual(TEXT("1.0x reached exact 90 ticks"), Acc1x.CurrentTickIndex, static_cast<int64>(TargetTicks));
		TestTrue(TEXT("2.5x multi-substep frame crossed 90 ticks cleanly"), Acc2_5x.CurrentTickIndex >= TargetTicks && Acc2_5x.CurrentTickIndex <= TargetTicks + 1);
		TestEqual(TEXT("4.0x reached exact 90 ticks"), Acc4x.CurrentTickIndex, static_cast<int64>(TargetTicks));

		TestTrue(TEXT("0.1x took ~900 frames at 30Hz"), FramesSlowMo >= 899 && FramesSlowMo <= 902);
		TestTrue(TEXT("1.0x took ~180 frames at 60Hz"), Frames1x >= 179 && Frames1x <= 181);
		TestEqual(TEXT("4.0x took 45 frames at 60Hz"), Frames4x, 45);

		TestEqual(TEXT("0.1x and 1.0x produce identical deterministic simulation result"), PosSlowMo, Pos1x, 0.0f);
		TestEqual(TEXT("2.5x and 1.0x produce identical deterministic simulation result"), Pos2_5x, Pos1x, 0.0f);
		TestEqual(TEXT("4.0x and 1.0x produce identical deterministic simulation result"), Pos4x, Pos1x, 0.0f);
		TestEqual(TEXT("Elapsed logic seconds equals 3.0s"), Acc1x.GetElapsedLogicSeconds(), 3.0, 1e-4);

		const float Alpha = AccSlowMo.GetRenderInterpolationAlpha();
		TestTrue(TEXT("Render interpolation alpha is in [0, 1)"), Alpha >= 0.0f && Alpha < 1.0f);
	}

	// 2. FWSFCampaignClock: Generic PhasesPerDay (4 / 12 / 1), NormalizedTimeOfDay, orthogonal bPaused + TimeScale & hitch cap
	{
		FWSFCampaignClock Clock;
		Clock.Year = 1;
		Clock.Month = 1;
		Clock.Day = 1;
		Clock.PhasesPerDay = 4; // 0=Midnight(00:00), 1=Dawn(06:00), 2=Noon(12:00), 3=Dusk(18:00)
		Clock.PhaseOfDay = 1;
		Clock.SecondsPerPhase = 10.0f;
		Clock.DaysPerMonth = 30;
		Clock.MonthsPerYear = 12;

		bool bPhase = false, bDay = false, bMonth = false, bYear = false;

		// Test orthogonal pause on strategic clock
		Clock.SetTimeScale(4.0f, /*bAutoUnpause=*/true);
		Clock.SetPaused(true);
		TestEqual(TEXT("Paused campaign clock advances 0 phases"), Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear), 0);
		TestFalse(TEXT("Paused campaign clock does not change phase"), bPhase);
		Clock.SetPaused(false);
		Clock.SetTimeScale(1.0f, /*bAutoUnpause=*/true);

		// Phase 1 (06:00) -> Phase 2 (12:00 Noon)
		TestEqual(TEXT("10s at 1x advances 1 phase"), Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear), 1);
		TestTrue(TEXT("Phase 1 -> 2 changed phase"), bPhase);
		TestFalse(TEXT("Phase 1 -> 2 did not change day"), bDay);
		TestEqual(TEXT("PhaseOfDay is 2 (Noon)"), Clock.PhaseOfDay, 2);
		TestEqual(TEXT("NormalizedTimeOfDay at Phase 2/4 is 0.50"), Clock.GetNormalizedTimeOfDay(), 0.50f, 1e-4f);

		FWSFBattleEnvironmentState BridgedEnv;
		BridgedEnv.FixedTimeOfDayNormalized = Clock.GetNormalizedTimeOfDay();
		TestFalse(TEXT("Noon (0.50) is not a night battle"), BridgedEnv.IsNightBattle());

		// Advance at 2.0x TimeScale: 10s real delta * 2.0x = 20s -> crosses Phase 2 -> 3 -> 0 (Midnight of Day 2!)
		Clock.SetTimeScale(2.0f);
		TestEqual(TEXT("10s at 2.0x advances 2 phases"), Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear), 2);
		TestTrue(TEXT("Phase 2 -> 3 -> 0 rolled day"), bDay);
		TestEqual(TEXT("Day incremented to 2"), Clock.Day, 2);
		TestEqual(TEXT("PhaseOfDay wrapped to 0 (00:00 Midnight)"), Clock.PhaseOfDay, 0);
		TestEqual(TEXT("NormalizedTimeOfDay at Phase 0/4 is 0.00"), Clock.GetNormalizedTimeOfDay(), 0.00f, 1e-4f);

		BridgedEnv.FixedTimeOfDayNormalized = Clock.GetNormalizedTimeOfDay();
		TestTrue(TEXT("Midnight (0.00) triggers IsNightBattle"), BridgedEnv.IsNightBattle());

		// Anti-death-spiral hitch cap on strategic clock
		Clock.SetTimeScale(1.0f);
		Clock.MaxPhasesPerAdvance = 8;
		const int32 HitchPhases = Clock.Advance(500.0f, bPhase, bDay, bMonth, bYear); // 500s would be 50 phases without cap
		TestEqual(TEXT("Campaign hitch is capped at MaxPhasesPerAdvance (8 = 2 days)"), HitchPhases, 8);
		TestEqual(TEXT("Day after capped 2-day hitch is Day 4"), Clock.Day, 4);
		Clock.MaxPhasesPerAdvance = 16;

		// Advance remaining 27 days (27 * 4 phases) to roll Month 1 -> Month 2
		bool bObservedMonthRoll = false;
		for (int32 PhaseStep = 0; PhaseStep < 27 * 4; ++PhaseStep)
		{
			Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
			bObservedMonthRoll |= bMonth;
			TestFalse(TEXT("Year should not roll during Month 1 -> 2"), bYear);
		}
		TestTrue(TEXT("Month rollover flag triggered"), bObservedMonthRoll);
		TestEqual(TEXT("Month rolled to 2"), Clock.Month, 2);
		TestEqual(TEXT("Day wrapped to 1 on new month"), Clock.Day, 1);

		// Advance remaining 11 months at 4.0x strategic fast-forward (each 10s step advances 4 phases = 1 full day!)
		Clock.SetTimeScale(4.0f);
		bool bObservedYearRoll = false;
		for (int32 DayStep = 0; DayStep < 11 * 30; ++DayStep)
		{
			Clock.Advance(10.0f, bPhase, bDay, bMonth, bYear);
			bObservedYearRoll |= bYear;
		}
		TestTrue(TEXT("Year rollover flag triggered under 4.0x campaign fast-forward"), bObservedYearRoll);
		TestEqual(TEXT("Year rolled to 2"), Clock.Year, 2);
		TestEqual(TEXT("Month wrapped to 1 on new year"), Clock.Month, 1);
		TestEqual(TEXT("Day wrapped to 1 on new year"), Clock.Day, 1);

		// Verify 12-Shichen (PhasesPerDay = 12) custom calendar granularity
		FWSFCampaignClock ShichenClock;
		ShichenClock.PhasesPerDay = 12;
		ShichenClock.PhaseOfDay = 6; // Wu-Shi (Noon)
		ShichenClock.SecondsPerPhase = 5.0f;
		TestEqual(TEXT("12-Shichen clock at phase 6/12 reports 0.50 normalized time"), ShichenClock.GetNormalizedTimeOfDay(), 0.50f, 1e-4f);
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

	// 3. Generational Handles + TWSFGenerationalArena: in-place lifecycle, ABA safety, ReleaseIf, deep copy & FArchive Save/Load
	{
		int32 LiveInstanceCounter = 0;
		{
			TWSFGenerationalArena<FTestArenaItem, FTestArenaHandle> Arena;
			Arena.Reserve(2); // Intentionally small so 3rd/4th Emplace triggers TArray growth reallocation!
			TestEqual(TEXT("Reserve(2) constructs 0 TElement instances"), LiveInstanceCounter, 0);

			const FTestArenaHandle H0 = Arena.Emplace(100, &LiveInstanceCounter);
			const FTestArenaHandle H1 = Arena.Emplace(200, &LiveInstanceCounter);
			const FTestArenaHandle H2 = Arena.Emplace(300, &LiveInstanceCounter); // Triggers TArray<FSlot> move-reallocation!
			const FTestArenaHandle HExtra = Arena.AllocateWith([&LiveInstanceCounter](FTestArenaHandle /*H*/, FTestArenaItem& Item)
			{
				Item = FTestArenaItem(50, &LiveInstanceCounter);
			});

			TestEqual(TEXT("Arena has 4 alive items"), Arena.NumAlive(), 4);
			TestEqual(TEXT("Exact 4 live C++ instances after reallocation"), LiveInstanceCounter, 4);
			TestEqual(TEXT("H1 index is 1, generation is 1"), H1.GetIndex(), 1);
			TestEqual(TEXT("H1 initial generation is 1"), H1.GetGeneration(), 1);

			// Destroy H1 (slot 1) -> must immediately run ~FTestArenaItem()!
			TestTrue(TEXT("Release(H1) succeeds"), Arena.Release(H1));
			TestEqual(TEXT("Release immediately destructed 1 instance (4 -> 3)"), LiveInstanceCounter, 3);
			TestFalse(TEXT("Double Release(H1) safely fails"), Arena.Release(H1));
			TestFalse(TEXT("Stale handle H1 is immediately invalid"), Arena.IsValidHandle(H1));
			TestNull(TEXT("TryGet(stale H1) returns nullptr"), Arena.TryGet(H1));

			// Allocate H3 -> deterministically reuses lowest free slot (1) with Generation 2
			const FTestArenaHandle H3 = Arena.Emplace(999, &LiveInstanceCounter);
			TestEqual(TEXT("H3 reuses slot index 1"), H3.GetIndex(), 1);
			TestEqual(TEXT("H3 increments generation to 2"), H3.GetGeneration(), 2);
			TestTrue(TEXT("H1 != H3 despite sharing slot index 1"), H1 != H3);
			TestNull(TEXT("ABA check: stale H1 still returns nullptr after slot reuse"), Arena.TryGet(H1));
			TestEqual(TEXT("New H3 reads 999 durability"), Arena.GetChecked(H3).Durability, 999);

			// Batch conditional prune via ReleaseIf (prune items with Durability < 100 -> removes HExtra at slot 3)
			const int32 BatchPruned = Arena.ReleaseIf([](FTestArenaHandle /*H*/, const FTestArenaItem& Item)
			{
				return Item.Durability < 100;
			});
			TestEqual(TEXT("ReleaseIf pruned 1 low-durability item"), BatchPruned, 1);
			TestFalse(TEXT("Pruned HExtra is now invalid"), Arena.IsValidHandle(HExtra));
			TestEqual(TEXT("Live C++ instances dropped back to 3"), LiveInstanceCounter, 3);

			TArray<int32> VisitedDurabilities;
			Arena.ForEachAlive([&VisitedDurabilities](FTestArenaHandle /*Handle*/, const FTestArenaItem& Elem)
			{
				VisitedDurabilities.Add(Elem.Durability);
			});
			TestEqual(TEXT("ForEachAlive visits all 3 alive slots"), VisitedDurabilities.Num(), 3);
			TestEqual(TEXT("Slot 0 visited first"), VisitedDurabilities[0], 100);
			TestEqual(TEXT("Reused Slot 1 visited second in ascending slot order"), VisitedDurabilities[1], 999);
			TestEqual(TEXT("Slot 2 visited third"), VisitedDurabilities[2], 300);

			// Deep copy snapshot + Checksum + FArchive binary Save/Load roundtrip
			const TWSFGenerationalArena<FTestArenaItem, FTestArenaHandle> SnapshotCopy = Arena;
			TestEqual(TEXT("Deep-copied snapshot duplicated 3 live instances (3 -> 6)"), LiveInstanceCounter, 6);

			auto HashArenaItem = [](FWSFChecksum& Cs, FTestArenaHandle H, const FTestArenaItem& Item)
			{
				H.AppendChecksum(Cs);
				Cs.AddInt32(Item.Durability);
			};

			FWSFChecksum PreSaveChecksum;
			Arena.AppendChecksum(PreSaveChecksum, HashArenaItem);

			TArray<uint8> SaveBytes;
			{
				FMemoryWriter Writer(SaveBytes, /*bIsPersistent=*/true);
				Writer << Arena;
			}

			TWSFGenerationalArena<FTestArenaItem, FTestArenaHandle> LoadedArena;
			{
				FMemoryReader Reader(SaveBytes, /*bIsPersistent=*/true);
				Reader << LoadedArena;
			}

			FWSFChecksum PostLoadChecksum;
			LoadedArena.AppendChecksum(PostLoadChecksum, HashArenaItem);
			TestEqual(TEXT("Loaded arena checksum matches pre-save arena bit-for-bit"),
				PostLoadChecksum.Finalize(), PreSaveChecksum.Finalize());
			TestTrue(TEXT("Saved handle H0 valid in LoadedArena"), LoadedArena.IsValidHandle(H0));
			TestTrue(TEXT("Saved v2 handle H3 valid in LoadedArena"), LoadedArena.IsValidHandle(H3));
			TestFalse(TEXT("Stale v1 handle H1 remains invalid in LoadedArena"), LoadedArena.IsValidHandle(H1));
			TestFalse(TEXT("Pruned handle HExtra remains invalid in LoadedArena"), LoadedArena.IsValidHandle(HExtra));

			// Next allocation in LoadedArena must reuse pruned slot 3 at Generation 2!
			const FTestArenaHandle HNextAfterLoad = LoadedArena.Emplace(777);
			TestEqual(TEXT("Post-load allocation reuses slot 3"), HNextAfterLoad.GetIndex(), 3);
			TestEqual(TEXT("Post-load reused slot 3 preserved Generation 2"), HNextAfterLoad.GetGeneration(), 2);
		}
		TestEqual(TEXT("Destroying arenas destructed 100% of tracked elements (zero leaks)"), LiveInstanceCounter, 0);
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

		// 5. FinalFlatAdd (unscaled post-multiplier) & ClampMin / ClampMax multi-tier Priority conflict resolution
		{
			// (100 + 20) * (1 + 0.5) * 0.5 + 15 = 120 * 1.5 * 0.5 + 15 = 90 + 15 = 105 (FinalFlatAdd +15 is NOT scaled by 0.5!)
			TArray<FWSFAttributeModifier> ArithMods;
			ArithMods.Add(FWSFAttributeModifier::MakeFlat(Tag_Source_Weapon.GetTag(), Tag_Attr_Valor.GetTag(), 20.0f));
			ArithMods.Add(FWSFAttributeModifier::MakePercentAdd(Tag_Source_Formation.GetTag(), Tag_Attr_Valor.GetTag(), 0.50f));
			ArithMods.Add(FWSFAttributeModifier::MakeFinalMultiply(Tag_Source_Weather.GetTag(), Tag_Attr_Valor.GetTag(), 0.50f));
			ArithMods.Add(FWSFAttributeModifier::MakeFinalFlat(Tag_Source_Title.GetTag(), Tag_Attr_Valor.GetTag(), 15.0f));

			const float EvalFinalFlat = FWSFAttributeSetData::EvaluateModifierStack(100.0f, Tag_Attr_Valor.GetTag(), ArithMods, 0.0f);
			TestEqual(TEXT("FinalFlatAdd applies after PercentAdd & FinalMultiply without scaling"), EvalFinalFlat, 105.0f, 1e-3f);

			// Fog visibility ClampMax(600): Scout (1500) -> 600, Heavy Infantry (400) -> stays 400 (unlike Override!)
			TArray<FWSFAttributeModifier> FogMods;
			FogMods.Add(FWSFAttributeModifier::MakeClampMax(Tag_Source_Weather.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 600.0f, 10));
			TestEqual(TEXT("ClampMax(600) caps 1500 down to 600"),
				FWSFAttributeSetData::EvaluateModifierStack(1500.0f, WSFTags::Attr::Hero::MoveSpeed, FogMods, 0.0f), 600.0f, 1e-3f);
			TestEqual(TEXT("ClampMax(600) leaves 400 untouched (does NOT inflate like Override)"),
				FWSFAttributeSetData::EvaluateModifierStack(400.0f, WSFTags::Attr::Hero::MoveSpeed, FogMods, 0.0f), 400.0f, 1e-3f);

			// Non-contradictory window [ClampMin(240), ClampMax(600)]: multiple bounds tighten deterministically
			TArray<FWSFAttributeModifier> WindowMods;
			WindowMods.Add(FWSFAttributeModifier::MakeClampMin(Tag_Source_Title.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 180.0f, 0));
			WindowMods.Add(FWSFAttributeModifier::MakeClampMin(Tag_Source_Formation.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 240.0f, 0));
			WindowMods.Add(FWSFAttributeModifier::MakeClampMax(Tag_Source_Weather.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 800.0f, 0));
			WindowMods.Add(FWSFAttributeModifier::MakeClampMax(Tag_Source_Weapon.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 600.0f, 0));
			TestEqual(TEXT("Window [240, 600] raises 120 up to 240"),
				FWSFAttributeSetData::EvaluateModifierStack(120.0f, WSFTags::Attr::Hero::MoveSpeed, WindowMods, 0.0f), 240.0f, 1e-3f);
			TestEqual(TEXT("Window [240, 600] keeps 350 unchanged"),
				FWSFAttributeSetData::EvaluateModifierStack(350.0f, WSFTags::Attr::Hero::MoveSpeed, WindowMods, 0.0f), 350.0f, 1e-3f);

			// 3-tier conflict resolution: ClampMin(260, P=0) -> beaten by ClampMax(150, P=10) -> beaten by ClampMin(200, P=50) => 200!
			TArray<FWSFAttributeModifier> ConflictMods;
			ConflictMods.Add(FWSFAttributeModifier::MakeClampMin(Tag_Source_Title.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 260.0f, 0));
			ConflictMods.Add(FWSFAttributeModifier::MakeClampMax(Tag_Source_Weather.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 150.0f, 10));
			TestEqual(TEXT("Priority 10 ClampMax(150) beats Priority 0 ClampMin(260) -> 150"),
				FWSFAttributeSetData::EvaluateModifierStack(180.0f, WSFTags::Attr::Hero::MoveSpeed, ConflictMods, 0.0f), 150.0f, 1e-3f);

			ConflictMods.Add(FWSFAttributeModifier::MakeClampMin(Tag_Source_Formation.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 200.0f, 50));
			TestEqual(TEXT("Priority 50 ClampMin(200) overrides Priority 10 ClampMax(150) without leaking P=0 260 -> 200"),
				FWSFAttributeSetData::EvaluateModifierStack(180.0f, WSFTags::Attr::Hero::MoveSpeed, ConflictMods, 0.0f), 200.0f, 1e-3f);

			// Equal-priority contradiction tie-break: later pushed modifier in stack wins
			TArray<FWSFAttributeModifier> SamePrioConflict;
			SamePrioConflict.Add(FWSFAttributeModifier::MakeClampMax(Tag_Source_Weather.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 150.0f, 5));
			SamePrioConflict.Add(FWSFAttributeModifier::MakeClampMin(Tag_Source_Formation.GetTag(), WSFTags::Attr::Hero::MoveSpeed, 250.0f, 5));
			TestEqual(TEXT("Same-priority ClampMin pushed after ClampMax wins -> 250"),
				FWSFAttributeSetData::EvaluateModifierStack(180.0f, WSFTags::Attr::Hero::MoveSpeed, SamePrioConflict, 0.0f), 250.0f, 1e-3f);
		}

		TestEqual(TEXT("ExpDecayFactor(0, dt) equals 1.0"), WSFFloatMath::ExpDecayFactor(0.0f, 0.033f), 1.0f, 1e-6f);
		TestEqual(TEXT("ExpDecayFactor(3.0, 1/30) matches exp(-0.1) within 5e-4"),
			WSFFloatMath::ExpDecayFactor(3.0f, 1.0f / 30.0f), FMath::Exp(-0.1f), 5e-4f);
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1HandleReflectionTest,
	"WarSim.M1.HandleReflectionAndSaveGame",
	WSFM1Tests::M1TestFlags)

bool FWSFM1HandleReflectionTest::RunTest(const FString& Parameters)
{
	// 经由脚本包全名查找实际注册的类型，既验证 UHT 产物，也避免宿主为测试引入战略模块的编译依赖。
	static constexpr const TCHAR* HandlePaths[] =
	{
		TEXT("/Script/WSFUnit.WSFFactionId"),
		TEXT("/Script/WSFUnit.WSFHeroId"),
		TEXT("/Script/WSFUnit.WSFSquadId"),
		TEXT("/Script/WSFSpatial.WSFGraphNodeId"),
		TEXT("/Script/WSFSpatial.WSFObstacleId"),
		TEXT("/Script/WSFCampaign.WSFArmyId"),
		TEXT("/Script/WSFCampaign.WSFSettlementId")
	};

	for (const TCHAR* Path : HandlePaths)
	{
		UScriptStruct* HandleType = FindObject<UScriptStruct>(nullptr, Path);
		if (!TestNotNull(Path, HandleType))
		{
			continue;
		}

		const FIntProperty* Index = FindFProperty<FIntProperty>(HandleType, TEXT("Value"));
		const FIntProperty* Generation = FindFProperty<FIntProperty>(HandleType, TEXT("Generation"));
		const bool bHasIndex = TestNotNull(FString::Printf(TEXT("%s.Value"), Path), Index);
		const bool bHasGeneration = TestNotNull(FString::Printf(TEXT("%s.Generation"), Path), Generation);
		if (!bHasIndex || !bHasGeneration)
		{
			continue;
		}
		for (const FIntProperty* Field : { Index, Generation })
		{
			TestTrue(FString::Printf(TEXT("%s.%s 可编辑、蓝图可读写且参与存档"), Path, *Field->GetName()),
				Field->HasAllPropertyFlags(CPF_Edit | CPF_BlueprintVisible | CPF_SaveGame)
				&& !Field->HasAnyPropertyFlags(CPF_BlueprintReadOnly));
		}

		// 两个独立实例通过 UE 属性序列化往返，不能用原生内存复制或对象池的自定义存档路径代替。
		FStructOnScope Original(HandleType);
		FStructOnScope Loaded(HandleType);
		Index->SetPropertyValue_InContainer(Original.GetStructMemory(), 7);
		Generation->SetPropertyValue_InContainer(Original.GetStructMemory(), 2);
		TArray<uint8> Bytes;
		{
			FMemoryWriter Writer(Bytes);
			FNameAsStringProxyArchive Archive(Writer);
			Archive.ArIsSaveGame = true;
			HandleType->SerializeItem(Archive, Original.GetStructMemory(), nullptr);
			if (!TestTrue(FString::Printf(TEXT("%s 写档成功"), Path), !Archive.IsError() && !Bytes.IsEmpty()))
			{
				continue;
			}
		}
		FMemoryReader Reader(Bytes);
		FNameAsStringProxyArchive Archive(Reader);
		Archive.ArIsSaveGame = true;
		HandleType->SerializeItem(Archive, Loaded.GetStructMemory(), nullptr);
		TestFalse(FString::Printf(TEXT("%s 读档无错误"), Path), Archive.IsError());
		TestEqual(FString::Printf(TEXT("%s 恢复槽位"), Path), Index->GetPropertyValue_InContainer(Loaded.GetStructMemory()), 7);
		TestEqual(FString::Printf(TEXT("%s 恢复世代"), Path), Generation->GetPropertyValue_InContainer(Loaded.GetStructMemory()), 2);
	}
	return true;
}

namespace WSFPurityAuditInternal
{
	struct FForbiddenDeterminismRule
	{
		const TCHAR* Token;
		const TCHAR* ReplacementHint;
	};

	static constexpr FForbiddenDeterminismRule ForbiddenSimulationTokens[] =
	{
		{ TEXT("FMath::SinCos"),     TEXT("WSFFloatMath::SinCosRad") },
		{ TEXT("FMath::Sin"),        TEXT("WSFFloatMath::SinRad") },
		{ TEXT("FMath::Cos"),        TEXT("WSFFloatMath::CosRad") },
		{ TEXT("FMath::Tan"),        TEXT("WSFFloatMath SinRad/CosRad") },
		{ TEXT("FMath::Asin"),       TEXT("WSFFloatMath polynomial approximation") },
		{ TEXT("FMath::FastAsin"),   TEXT("WSFFloatMath polynomial approximation") },
		{ TEXT("FMath::Acos"),       TEXT("WSFFloatMath polynomial approximation") },
		{ TEXT("FMath::Atan2"),      TEXT("WSFFloatMath::Atan2Rad") },
		{ TEXT("FMath::Atan"),       TEXT("WSFFloatMath::Atan2Rad") },
		{ TEXT("FMath::Exp2"),       TEXT("WSFFloatMath rational/polynomial approximation") },
		{ TEXT("FMath::Exp"),        TEXT("WSFFloatMath::ExpDecayFactor") },
		{ TEXT("FMath::Loge"),       TEXT("WSFFloatMath deterministic log") },
		{ TEXT("FMath::Log2"),       TEXT("WSFFloatMath deterministic log") },
		{ TEXT("FMath::LogX"),       TEXT("WSFFloatMath deterministic log") },
		{ TEXT("FMath::Pow"),        TEXT("explicit integer/multiplication power") },
		{ TEXT("FMath::Fmod"),       TEXT("WSFFloatMath::WrapAnglePi or integer tick modulo") },
		{ TEXT("FMath::InvSqrtEst"), TEXT("1.0f / FMath::Sqrt(...)") },
		{ TEXT("FMath::InvSqrt"),    TEXT("1.0f / FMath::Sqrt(...)") },
		{ TEXT("FMath::RandRange"),  TEXT("FWSFDeterministicRng::RandRangeInt32 / RandRangeFloat") },
		{ TEXT("FMath::FRandRange"), TEXT("FWSFDeterministicRng::RandRangeFloat") },
		{ TEXT("FMath::RandHelper"), TEXT("FWSFDeterministicRng::RandRangeInt32") },
		{ TEXT("FMath::RandBool"),   TEXT("FWSFDeterministicRng::RollPermille") },
		{ TEXT("FMath::RandInit"),   TEXT("FWSFDeterministicRng::Initialize") },
		{ TEXT("FMath::SRandInit"),  TEXT("FWSFDeterministicRng::Initialize") },
		{ TEXT("FMath::SRand"),      TEXT("FWSFDeterministicRng::NextFloat01") },
		{ TEXT("FMath::FRand"),      TEXT("FWSFDeterministicRng::NextFloat01") },
		{ TEXT("FMath::VRand"),      TEXT("FWSFDeterministicRng::NextUnitVector2f") },
		{ TEXT("FMath::Rand"),       TEXT("FWSFDeterministicRng::NextUInt32") },
		{ TEXT("FRandomStream"),     TEXT("FWSFDeterministicRng") },
		{ TEXT("std::sin"),          TEXT("WSFFloatMath::SinRad") },
		{ TEXT("std::cos"),          TEXT("WSFFloatMath::CosRad") },
		{ TEXT("std::tan"),          TEXT("WSFFloatMath SinRad/CosRad") },
		{ TEXT("std::asin"),         TEXT("WSFFloatMath polynomial approximation") },
		{ TEXT("std::acos"),         TEXT("WSFFloatMath polynomial approximation") },
		{ TEXT("std::atan"),         TEXT("WSFFloatMath::Atan2Rad") },
		{ TEXT("std::atan2"),        TEXT("WSFFloatMath::Atan2Rad") },
		{ TEXT("std::exp"),          TEXT("WSFFloatMath::ExpDecayFactor") },
		{ TEXT("std::exp2"),         TEXT("WSFFloatMath rational/polynomial approximation") },
		{ TEXT("std::log"),          TEXT("WSFFloatMath deterministic log") },
		{ TEXT("std::log2"),         TEXT("WSFFloatMath deterministic log") },
		{ TEXT("std::log10"),        TEXT("WSFFloatMath deterministic log") },
		{ TEXT("std::fmod"),         TEXT("WSFFloatMath::WrapAnglePi or integer tick modulo") },
		{ TEXT("std::pow"),          TEXT("explicit integer/multiplication power") },
		{ TEXT("std::rand"),         TEXT("FWSFDeterministicRng") }
	};

	FORCEINLINE bool IsIdentifierChar(TCHAR Ch)
	{
		return FChar::IsAlnum(Ch) || Ch == TEXT('_');
	}

	/**
	 * 去掉行注释与块注释，并保留换行，便于报告准确行号。
	 * 确定性审计时抹去字面量内容，避免诊断字符串产生误报。资产路径审计时保留字符串。
	 */
	static FString SanitizeCppSourcePreservingLines(const FString& RawSource, bool bStripStringLiterals)
	{
		FString Out;
		Out.Reserve(RawSource.Len());

		const int32 Len = RawSource.Len();
		int32 Idx = 0;
		bool bInBlockComment = false;
		bool bInLineComment = false;
		bool bInString = false;
		bool bInChar = false;

		while (Idx < Len)
		{
			const TCHAR Ch = RawSource[Idx];
			const TCHAR Next = (Idx + 1 < Len) ? RawSource[Idx + 1] : TEXT('\0');

			if (bInLineComment)
			{
				if (Ch == TEXT('\n'))
				{
					bInLineComment = false;
					Out.AppendChar(TEXT('\n'));
				}
				else
				{
					Out.AppendChar(TEXT(' '));
				}
				++Idx;
				continue;
			}

			if (bInBlockComment)
			{
				if (Ch == TEXT('*') && Next == TEXT('/'))
				{
					bInBlockComment = false;
					Out.Append(TEXT("  "));
					Idx += 2;
				}
				else
				{
					Out.AppendChar((Ch == TEXT('\n')) ? TEXT('\n') : TEXT(' '));
					++Idx;
				}
				continue;
			}

			if (bInString)
			{
				if (Ch == TEXT('\\') && Next != TEXT('\0'))
				{
					Out.Append(bStripStringLiterals ? TEXT("  ") : FStringView(&RawSource[Idx], 2));
					Idx += 2;
					continue;
				}
				if (Ch == TEXT('"'))
				{
					bInString = false;
					Out.AppendChar(TEXT('"'));
					++Idx;
					continue;
				}
				Out.AppendChar((Ch == TEXT('\n')) ? TEXT('\n') : (bStripStringLiterals ? TEXT(' ') : Ch));
				++Idx;
				continue;
			}

			if (bInChar)
			{
				if (Ch == TEXT('\\') && Next != TEXT('\0'))
				{
					Out.Append(TEXT("  "));
					Idx += 2;
					continue;
				}
				if (Ch == TEXT('\''))
				{
					bInChar = false;
				}
				Out.AppendChar((Ch == TEXT('\n')) ? TEXT('\n') : TEXT(' '));
				++Idx;
				continue;
			}

			if (Ch == TEXT('/') && Next == TEXT('/'))
			{
				bInLineComment = true;
				Out.Append(TEXT("  "));
				Idx += 2;
				continue;
			}
			if (Ch == TEXT('/') && Next == TEXT('*'))
			{
				bInBlockComment = true;
				Out.Append(TEXT("  "));
				Idx += 2;
				continue;
			}
			if (Ch == TEXT('"'))
			{
				bInString = true;
				Out.AppendChar(TEXT('"'));
				++Idx;
				continue;
			}
			if (Ch == TEXT('\''))
			{
				bInChar = true;
				Out.AppendChar(TEXT(' '));
				++Idx;
				continue;
			}

			Out.AppendChar(Ch);
			++Idx;
		}

		return Out;
	}

	/** 预处理指令与注释允许位于作用域外。其余代码必须处于成对的确定性浮点宏之间。 */
	static bool HasDeterministicFloatScope(const FString& StrippedCode)
	{
		TArray<FString> Lines;
		StrippedCode.ParseIntoArrayLines(Lines);
		bool bInside = false;
		bool bSawScope = false;
		for (FString& Line : Lines)
		{
			Line.TrimStartAndEndInline();
			if (Line.IsEmpty() || Line.StartsWith(TEXT("#")))
			{
				continue;
			}
			if (Line == TEXT("WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT"))
			{
				if (bInside)
				{
					return false;
				}
				bInside = true;
				bSawScope = true;
			}
			else if (Line == TEXT("WSF_PRAGMA_END_DETERMINISTIC_FLOAT"))
			{
				if (!bInside)
				{
					return false;
				}
				bInside = false;
			}
			else if (!bInside)
			{
				return false;
			}
		}
		return bSawScope && !bInside;
	}

	static void ScanCodeForForbiddenTokens(
		const FString& StrippedCode,
		const FString& DisplayFilePath,
		TArray<FString>& OutViolations)
	{
		TArray<FString> Lines;
		StrippedCode.ParseIntoArrayLines(Lines, /*bCullEmpty=*/false);

		for (int32 LineIdx = 0; LineIdx < Lines.Num(); ++LineIdx)
		{
			const FString& Line = Lines[LineIdx];
			if (Line.IsEmpty())
			{
				continue;
			}

			for (const FForbiddenDeterminismRule& Rule : ForbiddenSimulationTokens)
			{
				const int32 TokenLen = FCString::Strlen(Rule.Token);
				int32 SearchFrom = 0;
				while (SearchFrom < Line.Len())
				{
					const int32 HitPos = Line.Find(Rule.Token, ESearchCase::CaseSensitive, ESearchDir::FromStart, SearchFrom);
					if (HitPos == INDEX_NONE)
					{
						break;
					}

					const bool bLeftBoundary = (HitPos == 0) || !IsIdentifierChar(Line[HitPos - 1]);
					const int32 AfterPos = HitPos + TokenLen;
					const bool bRightBoundary = (AfterPos >= Line.Len()) || !IsIdentifierChar(Line[AfterPos]);

					if (bLeftBoundary && bRightBoundary)
					{
						OutViolations.Add(FString::Printf(
							TEXT("[Determinism Gate] %s:%d calls forbidden '%s' -> use '%s' instead."),
							*DisplayFilePath,
							LineIdx + 1,
							Rule.Token,
							Rule.ReplacementHint));
						break;
					}

					SearchFrom = HitPos + 1;
				}
			}
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1PluginPurityAndDeterminismAuditTest,
	"WarSim.M1.PluginPurityAndDeterminismAudit",
	WSFM1Tests::M1TestFlags)

bool FWSFM1PluginPurityAndDeterminismAuditTest::RunTest(const FString& Parameters)
{
	using namespace WSFPurityAuditInternal;

	// 自测词法过滤和浮点作用域。实际源文件的路径分组与覆盖率另行验证。
	{
		const FString SyntheticClean = SanitizeCppSourcePreservingLines(
			TEXT("// FMath::Atan2(y, x) and FRandomStream inside comment must be ignored\n")
			TEXT("/* Multi-line FMath::Sin(x) ignored */\n")
			TEXT("const char* Msg = \"FMath::Cos inside string literal\";\n")
			TEXT("float Safe = WSFFloatMath::Atan2Rad(Y, X) + FMath::Clamp(FMath::Sqrt(2.0f), 0.0f, 5.0f);\n"),
			/*bStripStringLiterals=*/true);
		TArray<FString> CleanViolations;
		ScanCodeForForbiddenTokens(SyntheticClean, TEXT("SyntheticClean.cpp"), CleanViolations);
		TestEqual(TEXT("Audit self-test passes clean WSFFloatMath & comments"), CleanViolations.Num(), 0);

		const FString SyntheticBad = SanitizeCppSourcePreservingLines(
			TEXT("float Ok = 1.0f;\nfloat Bad = FMath::Atan2(Y, X);\nFRandomStream BadRng;\n"),
			/*bStripStringLiterals=*/true);
		TArray<FString> BadViolations;
		ScanCodeForForbiddenTokens(SyntheticBad, TEXT("SyntheticBad.cpp"), BadViolations);
		TestEqual(TEXT("Audit self-test catches both FMath::Atan2 and FRandomStream"), BadViolations.Num(), 2);

		const FString Wrapped = TEXT("WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT\nfloat X;\nWSF_PRAGMA_END_DETERMINISTIC_FLOAT\n");
		TestTrue(TEXT("成对浮点宏应覆盖实现"), HasDeterministicFloatScope(Wrapped));
		TestFalse(TEXT("缺少结束宏应失败"), HasDeterministicFloatScope(TEXT("WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT\n")));
		TestFalse(TEXT("作用域外的代码应失败"), HasDeterministicFloatScope(Wrapped + TEXT("float Y;")));
		TestFalse(TEXT("注释中的宏不能替代实际宏"), HasDeterministicFloatScope(
			SanitizeCppSourcePreservingLines(TEXT("/*") + Wrapped + TEXT("*/"), true)));
	}

	// MakePathRelativeTo 会取第二个参数的父目录。保留尾部斜杠，确保相对路径以模块名开头。
	const FString PluginSourceRoot = FPaths::ConvertRelativePathToFull(
		FPaths::Combine(FPaths::ProjectDir(), TEXT("Plugins/WarSimFramework/Source"))) + TEXT("/");
	TestTrue(FString::Printf(TEXT("WarSimFramework Source directory exists (%s)"), *PluginSourceRoot),
		IFileManager::Get().DirectoryExists(*PluginSourceRoot));

	TArray<FString> SourceFiles;
	IFileManager::Get().FindFilesRecursive(SourceFiles, *PluginSourceRoot, TEXT("*.h"), /*Files=*/true, /*Directories=*/false);
	// 第二次枚举必须追加，否则默认清空已有结果会漏掉全部头文件。
	IFileManager::Get().FindFilesRecursive(SourceFiles, *PluginSourceRoot, TEXT("*.cpp"), true, false, /*bClearFileNames=*/false);

	const TSet<FString> SimulationModules =
	{
		TEXT("WSFCore"),
		TEXT("WSFSpatial"),
		TEXT("WSFEnvironment"),
		TEXT("WSFUnit"),
		TEXT("WSFBattle"),
		TEXT("WSFCampaign")
	};

	TSet<FString> ScannedHeaders;
	TSet<FString> ScannedImplementations;
	TArray<FString> PurityViolations;
	TArray<FString> DeterminismViolations;

	for (const FString& FullPath : SourceFiles)
	{
		FString RawContent;
		if (!FFileHelper::LoadFileToString(RawContent, *FullPath))
		{
			AddError(FString::Printf(TEXT("审计无法读取 %s"), *FullPath));
			continue;
		}

		FString RelPath = FullPath;
		if (!FPaths::MakePathRelativeTo(RelPath, *PluginSourceRoot))
		{
			AddError(FString::Printf(TEXT("无法解析插件源码路径 %s"), *FullPath));
			continue;
		}
		RelPath.ReplaceInline(TEXT("\\"), TEXT("/"));

		int32 SlashIdx = INDEX_NONE;
		const FString ModuleName = RelPath.FindChar(TEXT('/'), SlashIdx) ? RelPath.Left(SlashIdx) : RelPath;

		// 全部模块均禁止硬编码宿主资产路径，包括带类型前缀的资源引用。
		const FString CommentStrippedWithStrings = SanitizeCppSourcePreservingLines(RawContent, /*bStripStringLiterals=*/false);
		if (CommentStrippedWithStrings.Contains(TEXT("/Game/"), ESearchCase::IgnoreCase))
		{
			PurityViolations.Add(FString::Printf(
				TEXT("[Plugin Purity Gate] %s contains prohibited hardcoded '/Game/' host asset path!"),
				*RelPath));
		}

		// 六个仿真模块同时检查头文件和实现文件。浮点作用域约束只应用于编译单元。
		const bool bImplementation = RelPath.EndsWith(TEXT(".cpp"));
		if (SimulationModules.Contains(ModuleName))
		{
			const FString CodeOnly = SanitizeCppSourcePreservingLines(RawContent, /*bStripStringLiterals=*/true);
			ScanCodeForForbiddenTokens(CodeOnly, RelPath, DeterminismViolations);
			if (bImplementation && !HasDeterministicFloatScope(CodeOnly))
			{
				DeterminismViolations.Add(FString::Printf(TEXT("%s 缺少成对的确定性浮点宏或有实现位于作用域外"), *RelPath));
			}
		}
		(bImplementation ? ScannedImplementations : ScannedHeaders).Add(ModuleName);
	}

	// 按模块和文件类型验证实际覆盖，避免相对路径错位、枚举丢失仍然显示零违规。
	TSet<FString> ExpectedModules = SimulationModules;
	ExpectedModules.Append({ TEXT("WSFBattleView"), TEXT("WSFCampaignView"), TEXT("WSFScenario"), TEXT("WSFSandbox"), TEXT("WSFEditor") });
	for (const FString& Module : ExpectedModules)
	{
		// 只观察启动结果，禁止在测试里主动加载缺失模块，否则空入口漏注册仍会通过。
		if (Module != TEXT("WSFEditor") || GIsEditor)
		{
			TestTrue(FString::Printf(TEXT("%s 已按插件描述加载"), *Module),
				FModuleManager::Get().IsModuleLoaded(FName(*Module)));
		}
		TestTrue(FString::Printf(TEXT("%s 已扫描头文件"), *Module), ScannedHeaders.Contains(Module));
		TestTrue(FString::Printf(TEXT("%s 已扫描实现文件"), *Module), ScannedImplementations.Contains(Module));
	}

	for (const FString& Err : PurityViolations)
	{
		AddError(Err);
	}
	for (const FString& Err : DeterminismViolations)
	{
		AddError(Err);
	}

	TestEqual(TEXT("All 10 plugin modules have 0 '/Game/' asset path violations"), PurityViolations.Num(), 0);
	TestEqual(TEXT("六个仿真模块的确定性审计通过"), DeterminismViolations.Num(), 0);

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1BattleField25DAndFlowFieldTest,
	"WarSim.M1.BattleField25DAndFlowField",
	WSFM1Tests::M1TestFlags)

bool FWSFM1BattleField25DAndFlowFieldTest::RunTest(const FString& Parameters)
{
	using namespace WSFM1Tests;

	// 1. Continuous steep-drop plateau + carved walkable slope choke + FWSFFlowField25D steering
	{
		FWSFBattleField25D Field;
		Field.Initialize(32, 16, 100.0f, FVector2f::ZeroVector);
		TestTrue(TEXT("BattleField25D is valid 32x16"), Field.IsValidGrid());
		TestEqual(TEXT("BattleField25D has 512 cells"), Field.GetNumCells(), 512);

		// Raise right half (X >= 16) to BaseHeight = 200 cm (200cm drop > MaxClimb=100cm -> steep impassable cliff)
		for (int32 Y = 0; Y < 16; ++Y)
		{
			for (int32 X = 16; X < 32; ++X)
			{
				Field.GetCellMutable(X, Y).BaseHeight = 200.0f;
			}
		}

		// Carve a smooth continuous walkable slope choke at Y = 12 (0 -> 66.7 -> 133.3 -> 200cm, each step <= 66.7cm < 100cm)
		{
			Field.GetCellMutable(15, 12).BaseHeight = 66.7f;
			Field.GetCellMutable(16, 12).BaseHeight = 133.3f;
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

	// 2. DeformHeightCircle: continuous crater depression & mound raising (pure BaseHeight)
	{
		FWSFBattleField25D DeformField;
		DeformField.Initialize(16, 16, 100.0f, FVector2f::ZeroVector);

		const FVector2f CraterCenter = DeformField.CellToWorldCenter(5, 5);
		DeformField.DeformHeightCircle(CraterCenter, 250.0f, -120.0f);

		const float CenterHeight = DeformField.GetCell(5, 5).BaseHeight;
		const float NeighborHeight = DeformField.GetCell(6, 5).BaseHeight;
		const float FarHeight = DeformField.GetCell(10, 5).BaseHeight;

		TestTrue(TEXT("Crater center depressed significantly"), CenterHeight < -100.0f);
		TestTrue(TEXT("Crater neighbor has smooth partial falloff"), NeighborHeight < 0.0f && NeighborHeight > CenterHeight);
		TestEqual(TEXT("Cell outside crater radius is untouched"), FarHeight, 0.0f, KINDA_SMALL_NUMBER);

		const FVector2f MoundCenter = DeformField.CellToWorldCenter(11, 11);
		DeformField.DeformHeightCircle(MoundCenter, 250.0f, 250.0f);

		TestTrue(TEXT("Mound center elevated >= 200 cm"), DeformField.GetCell(11, 11).BaseHeight >= 200.0f);
		TestTrue(TEXT("Mound neighbor smoothly tapers between ground and peak"),
			DeformField.GetCell(12, 11).BaseHeight > 20.0f && DeformField.GetCell(12, 11).BaseHeight < DeformField.GetCell(11, 11).BaseHeight);
	}

	// 3. Water dam breach flooding via StepWaterFloodAutomata (WSFEnvironment-owned SoA water depth + hydraulic structures) & volume conservation
	{
		FWSFBattleField25D FloodField;
		FloodField.Initialize(16, 8, 100.0f, FVector2f::ZeroVector);

		TArray<float> WaterDepths;
		WaterDepths.SetNumZeroed(FloodField.GetNumCells());

		TArray<FWSFCellElementState> FloodElements;
		FloodElements.SetNum(FloodField.GetNumCells());

		auto MarkHydraulicWallRect = [&](int32 MinX, int32 MaxX, int32 MinY, int32 MaxY)
		{
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				for (int32 X = MinX; X <= MaxX; ++X)
				{
					FloodElements[FloodField.GetCellIndex(X, Y)].bHydraulicWall = 1;
				}
			}
		};

		// Build enclosed reservoir on X in [1..5], Y in [1..6] with bHydraulicWall walls
		MarkHydraulicWallRect(0, 0, 0, 7); // X=0
		MarkHydraulicWallRect(0, 6, 0, 0); // Y=0
		MarkHydraulicWallRect(0, 6, 7, 7); // Y=7
		MarkHydraulicWallRect(6, 6, 1, 2); // X=6, Y=1..2
		MarkHydraulicWallRect(6, 6, 5, 6); // X=6, Y=5..6
		// Destructible WaterDam across X=6, Y=3..4
		FloodElements[FloodField.GetCellIndex(6, 3)].bWaterDamBarrier = 1;
		FloodElements[FloodField.GetCellIndex(6, 4)].bWaterDamBarrier = 1;

		for (int32 Y = 1; Y <= 6; ++Y)
		{
			for (int32 X = 1; X <= 5; ++X)
			{
				WaterDepths[FloodField.GetCellIndex(X, Y)] = 100.0f;
			}
		}

		const double InitialVolume = ComputeTotalWaterVolume(WaterDepths);
		TestEqual(TEXT("Initial reservoir volume is 3000.0"), InitialVolume, 3000.0, 1e-3);

		TArray<float> ScratchWaterDelta;
		ScratchWaterDelta.SetNumZeroed(FloodField.GetNumCells());

		// Intact dam prevents downstream flooding
		for (int32 Step = 0; Step < 5; ++Step)
		{
			FWSFHydrologySolver::StepWaterFloodAutomata(FloodField, WaterDepths, FloodElements, ScratchWaterDelta, 0.25f);
		}
		TestEqual(TEXT("Intact dam blocks water from reaching downstream cell (8,3)"),
			WaterDepths[FloodField.GetCellIndex(8, 3)], 0.0f, KINDA_SMALL_NUMBER);
		TestEqual(TEXT("Water volume conserved while dam intact"),
			ComputeTotalWaterVolume(WaterDepths), InitialVolume, 0.05);

		// Breach the dam
		FloodElements[FloodField.GetCellIndex(6, 3)].bWaterDamBarrier = 0;
		FloodElements[FloodField.GetCellIndex(6, 4)].bWaterDamBarrier = 0;
		for (int32 Step = 0; Step < 25; ++Step)
		{
			FWSFHydrologySolver::StepWaterFloodAutomata(FloodField, WaterDepths, FloodElements, ScratchWaterDelta, 0.25f);
		}

		TestTrue(TEXT("Breached dam floods downstream cell (8,3)"), WaterDepths[FloodField.GetCellIndex(8, 3)] > 0.1f);
		TestEqual(TEXT("Total water volume is conserved after dam breach flooding"),
			ComputeTotalWaterVolume(WaterDepths), InitialVolume, 0.05);
	}

	// 4. Night battle FWSFWeatherSystem::IsWorldPosIlluminated (dark vs bStaticLightSource vs active burning SoA element)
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

		// Place a torch / bStaticLightSource flag within radius (3 cells away)
		NightElements[NightField.GetCellIndex(13, 10)].bStaticLightSource = 1;
		TestTrue(TEXT("Night battle position near bStaticLightSource cell is illuminated"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, TargetPos, true, 6.0f));
		TestFalse(TEXT("Distant night battle position beyond LightSourceRadiusCells stays dark"),
			FWSFWeatherSystem::IsWorldPosIlluminated(NightField, NightElements, FarPos, true, 6.0f));

		// Clear bStaticLightSource and test active burning SoA element illumination
		NightElements[NightField.GetCellIndex(13, 10)].bStaticLightSource = 0;
		TestFalse(TEXT("Clearing bStaticLightSource returns target to darkness"),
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

	// 5. Exact 2D Grid DDA RaycastHeightField25D: zero tunneling across 320-cell (320m) 1-cell-thin ridge & diagonal corner seam
	{
		FWSFBattleField25D LongField;
		LongField.Initialize(320, 12, 100.0f, FVector2f::ZeroVector);

		// Raise a single 1-cell-thin (100cm) terrain ridge column at X = 183 (a fixed 128-sample ray over 31,000cm would step 242cm and tunnel straight through!)
		for (int32 Y = 0; Y < 12; ++Y)
		{
			LongField.GetCellMutable(183, Y).BaseHeight = 250.0f;
		}

		float HitFraction = 1.0f;
		FIntPoint BlockedCell(INDEX_NONE, INDEX_NONE);
		const bool bHitThinRidge = LongField.RaycastHeightField25D(
			FVector3f(50.0f, 550.0f, 120.0f),
			FVector3f(31550.0f, 550.0f, 120.0f),
			20.0f,
			HitFraction,
			BlockedCell);
		TestTrue(TEXT("315m DDA raycast reliably hits 1-cell-thin terrain ridge at X=183 without tunneling"), bHitThinRidge);
		TestEqual(TEXT("Blocked cell X is exact 183"), BlockedCell.X, 183);

		// Diagonal corner-touching ridge seam at (5,4) and (4,5) must block diagonal ray from (250, 250) -> (750, 750)
		FWSFBattleField25D CornerField;
		CornerField.Initialize(12, 12, 100.0f, FVector2f::ZeroVector);
		CornerField.GetCellMutable(5, 4).BaseHeight = 250.0f;
		CornerField.GetCellMutable(4, 5).BaseHeight = 250.0f;

		const bool bHitDiagonalSeam = CornerField.RaycastHeightField25D(
			FVector3f(250.0f, 250.0f, 100.0f),
			FVector3f(750.0f, 750.0f, 100.0f),
			10.0f,
			HitFraction,
			BlockedCell);
		TestTrue(TEXT("Exact 45-degree diagonal ray is blocked by corner-touching dual ridge seam"), bHitDiagonalSeam);
	}

	// 6. KxK Multi-Cell Clearance (1x1 vs 2x2 vs 3x3) & Multi-Terrain Cost Routing in FWSFFlowField25D
	{
		FWSFBattleField25D GateField;
		GateField.Initialize(20, 20, 100.0f, FVector2f::ZeroVector);

		// Build a north-south static impassable terrain wall along X = 10 (TerrainPaletteIndex = 1, cost = 0.0f) with three distinct openings:
		// - Y = 2:       1-cell narrow gap (100cm, only K=1 infantry fits)
		// - Y = 7..8:    2-cell bridge (200cm, K=1 and K=2 cart fit; K=3 siege tower blocked)
		// - Y = 14..16:  3-cell main gate (300cm, K=1, K=2, and K=3 siege tower all fit)
		for (int32 Y = 0; Y < 20; ++Y)
		{
			const bool bIn1CellGap = (Y == 2);
			const bool bIn2CellBridge = (Y >= 7 && Y <= 8);
			const bool bIn3CellMainGate = (Y >= 14 && Y <= 16);
			if (!bIn1CellGap && !bIn2CellBridge && !bIn3CellMainGate)
			{
				GateField.GetCellMutable(10, Y).TerrainPaletteIndex = 1;
			}
		}

		const float GatePaletteCosts[2] = { 1.0f, 0.0f };
		FWSFFlowFieldCostParams Params;
		Params.TerrainCosts.PaletteTraversalCosts = TConstArrayView<float>(GatePaletteCosts, 2);

		TArray<uint8> ClearanceMap;
		FWSFFlowField25D::ComputeTrueClearanceMap(GateField, Params, 4, ClearanceMap);
		TestEqual(TEXT("1-cell gap (10,2) has TrueClearance == 1"), static_cast<int32>(ClearanceMap[GateField.GetCellIndex(10, 2)]), 1);
		TestTrue(TEXT("3-cell gate (9,14) supports TrueClearance >= 3"), ClearanceMap[GateField.GetCellIndex(9, 14)] >= 3);

		const FIntPoint GoalEast(16, 2); // Goal right behind the 1-cell gap at Y=2!
		FWSFFlowField25D FlowK1, FlowK2, FlowK3;

		Params.RequiredClearanceCells = 1;
		FlowK1.GenerateFlowField(GateField, TConstArrayView<FIntPoint>(&GoalEast, 1), Params);

		Params.RequiredClearanceCells = 2;
		FlowK2.GenerateFlowField(GateField, TConstArrayView<FIntPoint>(&GoalEast, 1), Params);

		Params.RequiredClearanceCells = 3;
		FlowK3.GenerateFlowField(GateField, TConstArrayView<FIntPoint>(&GoalEast, 1), Params);

		// West start near Y=2 (X=4, Y=2):
		// - K=1 heads straight +X through the 1-cell gap at Y=2;
		// - K=2 rejects the 1-cell gap and steers +Y toward the 2-cell bridge at Y=7..8;
		// - K=3 rejects both 1-cell gap & 2-cell bridge (unreachable at bridge anchor (10,7)), routing all the way to Y=14..16!
		const FVector2f StartWestPos = GateField.CellToWorldCenter(4, 2);
		const FVector2f DirK1 = FlowK1.SampleFlowVector(GateField, StartWestPos);
		const FVector2f DirK2 = FlowK2.SampleFlowVector(GateField, StartWestPos);

		TestTrue(TEXT("1x1 Infantry steers directly +X through 1-cell gap"), DirK1.X > 0.85f);
		TestFalse(TEXT("2x2 Cart marks 1-cell gap (10,2) unreachable"), FlowK2.IsCellReachable(10, 2));
		TestTrue(TEXT("2x2 Cart marks 2-cell bridge anchor (10,7) reachable"), FlowK2.IsCellReachable(10, 7));
		TestTrue(TEXT("2x2 Cart at (4,2) detours +Y toward 2-cell bridge"), DirK2.Y > 0.35f);

		TestFalse(TEXT("3x3 Siege Tower marks 2-cell bridge anchor (10,7) unreachable"), FlowK3.IsCellReachable(10, 7));
		TestTrue(TEXT("3x3 Siege Tower marks 3-cell main gate anchor (10,14) reachable"), FlowK3.IsCellReachable(10, 14));
		TestTrue(TEXT("3x3 Siege Tower west side is reachable via 3-cell gate"), FlowK3.IsWorldPosReachable(GateField, GateField.CellToWorldCenter(5, 5)));

		// Verify terrain palette costs: Swamp (Idx 1 = 4.0x) vs Paved Highway (Idx 2 = 0.5x) vs Forbidden Cliff-Marsh (Idx 3 = 0.0f)
		FWSFBattleField25D TerrainField;
		TerrainField.Initialize(16, 10, 100.0f, FVector2f::ZeroVector);
		for (int32 X = 2; X <= 13; ++X)
		{
			TerrainField.GetCellMutable(X, 5).TerrainPaletteIndex = 1; // Direct line Y=5 is heavy Swamp (4.0x)
			TerrainField.GetCellMutable(X, 7).TerrainPaletteIndex = 2; // Slight detour Y=7 is fast Highway (0.5x)
			TerrainField.GetCellMutable(X, 2).TerrainPaletteIndex = 3; // Y=2 is Impassable Marsh (0.0f)
		}

		const float PaletteCosts[4] = { 1.0f, 4.0f, 0.5f, 0.0f };
		FWSFFlowFieldCostParams TerrainCostParams;
		TerrainCostParams.TerrainCosts.PaletteTraversalCosts = TConstArrayView<float>(PaletteCosts, 4);

		const FIntPoint TerrainGoal(14, 5);
		FWSFFlowField25D TerrainFlow;
		TerrainFlow.GenerateFlowField(TerrainField, TConstArrayView<FIntPoint>(&TerrainGoal, 1), TerrainCostParams);

		TestFalse(TEXT("Impassable terrain palette entry (cost 0.0) is unreachable"), TerrainFlow.IsCellReachable(6, 2));
		const FVector2f DetourSteer = TerrainFlow.SampleFlowVector(TerrainField, TerrainField.CellToWorldCenter(2, 5));
		TestTrue(TEXT("Unit at (2,5) steers +Y onto fast 0.5x Highway at Y=7 to bypass 4.0x Swamp"), DetourSteer.Y > 0.25f);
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

	// Dual-Tier Heterogeneous Radii Test: 2,000 standard soldiers (35~50cm) + 12 giant siege engines (190~240cm)
	{
		TArray<float> AgentRadii;
		AgentRadii.SetNumUninitialized(NumAgents);
		for (int32 Index = 0; Index < NumAgents; ++Index)
		{
			// Every 170th unit (12 units total) is an oversized siege ram / war elephant (radius > 0.65 * 250 = 162.5cm)
			AgentRadii[Index] = (Index % 170 == 0)
				? Rng.FRandRange(190.0f, 240.0f)
				: Rng.FRandRange(35.0f, 50.0f);
		}

		SpatialHash.RebuildWithRadii(AgentPositions, AgentRadii);
		TestEqual(TEXT("Dual-tier hash isolated exact 12 giant siege units"), SpatialHash.GetLargeTierAgentCount(), 12);
		TestTrue(TEXT("Small-tier max radius stays <= 50cm (unbloated by 240cm siege units)"),
			SpatialHash.GetMaxSmallTierRadius() <= 50.01f);

		// Verify QueryOverlappingDiscs matches 100% brute-force disc-disc overlap, including small soldiers right next to giant siege units!
		for (int32 TestCase = 0; TestCase < 24; ++TestCase)
		{
			const int32 RefIdx = (TestCase < 12) ? (TestCase * 170) : Rng.RandRange(0, NumAgents - 1);
			// Place a small 40cm probe soldier 210cm away from a giant siege engine (outside narrow 90cm reach, inside 40 + 200 = 240cm contact!)
			const FVector2f ProbeCenter = (TestCase < 12)
				? (AgentPositions[RefIdx] + FVector2f(205.0f, 0.0f))
				: AgentPositions[RefIdx];
			const float ProbeRadius = 40.0f;
			const int32 IgnoreIdx = (TestCase < 12) ? INDEX_NONE : RefIdx;

			HashResults.Reset();
			BruteForceResults.Reset();

			SpatialHash.QueryOverlappingDiscs(ProbeCenter, ProbeRadius, AgentPositions, AgentRadii, HashResults, IgnoreIdx);

			for (int32 AgentIdx = 0; AgentIdx < NumAgents; ++AgentIdx)
			{
				if (AgentIdx == IgnoreIdx)
				{
					continue;
				}
				const float CombinedR = ProbeRadius + AgentRadii[AgentIdx];
				if (FVector2f::DistSquared(AgentPositions[AgentIdx], ProbeCenter) <= (CombinedR * CombinedR))
				{
					BruteForceResults.Add(AgentIdx);
				}
			}

			HashResults.Sort();
			BruteForceResults.Sort();

			if (!TestEqual(TEXT("Heterogeneous QueryOverlappingDiscs count matches brute-force (zero duplicates, zero missed giants)"),
				HashResults.Num(), BruteForceResults.Num()))
			{
				return false;
			}
			for (int32 i = 0; i < BruteForceResults.Num(); ++i)
			{
				if (!TestEqual(TEXT("Heterogeneous overlapping disc index matches brute-force"), HashResults[i], BruteForceResults[i]))
				{
					return false;
				}
			}
		}
	}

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
		CityGrid.Initialize(10, 10, static_cast<uint8>(EWSFGridTerrainMask::Buildable));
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

		// Out-of-bounds & Blocked terrain rejection
		TestFalse(TEXT("PlaceBuilding rejects out-of-bounds footprint"),
			CityGrid.PlaceBuilding(102, FIntPoint(9, 9), FIntPoint(2, 2), 0));
		CityGrid.SetCellTerrainMask(0, 0, static_cast<uint8>(EWSFGridTerrainMask::Blocked));
		TestFalse(TEXT("PlaceBuilding rejects Blocked terrain"),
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
		constexpr int32 GroupA = 1;
		constexpr int32 GroupB = 2;

		const FWSFGraphNodeId NodeStart(1);
		const FWSFGraphNodeId NodeEnemyPass(2);
		const FWSFGraphNodeId NodeDetour(3);
		const FWSFGraphNodeId NodeGoal(4);

		FWSFCampaignGraph Graph;
		Graph.AddOrUpdateNode({ NodeStart, FVector2f(0.0f, 0.0f), Tag_Node_Capital.GetTag(), GroupA, true });
		Graph.AddOrUpdateNode({ NodeEnemyPass, FVector2f(100.0f, 0.0f), Tag_Node_Pass.GetTag(), GroupB, true });
		Graph.AddOrUpdateNode({ NodeDetour, FVector2f(100.0f, 150.0f), Tag_Node_Capital.GetTag(), GroupA, false });
		Graph.AddOrUpdateNode({ NodeGoal, FVector2f(200.0f, 0.0f), Tag_Node_Capital.GetTag(), GroupB, true });

		Graph.AddOrUpdateEdge({ 1, NodeStart, NodeEnemyPass, 100.0f, Tag_Road_Highway.GetTag(), true });
		Graph.AddOrUpdateEdge({ 2, NodeEnemyPass, NodeGoal, 100.0f, Tag_Road_Highway.GetTag(), true });
		Graph.AddOrUpdateEdge({ 3, NodeStart, NodeDetour, 180.0f, Tag_Road_Highway.GetTag(), true });
		Graph.AddOrUpdateEdge({ 4, NodeDetour, NodeGoal, 180.0f, Tag_Road_Highway.GetTag(), true });

		TArray<FWSFGraphNodeId> NodePath;
		TArray<int32> EdgePath;

		// GroupA marching Start -> Goal must detour around enemy-held NodeEnemyPass (bBlocksEnemyTransit = true)
		const bool bFoundDetour = Graph.FindShortestPathAStar(NodeStart, NodeGoal, GroupA, NodePath, EdgePath);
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
		const bool bFoundDirectAttack = Graph.FindShortestPathAStar(NodeStart, NodeEnemyPass, GroupA, NodePath, EdgePath);
		TestTrue(TEXT("A* allows targeting enemy blocking pass directly"), bFoundDirectAttack);
		TestEqual(TEXT("Direct attack NodePath has 2 nodes"), NodePath.Num(), 2);
		if (NodePath.Num() == 2 && EdgePath.Num() == 1)
		{
			TestTrue(TEXT("Direct attack ends at NodeEnemyPass"), NodePath[1] == NodeEnemyPass);
			TestEqual(TEXT("Direct attack uses Edge 1"), EdgePath[0], 1);
		}

		// Once GroupA captures NodeEnemyPass, shortest path switches back to the pass
		TestTrue(TEXT("SetNodeOwner captures NodeEnemyPass for GroupA"), Graph.SetNodeOwner(NodeEnemyPass, GroupA));
		const bool bFoundPassRoute = Graph.FindShortestPathAStar(NodeStart, NodeGoal, GroupA, NodePath, EdgePath);
		TestTrue(TEXT("A* finds shorter route after pass capture"), bFoundPassRoute);
		if (NodePath.Num() == 3)
		{
			TestTrue(TEXT("Captured pass NodePath[1] == NodeEnemyPass"), NodePath[1] == NodeEnemyPass);
		}

		// Eager adjacency synchronization check (zero const mutable mutation -> ParallelFor thread-safe)
		TestTrue(TEXT("CampaignGraph adjacency is eagerly synced after AddOrUpdate"), Graph.IsAdjacencySynced());

		// Road interception checks (genre-agnostic edge contact queries)
		TestTrue(TEXT("Edge positions within ContactRadius are in contact"),
			Graph.AreEdgePositionsWithinContact(48.0f, 52.0f, 5.0f));
		TestFalse(TEXT("Edge positions outside ContactRadius are not in contact"),
			Graph.AreEdgePositionsWithinContact(40.0f, 52.0f, 5.0f));
		TestTrue(TEXT("Normalized edge positions within world radius are in contact"),
			Graph.AreNormalizedEdgePositionsWithinContact(1, 0.48f, 0.52f, 5.0f));
		TestFalse(TEXT("Normalized edge positions outside world radius are not in contact"),
			Graph.AreNormalizedEdgePositionsWithinContact(1, 0.40f, 0.52f, 5.0f));

		// 3. Multi-Terrain Weighted & Water-Restricted Strategic A* + CityGrid Order-Independent Checksum
		{
			FWSFCityGrid2D CityOrderA, CityOrderB;
			CityOrderA.Initialize(8, 8);
			CityOrderB.Initialize(8, 8);
			CityOrderA.PlaceBuilding(300, FIntPoint(5, 5), FIntPoint(2, 2), 0);
			CityOrderA.PlaceBuilding(100, FIntPoint(0, 0), FIntPoint(2, 1), 0);
			CityOrderB.PlaceBuilding(100, FIntPoint(0, 0), FIntPoint(2, 1), 0);
			CityOrderB.PlaceBuilding(300, FIntPoint(5, 5), FIntPoint(2, 2), 0);

			FWSFChecksum CsCityA, CsCityB;
			CityOrderA.AppendChecksum(CsCityA);
			CityOrderB.AppendChecksum(CsCityB);
			TestEqual(TEXT("Sorted PlacedBuildings yields identical CityGrid checksum regardless of placement order"),
				CsCityA.Finalize(), CsCityB.Finalize());

			// Build 3 parallel routes between WestPort(10) and EastCapital(20):
			// - Edge 101 via RiverPort(11): Waterway, total length = 60 + 60 = 120
			// - Edge 103 via MountainPass(12): MountainPath, total length = 80 + 80 = 160
			// - Edge 105 via ImperialPost(13): Highway, total length = 110 + 110 = 220
			FWSFCampaignGraph TerrainGraph;
			const FWSFGraphNodeId NWest(10), NRiver(11), NMountain(12), NPost(13), NEast(20);
			TerrainGraph.AddOrUpdateNode({ NWest,     FVector2f(0.0f, 0.0f),    Tag_Node_Capital.GetTag(), GroupA, false });
			TerrainGraph.AddOrUpdateNode({ NRiver,    FVector2f(50.0f, -20.0f), Tag_Node_Capital.GetTag(), GroupA, false });
			TerrainGraph.AddOrUpdateNode({ NMountain, FVector2f(50.0f, 40.0f),  Tag_Node_Pass.GetTag(),    GroupA, false });
			TerrainGraph.AddOrUpdateNode({ NPost,     FVector2f(50.0f, 100.0f), Tag_Node_Capital.GetTag(), GroupA, false });
			TerrainGraph.AddOrUpdateNode({ NEast,     FVector2f(100.0f, 0.0f),  Tag_Node_Capital.GetTag(), GroupA, false });

			TerrainGraph.AddOrUpdateEdge({ 101, NWest, NRiver,    60.0f,  Tag_Road_Waterway.GetTag(), true });
			TerrainGraph.AddOrUpdateEdge({ 102, NRiver, NEast,    60.0f,  Tag_Road_Waterway.GetTag(), true });
			TerrainGraph.AddOrUpdateEdge({ 103, NWest, NMountain, 80.0f,  Tag_Road_Mountain.GetTag(), true });
			TerrainGraph.AddOrUpdateEdge({ 104, NMountain, NEast, 80.0f,  Tag_Road_Mountain.GetTag(), true });
			TerrainGraph.AddOrUpdateEdge({ 105, NWest, NPost,     110.0f, Tag_Road_Highway.GetTag(),  true });
			TerrainGraph.AddOrUpdateEdge({ 106, NPost, NEast,     110.0f, Tag_Road_Highway.GetTag(),  true });

			// Case A: Heavy Cavalry Corps (Waterway = 0.0f forbidden, Mountain = 2.0f -> 320, Highway = 0.6f -> 132)
			const FWSFGraphTerrainCostEntry CavalryCosts[] =
			{
				{ Tag_Road_Waterway.GetTag(), 0.0f },
				{ Tag_Road_Mountain.GetTag(), 2.0f },
				{ Tag_Road_Highway.GetTag(),  0.6f }
			};
			FWSFGraphPathParams CavalryParams;
			CavalryParams.MovingGroupId = GroupA;
			CavalryParams.TerrainCostMultipliers = CavalryCosts;

			float TotalCost = 0.0f;
			TestTrue(TEXT("Cavalry finds optimal terrain-weighted route"),
				TerrainGraph.FindShortestPathAStar(NWest, NEast, CavalryParams, NodePath, EdgePath, &TotalCost));
			TestTrue(TEXT("Cavalry forbids Waterway and routes via fast 0.6x Highway (NPost)"),
				NodePath.Num() == 3 && NodePath[1] == NPost);
			TestEqual(TEXT("Cavalry weighted path cost equals 220 * 0.6 = 132.0"), TotalCost, 132.0f, 1e-2f);

			// Case B: Mountain Vanguard (Waterway = 0.0f forbidden, Mountain = 0.55f -> 88, Highway = 1.0f -> 220)
			const FWSFGraphTerrainCostEntry MountainCosts[] =
			{
				{ Tag_Road_Waterway.GetTag(), 0.0f },
				{ Tag_Road_Mountain.GetTag(), 0.55f },
				{ Tag_Road_Highway.GetTag(),  1.0f }
			};
			FWSFGraphPathParams MountainParams;
			MountainParams.MovingGroupId = GroupA;
			MountainParams.TerrainCostMultipliers = MountainCosts;
			TestTrue(TEXT("Mountain Vanguard finds shortcut over MountainPath"),
				TerrainGraph.FindShortestPathAStar(NWest, NEast, MountainParams, NodePath, EdgePath, &TotalCost));
			TestTrue(TEXT("Mountain Vanguard selects NMountain"), NodePath.Num() == 3 && NodePath[1] == NMountain);
			TestEqual(TEXT("Mountain Vanguard cost equals 160 * 0.55 = 88.0"), TotalCost, 88.0f, 1e-2f);

			// Case C: Amphibious Army with directional river current (Downstream West->East = 0.5x -> 60; Upstream East->West = 3.0x -> 360 > Highway 220!)
			FWSFGraphPathParams RiverParams;
			RiverParams.MovingGroupId = GroupA;
			RiverParams.MinPossibleCustomCostScale = 0.5f;
			RiverParams.CustomEdgeCostScaleFn = [](const FWSFGraphEdge& Edge, FWSFGraphNodeId FromNode, FWSFGraphNodeId /*ToNode*/) -> float
			{
				if (Edge.RoadTerrainTag == Tag_Road_Waterway.GetTag())
				{
					return (FromNode == Edge.NodeA) ? 0.5f : 3.0f;
				}
				return 1.0f;
			};

			TestTrue(TEXT("Downstream march selects fast Waterway"),
				TerrainGraph.FindShortestPathAStar(NWest, NEast, RiverParams, NodePath, EdgePath, &TotalCost));
			TestTrue(TEXT("Downstream uses NRiver"), NodePath.Num() == 3 && NodePath[1] == NRiver);
			TestEqual(TEXT("Downstream cost is 120 * 0.5 = 60.0"), TotalCost, 60.0f, 1e-2f);

			TestTrue(TEXT("Upstream return march avoids 3.0x river current and takes MountainPath (160 < 360)"),
				TerrainGraph.FindShortestPathAStar(NEast, NWest, RiverParams, NodePath, EdgePath, &TotalCost));
			TestTrue(TEXT("Upstream switches to NMountain"), NodePath.Num() == 3 && NodePath[1] == NMountain);
			TestEqual(TEXT("Upstream land cost is 160.0"), TotalCost, 160.0f, 1e-2f);
		}
	}

	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1PointTerrainCorridorTest,
	"WarSim.M1.PointTerrainCorridor",
	WSFM1Tests::M1TestFlags)

bool FWSFM1PointTerrainCorridorTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(4, 4, 100.0f, FVector2f::ZeroVector);
	Field.GetCellMutable(1, 0).TerrainPaletteIndex = 1;
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field);

	FWSFTacticalPathParams Params;
	Params.BodySpec.Radius = 0.0f;
	FWSFMovementBodySpec Probe = Params.BodySpec;
	Probe.TerrainCostProfile = &Params.TerrainCosts;
	const TArray<float> PaletteCosts = { 1.0f, 0.0f };
	Params.TerrainCosts.PaletteTraversalCosts = PaletteCosts;

	// 线段只在参数区间 [0.35, 0.475) 内穿过禁行格 (1, 0)。
	// 半格等距采样与弦段中点求积都会漏掉该区间，不能据此放行直达或路径平滑。
	const FVector2f Start(86.0f, 81.0f);
	const FVector2f End(126.0f, 121.0f);
	TestTrue(TEXT("点探针两端均合法"), Obstacles.IsFree(Field, Start, Probe) && Obstacles.IsFree(Field, End, Probe));
	TestFalse(TEXT("正向穿过禁行格角必须阻断"), Obstacles.IsCorridorClear(Field, Start, End, Probe));
	TestFalse(TEXT("反向穿过禁行格角同样阻断"), Obstacles.IsCorridorClear(Field, End, Start, Probe));
	TestFalse(TEXT("经过公共顶点时禁止对角切入禁行格"),
		Obstacles.IsCorridorClear(Field, FVector2f(50.0f, 50.0f), FVector2f(150.0f, 150.0f), Probe));
	TestTrue(TEXT("从顶点另一侧合法绕行不受影响"),
		Obstacles.IsCorridorClear(Field, FVector2f(81.0f, 86.0f), FVector2f(121.0f, 126.0f), Probe));

	FWSFTacticalPathfinder25D Pathfinder;
	FWSFTacticalRoute25D Route;
	TestTrue(TEXT("零半径战术寻路可从空闲侧绕开格角"), Pathfinder.PlanRoute(Field, Obstacles, Start, End, Params, Route));
	TestTrue(TEXT("路径平滑不得重新拉直穿过禁行格"), Route.Waypoints.Num() > 1);

	Params.TerrainCosts.PaletteTraversalCosts = {};
	TArray<float> Penalties;
	Penalties.Init(0.0f, Field.GetNumCells());
	Params.TerrainCosts.ExternalCellCostPenalties = Penalties;
	Penalties[Field.GetCellIndex(1, 0)] = -1.0f;
	TestFalse(TEXT("动态禁行同样阻断点探针"), Obstacles.IsCorridorClear(Field, Start, End, Probe));
	Penalties[Field.GetCellIndex(1, 0)] = 1.0f;
	TestTrue(TEXT("解除禁行后正代价只影响选路"), Obstacles.IsCorridorClear(Field, Start, End, Probe));
	TestTrue(TEXT("沿最外列格心的轴向走廊可通行"),
		Obstacles.IsCorridorClear(Field, FVector2f(350.0f, 350.0f), FVector2f(350.0f, 50.0f), Probe));
	TestFalse(TEXT("点探针沿战场外框移动仍受硬屏障阻挡"),
		Obstacles.IsCorridorClear(Field, FVector2f(400.0f, 400.0f), FVector2f(400.0f, 0.0f), Probe));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM1ObstacleShapesAndTacticalPathfinderTest,
	"WarSim.M1.ObstacleShapesAndTacticalPathfinder",
	WSFM1Tests::M1TestFlags)

bool FWSFM1ObstacleShapesAndTacticalPathfinderTest::RunTest(const FString& Parameters)
{
	// 1. 3D Height-Ranged Shapes ([BottomZ, TopZ]), Free/Clear Tangent Precision, ClipMotion, Interacts & 3D Raycast
	{
		FWSFBattleField25D Field;
		Field.Initialize(16, 16, 100.0f, FVector2f::ZeroVector);

		// Raise upper terrace on X >= 8 (BaseHeight = 250cm > default 150cm walkable step) with a continuous 2-cell walkable slope at Y ∈ [7, 8]
		for (int32 Y = 0; Y < 16; ++Y)
		{
			for (int32 X = 8; X < 16; ++X)
			{
				Field.GetCellMutable(X, Y).BaseHeight = 250.0f;
			}
		}
		for (int32 RampY = 7; RampY <= 8; ++RampY)
		{
			Field.GetCellMutable(7, RampY).BaseHeight = 125.0f;
		}

		FWSFObstacleField25D ObstacleField;
		ObstacleField.RebuildFromField(Field);
		TestTrue(TEXT("ObstacleField synchronized with 16x16 heightfield"), ObstacleField.IsSynchronizedWithField(Field));

		FWSFMovementBodySpec InfantrySpec;
		InfantrySpec.Radius = 35.0f;
		InfantrySpec.BodyHeight = 180.0f;

		FWSFMovementBodySpec SiegeTowerSpec;
		SiegeTowerSpec.Radius = 45.0f;
		SiegeTowerSpec.BodyHeight = 360.0f;

		// (a) Cliff barrier exact tangent legality: cliff edge is at X = 800.0f (for Y = 3 -> non-ramp)
		// Center at X = 765.0f with Radius = 35.0f touches X = 800.0f tangentially -> MUST be Free!
		// Center at X = 765.2f penetrates cliff barrier by 0.2cm -> MUST be Blocked!
		TestTrue(TEXT("Disc tangentially touching cliff barrier (Dist == Radius) is legal"),
			ObstacleField.IsFree(Field, FVector2f(765.0f, 350.0f), InfantrySpec));
		TestFalse(TEXT("Disc overhanging cliff barrier by 0.2cm is blocked"),
			ObstacleField.IsFree(Field, FVector2f(765.2f, 350.0f), InfantrySpec));

		// (b) ClipMotion against cliff edge: pushing +X toward cliff at Y=350 must never cross X=765 and must slide along +Y!
		const FVector2f ClippedCliffMove = ObstacleField.ClipMotion(Field, FVector2f(755.0f, 350.0f), FVector2f(40.0f, 30.0f), InfantrySpec);
		const FVector2f PostCliffPos = FVector2f(755.0f, 350.0f) + ClippedCliffMove;
		TestTrue(TEXT("ClipMotion keeps soldier legally Free before cliff edge"),
			ObstacleField.IsFree(Field, PostCliffPos, InfantrySpec));
		TestTrue(TEXT("ClipMotion slides smoothly along cliff Y axis"), ClippedCliffMove.Y > 25.0f);

		// (c) CanInteractLocally (Interacts):
		// - Open plain (200,200) <-> (260,200): O(1) prefix-sum proves unobstructed -> true
		// - Same side of cliff (755,320) <-> (755,380): parallel along cliff edge -> true (comrades still push each other!)
		// - Across cliff edge (755,350) <-> (845,350): 90cm apart in 2D but separated by cliff barrier -> false (never push across cliff!)
		TestTrue(TEXT("Open-plain neighbors can interact locally via O(1) prefix-sum"),
			ObstacleField.CanInteractLocally(Field, FVector2f(200.0f, 200.0f), FVector2f(260.0f, 200.0f)));
		TestTrue(TEXT("Comrades side-by-side along same side of cliff can interact locally"),
			ObstacleField.CanInteractLocally(Field, FVector2f(755.0f, 320.0f), FVector2f(755.0f, 380.0f)));
		TestFalse(TEXT("Soldiers across cliff discontinuity CANNOT push each other through cliff"),
			ObstacleField.CanInteractLocally(Field, FVector2f(755.0f, 350.0f), FVector2f(845.0f, 350.0f)));

		// (d) Low Barricade [0 ~ 110cm] vs Overhead Gate Lintel [240 ~ 450cm]
		const FWSFObstacleShape25D LowBarricade = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field,
			FVector2f(400.0f, 300.0f),
			FVector2f(30.0f, 80.0f),
			/*InYawRadians=*/0.0f,
			/*LocalBottomOffsetCm=*/0.0f,
			/*LocalTopOffsetCm=*/110.0f);
		const FWSFObstacleId BarricadeId = ObstacleField.AddObstacle(Field, LowBarricade);

		const FWSFObstacleShape25D GateLintel = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field,
			FVector2f(400.0f, 1150.0f),
			FVector2f(40.0f, 100.0f),
			/*InYawRadians=*/0.0f,
			/*LocalBottomOffsetCm=*/240.0f,
			/*LocalTopOffsetCm=*/450.0f);
		const FWSFObstacleId LintelId = ObstacleField.AddObstacle(Field, GateLintel);

		// Low barricade blocks infantry ground movement, blocks low 60cm ray, but lets 150cm arrow fly over!
		TestFalse(TEXT("Low barricade [0~110cm] blocks infantry movement"),
			ObstacleField.IsFree(Field, FVector2f(400.0f, 300.0f), InfantrySpec));

		FWSFSpatialRayHit3D RayHit;
		TestTrue(TEXT("Low knee-height shot (Z=60cm) hits low barricade [0~110cm]"),
			ObstacleField.RaycastBattleFieldAndShapes3D(
				Field,
				FVector3f(200.0f, 300.0f, 60.0f),
				FVector3f(600.0f, 300.0f, 60.0f),
				5.0f,
				WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile),
				RayHit));
		TestTrue(TEXT("Low shot reports exact BarricadeId"), RayHit.HitObstacleId == BarricadeId);

		TestFalse(TEXT("Chest-height arrow (Z=150cm) flies cleanly OVER low barricade [0~110cm]"),
			ObstacleField.RaycastBattleFieldAndShapes3D(
				Field,
				FVector3f(200.0f, 300.0f, 150.0f),
				FVector3f(600.0f, 300.0f, 150.0f),
				5.0f,
				WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile),
				RayHit));

		// Overhead gate lintel [240~450cm]: infantry (180cm) walks freely underneath, tall siege tower (360cm) is blocked!
		TestTrue(TEXT("Infantry (180cm) walks freely under overhead gate lintel [240~450cm]"),
			ObstacleField.IsCorridorClear(Field, FVector2f(250.0f, 1150.0f), FVector2f(550.0f, 1150.0f), InfantrySpec));
		TestFalse(TEXT("Tall siege tower (360cm) is blocked by overhead gate lintel [240~450cm]"),
			ObstacleField.IsCorridorClear(Field, FVector2f(250.0f, 1150.0f), FVector2f(550.0f, 1150.0f), SiegeTowerSpec));

		// High projectile at Z=320cm hits the overhead lintel, while flat arrow at Z=150cm shoots right through the open gate!
		TestFalse(TEXT("Flat arrow (Z=150cm) passes underneath gate lintel [240~450cm]"),
			ObstacleField.RaycastShapes3D(FVector3f(200.0f, 1150.0f, 150.0f), FVector3f(600.0f, 1150.0f, 150.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), RayHit));
		TestTrue(TEXT("High catapult stone (Z=320cm) collides with gate lintel [240~450cm]"),
			ObstacleField.RaycastShapes3D(FVector3f(200.0f, 1150.0f, 320.0f), FVector3f(600.0f, 1150.0f, 320.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), RayHit));
		TestTrue(TEXT("High projectile reports exact LintelId"), RayHit.HitObstacleId == LintelId);

		// Verify FlowField integration with 3D height-ranged shapes (even when thin lintel sits right on grid line X=400 between cell 3 and cell 4!):
		// Infantry FlowField flows straight +X from (3, 11) -> (6, 11) under lintel (Cost == 3.0);
		// SiegeTower FlowField is blocked at the X=400 seam under the lintel and must detour around (Cost > 4.5, vertical detour flow)!
		FWSFFlowField25D InfantryFlow, SiegeFlow;
		const FIntPoint GoalSeed(6, 11);
		FWSFFlowFieldCostParams InfFlowParams;
		InfFlowParams.ObstacleField = &ObstacleField;
		InfFlowParams.UnitBodyHeight = 180.0f;
		InfantryFlow.GenerateFlowField(Field, MakeArrayView(&GoalSeed, 1), InfFlowParams);
		TestEqual(TEXT("Infantry FlowField marches straight 3 cells underneath overhead gate lintel"),
			InfantryFlow.GetCellIntegrationCost(3, 11), 3.0f, 1.0e-3f);
		TestTrue(TEXT("Infantry FlowField at (3,11) points straight +X through open archway"),
			InfantryFlow.GetCellFlowVector(3, 11).X > 0.95f);

		FWSFFlowFieldCostParams SiegeFlowParams;
		SiegeFlowParams.ObstacleField = &ObstacleField;
		SiegeFlowParams.UnitBodyHeight = 360.0f;
		SiegeFlow.GenerateFlowField(Field, MakeArrayView(&GoalSeed, 1), SiegeFlowParams);
		TestTrue(TEXT("SiegeTower FlowField is blocked from crossing grid-line lintel and detours around (Cost > 4.5)"),
			SiegeFlow.GetCellIntegrationCost(3, 11) > 4.5f);
		TestTrue(TEXT("SiegeTower FlowField at (3,11) steers laterally to bypass low gate lintel"),
			FMath::Abs(SiegeFlow.GetCellFlowVector(3, 11).Y) > 0.5f);

		// (e) Orthogonal collision channel filtering:
		// - Movement-only iron fence blocks infantry walking, but lets Projectile arrows & Vision rays pass right through!
		// - Custom0-only light obstacle blocks infantry with (Movement | Custom0), while heavy ram with (Movement) ignores it!
		const FWSFObstacleShape25D IronFence = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field,
			FVector2f(400.0f, 1450.0f),
			FVector2f(20.0f, 60.0f),
			0.0f,
			0.0f,
			220.0f,
			static_cast<uint8>(EWSFObstacleCollisionLayer::Movement));
		ObstacleField.AddObstacle(Field, IronFence);

		TestFalse(TEXT("Movement-only iron fence blocks infantry walking"),
			ObstacleField.IsFree(Field, FVector2f(400.0f, 1450.0f), InfantrySpec));
		TestFalse(TEXT("Movement-only iron fence lets Projectile ray pass cleanly through"),
			ObstacleField.RaycastShapes3D(FVector3f(250.0f, 1450.0f, 100.0f), FVector3f(550.0f, 1450.0f, 100.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), RayHit));

		const FWSFObstacleShape25D CustomBarricade = FWSFObstacleShape25D::MakeGroundRelativeCircle(
			Field,
			FVector2f(200.0f, 1450.0f),
			40.0f,
			0.0f,
			150.0f,
			static_cast<uint8>(EWSFObstacleCollisionLayer::Custom0));
		ObstacleField.AddObstacle(Field, CustomBarricade);

		FWSFMovementBodySpec InfantryWithCustom0 = InfantrySpec;
		InfantryWithCustom0.BlockingLayerMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement | EWSFObstacleCollisionLayer::Custom0);
		TestFalse(TEXT("Infantry opting into Custom0 channel is blocked by Custom0 obstacle"),
			ObstacleField.IsFree(Field, FVector2f(200.0f, 1450.0f), InfantryWithCustom0));
		TestTrue(TEXT("Heavy ram querying Movement-only ignores Custom0 obstacle"),
			ObstacleField.IsFree(Field, FVector2f(200.0f, 1450.0f), SiegeTowerSpec));

		// (f) Tangent sliding along a 45-degree rotated OrientedBox shield wall
		const FWSFObstacleShape25D AngledShieldWall = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field,
			FVector2f(300.0f, 700.0f),
			FVector2f(120.0f, 20.0f),
			/*InYawRadians=*/0.25f * WSFFloatMath::Pi, // 45 degrees
			0.0f,
			220.0f);
		ObstacleField.AddObstacle(Field, AngledShieldWall);

		// Position a soldier near the 45-deg wall face and push +X into the angled face -> should deflect diagonally (+X, +Y)!
		const FVector2f AngledStart(210.0f, 700.0f);
		TestTrue(TEXT("Start position outside 45-deg wall is Free"), ObstacleField.IsFree(Field, AngledStart, InfantrySpec));
		const FVector2f AngledClip = ObstacleField.ClipMotion(Field, AngledStart, FVector2f(60.0f, 0.0f), InfantrySpec);
		TestTrue(TEXT("ClipMotion against 45-deg rotated OBB produces smooth diagonal tangent slide"),
			AngledClip.X > 10.0f && FMath::Abs(AngledClip.Y) > 10.0f);
		TestTrue(TEXT("Post-slide position against 45-deg OBB stays 100% Free"),
			ObstacleField.IsFree(Field, AngledStart + AngledClip, InfantrySpec));
	}

	// 2. Continuous-Radius Tactical A* (DirectClear, Sub-Cell Boulder Gap Filtering, Swamp vs Highway Cost-Aware String-Pulling)
	{
		FWSFBattleField25D Field;
		Field.Initialize(16, 12, 100.0f, FVector2f::ZeroVector);
		FWSFObstacleField25D ObstacleField;
		ObstacleField.RebuildFromField(Field);

		FWSFTacticalPathfinder25D Pathfinder;
		Pathfinder.ReserveForGrid(16, 12);

		FWSFTacticalPathParams HeroParams;
		HeroParams.BodySpec.Radius = 35.0f;
		HeroParams.BodySpec.BodyHeight = 190.0f;

		FWSFTacticalRoute25D Route;

		// (a) Open plain DirectClear fast path (0 A* node expansions)
		TestTrue(TEXT("Open plain PlanRoute succeeds"),
			Pathfinder.PlanRoute(Field, ObstacleField, FVector2f(150.0f, 150.0f), FVector2f(1450.0f, 250.0f), HeroParams, Route));
		TestTrue(TEXT("Open plain uses DirectClear fast path"), Route.Outcome == EWSFTacticalPathOutcome::DirectClear);
		TestEqual(TEXT("DirectClear expands 0 grid nodes"), Route.ExpandedNodes, 0);
		TestEqual(TEXT("DirectClear produces 1 direct waypoint"), Route.Waypoints.Num(), 1);

		// (b) Place two circular boulders at X = 800 forming a 100cm clear gap centered at Y = 550:
		// Boulder A at (800, 440) R=60 -> top edge at Y=500; Boulder B at (800, 660) R=60 -> bottom edge at Y=600.
		// Clear gap width = 600 - 500 = 100cm!
		// - Lone Hero (Radius = 35cm, Diameter = 70cm < 100cm) fits cleanly RIGHT THROUGH the gap!
		// - Heavy Chariot (Radius = 55cm, Diameter = 110cm > 100cm) CANNOT fit through the 100cm gap and must detour around Y < 380 or Y > 720!
		ObstacleField.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, FVector2f(800.0f, 440.0f), 60.0f, 0.0f, 250.0f));
		ObstacleField.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, FVector2f(800.0f, 660.0f), 60.0f, 0.0f, 250.0f));

		FWSFTacticalRoute25D HeroGapRoute;
		TestTrue(TEXT("Hero (diameter 70cm) threads straight through 100cm sub-cell boulder gap"),
			Pathfinder.PlanRoute(Field, ObstacleField, FVector2f(350.0f, 550.0f), FVector2f(1250.0f, 550.0f), HeroParams, HeroGapRoute));
		TestEqual(TEXT("Hero threads boulder gap in 1 straight segment"), HeroGapRoute.Waypoints.Num(), 1);

		FWSFTacticalPathParams ChariotParams = HeroParams;
		ChariotParams.BodySpec.Radius = 55.0f; // Diameter 110cm > 100cm gap
		FWSFTacticalRoute25D ChariotDetourRoute;
		TestTrue(TEXT("Wide chariot (diameter 110cm) finds detour around 100cm boulder gap"),
			Pathfinder.PlanRoute(Field, ObstacleField, FVector2f(350.0f, 550.0f), FVector2f(1250.0f, 550.0f), ChariotParams, ChariotDetourRoute));
		TestTrue(TEXT("Wide chariot route has intermediate detour waypoints (>= 2)"), ChariotDetourRoute.Waypoints.Num() >= 2);

		// Verify every segment of ChariotDetourRoute is 100% collision-free for Radius=55cm!
		FVector2f PrevPt(350.0f, 550.0f);
		for (const FVector2f& Wp : ChariotDetourRoute.Waypoints)
		{
			TestTrue(TEXT("Every smoothed chariot detour chord satisfies IsCorridorClear"),
				ObstacleField.IsCorridorClear(Field, PrevPt, Wp, ChariotParams.BodySpec));
			PrevPt = Wp;
		}

		// (c) Multi-terrain soft cost + Cost-Aware String-Pulling:
		// Paint heavy mud swamp (Palette 1 -> cost 5.0x) across direct lane X ∈ [4..11], Y ∈ [9..11],
		// while Y = 8 is paved highway (Palette 2 -> cost 0.5x).
		for (int32 Y = 9; Y <= 11; ++Y)
		{
			for (int32 X = 4; X <= 11; ++X)
			{
				Field.GetCellMutable(X, Y).TerrainPaletteIndex = 1; // Swamp 5.0x
			}
		}
		for (int32 X = 2; X <= 13; ++X)
		{
			Field.GetCellMutable(X, 8).TerrainPaletteIndex = 2; // Highway 0.5x
		}

		const float PaletteCosts[3] = { 1.0f, 5.0f, 0.5f };
		HeroParams.TerrainCosts.PaletteTraversalCosts = PaletteCosts;

		FWSFTacticalRoute25D SwampAvoidRoute;
		TestTrue(TEXT("Hero plans route bypassing 5.0x mud swamp via 0.5x highway"),
			Pathfinder.PlanRoute(Field, ObstacleField, FVector2f(250.0f, 1050.0f), FVector2f(1350.0f, 1050.0f), HeroParams, SwampAvoidRoute));
		TestTrue(TEXT("Cost-aware string-pulling preserves highway detour instead of shortcutting back through swamp"),
			SwampAvoidRoute.Waypoints.Num() >= 2);
		bool bVisitedHighwayRow = false;
		for (const FVector2f& Wp : SwampAvoidRoute.Waypoints)
		{
			if (Wp.Y < 900.0f)
			{
				bVisitedHighwayRow = true;
			}
		}
		TestTrue(TEXT("Detour waypoints dip down onto Y=850 highway row"), bVisitedHighwayRow);
	}

	// 3. Dynamic Obstacle Escape Search (AlreadyClear / EscapeRouteFound / AllExitsOccupied / TrappedByTerrain)
	{
		FWSFBattleField25D Field;
		Field.Initialize(10, 10, 100.0f, FVector2f::ZeroVector);
		FWSFObstacleField25D ObstacleField;
		ObstacleField.RebuildFromField(Field);

		FWSFTacticalPathfinder25D Pathfinder;
		FWSFMovementBodySpec SoldierSpec;
		SoldierSpec.Radius = 30.0f;
		SoldierSpec.BodyHeight = 180.0f;

		// Candidate closing gate / falling boulder box covering [400..600] x [400..600]
		const FWSFObstacleShape25D ClosingGate = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field,
			FVector2f(500.0f, 500.0f),
			FVector2f(100.0f, 100.0f),
			0.0f,
			0.0f,
			300.0f);

		FWSFEscapePlan25D EscapePlan;

		// (a) Soldier at (200, 200) is already outside the closing gate -> AlreadyClear
		TestTrue(TEXT("Soldier outside candidate gate reports AlreadyClear"),
			Pathfinder.PlanEscapeFromShape(Field, ObstacleField, ClosingGate, FVector2f(200.0f, 200.0f), SoldierSpec, {}, EscapePlan)
			== EWSFEscapeOutcome::AlreadyClear);

		// (b) Soldier standing inside the closing gate at (480, 500) -> EscapeRouteFound to nearest free cell outside [400..600]^2!
		TestTrue(TEXT("Soldier inside closing gate finds legal escape route"),
			Pathfinder.PlanEscapeFromShape(Field, ObstacleField, ClosingGate, FVector2f(480.0f, 500.0f), SoldierSpec, {}, EscapePlan)
			== EWSFEscapeOutcome::EscapeRouteFound);
		TestTrue(TEXT("Escape route endpoint is legally Free after gate closes"),
			EscapePlan.bHasTerrainExit && ObstacleField.IsFree(Field, EscapePlan.Route.Goal2D, SoldierSpec, &ClosingGate));

		// (c) Narrow 1-cell corridor at Y=5 bounded by static 3D obstacle walls at Y=4 and Y=6, X ∈ [2..7], plus wall at X=6..7:
		// Only terrain exit out of TunnelCollapse [400..600, 505..595] is leftward to cell (3, 5) = (350, 550)!
		auto AddStaticWallBox = [&](FVector2f Min2D, FVector2f Max2D)
		{
			const FVector2f Center = (Min2D + Max2D) * 0.5f;
			const FVector2f HalfExtents = (Max2D - Min2D) * 0.5f;
			ObstacleField.AddObstacle(
				Field,
				FWSFObstacleShape25D::MakeGroundRelativeBox(
					Field,
					Center,
					HalfExtents,
					0.0f,
					0.0f,
					300.0f,
					WSFDefaultFullObstacleLayers));
		};

		AddStaticWallBox(FVector2f(200.0f, 400.0f), FVector2f(800.0f, 500.0f));
		AddStaticWallBox(FVector2f(200.0f, 600.0f), FVector2f(800.0f, 700.0f));
		AddStaticWallBox(FVector2f(600.0f, 500.0f), FVector2f(800.0f, 600.0f));

		const FWSFObstacleShape25D TunnelCollapse = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field,
			FVector2f(500.0f, 550.0f),
			FVector2f(100.0f, 45.0f),
			0.0f,
			0.0f,
			250.0f);

		// With leftward tunnel open and unoccupied -> escapes to X <= 350!
		TestTrue(TEXT("Tunnel soldier escapes leftward when exit is clear"),
			Pathfinder.PlanEscapeFromShape(Field, ObstacleField, TunnelCollapse, FVector2f(450.0f, 550.0f), SoldierSpec, {}, EscapePlan)
			== EWSFEscapeOutcome::EscapeRouteFound);

		// Now block the leftward tunnel exit cells (X = 0..3, Y = 5) with crowded friendly soldiers -> AllExitsOccupied (bHasTerrainExit == true!)
		const FWSFOccupiedDisc2D BlockingPeers[4] =
		{
			{ FVector2f(350.0f, 550.0f), 45.0f },
			{ FVector2f(250.0f, 550.0f), 45.0f },
			{ FVector2f(150.0f, 550.0f), 45.0f },
			{ FVector2f(50.0f,  550.0f), 45.0f }
		};
		// Seal X=0..1 side walls too so the tunnel doesn't flare out before X=0
		AddStaticWallBox(FVector2f(0.0f, 400.0f), FVector2f(200.0f, 500.0f));
		AddStaticWallBox(FVector2f(0.0f, 600.0f), FVector2f(200.0f, 700.0f));

		TestTrue(TEXT("Crowded tunnel reports AllExitsOccupied while distinguishing bHasTerrainExit == true"),
			Pathfinder.PlanEscapeFromShape(Field, ObstacleField, TunnelCollapse, FVector2f(450.0f, 550.0f), SoldierSpec, BlockingPeers, EscapePlan)
			== EWSFEscapeOutcome::AllExitsOccupied);
		TestTrue(TEXT("AllExitsOccupied preserves bHasTerrainExit == true"), EscapePlan.bHasTerrainExit);

		// Finally seal X=3 with a permanent rock wall so zero terrain exit exists -> TrappedByTerrain (bHasTerrainExit == false!)
		AddStaticWallBox(FVector2f(300.0f, 500.0f), FVector2f(400.0f, 600.0f));

		TestTrue(TEXT("Completely walled-in soldier reports TrappedByTerrain"),
			Pathfinder.PlanEscapeFromShape(Field, ObstacleField, TunnelCollapse, FVector2f(450.0f, 550.0f), SoldierSpec, {}, EscapePlan)
			== EWSFEscapeOutcome::TrappedByTerrain);
		TestFalse(TEXT("TrappedByTerrain reports bHasTerrainExit == false"), EscapePlan.bHasTerrainExit);
	}

	// 4. Per-Unit MaxWalkableSlopeDegrees x Per-Surface PaletteMaxClimbScales (Single ObstacleField + FlowField + TacticalPathfinder consistency)
	{
		FWSFBattleField25D SlopeField;
		SlopeField.Initialize(12, 10, 100.0f, FVector2f::ZeroVector);

		// Terrain palettes:
		// 0 = Plain (Scale 1.0), 1 = SlipperyMud (Scale 0.6), 2 = StoneRoad (Scale 1.3)
		// Build a north-south ridge step between X=5 and X=6:
		// - Y in [0..2]: Plain, step = +60cm (~31 deg)
		// - Y in [3..5]: SlipperyMud, step = +60cm (~31 deg)
		// - Y in [6..9]: StoneRoad, step = +84cm (~40 deg)
		for (int32 Y = 0; Y < 10; ++Y)
		{
			const uint8 PaletteIdx = (Y <= 2) ? 0 : ((Y <= 5) ? 1 : 2);
			const float RidgeHeight = (Y <= 5) ? 60.0f : 84.0f;
			for (int32 X = 0; X < 12; ++X)
			{
				FWSFBattleCell& Cell = SlopeField.GetCellMutable(X, Y);
				Cell.TerrainPaletteIndex = PaletteIdx;
				Cell.BaseHeight = (X >= 6) ? RidgeHeight : 0.0f;
			}
		}

		// Rebuild ONE single ObstacleField (default MinSlopeBarrierHeightStep = 25cm) shared across all unit archetypes!
		FWSFObstacleField25D SharedObstacles;
		SharedObstacles.RebuildFromField(SlopeField);

		const float ClimbScales[3] = { 1.0f, 0.6f, 1.3f };
		FWSFNavTerrainCostProfile SharedTerrainProfile;
		SharedTerrainProfile.PaletteMaxClimbScales = TConstArrayView<float>(ClimbScales, 3);

		// Deterministic angle -> height conversion sanity check
		const float RamMaxClimb = FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(18.0f, 100.0f);
		const float CavMaxClimb = FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(35.0f, 100.0f);
		const float MtnMaxClimb = FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(50.0f, 100.0f);
		TestTrue(TEXT("18 deg on 100cm cell converts to ~32.5cm"), RamMaxClimb > 31.5f && RamMaxClimb < 33.5f);
		TestTrue(TEXT("35 deg on 100cm cell converts to ~70.0cm"), CavMaxClimb > 69.0f && CavMaxClimb < 71.0f);
		TestTrue(TEXT("50 deg on 100cm cell converts to ~119.2cm"), MtnMaxClimb > 118.0f && MtnMaxClimb < 120.5f);

		FWSFMovementBodySpec SiegeRamSpec;
		SiegeRamSpec.Radius = 30.0f;
		SiegeRamSpec.SetMaxWalkableSlopeDegrees(18.0f, 100.0f);
		SiegeRamSpec.TerrainCostProfile = &SharedTerrainProfile;

		FWSFMovementBodySpec HeavyCavSpec;
		HeavyCavSpec.Radius = 30.0f;
		HeavyCavSpec.SetMaxWalkableSlopeDegrees(35.0f, 100.0f);
		HeavyCavSpec.TerrainCostProfile = &SharedTerrainProfile;

		FWSFMovementBodySpec MountainInfSpec;
		MountainInfSpec.Radius = 30.0f;
		MountainInfSpec.SetMaxWalkableSlopeDegrees(50.0f, 100.0f);
		MountainInfSpec.TerrainCostProfile = &SharedTerrainProfile;

		// (a) Single ObstacleField dynamically filters per unit & per surface!
		// Plain 31 deg (60cm): SiegeRam blocked (32.5 < 60), HeavyCav clear (70.0 >= 60), MountainInf clear (119.2 >= 60)
		TestFalse(TEXT("SiegeRam (18 deg) is blocked by 31 deg plain slope"),
			SharedObstacles.IsCorridorClear(SlopeField, FVector2f(450.0f, 150.0f), FVector2f(750.0f, 150.0f), SiegeRamSpec));
		TestTrue(TEXT("HeavyCavalry (35 deg) climbs 31 deg plain slope cleanly"),
			SharedObstacles.IsCorridorClear(SlopeField, FVector2f(450.0f, 150.0f), FVector2f(750.0f, 150.0f), HeavyCavSpec));

		// SlipperyMud 31 deg (60cm, scale 0.6): HeavyCav blocked (42.0 < 60), MountainInf still climbs (71.5 >= 60)!
		TestFalse(TEXT("HeavyCavalry (35 deg) slips & is blocked on 31 deg slippery mud slope (scale 0.6 -> 42cm < 60cm)"),
			SharedObstacles.IsCorridorClear(SlopeField, FVector2f(450.0f, 450.0f), FVector2f(750.0f, 450.0f), HeavyCavSpec));
		TestTrue(TEXT("MountainInfantry (50 deg) still climbs 31 deg slippery mud slope (scale 0.6 -> 71.5cm >= 60cm)"),
			SharedObstacles.IsCorridorClear(SlopeField, FVector2f(450.0f, 450.0f), FVector2f(750.0f, 450.0f), MountainInfSpec));

		// StoneRoad 40 deg (84cm, scale 1.3): SiegeRam blocked (42.2 < 84), HeavyCav climbs thanks to stone steps (91.0 >= 84)!
		TestFalse(TEXT("SiegeRam (18 deg) is blocked even on 40 deg stone steps (42.2 < 84)"),
			SharedObstacles.IsCorridorClear(SlopeField, FVector2f(450.0f, 750.0f), FVector2f(750.0f, 750.0f), SiegeRamSpec));
		TestTrue(TEXT("HeavyCavalry (35 deg) climbs 40 deg stone-stepped road (scale 1.3 -> 91cm >= 84cm)"),
			SharedObstacles.IsCorridorClear(SlopeField, FVector2f(450.0f, 750.0f), FVector2f(750.0f, 750.0f), HeavyCavSpec));

		// (b) FlowField consistency on the same ridge (Goal on high ground behind SlipperyMud at (9, 4))
		const FIntPoint RidgeGoal(9, 4);
		FWSFFlowField25D RamFlow, CavFlow, MtnFlow;

		FWSFFlowFieldCostParams RamFlowParams;
		RamFlowParams.TerrainCosts = SharedTerrainProfile;
		RamFlowParams.SetMaxWalkableSlopeDegrees(18.0f, 100.0f);
		RamFlow.GenerateFlowField(SlopeField, MakeArrayView(&RidgeGoal, 1), RamFlowParams);
		TestFalse(TEXT("SiegeRam FlowField cannot reach high ground from valley (3,4)"), RamFlow.IsCellReachable(3, 4));

		FWSFFlowFieldCostParams CavFlowParams;
		CavFlowParams.TerrainCosts = SharedTerrainProfile;
		CavFlowParams.SetMaxWalkableSlopeDegrees(35.0f, 100.0f);
		CavFlow.GenerateFlowField(SlopeField, MakeArrayView(&RidgeGoal, 1), CavFlowParams);
		TestTrue(TEXT("HeavyCavalry FlowField reaches (9,4) by detouring off SlipperyMud onto Plain/StoneRoad"), CavFlow.IsCellReachable(3, 4));
		TestTrue(TEXT("HeavyCavalry at foot of SlipperyMud (5,4) steers laterally (|Y| > 0.3) instead of straight +X"),
			FMath::Abs(CavFlow.GetCellFlowVector(5, 4).Y) > 0.3f);

		FWSFFlowFieldCostParams MtnFlowParams;
		MtnFlowParams.TerrainCosts = SharedTerrainProfile;
		MtnFlowParams.SetMaxWalkableSlopeDegrees(50.0f, 100.0f);
		MtnFlow.GenerateFlowField(SlopeField, MakeArrayView(&RidgeGoal, 1), MtnFlowParams);
		TestTrue(TEXT("MountainInfantry at foot of SlipperyMud (5,4) marches straight +X over muddy slope"),
			MtnFlow.GetCellFlowVector(5, 4).X > 0.85f);

		// (c) TacticalPathfinder consistency & LRU clearance cache separation across different slope limits
		FWSFTacticalPathfinder25D SlopePathfinder;
		SlopePathfinder.ReserveForGrid(12, 10);

		FWSFTacticalPathParams CavPathParams;
		CavPathParams.BodySpec = HeavyCavSpec;
		CavPathParams.TerrainCosts = SharedTerrainProfile;

		FWSFTacticalPathParams MtnPathParams;
		MtnPathParams.BodySpec = MountainInfSpec;
		MtnPathParams.TerrainCosts = SharedTerrainProfile;

		FWSFTacticalRoute25D CavRoute, MtnRoute;
		TestTrue(TEXT("HeavyCavalry tactical A* detours around SlipperyMud 31 deg slope"),
			SlopePathfinder.PlanRoute(SlopeField, SharedObstacles, FVector2f(450.0f, 450.0f), FVector2f(750.0f, 450.0f), CavPathParams, CavRoute));
		TestTrue(TEXT("HeavyCavalry detour uses >= 2 waypoints (not direct through mud)"), CavRoute.Waypoints.Num() >= 2);

		TestTrue(TEXT("MountainInfantry tactical A* climbs directly over SlipperyMud 31 deg slope"),
			SlopePathfinder.PlanRoute(SlopeField, SharedObstacles, FVector2f(450.0f, 450.0f), FVector2f(750.0f, 450.0f), MtnPathParams, MtnRoute));
		TestTrue(TEXT("MountainInfantry climbs straight over SlipperyMud slope in 1 direct segment (distinct LRU cache entry!)"),
			MtnRoute.IsSuccess() && MtnRoute.Waypoints.Num() == 1);
	}

	// 5. Capsule & RoundedBox (Box with Radius > 0) closed-form IsFree, IsCorridorClear, ClipMotion & 3D Raycast
	{
		FWSFBattleField25D ShapeField;
		ShapeField.Initialize(12, 12, 100.0f, FVector2f::ZeroVector);
		FWSFObstacleField25D ShapeObs;
		ShapeObs.RebuildFromField(ShapeField);

		FWSFMovementBodySpec UnitSpec;
		UnitSpec.Radius = 30.0f;
		UnitSpec.BodyHeight = 180.0f;

		// (a) Capsule wall segment from (300, 300) to (500, 300), Radius = 40cm, Height [0..200cm]
		// Outer span: X in [260..540], Y in [260..340] with circular endcaps at (300,300) and (500,300)!
		const FWSFObstacleShape25D LogWall = FWSFObstacleShape25D::MakeGroundRelativeCapsule(
			ShapeField,
			FVector2f(300.0f, 300.0f),
			FVector2f(500.0f, 300.0f),
			40.0f,
			0.0f,
			200.0f);
		const FWSFObstacleId LogId = ShapeObs.AddObstacle(ShapeField, LogWall);

		// Endcap exact tangent check: at X = 260 - 30 = 230 -> Dist from (300,300) = 70 == 40+30 -> Free! At 230.2 -> Blocked!
		TestTrue(TEXT("Unit tangentially touching Capsule endcap (Dist == 70cm) is Free"),
			ShapeObs.IsFree(ShapeField, FVector2f(230.0f, 300.0f), UnitSpec));
		TestFalse(TEXT("Unit penetrating Capsule endcap by 0.2cm is Blocked"),
			ShapeObs.IsFree(ShapeField, FVector2f(230.2f, 300.0f), UnitSpec));
		TestFalse(TEXT("Corridor crossing Capsule shaft is Blocked"),
			ShapeObs.IsCorridorClear(ShapeField, FVector2f(400.0f, 200.0f), FVector2f(400.0f, 400.0f), UnitSpec));

		// Smooth ClipMotion sliding around curved Capsule endcap
		const FVector2f CapSlideStart(240.0f, 345.0f);
		TestTrue(TEXT("Position outside curved Capsule endcap is Free"), ShapeObs.IsFree(ShapeField, CapSlideStart, UnitSpec));
		const FVector2f CapSlide = ShapeObs.ClipMotion(ShapeField, CapSlideStart, FVector2f(50.0f, -15.0f), UnitSpec);
		TestTrue(TEXT("ClipMotion slides smoothly around Capsule endcap while remaining Free"),
			ShapeObs.IsFree(ShapeField, CapSlideStart + CapSlide, UnitSpec) && CapSlide.Size() > 15.0f);

		// 3D Raycast hits Capsule shaft and curved endcap, and flies cleanly over Z=220cm
		FWSFSpatialRayHit3D Hit;
		TestTrue(TEXT("3D Ray at Z=100cm hits Capsule curved endcap"),
			ShapeObs.RaycastShapes3D(FVector3f(150.0f, 315.0f, 100.0f), FVector3f(350.0f, 315.0f, 100.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), Hit));
		TestTrue(TEXT("Capsule endcap hit reports exact LogId and curved outward normal"),
			Hit.HitObstacleId == LogId && Hit.HitNormal.X < -0.5f && Hit.HitNormal.Y > 0.1f);
		TestFalse(TEXT("3D Ray at Z=220cm clears Capsule [0..200cm]"),
			ShapeObs.RaycastShapes3D(FVector3f(400.0f, 200.0f, 220.0f), FVector3f(400.0f, 400.0f, 220.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), Hit));

		// (b) RoundedBox centered at (800, 800), OuterHalfExtents = (100, 80), CornerRadius = 40cm
		// CoreHalfExtents = (60, 40), InflationRadius = 40 -> outer corner point (900, 880) is at distance sqrt(40^2 + 40^2) = 56.57cm > 40cm from core corner (860, 840)!
		const FWSFObstacleShape25D RoundedTent = FWSFObstacleShape25D::MakeGroundRelativeRoundedBox(
			ShapeField,
			FVector2f(800.0f, 800.0f),
			FVector2f(100.0f, 80.0f),
			40.0f,
			0.0f,
			0.0f,
			240.0f);
		const FWSFObstacleId TentId = ShapeObs.AddObstacle(ShapeField, RoundedTent);

		// Sharp box would block point (895, 875), whereas RoundedBox corner arc leaves (895, 875) open!
		FWSFMovementBodySpec PointProbe = UnitSpec;
		PointProbe.Radius = 0.0f;
		TestTrue(TEXT("RoundedBox corner void (895,875) is Free (unlike sharp box)"),
			ShapeObs.IsFree(ShapeField, FVector2f(895.0f, 875.0f), PointProbe));
		TestFalse(TEXT("RoundedBox outer flat side midpoint (895,800) is Blocked"),
			ShapeObs.IsFree(ShapeField, FVector2f(895.0f, 800.0f), PointProbe));

		// 3D Ray grazing corner void misses RoundedBox, while ray hitting curved corner arc hits with 45-deg diagonal normal!
		TestFalse(TEXT("3D Ray grazing RoundedBox outer corner void misses cleanly"),
			ShapeObs.RaycastShapes3D(FVector3f(895.0f, 920.0f, 100.0f), FVector3f(920.0f, 875.0f, 100.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), Hit));
		TestTrue(TEXT("3D Ray aimed diagonally at RoundedBox curved corner hits with diagonal normal"),
			ShapeObs.RaycastShapes3D(FVector3f(950.0f, 930.0f, 100.0f), FVector3f(800.0f, 780.0f, 100.0f), WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile), Hit));
		TestTrue(TEXT("RoundedBox curved corner hit reports TentId and diagonal (+X, +Y) outward normal"),
			Hit.HitObstacleId == TentId && Hit.HitNormal.X > 0.5f && Hit.HitNormal.Y > 0.5f);
	}

	return true;
}

#endif // WITH_DEV_AUTOMATION_TESTS

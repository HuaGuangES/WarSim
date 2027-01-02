// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Hydrology/WSFMapWaterWork.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterReplayTest, "WarSim.M2.Environment.WaterCycle.MixedReplay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterReplayTest::RunTest(const FString&)
{
	// 奇数行宽使活动块跨行。两个含水区分界穿过同质土层的合并段，第二个区很快蓄满。
	FWSFBattleField25D Field;
	Field.Initialize(257, 129, 200.f);
	FWSFEnvironmentSimulator Direct;
	Direct.ReserveBuffers(Field.GetNumCells());
	Direct.SetWaterDepth(0, 40.f);
	FWSFWaterCycleConfig Config;
	Config.bEnabled = true;
	Config.InitialSaturation = .72f;
	Config.Weather.TimeScale = 18000.f;
	Config.Weather.TemperatureC = -1.f;
	Config.Weather.RainMmPerHour = 1.5f;
	Config.Weather.SnowMmPerHour = 2.f;
	Config.Weather.EvaporationMmPerHour = .4f;
	Config.Season.bEnabled = true;
	Config.Season.SeasonHours = 2.f;
	for (int32 I = 0; I < 2; ++I)
	{
		auto& Zone = Config.Supply.Aquifers.AddDefaulted_GetRef();
		Zone.First = FIntPoint(I * 109, 0);
		Zone.Last = FIntPoint(I == 0 ? 108 : 256, 128);
		Zone.InitialM3 = 1.0;
		Zone.CapacityM3 = I == 0 ? 10000.0 : 2.0;
		Zone.BaseLevelCm = 70.f;
		Zone.bSpring = I == 0;
		Zone.SpringM3PerSecond = .2f;
	}
	auto& Use = Config.Supply.Uses.AddDefaulted_GetRef();
	Use.First = FIntPoint(70, 20);
	Use.Last = FIntPoint(77, 32);
	Use.bIrrigate = true;
	Use.TargetSaturation = .95f;
	Use.WellM3PerSecond = 2.f;
	Use.DemandM3PerHour = .1f;
	Use.TranspirationMmPerHour = .25f;
	Config.Works.Items.AddDefaulted_GetRef().Kind = EWSFWaterWorkKind::Gate;
	FString Error;
	if (!Direct.ConfigureWaterCycle(Field, Config, Error)) { AddError(Error); return false; }
	auto Split = Direct;
	Direct.SetWaterParallelOverride(false);
	Split.SetWaterParallelOverride(true);
	FWSFMapWaterWork Work;
	FWSFBattleEnvironmentState Climate;
	FWSFDeterministicRng Random{852};
	FWSFWaterState State;
	bool bParallel = false;
	for (int32 Step = 0; Step < 16; ++Step)
	{
		if (Step == 4)
		{
			Direct.SetGateOpening(1, .65f);
			Split.SetGateOpening(1, .65f);
			Work.Invalidate();
		}
		Direct.Step5Hz(Field, Climate, {}, Random);
		if (!TestTrue(TEXT("混合水情可分帧"), Work.Supports(Split))) { return false; }
		Work.AcquireScratch(Split);
		while (Work.GetStage() != FWSFMapWaterWork::EStage::Ready) { Work.Advance(Split, Field, Climate); }
		Work.Publish(Split);
		bParallel |= Split.GetWaterWorkStats().WeatherJobs > 1;
		if (!Split.CaptureWaterState(State) || !State.Validate(Error)) { AddError(Error); return false; }
		FWSFChecksum A, B;
		Direct.AppendWaterCycleChecksum(A);
		State.AppendChecksum(B);
		if (!TestEqual(TEXT("串行与分帧跨季水情、设施和收支逐步相同"), A.Finalize(), B.Finalize())) { return false; }
		if (Step == 6)
		{
			auto Saved = State;
			if (!Split.RestoreWaterState(Field, Saved, Error)) { AddError(Error); return false; }
			Work.Invalidate();
			Saved.Budget.RechargeM3 += 1.0;
			TestFalse(TEXT("拒绝损坏的含水层收支"), Split.RestoreWaterState(Field, Saved, Error));
		}
	}
	const auto& B = State.Budget;
	TestTrue(TEXT("并行期间实际经历补给、出泉、灌溉、融雪和深排"), bParallel && B.RechargeM3 > 0.0
		&& B.SpringM3 > 0.0 && B.IrrigationM3 > 0.0 && B.SnowmeltM3 > 0.0 && B.DrainageM3 > 0.0
		&& B.TranspirationM3 > 0.0 && B.ConsumptionM3 > 0.0 && FMath::Abs(B.ResidualM3) < .01);
	return !HasAnyErrors();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

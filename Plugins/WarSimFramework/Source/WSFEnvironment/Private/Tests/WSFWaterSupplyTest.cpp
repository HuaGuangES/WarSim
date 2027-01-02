// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Hydrology/WSFMapWaterWork.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterSupplyTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	static bool Close(double A, double B) { return FMath::Abs(A - B) < 1.e-8; }

	static uint64 Fingerprint(const FWSFEnvironmentSimulator& Sim)
	{
		FWSFChecksum Sum;
		Sim.AppendWaterCycleChecksum(Sum);
		return Sum.Finalize();
	}

	struct FFixture
	{
		FWSFBattleField25D Field;
		FWSFEnvironmentSimulator Sim;
		FWSFBattleEnvironmentState Air;
		FWSFWaterCycleConfig Config;
		FString Error;

		explicit FFixture(int32 Width = 1, int32 Height = 1)
		{
			Field.Initialize(Width, Height, 100.f);
			Sim.ReserveBuffers(Field.GetNumCells());
			Sim.HydrologyConfig.FloodSubSteps = 0;
			Config.bEnabled = true;
			Config.InitialSaturation = 0.f;
			Config.SoilCapacityMm = 10.f;
			Config.RetentionMm = 0.f;
			Config.DrainageMmPerHour = 0.f;
			auto& A = Config.Supply.Aquifers.AddDefaulted_GetRef();
			A.Last = FIntPoint(Width - 1, Height - 1);
			A.SpecificYield = 1.f;
		}

		bool Start() { return Sim.ConfigureWaterCycle(Field, Config, Error); }
		bool Period(float Seconds = 3600.f) { return Sim.AdvanceWaterPeriod(Field, Air, Seconds, Error); }
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRecharge, "WarSim.M2.Environment.WaterCycle.Supply.Recharge", Flags)
	bool FRecharge::RunTest(const FString&)
	{
		// 两行同质地表在气象阶段可以合成一段，深排仍须按真实二维坐标归属到两个区或外排。
		FFixture S(3, 2);
		S.Config.InitialSaturation = 1.f;
		S.Config.FieldCapacity = .5f;
		S.Config.DrainageMmPerHour = 3.f;
		auto& Zones = S.Config.Supply.Aquifers;
		Zones[0].Last = FIntPoint(1, 1);
		Zones[0].CapacityM3 = .010;
		Zones[0].InitialM3 = .006;
		Zones[0].BaseLevelCm = 100.f;
		Zones[0].SpecificYield = .5f;
		auto& Other = Zones.AddDefaulted_GetRef();
		Other.First = Other.Last = FIntPoint(2, 0);
		if (!TestTrue(TEXT("非重叠分区可推进"), S.Start() && S.Period())) { return false; }
		const auto& B = S.Sim.GetWaterBudget();
		const auto& State = S.Sim.GetWaterSupply();
		TestTrue(TEXT("首区仅剩四升容量，另一区接纳三升，溢出和分区外深排离开地图"),
			State.StorageM3.Num() == 2 && Close(State.StorageM3[0], .010) && Close(State.StorageM3[1], .003)
			&& Close(B.RechargeM3, .007) && Close(B.DrainageM3, .011) && Close(B.GroundwaterM3, .013)
			&& Close(S.Sim.GetGroundwaterLevelCm(0), 100.5) && Close(B.ResidualM3, 0.0));
		FWSFWaterState Saved;
		if (!TestTrue(TEXT("保存时核对地下水总量"), S.Sim.CaptureWaterState(Saved) && Saved.Validate(S.Error))) { return false; }
		Saved.Supply.StorageM3[0] += .001;
		TestFalse(TEXT("拒绝超过容量的存量"), Saved.Validate(S.Error));
		Other.First.X = 1;
		TestFalse(TEXT("共享同一格的分区被拒绝"), S.Config.Validate(S.Field, S.Error));
		Other.First.X = 2;
		Other.SpecificYield = 0.f;
		TestFalse(TEXT("给水度不能为零"), S.Config.Validate(S.Field, S.Error));
		FWSFWaterSupplyConfig Empty;
		FWSFWaterSupplyState NoSupply;
		NoSupply.Initialize(Empty);
		FWSFChecksum Sum;
		Empty.AppendChecksum(Sum);
		NoSupply.AppendChecksum(Sum);
		TestTrue(TEXT("空配置不占数组容量、不改变旧指纹"), NoSupply.StorageM3.GetAllocatedSize() == 0
			&& NoSupply.Uses.GetAllocatedSize() == 0 && Sum.GetRawState() == FWSFChecksum::OffsetBasis);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpring, "WarSim.M2.Environment.WaterCycle.Supply.Spring", Flags)
	bool FSpring::RunTest(const FString&)
	{
		FFixture S;
		S.Config.SoilCapacityMm = 0.f;
		auto& Zone = S.Config.Supply.Aquifers[0];
		Zone.InitialM3 = 1.0;
		Zone.bSpring = true;
		Zone.SpringM3PerSecond = .125f;
		S.Config.Weather.TimeScale = 0.f;
		if (!S.Start()) { return false; }
		FWSFDeterministicRng Random{81};
		S.Sim.Step5Hz(S.Field, S.Air, {}, Random);
		const auto& B = S.Sim.GetWaterBudget();
		TestTrue(TEXT("暂停气象倍率时泉口仍按实际秒限流"), Close(B.SpringM3, .025) && S.Sim.GetWaterDepth(0) == 2.5f);
		FWSFCellElementState Blocker;
		Blocker.bWaterDamBarrier = 1;
		S.Sim.SetCellElement(0, Blocker);
		TestTrue(TEXT("坝体阻断泉口"), S.Period(1.f) && Close(B.SpringM3, .025));
		Blocker.bWaterDamBarrier = 0;
		Blocker.bFrozenSurface = 1;
		S.Sim.SetCellElement(0, Blocker);
		TestTrue(TEXT("本步初冰封不能出泉"), S.Period(1.f) && Close(B.SpringM3, .025));
		S.Sim.SetCellElement(0, {});
		S.Field.Cells[0].BaseHeight = 120.f;
		TestTrue(TEXT("高于地下水位的泉口不倒灌"), S.Period(10.f) && Close(B.SpringM3, .025));
		S.Field.Cells[0].BaseHeight = 0.f;
		TestTrue(TEXT("两侧水头相等即停止，出泉量只作内部转移"), S.Period(10.f) && S.Period(10.f)
			&& Close(S.Sim.GetGroundwaterLevelCm(0), 50.0) && S.Sim.GetWaterDepth(0) == 50.f
			&& Close(B.SpringM3, .5) && Close(B.SurfaceM3, .5) && Close(B.GroundwaterM3, .5)
			&& B.InflowM3 == 0.0 && Close(B.ResidualM3, 0.0));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWells, "WarSim.M2.Environment.WaterCycle.Supply.Wells", Flags)
	bool FWells::RunTest(const FString&)
	{
		FFixture S;
		S.Config.Supply.Aquifers[0].InitialM3 = 1.0;
		auto& Wells = S.Config.Supply.Uses;
		Wells.SetNum(2);
		for (auto& Use : Wells)
		{
			Use.WellMinLevelCm = 50.f;
			Use.WellM3PerSecond = 1.f;
			Use.DemandM3PerHour = 3600.f;
		}
		Wells[0].WellM3PerSecond = .125f;
		if (!S.Start() || !S.Period(1.f)) { return false; }
		const auto& B = S.Sim.GetWaterBudget();
		const auto& Records = S.Sim.GetWaterSupply().Uses;
		if (!TestTrue(TEXT("两井共享同一有限库存"), Records.Num() == 2)) { return false; }
		TestTrue(TEXT("首井受泵速限制，次井只可抽至最低井位"), Close(Records[0].ConsumptionM3, .125)
			&& Close(Records[1].ConsumptionM3, .375) && Close(B.ConsumptionM3, .5)
			&& Close(S.Sim.GetGroundwaterLevelCm(0), 50.0) && Close(B.ResidualM3, 0.0));
		TestTrue(TEXT("井位不足时新增需求保留缺口，不重复抽取"), S.Period(1.f)
			&& Close(Records[0].GetSupplyRatio(), .0625) && Close(Records[1].GetSupplyRatio(), .1875)
			&& Close(B.GroundwaterM3, .5) && Close(B.ResidualM3, 0.0));
		Wells[0].Zone = 2;
		TestFalse(TEXT("拒绝未配置分区"), S.Config.Validate(S.Field, S.Error));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrops, "WarSim.M2.Environment.WaterCycle.Supply.Crops", Flags)
	bool FCrops::RunTest(const FString&)
	{
		FFixture S(3);
		S.Config.Supply.Aquifers[0].InitialM3 = .018;
		S.Field.Cells[2].TerrainPaletteIndex = 1;
		S.Config.InfiltrationScales = { 1.f, 0.f };
		auto& Use = S.Config.Supply.Uses.AddDefaulted_GetRef();
		Use.WellM3PerSecond = 1.f;
		Use.bIrrigate = true;
		Use.TargetSaturation = 1.f;
		Use.TranspirationMmPerHour = 4.f;
		Use.Last = FIntPoint(2, 0);
		if (!S.Start() || !S.Period()) { return false; }
		const auto& B = S.Sim.GetWaterBudget();
		TestTrue(TEXT("缺水时按相同缺口等比分水，硬铺装不灌溉"), Close(B.IrrigationM3, .018)
			&& Close(B.GroundwaterM3, 0.0) && S.Sim.GetSoilMm()[0] == 9.f && S.Sim.GetSoilMm()[1] == 9.f
			&& S.Sim.GetSoilMm()[2] == 0.f && S.Sim.GetMuddyCellCount() == 2 && Close(B.ResidualM3, 0.0));
		FWSFWaterState Saved;
		FFixture Restored(3);
		if (!S.Sim.CaptureWaterState(Saved) || !Restored.Sim.RestoreWaterState(S.Field, Saved, Restored.Error)) { return false; }
		Restored.Field = S.Field;
		FWSFWaterWeather Sun;
		Sun.EvaporationMmPerHour = 6.f;
		if (!S.Sim.SetWaterWeather(Sun) || !Restored.Sim.SetWaterWeather(Sun)) { return false; }
		TestTrue(TEXT("每格六毫米需求拆分为土壤二毫米和植被四毫米，只扣一次"),
			S.Period() && Restored.Period() && Close(B.EvaporationM3, .004) && Close(B.TranspirationM3, .008)
			&& S.Sim.GetMuddyCellCount() == 0 && Close(B.SoilM3, .006) && Close(B.ResidualM3, 0.0));
		TestTrue(TEXT("干透后蒸腾受根区库存限制，读档重放同轨"),
			S.Period() && Restored.Period() && Close(B.EvaporationM3, .008) && Close(B.TranspirationM3, .010)
			&& Close(B.SoilM3, 0.0) && Close(B.ResidualM3, 0.0)
			&& Close(S.Sim.GetWaterSupply().Uses[0].GetGrowthRatio(), .625)
			&& Fingerprint(S.Sim) == Fingerprint(Restored.Sim));
		auto Copy = Use;
		S.Config.Supply.Uses.Add(Copy);
		TestFalse(TEXT("灌溉地块不能重复分配同一格的蒸散需求"), S.Config.Validate(S.Field, S.Error));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSupplyPipeline, "WarSim.M2.Environment.WaterCycle.Supply.Pipeline", Flags)
	bool FSupplyPipeline::RunTest(const FString&)
	{
		FFixture S(257, 65);
		S.Config.InitialSaturation = 1.f;
		S.Config.FieldCapacity = .5f;
		S.Config.DrainageMmPerHour = 1.f;
		S.Config.Weather.TimeScale = 18000.f;
		S.Config.Supply.Aquifers[0].CapacityM3 = 100.0;
		auto& Use = S.Config.Supply.Uses.AddDefaulted_GetRef();
		Use.WellM3PerSecond = 1.f;
		Use.bIrrigate = true;
		Use.TargetSaturation = 1.f;
		Use.TranspirationMmPerHour = .25f;
		Use.First = FIntPoint(252, 63);
		Use.Last = FIntPoint(256, 64);
		if (!S.Start()) { return false; }
		FWSFEnvironmentSimulator Serial = S.Sim;
		Serial.SetWaterParallelOverride(TOptional<bool>(false));
		S.Sim.SetWaterParallelOverride(TOptional<bool>(true));
		FWSFMapWaterWork Work;
		FWSFDeterministicRng Rng{157};
		for (int32 Step = 0; Step < 4; ++Step)
		{
			if (Step == 1)
			{
				S.Config.Weather.EvaporationMmPerHour = .5f;
				if (!S.Sim.SetWaterWeather(S.Config.Weather) || !Serial.SetWaterWeather(S.Config.Weather)) { return false; }
			}
			if (!FWSFMapWaterWork::Supports(S.Sim)) { return false; }
			Work.AcquireScratch(S.Sim);
			while (Work.GetStage() != FWSFMapWaterWork::EStage::Ready) { Work.Advance(S.Sim, S.Field, S.Air); }
			Serial.Step5Hz(S.Field, S.Air, {}, Rng);
			Work.Publish(S.Sim);
			if (!TestTrue(TEXT("串行和分帧并行逐步保留分区回补、末块土层、泥泞和累计收支"),
				Fingerprint(S.Sim) == Fingerprint(Serial) && S.Sim.GetMuddyCellCount() == Serial.GetMuddyCellCount())) { return false; }
		}
		const auto& B = S.Sim.GetWaterBudget();
		TestTrue(TEXT("实际发生过深排回补、灌溉和蒸腾"), B.RechargeM3 > 0.0 && B.IrrigationM3 > 0.0
			&& B.TranspirationM3 > 0.0 && FMath::Abs(B.ResidualM3) < 1.e-6);
		return !HasAnyErrors();
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

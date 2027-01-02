// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Hydrology/WSFMapWaterWork.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "WSFEnvironmentRows.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterSeasonTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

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

		explicit FFixture(int32 Width)
		{
			Field.Initialize(Width, 1, 100.f);
			Sim.ReserveBuffers(Width);
			Sim.HydrologyConfig.FloodSubSteps = 0;
			Config.bEnabled = true;
			Config.InitialSaturation = 0.f;
			Config.DrainageMmPerHour = 0.f;
			Config.Season.bEnabled = true;
			Config.Season.FreezeThicknessCm = 2.f;
			Config.Season.IceGrowthCmPerDegreeHour = 0.5f;
			Config.Season.IceMeltCmPerDegreeHour = 1.f;
			Config.Weather.TemperatureC = -2.f;
		}

		bool Start() { return Sim.ConfigureWaterCycle(Field, Config, Error); }
		bool Hour() { return Sim.AdvanceWaterPeriod(Field, Air, 3600.f, Error); }
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSnow, "WarSim.M2.Environment.WaterCycle.Season.Snow", Flags)
	bool FSnow::RunTest(const FString&)
	{
		// 两格一平方米陆地。独立输入的冷雨仍入渗，积雪只在回暖时按度时释放。
		FFixture S(2);
		S.Config.Weather.SnowMmPerHour = 8.f;
		S.Config.Weather.RainMmPerHour = 2.f;
		S.Config.Weather.TimeScale = 0.f;
		S.Config.SoilCapacityMm = 8.f;
		S.Config.InfiltrationMmPerHour = 4.f;
		S.Config.RetentionMm = 1.f;
		S.Config.Season.SnowMeltMmPerDegreeHour = 2.f;
		S.Config.Season.SeasonHours = 24.f;
		if (!TestTrue(TEXT("启用并推进一小时"), S.Start() && S.Hour())) { return false; }
		auto Close = [](double A, double B) { return FMath::Abs(A - B) < 1.e-8; };
		const auto& Budget = S.Sim.GetWaterBudget();
		TestTrue(TEXT("冷雨和降雪分账，战略时段不乘战术倍率"),
			Close(Budget.RainM3, .004) && Close(Budget.SoilM3, .004) && Close(Budget.SnowfallM3, .016)
			&& Close(Budget.SnowM3, .016) && Budget.SnowmeltM3 == 0.0 && Close(Budget.ResidualM3, 0.0));

		FWSFWaterWeather Warm;
		Warm.TemperatureC = 3.f;
		if (!S.Sim.SetWaterWeather(Warm) || !S.Hour()) { return false; }
		TestTrue(TEXT("融雪走入渗、截留和明水通道，不增加外部输入"),
			Close(Budget.RainM3, .004) && Close(Budget.SnowfallM3, .016) && Close(Budget.SnowmeltM3, .012)
			&& Close(Budget.SnowM3, .004) && Close(Budget.SoilM3, .012) && Close(Budget.RetainedM3, .002)
			&& Close(Budget.SurfaceM3, .002) && Close(Budget.ResidualM3, 0.0));

		FWSFWaterState State, Loaded;
		if (!S.Sim.CaptureWaterState(State)) { return false; }
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FWSFWaterState::StaticStruct()->SerializeItem(Writer, &State, nullptr);
		FMemoryReader Reader(Bytes);
		FWSFWaterState::StaticStruct()->SerializeItem(Reader, &Loaded, nullptr);
		FFixture Copy(2);
		if (!TestTrue(TEXT("读档保留剩余雪量、季节进度和指纹"), !Reader.IsError() && Loaded.Season.SnowMm == 2.0
			&& Loaded.Season.YearHour == 2.0 && Copy.Sim.RestoreWaterState(Copy.Field, Loaded, Copy.Error)
			&& Fingerprint(Copy.Sim) == Fingerprint(S.Sim))) { return false; }
		TestTrue(TEXT("恢复后融雪供给不超过库存，结束后继续同轨"),
			Copy.Hour() && S.Hour() && Fingerprint(Copy.Sim) == Fingerprint(S.Sim)
			&& Budget.SnowM3 == 0.0 && Close(Budget.SnowmeltM3, .016) && Close(Budget.ResidualM3, 0.0));
		Loaded.Season.SnowMm += 1.0;
		TestFalse(TEXT("拒绝雪储量与账本不符的快照"), Loaded.Validate(S.Error));
		Loaded = State;
		Loaded.Season.YearHour = 96.0;
		TestFalse(TEXT("拒绝越过年末未折返的季节时钟"), Loaded.Validate(S.Error));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FIce, "WarSim.M2.Environment.WaterCycle.Season.Ice", Flags)
	bool FIce::RunTest(const FString&)
	{
		FFixture S(4);
		S.Sim.SetWaterDepth(0, 5.f);
		S.Sim.SetWaterDepth(1, 50.f);
		S.Sim.SetWaterDepth(2, 140.f);
		S.Sim.SetWaterDepth(3, 50.f);
		FWSFWaterState State;
		auto Capture = [&] { return S.Sim.CaptureWaterState(State) && State.Validate(S.Error) && State.Season.IceCm.Num() == 4; };
		if (!TestTrue(TEXT("首次结冰保持薄冰可流动"), S.Start() && S.Hour() && Capture()
			&& State.Season.IceCm[1] == 1.f && !State.Frozen[1])) { return false; }
		TestTrue(TEXT("冰深上下界均为开区间"), State.Season.IceCm[0] == 0.f && State.Season.IceCm[2] == 0.f);
		if (!TestTrue(TEXT("静止水面继续增厚，到达阈值后冻结"), S.Hour() && S.Hour() && Capture()
			&& State.Frozen[1] && State.Frozen[3] && State.Season.IceCm[1] == 3.f)) { return false; }
		const double Initial = State.Budget.InitialM3;
		TestTrue(TEXT("冰厚不重复计算水量"), State.Budget.SurfaceM3 == Initial && FMath::Abs(State.Budget.ResidualM3) < 1.e-8);

		FWSFWaterCheckpoint Frozen;
		if (!S.Sim.CaptureWaterCheckpoint(S.Field, Frozen, S.Error)) { return false; }
		const uint64 FrozenHash = Fingerprint(S.Sim);
		TArray<FIntPoint> Broken;
		if (!TestTrue(TEXT("破冰只清指定格和旧厚度，保留落水风险"),
			S.Sim.ShatterFrozenIceCircle(S.Field, S.Field.CellToWorldCenter(1, 0), 20.f, 40.f, Broken)
			&& Broken.Num() == 1 && Capture() && State.Season.IceCm[1] == 0.f && State.Frozen[3])) { return false; }
		TestTrue(TEXT("原格从零重新结冰，邻格继续增厚"),
			S.Hour() && Capture() && State.Season.IceCm[1] == 1.f && !State.Frozen[1] && State.Season.IceCm[3] == 4.f);
		FWSFWaterWeather Warm;
		Warm.TemperatureC = 3.f;
		TestTrue(TEXT("回暖后低于阈值恢复通行规则，不向明水再加一份融冰"),
			S.Sim.SetWaterWeather(Warm) && S.Hour() && Capture() && !State.Frozen[3]
			&& State.Season.IceCm[3] == 1.f && State.Budget.SurfaceM3 == Initial);
		TestTrue(TEXT("回退同时还原冻结位和冰厚"), S.Sim.RestoreWaterCheckpoint(S.Field, Frozen, S.Error)
			&& Fingerprint(S.Sim) == FrozenHash && Capture() && State.Season.IceCm[1] == 3.f);
		State.Season.IceCm[1] = 51.f;
		TestFalse(TEXT("冰厚不得超过水深"), State.Validate(S.Error));
		State.Season.IceCm[1] = 1.f;
		TestFalse(TEXT("快照冻结位必须与冰厚一致"), State.Validate(S.Error));
		S.Sim.SetCellElement(1, {});
		TestTrue(TEXT("外部技能清除冰位时同时清除厚度"), Capture() && State.Season.IceCm[1] == 0.f);
		FWSFCellElementState Forced;
		Forced.bFrozenSurface = 1;
		S.Sim.SetCellElement(1, Forced);
		TestTrue(TEXT("技能瞬时造冰厚度达到阻流阈值"), Capture() && State.Season.IceCm[1] == 2.f);
		S.Config.Season.FreezeThicknessCm = 0.f;
		TestFalse(TEXT("零阈值不得令干地结冰"), S.Config.Validate(S.Field, S.Error));
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCalendar, "WarSim.M2.Environment.WaterCycle.Season.Calendar", Flags)
	bool FCalendar::RunTest(const FString&)
	{
		FFixture S(1);
		auto& Config = S.Config.Season;
		Config.SeasonHours = 1.f;
		Config.SpringOffsetC = 5.f;
		Config.SummerOffsetC = 4.f;
		Config.AutumnOffsetC = 0.f;
		Config.WinterOffsetC = -4.f;
		Config.SnowMeltMmPerDegreeHour = 1.f;
		Config.IceGrowthCmPerDegreeHour = 1.f;
		const TArray<float> Depth = { 10.f };
		TArray<FWSFCellElementState> Elements;
		Elements.SetNum(1);
		FWSFWaterSeasonState Season;
		Season.Initialize(Config, Depth, Elements);
		const FWSFEnvironmentRows Rows(S.Field);
		auto Advance = [&](double Hours)
		{
			const double Melt = Season.Advance(Config, Hours, 0.0, 2.0);
			Season.StepIce(Config, S.Field, Rows, Depth, Elements, 140.f);
			return Melt;
		};
		if (!TestTrue(TEXT("年度内先暖后冷，不能把早春融雪能力借给冬季"),
			Advance(4.0) == 4.0 && Season.SnowMm == 4.0 && Season.YearHour == 0.0
			&& Season.IceCm[0] == 4.f && Elements[0].bFrozenSurface)) { return false; }
		Advance(0.25);
		const auto Start = Season;
		const auto StartElements = Elements;
		const double Melt = Advance(40.5);
		const auto Jump = Season;
		Season = Start;
		Elements = StartElements;
		double Total = 0.0;
		for (int32 I = 0; I < 162; ++I) { Total += Advance(0.25); }
		TestTrue(TEXT("从季中跨过十年和余段，与逐刻演算一致"),
			Season.SnowMm == Jump.SnowMm && Season.YearHour == .75 && Season.YearHour == Jump.YearHour
			&& Season.IceCm == Jump.IceCm && Total == Melt);
		// 暖季的邻火不能提前融掉尚未形成的冬冰。火源所在格则始终不结冰。
		FFixture Fire(2);
		Fire.Config.Season = Config;
		Fire.Config.Weather.TemperatureC = 0.f;
		FWSFCellElementState Flame;
		Flame.ElementIndex = uint8(EWSFBuiltinElementType::Fire);
		Flame.bEmitsLight = 1;
		Flame.RemainingTicks = 100;
		Fire.Sim.SetCellElement(0, Flame);
		Fire.Sim.SetWaterDepth(0, 10.f);
		Fire.Sim.SetWaterDepth(1, 10.f);
		TestTrue(TEXT("跨季后邻火格在严寒重新结冰"), Fire.Start()
			&& Fire.Sim.AdvanceWaterPeriod(Fire.Field, Fire.Air, 14400.f, Fire.Error)
			&& !Fire.Sim.GetCellElement(0).bFrozenSurface && Fire.Sim.GetCellElement(1).bFrozenSurface);
		Fire.Config.Weather.TemperatureC = -5.f;
		TestTrue(TEXT("回暖至零度时邻火可局部化冰"), Fire.Sim.SetWaterWeather(Fire.Config.Weather)
			&& Fire.Hour() && !Fire.Sim.GetCellElement(1).bFrozenSurface);
		FFixture Grouped(2), Split(2);
		for (FFixture* Scene : { &Grouped, &Split })
		{
			Scene->Config.Season = Config;
			Scene->Config.Season.SpringOffsetC = 4.f;
			Scene->Config.Season.SummerOffsetC = -4.f;
			Scene->Config.Weather.TemperatureC = 0.f;
			FWSFCellElementState Light;
			Light.bStaticLightSource = 1;
			Scene->Sim.SetCellElement(0, Light);
			Scene->Sim.SetWaterDepth(1, 50.f);
			if (!Scene->Start()) { return false; }
		}
		TestTrue(TEXT("固定篝火旁先暖后寒，跨季一步与两次单季推进均得到四厘米冰层"),
			Grouped.Sim.AdvanceWaterPeriod(Grouped.Field, Grouped.Air, 7200.f, Grouped.Error)
			&& Split.Hour() && Split.Hour() && Grouped.Sim.GetCellElement(1).bFrozenSurface
			&& Grouped.Sim.GetWaterSeason().IceCm[1] == 4.f && Fingerprint(Grouped.Sim) == Fingerprint(Split.Sim));
		// 关闭季节后不分配冰层，亦不向旧版指纹附加任何字节。
		Config.bEnabled = false;
		Season.Initialize(Config, Depth, Elements);
		FWSFChecksum Checksum;
		Config.AppendChecksum(Checksum);
		Season.AppendChecksum(Checksum);
		TestTrue(TEXT("关闭时无冰层和额外指纹"), Season.IceCm.GetAllocatedSize() == 0
			&& Checksum.GetRawState() == FWSFChecksum::OffsetBasis);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlowThaw, "WarSim.M2.Environment.WaterCycle.Season.SlowThaw", Flags)
	bool FSlowThaw::RunTest(const FString&)
	{
		FFixture S(1);
		FWSFWaterSeasonState Ice;
		auto& C = S.Config.Season;
		C.IceGrowthCmPerDegreeHour = 1.f;
		C.IceMeltCmPerDegreeHour = .1f;
		TArray<float> Depth = {50.f};
		TArray<FWSFCellElementState> Cells;
		Cells.SetNum(1);
		Cells[0].bFrozenSurface = true;
		Ice.Initialize(C, Depth, Cells);
		const FWSFEnvironmentRows Rows(S.Field);
		for (int32 I = 0; I < 18000; ++I)
		{
			Ice.Advance(C, 1.0 / 18000.0, .01, 0.0);
			Ice.StepIce(C, S.Field, Rows, Depth, Cells, 140.f);
		}
		TestTrue(TEXT("低速融冰连续积分一小时，冰面退出阻流状态"),
			!Cells[0].bFrozenSurface && FMath::Abs(Ice.IceCm[0] - 1.999) < 1.e-8);
		C.SeasonHours = 1.f;
		C.SpringOffsetC = 4.f;
		C.SummerOffsetC = -4.f;
		C.IceMeltCmPerDegreeHour = 1.f;
		Depth[0] = 200.f;
		Cells[0].bFrozenSurface = true;
		Ice.IceCm[0] = 4.0;
		Ice.Advance(C, 2.0, 0.0, 0.0);
		Ice.StepIce(C, S.Field, Rows, Depth, Cells, 140.f);
		TestTrue(TEXT("超过结冰水深的旧冰融化后不会在本时段重新结冰"), !Cells[0].bFrozenSurface && Ice.IceCm[0] == 0.0);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPipeline, "WarSim.M2.Environment.WaterCycle.Season.Pipeline", Flags)
	bool FPipeline::RunTest(const FString&)
	{
		FFixture S(129);
		S.Sim.SetWaterDepth(128, 50.f);
		S.Config.Weather.TimeScale = 18000.f;
		S.Config.Weather.SnowMmPerHour = 1.f;
		S.Config.Season.SeasonHours = 3.f;
		if (!S.Start()) { AddError(S.Error); return false; }
		FWSFEnvironmentSimulator Serial = S.Sim;
		FWSFMapWaterWork Work;
		FWSFDeterministicRng Rng{947};
		bool bFroze = false, bThawed = false;
		for (int32 Step = 0; Step < 13; ++Step)
		{
			if (!TestTrue(TEXT("纯季节水文允许分帧"), FWSFMapWaterWork::Supports(S.Sim))) { return false; }
			const uint64 Before = Fingerprint(Serial);
			auto Prepare = [&]
			{
				Work.AcquireScratch(S.Sim);
				while (Work.GetStage() != FWSFMapWaterWork::EStage::Ready) { Work.Advance(S.Sim, S.Field, S.Air); }
			};
			Prepare();
			if (Step == 1 || Step == 3) { Work.Invalidate(); Prepare(); }
			TestTrue(TEXT("季节、雪和冰不能提前发布"), Fingerprint(S.Sim) == Before);
			const auto A = Serial.Step5Hz(S.Field, S.Air, {}, Rng);
			const auto B = Work.Publish(S.Sim);
			if (!TestTrue(TEXT("取消后重算及跨季镜像与同步路径逐步一致"),
				Fingerprint(S.Sim) == Fingerprint(Serial) && A.bTopologyChanged == B.bTopologyChanged
				&& A.bVisualChanged == B.bVisualChanged)) { return false; }
			const bool bFrozen = S.Sim.GetCellElement(128).bFrozenSurface != 0;
			bThawed |= bFroze && !bFrozen;
			bFroze |= bFrozen;
		}
		TestTrue(TEXT("完整年内经历冻结和消融"), bFroze && bThawed);
		return !HasAnyErrors();
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFEnvironmentSimulator.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterCycleTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	struct FScene
	{
		FWSFBattleField25D Field;
		FWSFEnvironmentSimulator Sim;
		FWSFBattleEnvironmentState Air;
		FWSFWaterCycleConfig Config;
		FWSFDeterministicRng Random{271};
		FString Error;

		explicit FScene(int32 Width = 1, int32 Height = 1, float Size = 100.f)
		{
			Field.Initialize(Width, Height, Size);
			Sim.ReserveBuffers(Field.GetNumCells());
			Config.bEnabled = true;
			Config.InitialSaturation = 0.f;
		}

		bool Start() { return Sim.ConfigureWaterCycle(Field, Config, Error); }
		void Step() { Sim.Step5Hz(Field, Air, {}, Random); }
		bool Period(float Seconds) { return Sim.AdvanceWaterPeriod(Field, Air, Seconds, Error); }
		uint64 Hash() const
		{
			FWSFChecksum Sum;
			Sim.AppendWaterCycleChecksum(Sum);
			return Sum.Finalize();
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCheckpoint, "WarSim.M2.Environment.WaterCycle.Checkpoint", Flags)
	bool FCheckpoint::RunTest(const FString&)
	{
		// 最后一块不足 64 格，第一段跨行。回退点同时包含旧冰面、干地和湿河床。
		FScene S(79, 5);
		S.Config.SoilCapacityMm = 40.f;
		S.Config.InitialSaturation = .2f;
		S.Config.InfiltrationMmPerHour = 50.f;
		S.Sim.SetWaterDepth(62, 150.f);
		S.Sim.SetWaterDepth(394, 8.f);
		FWSFCellElementState Ice;
		Ice.bFrozenSurface = true;
		S.Sim.SetCellElement(63, Ice);
		if (!TestTrue(TEXT("建立初始水情"), S.Start())) { return false; }
		FWSFWaterCheckpoint Point;
		TestFalse(TEXT("未建立的回退点不可用"), S.Sim.RestoreWaterCheckpoint(S.Field, Point, S.Error));
		if (!TestTrue(TEXT("建立已验证的回退点"), S.Sim.CaptureWaterCheckpoint(S.Field, Point, S.Error))) { return false; }
		const uint64 Baseline = S.Hash();
		const TArray<float> ExpectedCosts(S.Sim.GetCellHazardCosts().GetData(), S.Field.GetNumCells());
		TArray<int32> Selected;
		S.Sim.VisitWaterCellRanges([&](int32 Begin, int32 End)
		{
			for (int32 I = Begin; I < End; ++I) { Selected.Add(I); }
		});
		TestTrue(TEXT("合并区间覆盖首尾和冰面，跳过干地"), Selected.Num() < S.Field.GetNumCells()
			&& Selected.Contains(62) && Selected.Contains(63) && Selected.Contains(394) && !Selected.Contains(200));
		FWSFWaterWeather Rain;
		Rain.RainMmPerHour = 30.f;
		for (int32 Trial = 0; Trial < 3; ++Trial)
		{
			S.Sim.SetCellElement(63, {});
			S.Sim.SetCellElement(123, Ice);
			S.Sim.SetWaterWeather(Rain);
			if (!S.Period(3600.f)) { return false; }
			TestTrue(TEXT("雨后旧干地产生泥泞"), S.Sim.GetMuddyCellCount() > 0);
			S.Sim.SetWaterDepth(199, 250.f);
			S.Sim.RefreshHazardCosts(S.Field);
			const uint64 Wet = S.Hash();
			S.Field.Origin2D.X += 1.f;
			TestFalse(TEXT("格距相同也须核对原点"), S.Sim.RestoreWaterCheckpoint(S.Field, Point, S.Error));
			S.Field.Origin2D.X -= 1.f;
			TestTrue(TEXT("失败不污染运行时"), Wet == S.Hash());
			TestTrue(TEXT("复位后水层、冰位、余量及收支逐位还原"),
				S.Sim.RestoreWaterCheckpoint(S.Field, Point, S.Error) && S.Hash() == Baseline);
			TestTrue(TEXT("移除旧泥泞和迁移的危险代价"), S.Sim.GetMuddyCellCount() == 0
				&& FMemory::Memcmp(ExpectedCosts.GetData(), S.Sim.GetCellHazardCosts().GetData(), ExpectedCosts.Num() * sizeof(float)) == 0);
		}
		// 裸引用绕开写入口，不能凭活动位省略复位或统计。外部快照仍需做账本校验。
		S.Sim.GetElementCellsMutable()[257].bFrozenSurface = true;
		S.Sim.GetWaterDepthCellsMutable()[196] = 2.f;
		int32 Count = 0;
		S.Sim.VisitWaterCellRanges([&](int32 Begin, int32 End) { Count += End - Begin; });
		TestEqual(TEXT("可写图层借出后保守访问"), Count, S.Field.GetNumCells());
		TestTrue(TEXT("还原未登记的新增冰与水"), S.Sim.RestoreWaterCheckpoint(S.Field, Point, S.Error) && S.Hash() == Baseline);
		FWSFWaterState External = Point.GetState();
		External.Budget.SurfaceM3 += 1.;
		TestFalse(TEXT("外部账本不符仍须拒绝"), S.Sim.RestoreWaterState(S.Field, External, S.Error));
		TestTrue(TEXT("拒绝后指纹未变"), Baseline == S.Hash());
		FScene Odd(1, 1, 333.f);
		Odd.Sim.SetWaterDepth(0, 1.f);
		if (!Odd.Start()) { return false; }
		Odd.Sim.GetWaterDepthCellsMutable()[0] = 1.f;
		Odd.Step();
		const uint64 OddBaseline = Odd.Hash();
		TestTrue(TEXT("非整数米格长下读取可写水深再复位不引入虚假来水"),
			Odd.Sim.CaptureWaterCheckpoint(Odd.Field, Point, Odd.Error)
			&& Odd.Sim.RestoreWaterCheckpoint(Odd.Field, Point, Odd.Error) && Odd.Hash() == OddBaseline);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBalance, "WarSim.M2.Environment.WaterCycle.Balance", Flags)
	bool FBalance::RunTest(const FString&)
	{
		// 两个边长两米的格子。每格 30 毫米新雨，入渗 10，深排 2，截留 2，明水 18。
		FScene S(2, 1, 200.f);
		S.Config.SoilCapacityMm = 10.f;
		S.Config.DrainageMmPerHour = 2.f;
		S.Config.Weather.RainMmPerHour = 30.f;
		S.Config.Weather.TimeScale = 7.f;
		if (!TestTrue(TEXT("战略时段忽略战术演示倍率"), S.Start() && S.Period(3600.f))) { return false; }
		const auto& B = S.Sim.GetWaterBudget();
		TestTrue(TEXT("降雨只按面积计入一次"), FMath::IsNearlyEqual(B.RainM3, .24, 1.e-8)
			&& FMath::IsNearlyEqual(B.SurfaceM3, .144, 1.e-7) && FMath::IsNearlyEqual(B.RetainedM3, .016, 1.e-7)
			&& FMath::IsNearlyEqual(B.SoilM3, .064, 1.e-7) && FMath::IsNearlyEqual(B.DrainageM3, .016, 1.e-7)
			&& FMath::Abs(B.ResidualM3) < 1.e-7);
		FWSFWaterWeather Dry;
		Dry.EvaporationMmPerHour = 50.f;
		if (!S.Sim.SetWaterWeather(Dry) || !S.Period(3600.f)) { return false; }
		TestTrue(TEXT("只能蒸散实际库存，不能重复扣减同一份能量或水源"), FMath::IsNearlyEqual(B.EvaporationM3, .224, 1.e-7)
			&& B.SurfaceM3 == 0.0 && B.SoilM3 == 0.0 && B.RetainedM3 == 0.0 && FMath::Abs(B.ResidualM3) < 1.e-7);

		// 一刻蒸发量小于深水上一个单精度间隔，累计后必须看得到水位下降。
		FScene Pond;
		Pond.Sim.SetWaterDepth(0, 230.f);
		Pond.Config.Weather.EvaporationMmPerHour = 1.f / 6.f;
		if (!Pond.Start()) { return false; }
		for (int32 I = 0; I < 450; ++I) { Pond.Step(); }
		TestTrue(TEXT("九十秒微量蒸发保留余量"), FMath::IsNearlyEqual(Pond.Sim.GetWaterDepth(0), 229.99958f, .00002f)
			&& FMath::Abs(Pond.Sim.GetWaterBudget().ResidualM3) < 1.e-8);

		// 明确约定战略只忽略时间倍率，晴雨、昼夜和风速照常生效。
		FScene Climate;
		Climate.Config.Weather.bUseBattleWeather = true;
		Climate.Config.Weather.TimeScale = 100.f;
		Climate.Config.Weather.RainMmPerHour = 30.f;
		Climate.Config.Weather.EvaporationMmPerHour = 1.f;
		Climate.Config.InitialSaturation = .25f;
		if (!Climate.Start() || !Climate.Period(3600.f)) { return false; }
		const auto& ClimateBudget = Climate.Sim.GetWaterBudget();
		TestTrue(TEXT("晴天不落潜在雨，白天按实际时长蒸散"),
			ClimateBudget.RainM3 == 0.0 && FMath::IsNearlyEqual(ClimateBudget.EvaporationM3, .001, 1.e-10));
		Climate.Air.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
		Climate.Air.AmbientWetness = .5f;
		Climate.Air.WindStrength = 1.f;
		if (!Climate.Period(3600.f)) { return false; }
		TestTrue(TEXT("雨夜按当前雨势产雨，昼夜、风与湿润度共同决定蒸散"),
			FMath::IsNearlyEqual(ClimateBudget.RainM3, .015, 1.e-10)
			&& FMath::IsNearlyEqual(ClimateBudget.EvaporationM3, .00118, 1.e-10));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRainDuration, "WarSim.M2.Environment.WaterCycle.RainDuration", Flags)
	bool FRainDuration::RunTest(const FString&)
	{
		// 既覆盖完整的 64 格块和末尾不足 64 格的尾块，也覆盖跨越行边界的连续块。
		FScene Storm(65, 3), Drizzle(65, 3), Scalar(65, 3);
		Storm.Config.Weather.RainMmPerHour = 30.f;
		Drizzle.Config.Weather.RainMmPerHour = 5.f;
		Drizzle.Config.InfiltrationScales = { 1.f, 1.f };
		Scalar.Config = Drizzle.Config;
		// 两种地表倍率完全相同，交替铺设让对照组逐格积分。预算和下一刻状态必须逐位一致。
		for (int32 I = 0; I < Scalar.Field.GetNumCells(); ++I)
		{
			Scalar.Field.Cells[I].TerrainPaletteIndex = uint8(I % 2);
		}
		if (!Storm.Start() || !Drizzle.Start() || !Scalar.Start() || !Storm.Period(3600.f)) { return false; }
		for (int32 Hour = 0; Hour < 6; ++Hour)
		{
			if (!Drizzle.Period(3600.f) || !Scalar.Period(3600.f)) { return false; }
			TestTrue(TEXT("连续同质块与逐格响应的指纹一致"), Drizzle.Hash() == Scalar.Hash());
		}
		TestTrue(TEXT("同量短时暴雨产流，长时小雨全部入渗且无明水求解"),
			FMath::IsNearlyEqual(Storm.Sim.GetWaterBudget().RainM3, Drizzle.Sim.GetWaterBudget().RainM3, 1.e-9)
			&& Storm.Sim.GetWaterDepth(0) > 1.5f && Drizzle.Sim.GetWaterDepth(0) == 0.f
			&& Drizzle.Sim.GetSoilMm().Last() == 30.f && Drizzle.Sim.IsWaterSleeping());
		if (!Drizzle.Period(73.f) || !Scalar.Period(73.f)) { return false; }
		TestTrue(TEXT("非整毫米降雨的浮点余量与收支也逐位相同"), Drizzle.Hash() == Scalar.Hash());
		FWSFWaterWeather Stop;
		if (!Storm.Sim.SetWaterWeather(Stop) || !Storm.Period(3600.f)) { return false; }
		TestTrue(TEXT("雨停后积水继续入渗并保持收支一致"),
			Storm.Sim.GetWaterDepth(0) < 1.f && Storm.Sim.GetSoilMm()[0] == 24.f
			&& FMath::Abs(Storm.Sim.GetWaterBudget().ResidualM3) < 1.e-6);

		// 坝在同质干地块中间，没有明水和冰面。雨前先经过空闲步，避免依靠刚设置时的脏位。
		FScene Barrier(64, 1);
		const FVector2f Dam(3150.f, 50.f);
		if (!Barrier.Start() || !Barrier.Sim.SetWaterDamRect(Barrier.Field, Dam, Dam, true)) { return false; }
		Barrier.Step();
		FWSFWaterWeather LightRain;
		LightRain.RainMmPerHour = 1.f;
		if (!Barrier.Sim.SetWaterWeather(LightRain) || !Barrier.Period(3600.f)) { return false; }
		TestTrue(TEXT("干坝两侧入渗，坝上单独截留"),
			Barrier.Sim.GetSoilMm()[30] == 1.f && Barrier.Sim.GetSoilMm()[32] == 1.f
			&& Barrier.Sim.GetSoilMm()[31] == 0.f && Barrier.Sim.GetRetainedMm()[31] == 1.f
			&& Barrier.Sim.GetWaterDepth(31) == 0.f);
		if (!Barrier.Sim.SetWaterDamRect(Barrier.Field, Dam, Dam, false)
			|| !Barrier.Sim.SetWaterWeather(Stop) || !Barrier.Period(3600.f)) { return false; }
		TestTrue(TEXT("拆坝后雨停也能入渗，不丢失截留量"),
			Barrier.Sim.GetSoilMm()[31] == 1.f && Barrier.Sim.GetRetainedMm()[31] == 0.f
			&& FMath::Abs(Barrier.Sim.GetWaterBudget().ResidualM3) < 1.e-8);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPorts, "WarSim.M2.Environment.WaterCycle.Boundaries", Flags)
	bool FPorts::RunTest(const FString&)
	{
		FScene S(2, 1);
		for (auto& Cell : S.Field.Cells) { Cell.BaseHeight = 100.f; }
		S.Config.RetentionMm = 0.f;
		S.Config.SoilCapacityMm = 0.f;
		S.Config.Weather.TimeScale = 20.f;
		auto& Port = S.Config.Boundaries.AddDefaulted_GetRef();
		Port.Last = FIntPoint(1, 0);
		Port.FlowM3PerSecond = 1.f;
		Port.bLimitLevel = true;
		Port.WaterLevelCm = 115.f;
		if (!S.Start()) { return false; }
		S.Step();
		TestTrue(TEXT("矩形总流量均分，仿真秒不受天气倍率影响"), S.Sim.GetWaterDepth(0) == 10.f && S.Sim.GetWaterDepth(1) == 10.f);
		S.Step();
		TestTrue(TEXT("补到水位即止"), S.Sim.GetWaterDepth(0) == 15.f && FMath::IsNearlyEqual(S.Sim.GetWaterBudget().InflowM3, .3, 1.e-8));
		Port.bOutlet = true;
		Port.WaterLevelCm = 102.f;
		TestTrue(TEXT("热切换出水口保留原水位"), S.Sim.SetWaterBoundaries(S.Field, S.Config.Boundaries) && S.Sim.GetWaterDepth(1) == 15.f);
		S.Step();
		TestTrue(TEXT("每步不超过出口泄量"), S.Sim.GetWaterDepth(0) == 5.f && S.Sim.GetWaterDepth(1) == 5.f);
		S.Step();
		S.Step();
		TestTrue(TEXT("尾水位以下不取水，收支闭合"), S.Sim.GetWaterDepth(1) == 2.f
			&& FMath::IsNearlyEqual(S.Sim.GetWaterBudget().OutflowM3, .26, 1.e-8) && FMath::Abs(S.Sim.GetWaterBudget().ResidualM3) < 1.e-8);
		Port.Last.X = 2;
		TestFalse(TEXT("矩形越界不改变当前边界"), S.Sim.SetWaterBoundaries(S.Field, S.Config.Boundaries));
		TestTrue(TEXT("移除边界不会丢失库存"), S.Sim.SetWaterBoundaries(S.Field, {}) && S.Sim.GetWaterDepth(0) == 2.f);
		S.Sim.SetWaterDepth(0, 4.f);
		TestTrue(TEXT("外部显式加水单独入账"), FMath::IsNearlyEqual(S.Sim.GetWaterBudget().ExternalM3, .02, 1.e-8));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRest, "WarSim.M2.Environment.WaterCycle.Rest", Flags)
	bool FRest::RunTest(const FString&)
	{
		FScene S(3, 1);
		S.Sim.SetWaterDepth(0, 100.f);
		S.Sim.SetWaterDamRect(S.Field, FVector2f(100.f, 0.f), FVector2f(200.f, 100.f), true);
		if (!S.Start()) { return false; }
		S.Step();
		const uint64 Initial = S.Hash();
		S.Step();
		TestTrue(TEXT("平衡库区休眠，无气象时收支和指纹保持不变"), S.Sim.IsWaterSleeping() && S.Hash() == Initial);
		S.Sim.SetWaterDamRect(S.Field, FVector2f(100.f, 0.f), FVector2f(200.f, 100.f), false);
		S.Step();
		TestTrue(TEXT("决堤后立即恢复漫灌"), !S.Sim.IsWaterSleeping() && S.Sim.GetWaterDepth(2) > 0.f
			&& FMath::Abs(S.Sim.GetWaterBudget().ResidualM3) < 1.e-6);
		FScene Stable(2, 1);
		Stable.Sim.SetWaterDepth(0, 30.f);
		Stable.Sim.SetWaterDepth(1, 30.f);
		if (!Stable.Start()) { return false; }
		Stable.Step();
		Stable.Field.Cells[1].BaseHeight = -10.f;
		Stable.Step();
		TestTrue(TEXT("裸地形修改也能唤醒相邻水格"), Stable.Sim.GetWaterDepth(1) > 30.f);
		auto Depth = Stable.Sim.GetWaterDepthCellsMutable();
		Depth[0] = 50.f;
		Stable.Step();
		TestTrue(TEXT("可写视图改水计入外部来源"), Stable.Sim.GetWaterBudget().ExternalM3 > 0.0);
		Stable.Sim.ReserveBuffers(2);
		TestTrue(TEXT("新战局不继承旧水情"), Stable.Sim.GetSoilMm().IsEmpty() && !Stable.Sim.GetWaterCycleConfig().bEnabled
			&& Stable.Sim.GetWaterDepth(0) == 0.f && Stable.Hash() == FWSFChecksum().Finalize());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoil, "WarSim.M2.Environment.WaterCycle.Soil", Flags)
	bool FSoil::RunTest(const FString&)
	{
		FScene S(2, 1);
		S.Field.Cells[0].BaseHeight = 2600.f;
		S.Field.Cells[1].TerrainPaletteIndex = 1;
		S.Config.InfiltrationScales = {1.f, 0.f};
		S.Config.Weather.RainMmPerHour = 8.f;
		S.Config.Weather.TimeScale = 18000.f;
		S.Config.Weather.bUseBattleWeather = true;
		S.Config.RetentionMm = 12.f;
		S.Config.SoilCapacityMm = 10.f;
		S.Config.MudThreshold = .75f;
		S.Config.DrainageMmPerHour = 0.f;
		if (!S.Start()) { return false; }
		S.Step();
		TestTrue(TEXT("晴天无潜在雨强泄漏"), S.Sim.GetWaterBudget().RainM3 == 0.);
		S.Air.AmbientWetness = 1.f;
		const auto Changed = S.Sim.Step5Hz(S.Field, S.Air, {}, S.Random);
		TestTrue(TEXT("土壤和截留变化需同步表现"), Changed.bVisualChanged);
		TestTrue(TEXT("高地吸水成泥，低处铺装只截留且不触发旧海拔判定"), S.Sim.IsMuddy(0) && !S.Sim.IsMuddy(1)
			&& S.Sim.GetMuddyCellCount() == 1 && S.Sim.GetRetainedMm()[1] == 8.f
			&& !S.Sim.GetCellElement(1).HasActiveElement() && S.Sim.GetCellHazardCosts()[0] == S.Config.MudCost);
		S.Air.AmbientWetness = 0.f;
		FWSFCellElementState Fire;
		Fire.ElementIndex = uint8(EWSFBuiltinElementType::Fire);
		Fire.RemainingTicks = 10;
		S.Sim.SetCellElement(0, Fire);
		S.Step();
		TestTrue(TEXT("雨停后湿土仍使火焰加速熄灭，危险代价不叠计"), S.Sim.GetCellElement(0).RemainingTicks == 7
			&& S.Sim.GetCellHazardCosts()[0] == S.Sim.ActiveElementPathHazardPenalty);
		FWSFWaterWeather Sunny;
		Sunny.EvaporationMmPerHour = 10.f;
		if (!S.Sim.SetWaterWeather(Sunny) || !S.Period(3600.f)) { return false; }
		TestFalse(TEXT("土层干燥后恢复通行"), S.Sim.IsMuddy(0));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSoilFireSpread, "WarSim.M2.Environment.WaterCycle.SoilFireSpread", Flags)
	bool FSoilFireSpread::RunTest(const FString&)
	{
		// 每组三格依次是干燥火源、有燃料的目标和隔离带。目标湿度低于全饱和，
		// 保证两次重放都对每个目标消耗一个随机数，避免把随机流错位当作湿度影响。
		constexpr int32 Groups = 256;
		FScene Dry(Groups * 3, 1), Wet(Groups * 3, 1);
		TArray<FWSFCellGroundCover> Cover;
		Cover.SetNum(Groups * 3);
		for (int32 Target = 1; Target < Cover.Num(); Target += 3)
		{
			Cover[Target].FuelTicks = 50;
			Dry.Field.Cells[Target].TerrainPaletteIndex = Wet.Field.Cells[Target].TerrainPaletteIndex = 1;
		}
		Wet.Config.InitialSaturation = .75f;
		FWSFDeterministicRng Replay = Dry.Random;
		for (FScene* S : { &Dry, &Wet })
		{
			S->Air.WindStrength = 0.f;
			S->Air.AmbientWetness = 0.f;
			S->Config.DrainageMmPerHour = 0.f;
			S->Config.InfiltrationScales = { 0.f, 1.f };
			if (!S->Start() || !S->Sim.SetGroundCover(Cover)) { return false; }
			FWSFCellElementState Fire;
			Fire.ElementIndex = uint8(EWSFBuiltinElementType::Fire);
			Fire.RemainingTicks = 20;
			for (int32 Source = 0; Source < Cover.Num(); Source += 3) { S->Sim.SetCellElement(Source, Fire); }
			S->Step();
		}
		int32 DryCount = 0, WetCount = 0;
		for (int32 Target = 1; Target < Cover.Num(); Target += 3)
		{
			const float Draw = Replay.NextFloat01();
			const bool bDryFire = Dry.Sim.GetCellElement(Target).ElementIndex == uint8(EWSFBuiltinElementType::Fire);
			const bool bWetFire = Wet.Sim.GetCellElement(Target).ElementIndex == uint8(EWSFBuiltinElementType::Fire);
			if (bDryFire != (Draw < .17f) || bWetFire != (Draw < .17f * .25f))
			{
				AddError(FString::Printf(TEXT("第 %d 格蔓延与同序概率判定不一致"), Target));
				return false;
			}
			DryCount += bDryFire;
			WetCount += bWetFire;
		}
		TestTrue(TEXT("晴天相同风向和燃料下，只有目标土壤湿润度不同"),
			Wet.Sim.GetSoilSaturation(0) == 0.f && Wet.Sim.GetSoilSaturation(1) == .75f
			&& Dry.Sim.GetSoilSaturation(1) == 0.f && Wet.Sim.GetWaterBudget().SurfaceM3 == 0.0);
		AddInfo(FString::Printf(TEXT("同序火源 %d 组，干土引燃 %d 格，75%% 饱和土壤引燃 %d 格"), Groups, DryCount, WetCount));
		TestTrue(TEXT("同一随机序列下湿土减少蔓延，并保留小概率引燃"),
			DryCount > WetCount && WetCount > 0 && Wet.Random.State == Replay.State && Dry.Random.State == Replay.State);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPersistence, "WarSim.M2.Environment.WaterCycle.Snapshot", Flags)
	bool FPersistence::RunTest(const FString&)
	{
		FScene A(5, 2), B(5, 2);
		A.Config.Weather.RainMmPerHour = 45.f;
		A.Sim.SetWaterDepth(0, 30.f);
		A.Air.AmbientColdness = 1.f;
		A.Sim.HydrologyConfig.FloodSubSteps = 0;
		if (!A.Start()) { return false; }
		A.Step();
		FWSFWaterState State, Reloaded;
		if (!A.Sim.CaptureWaterState(State)) { return false; }
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FWSFWaterState::StaticStruct()->SerializeItem(Writer, &State, nullptr);
		FMemoryReader Reader(Bytes);
		FWSFWaterState::StaticStruct()->SerializeItem(Reader, &Reloaded, nullptr);
		if (!TestTrue(TEXT("逐层存读并校验尺寸与收支"), !Reader.IsError() && Reloaded.Validate(A.Error)
			&& B.Sim.RestoreWaterState(B.Field, Reloaded, B.Error))) { return false; }
		TestTrue(TEXT("恢复冰面和原始指纹"), B.Sim.GetCellElement(0).bFrozenSurface && A.Hash() == B.Hash());
		A.Air.AmbientColdness = 0.f;
		A.Sim.HydrologyConfig.FloodSubSteps = 4;
		for (int32 I = 0; I < 20; ++I) { A.Step(); B.Step(); }
		TestTrue(TEXT("恢复后的演算逐步一致"), A.Hash() == B.Hash());
		Reloaded.DepthCm[0] += 1.f;
		const uint64 Before = B.Hash();
		TestTrue(TEXT("拒绝水量损坏，不能覆盖已有状态"), !B.Sim.RestoreWaterState(B.Field, Reloaded, B.Error) && B.Hash() == Before);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

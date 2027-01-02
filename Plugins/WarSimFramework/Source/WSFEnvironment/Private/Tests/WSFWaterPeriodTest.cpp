// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFFloatDeterminism.h"
#include "Hydrology/WSFMapWaterWork.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterPeriodTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	static uint64 Fingerprint(const FWSFEnvironmentSimulator& Sim)
	{
		FWSFChecksum Sum;
		Sim.AppendWaterCycleChecksum(Sum);
		// 加入非存档派生量，防止前后台水量相同却只有一边重新计算导航或湿地。
		Sum.AddUInt64(Sim.GetHazardCostRevision());
		Sum.AddUInt64(Sim.GetWaterLandRevision());
		Sum.AddBool(Sim.IsWaterSleeping());
		for (const float Cost : Sim.GetCellHazardCosts()) { Sum.AddFloat(Cost); }
		for (const uint8 Bits : Sim.GetWaterLandChanges()) { Sum.AddUInt8(Bits); }
		return Sum.Finalize();
	}

	/** 串行同步与并行分阶段解同一个气象小时。提交前后均比较，不能由下一帧的补拷贝掩盖错误。 */
	struct FPair
	{
		FWSFBattleField25D Field;
		FWSFBattleEnvironmentState Air;
		FWSFWaterCycleConfig Config;
		FWSFEnvironmentSimulator Serial, Published;
		FWSFMapWaterWork Work;
		FWSFDeterministicRng Rng{5497};
		FString Error;

		FPair(int32 Width, int32 Height)
		{
			Field.Initialize(Width, Height, 100.f);
			Published.ReserveBuffers(Field.GetNumCells());
			Published.HydrologyConfig.FloodSubSteps = 0;
			Config.bEnabled = true;
			Config.InitialSaturation = 0.f;
			Config.DrainageMmPerHour = 0.f;
			Config.Weather.TimeScale = 18000.f;
		}

		bool Start()
		{
			if (!Published.ConfigureWaterCycle(Field, Config, Error)) { return false; }
			Serial = Published;
			Serial.SetWaterParallelOverride(false);
			Published.SetWaterParallelOverride(true);
			return true;
		}

		bool Tick(bool bVisual, bool bTopology)
		{
			if (!FWSFMapWaterWork::Supports(Published)) { return false; }
			const uint64 Before = Fingerprint(Serial);
			Work.AcquireScratch(Published);
			while (Work.GetStage() != FWSFMapWaterWork::EStage::Ready) { Work.Advance(Published, Field, Air); }
			const auto A = Serial.Step5Hz(Field, Air, {}, Rng);
			const uint64 After = Fingerprint(Serial);
			const bool bMatched = Before == Fingerprint(Published) && After == Fingerprint(Work.GetPendingEnvironment());
			const auto B = Work.Publish(Published);
			return bMatched && After == Fingerprint(Published) && A.bVisualChanged == bVisual
				&& A.bTopologyChanged == bTopology && A.bVisualChanged == B.bVisualChanged
				&& A.bTopologyChanged == B.bTopologyChanged;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRootBlocks, "WarSim.M2.Environment.WaterCycle.Period.RootBlocks", Flags)
	bool FRootBlocks::RunTest(const FString&)
	{
		// 193 列的第一处行尾只占块首一格，下一行 0..62 列落在同一块。末块同样只有一格。
		FPair P(193, 97);
		auto& C = P.Config;
		C.SoilCapacityMm = 16.f;
		C.InitialSaturation = .5f;
		C.InfiltrationScales = {1.f, 0.f};
		C.Weather.EvaporationMmPerHour = 4.f;
		C.Supply.Aquifers.AddDefaulted();
		auto Plot = [&](FIntPoint First, FIntPoint Last, float Demand)
		{
			auto& Use = C.Supply.Uses.AddDefaulted_GetRef();
			Use.bIrrigate = true;
			Use.First = First;
			Use.Last = Last;
			Use.TranspirationMmPerHour = Demand;
		};
		Plot({0, 1}, {4, 3}, 1.f);
		Plot({62, 1}, {64, 2}, 7.f);
		Plot({188, 0}, {192, 2}, 2.f);
		Plot({192, 96}, {192, 96}, 3.f);
		// 第二块田有一个不可入渗格。超出每小时四毫米的部分不能重复算进根系需求。
		const int32 Stone = P.Field.GetCellIndex(63, 1);
		P.Field.Cells[Stone].TerrainPaletteIndex = 1;
		if (!P.Start()) { AddError(P.Error); return false; }
		const int32 N = P.Field.GetNumCells();
		const double Demand[] = { .015, .020, .030, .003 };
		for (int32 Hour = 1; Hour <= 3; ++Hour)
		{
			if (!TestTrue(TEXT("不对齐地块、跨行段和单格尾块与串行逐时同轨"), P.Tick(Hour <= 2, false))) { return false; }
			const auto& Stats = P.Published.GetWaterWorkStats();
			TestTrue(TEXT("启用并行，远离根区的普通陆地仍能按同值段积分"),
				Stats.WeatherJobs > 1 && Stats.WeatherCells == N && Stats.WeatherRuns < N / 4);
			const auto& Uses = P.Published.GetWaterSupply().Uses;
			if (Uses.Num() != UE_ARRAY_COUNT(Demand)) { return false; }
			const int32 WetHours = FMath::Min(2, Hour);
			for (int32 I = 0; I < Uses.Num(); ++I)
			{
				TestTrue(TEXT("枯竭后仍登记潜在需水，只在前两段有水可用"),
					FMath::IsNearlyEqual(Uses[I].PotentialTranspirationM3, Demand[I] * Hour, 1.e-10)
					&& FMath::IsNearlyEqual(Uses[I].TranspirationM3, Demand[I] * WetHours, 1.e-10));
			}
			const auto& B = P.Published.GetWaterBudget();
			TestTrue(TEXT("明水蒸发和根系蒸腾共用同一份潜在需求，土壤与收支守恒"),
				FMath::IsNearlyEqual(B.EvaporationM3 + B.TranspirationM3, (N - 1) * .004 * WetHours, 1.e-8)
				&& FMath::Abs(B.ResidualM3) < 1.e-8);
			const auto Soil = P.Published.GetSoilMm();
			for (int32 I = 0; I < N; ++I)
			{
				if (Soil[I] != (I == Stone ? 0.f : 8.f - 4.f * WetHours))
				{
					AddError(FString::Printf(TEXT("第 %d 小时第 %d 格土壤水不符"), Hour, I));
					return false;
				}
			}
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRestingIce, "WarSim.M2.Environment.WaterCycle.Period.RestingIce", Flags)
	bool FRestingIce::RunTest(const FString&)
	{
		// 首尾各一池静水，中间全干。分别覆盖薄冰、封冻、继续增厚、局部破冰、消融和退干。
		FPair P(129, 5);
		const int32 Last = P.Field.GetNumCells() - 1;
		P.Published.SetWaterDepth(0, 50.f);
		P.Published.SetWaterDepth(Last, 50.f);
		P.Config.Season.IceGrowthCmPerDegreeHour = P.Config.Season.IceMeltCmPerDegreeHour = 1.f;
		P.Config.Season.FreezeThicknessCm = 3.f;
		P.Config.Weather.TemperatureC = -1.f;
		if (!P.Start()) { AddError(P.Error); return false; }
		if (!TestTrue(TEXT("未启用季节时沿用原静水逻辑"), P.Tick(false, false))) { return false; }
		FWSFBattleField25D Wrong;
		Wrong.Initialize(5, 129, 100.f);
		TestFalse(TEXT("总格数相同但行列不匹配时不能在旧水情上启用冰层"), P.Published.EnableWaterSeason(Wrong, P.Error));
		for (auto* Sim : { &P.Serial, &P.Published })
		{
			if (!Sim->EnableWaterSeason(P.Field, P.Error)) { AddError(P.Error); return false; }
		}
		auto Ice = [&](double First, double Tail)
		{
			const auto& Cm = P.Published.GetWaterSeason().IceCm;
			return Cm.Num() == P.Field.GetNumCells() && Cm[0] == First && Cm[Last] == Tail
				&& bool(P.Published.GetCellElement(0).bFrozenSurface) == (First >= 3.)
				&& bool(P.Published.GetCellElement(Last).bFrozenSurface) == (Tail >= 3.);
		};
		for (int32 Hour = 1; Hour <= 5; ++Hour)
		{
			if (!TestTrue(TEXT("每次增厚都触发表现，只跨一次封冻阈值"),
				P.Tick(true, Hour == 3) && Ice(Hour, Hour))) { return false; }
			if (Hour == 2 || Hour == 5)
			{
				TestTrue(TEXT("静水跳过漫灌后仍逐步镜像冰厚"), !P.Published.GetWaterWorkStats().bSurfaceResolved);
			}
		}
		// 外部破冰必须先撤销工作区。只刷新通行代价即可回到分阶段路径，不能遗留光源脏位。
		const uint64 BeforeCancel = P.Work.GetBufferBytes();
		P.Work.Invalidate();
		TestTrue(TEXT("作废预测即归还冰厚工作层"),
			P.Work.GetBufferBytes() + P.Field.GetNumCells() * sizeof(double) <= BeforeCancel);
		for (auto* Sim : { &P.Serial, &P.Published })
		{
			TArray<FIntPoint> Broken;
			if (!TestTrue(TEXT("破冰只作用于首池"), Sim->ShatterFrozenIceCircle(P.Field,
				P.Field.CellToWorldCenter(0, 0), 20.f, 40.f, Broken) && Broken.Num() == 1)) { return false; }
			Sim->RefreshHazardCosts(P.Field);
			TestTrue(TEXT("纯破冰无需重新扫描光源"), FWSFMapWaterWork::Supports(*Sim));
		}
		if (!TestTrue(TEXT("首池从零重新长冰，尾池继续增厚"),
			Ice(0., 5.) && P.Tick(true, false) && Ice(1., 6.) && P.Tick(true, false) && Ice(2., 7.))) { return false; }
		auto Temperature = [&](float Celsius)
		{
			auto Weather = P.Config.Weather;
			Weather.TemperatureC = Celsius;
			return P.Serial.SetWaterWeather(Weather) && P.Published.SetWaterWeather(Weather);
		};
		if (!Temperature(1.f)) { return false; }
		for (int32 Hour = 1; Hour <= 7; ++Hour)
		{
			if (!TestTrue(TEXT("最后一层薄冰融尽仍刷新，只有退出阻流时改变拓扑"),
				P.Tick(true, Hour == 5) && Ice(FMath::Max(0, 2 - Hour), 7 - Hour))) { return false; }
		}
		if (!TestTrue(TEXT("无变化不重复刷新，降温后再次出现薄冰"),
			P.Tick(false, false) && Temperature(-1.f) && P.Tick(true, false) && Ice(1., 1.))) { return false; }
		FWSFWaterBoundary Outlet;
		Outlet.bOutlet = true;
		Outlet.FlowM3PerSecond = 10.f;
		for (auto* Sim : { &P.Serial, &P.Published })
		{
			if (!Sim->SetWaterBoundaries(P.Field, {Outlet})) { return false; }
		}
		TestTrue(TEXT("薄冰随明水退干，下一步不能从旧镜像恢复，尾池独立封冻"),
			P.Tick(true, true) && Ice(0., 2.) && P.Published.GetWaterDepth(0) == 0.f
			&& P.Tick(true, true) && Ice(0., 3.) && P.Tick(true, false) && Ice(0., 4.)
			&& P.Published.GetWaterBudget().OutflowM3 == .5 && P.Published.GetWaterBudget().SurfaceM3 == .5);
		return !HasAnyErrors();
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

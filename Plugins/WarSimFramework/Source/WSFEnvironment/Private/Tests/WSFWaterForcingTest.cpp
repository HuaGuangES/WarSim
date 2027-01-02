// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFEnvironmentSimulator.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Hydrology/WSFMapWaterWork.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterForcingTests
{
	/** 直接比较每一位，覆盖浮点余量、累计账本和可见泥地，不能只看总储水量或舍入后的面板值。 */
	static bool Matches(const FWSFEnvironmentSimulator& A, const FWSFEnvironmentSimulator& B)
	{
		FWSFWaterState X, Y;
		if (!A.CaptureWaterState(X) || !B.CaptureWaterState(Y)) { return false; }
		auto SameBytes = [](const auto& L, const auto& R)
		{
			return L.Num() == R.Num() && (L.IsEmpty()
				|| FMemory::Memcmp(L.GetData(), R.GetData(), SIZE_T(L.Num()) * sizeof(L[0])) == 0);
		};
		FWSFChecksum HashA, HashB;
		A.AppendWaterCycleChecksum(HashA);
		B.AppendWaterCycleChecksum(HashB);
		return SameBytes(X.DepthCm, Y.DepthCm) && SameBytes(X.SoilMm, Y.SoilMm)
			&& SameBytes(X.RetainedMm, Y.RetainedMm) && SameBytes(X.RemainderMm, Y.RemainderMm)
			&& SameBytes(X.Muddy, Y.Muddy) && SameBytes(X.Riverbed, Y.Riverbed) && SameBytes(X.Frozen, Y.Frozen)
			&& FMemory::Memcmp(&X.Budget, &Y.Budget, sizeof(X.Budget)) == 0
			&& SameBytes(A.GetCellHazardCosts(), B.GetCellHazardCosts())
			&& A.GetMuddyCellCount() == B.GetMuddyCellCount() && A.MayHaveSmoke() == B.MayHaveSmoke()
			&& A.GetHazardCostRevision() == B.GetHazardCostRevision() && A.IsWaterSleeping() == B.IsWaterSleeping()
			&& HashA.Finalize() == HashB.Finalize();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMixedRuns, "WarSim.M2.Environment.WaterCycle.MixedRuns",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
	bool FMixedRuns::RunTest(const FString&)
	{
		// 不整除 64 的行宽和尾块。首块同质，次块含短路段与单格地表，其余含交替地表和跨行段。
		FWSFBattleField25D Field;
		Field.Initialize(193, 7, 200.f);
		for (int32 I = 64; I < Field.GetNumCells(); ++I)
		{
			Field.Cells[I].TerrainPaletteIndex = I < 128 ? uint8(I == 65 ? 2 : I >= 90 ? 1 : 0)
				: uint8((I / (I < 256 ? 1 : 11)) % 5);
		}
		FWSFWaterCycleConfig Config;
		Config.bEnabled = true;
		Config.InitialSaturation = .34f;
		Config.MudThreshold = .82f;
		Config.InfiltrationMmPerHour = 30.f;
		Config.InfiltrationScales = { 1.2f, .96f, 1.35f, 0.f };
		Config.RetentionMm = 32.f;
		Config.Weather.RainMmPerHour = 30.f;
		Config.Weather.TimeScale = 600.f;
		FWSFEnvironmentSimulator Local, Scalar;
		FString Error;
		const int32 Pond = Field.GetCellIndex(170, 5);
		Field.Cells[Pond].BaseHeight = -60.f;
		for (auto* Sim : { &Local, &Scalar })
		{
			Sim->ReserveBuffers(Field.GetNumCells());
			Sim->SetWaterDepth(Pond, 60.f);
			if (!Sim->ConfigureWaterCycle(Field, Config, Error)) { AddError(Error); return false; }
		}
		// 调用方持有整层可写元素视图时必须走逐格保守分支。两组使用相同的实际地表和水文配置。
		auto External = Scalar.GetElementCellsMutable();
		FWSFDeterministicRng RngA{245}, RngB{245};
		FWSFBattleEnvironmentState Air;
		for (int32 Step = 0; Step < 104; ++Step)
		{
			if (Step == 7)
			{
				// 改回相同地表后，两段已有不同的湿润历史，不能共享首格的结果。
				for (int32 I = 256; I < 320; ++I) { Field.Cells[I].TerrainPaletteIndex = 0; }
			}
			if (Step == 30 || Step == 50 || Step == 90)
			{
				FWSFWaterWeather Weather;
				if (Step == 50) { Weather.EvaporationMmPerHour = .4f; Weather.TimeScale = 16200.f; }
				if (!Local.SetWaterWeather(Weather) || !Scalar.SetWaterWeather(Weather)) { return false; }
			}
			if (Step == 4 || Step == 35)
			{
				FWSFCellElementState Gate;
				Gate.bWaterDamBarrier = Step == 4;
				Gate.SmokeOverlayTicks = Step == 4 ? 3 : 0;
				Local.SetCellElement(351, Gate);
				External[351] = Gate;
			}
			if (Step == 36 || Step == 45)
			{
				// 淹没泥地后退水。折返时暴露的泥地数与通行代价必须同步恢复。
				for (auto* Sim : { &Local, &Scalar }) { Sim->SetWaterDepth(42, Step == 36 ? 29.f : 0.f); }
			}
			// 最后分别覆盖每格都换地表的极端混合地面，以及所有块都有明水的情形。
			if (Step == 96 || Step == 100)
			{
				if (!Local.SetWaterWeather(Config.Weather) || !Scalar.SetWaterWeather(Config.Weather)) { return false; }
				for (int32 I = 0; I < Field.GetNumCells(); ++I)
				{
					Field.Cells[I].TerrainPaletteIndex = uint8(I % 5);
					const float Depth = Step == 96 ? 0.f : 100.f + (I % 11) * .125f;
					Local.SetWaterDepth(I, Depth);
					Scalar.SetWaterDepth(I, Depth);
				}
			}
			Air.AmbientColdness = (Step >= 37 && Step < 40) || Step == 102 ? 1.f : 0.f;
			const auto A = Local.Step5Hz(Field, Air, {}, RngA);
			const auto B = Scalar.Step5Hz(Field, Air, {}, RngB);
			if (A.bVisualChanged != B.bVisualChanged || A.bTopologyChanged != B.bTopologyChanged
				|| RngA.State != RngB.State || !Matches(Local, Scalar))
			{
				AddError(FString::Printf(TEXT("第 %d 刻分段积分与逐格对照不一致"), Step + 1));
				return false;
			}
			if (Step == 29)
			{
				TestTrue(TEXT("同质整块和混合段部分成泥，慢渗段仍有截留水"),
					Local.IsMuddy(0) && Local.IsMuddy(65) && !Local.IsMuddy(90) && Local.GetRetainedMm()[90] > 1.f);
			}
		}
		// 宏观时间仍沿用同一保序积分，使用非整小时核对不能整除的双精度累计量。
		for (auto* Sim : { &Local, &Scalar })
		{
			if (!Sim->SetWaterWeather(Config.Weather) || !Sim->AdvanceWaterPeriod(Field, Air, 73.f, Error))
			{
				AddError(Error);
				return false;
			}
		}
		return TestTrue(TEXT("战略片段结束后所有水层与累计账本逐位相同"), Matches(Local, Scalar));
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWorkBuffersTest, "WarSim.M2.Environment.WaterCycle.WorkBuffers",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
	bool FWorkBuffersTest::RunTest(const FString&)
	{
		// 线性末块仅剩一格。首块为不透水地面，末块可入渗，中间有一格低洼存水供冻融与休眠检查。
		FWSFBattleField25D Field;
		Field.Initialize(257, 257, 200.f);
		const int32 N = Field.GetNumCells();
		constexpr int32 BlockSize = FWSFEnvironmentSimulator::WaterLandBlockSize;
		for (int32 I = 0; I < BlockSize; ++I) { Field.Cells[I].TerrainPaletteIndex = 1; }
		const int32 Pond = Field.GetCellIndex(128, 128);
		Field.Cells[Pond].BaseHeight = -100.f;
		FWSFWaterCycleConfig Config;
		Config.bEnabled = true;
		Config.InfiltrationScales = { 1.f, 0.f };
		Config.Weather.RainMmPerHour = 6.f;
		Config.Weather.TimeScale = 1800.f;
		FWSFEnvironmentSimulator Published;
		Published.EnsureSized(N);
		Published.SetWaterDepth(Pond, 30.f);
		FString Error;
		if (!Published.ConfigureWaterCycle(Field, Config, Error)) { AddError(Error); return false; }
		FWSFWaterCheckpoint Initial;
		if (!Published.CaptureWaterCheckpoint(Field, Initial, Error)) { AddError(Error); return false; }
		FWSFEnvironmentSimulator Serial = Published;
		Serial.SetWaterParallelOverride(TOptional<bool>(false));
		Published.SetWaterParallelOverride(TOptional<bool>(true));
		FWSFMapWaterWork Work;
		FWSFBattleEnvironmentState Climate;
		FWSFDeterministicRng Random{91};
		auto SameDelta = [&]()
		{
			const auto& A = Published.HydrologySolver.GetScratchWaterDeltaBuffer();
			const auto& B = Serial.HydrologySolver.GetScratchWaterDeltaBuffer();
			return A.Num() == B.Num() && (A.IsEmpty() || FMemory::Memcmp(A.GetData(), B.GetData(), SIZE_T(A.Num()) * sizeof(float)) == 0);
		};
		auto Prepare = [&]()
		{
			Work.AcquireScratch(Published);
			while (Work.GetStage() != FWSFMapWaterWork::EStage::Ready) { Work.Advance(Published, Field, Climate); }
		};
		const uint64 Baseline = Published.GetWaterLandRevision();
		for (int32 Step = 0; Step < 14; ++Step)
		{
			if (Step == 1)
			{
				Published.SetWaterWeather({});
				Serial.SetWaterWeather({});
			}
			if (Step == 2)
			{
				const uint64 Previous = Work.GetBufferBytes();
				Work.AcquireScratch(Published);
				TestTrue(TEXT("单份通量在两侧移交，无双份常驻"), Work.GetLedgerBytes() > 0
					&& Work.GetBufferBytes() == Previous + Work.GetLedgerBytes());
			}
			if (Step == 7) { Field.Cells[Pond].BaseHeight = 0.f; }
			Climate.AmbientColdness = Step == 4 || Step == 5 ? 1.f : 0.f;
			Published.HydrologyConfig.FloodSubSteps = Serial.HydrologyConfig.FloodSubSteps = Step == 8 || Step == 9 ? 0 : 4;
			if (Step == 11)
			{
				// 恢复时不允许沿用旧增量。此后第一步即使又变化，也与旧修订不相邻。
				const uint64 Previous = Published.GetWaterLandRevision();
				Work.Invalidate();
				Field.Cells[Pond].BaseHeight = -100.f;
				if (!Published.RestoreWaterCheckpoint(Field, Initial, Error) || !Serial.RestoreWaterCheckpoint(Field, Initial, Error))
				{
					AddError(Error);
					return false;
				}
				TestTrue(TEXT("回退使旧修订和脏位失效"), Published.GetWaterLandRevision() > Previous + 1
					&& Published.GetWaterLandChanges().IsEmpty());
			}
			if (!TestTrue(TEXT("输入允许分帧"), FWSFMapWaterWork::Supports(Published))) { return false; }
			Prepare();
			if (!TestTrue(TEXT("发布前旧环境和公开差分不变"), Matches(Published, Serial) && SameDelta())) { return false; }
			if (Step == 4 || Step == 10 || Step == 12)
			{
				Work.Invalidate();
				Prepare();
				TestTrue(TEXT("撤销后完整重算"), Work.GetMirroredBytes() >= uint64(N) * sizeof(float) * 3);
			}
			const auto Result = Serial.Step5Hz(Field, Climate, {}, Random);
			TestTrue(TEXT("待显示的土层修订与串行一致"),
				Work.GetPendingEnvironment().GetWaterLandRevision() == Serial.GetWaterLandRevision());
			const auto Change = Work.Publish(Published);
			if (!TestTrue(*FString::Printf(TEXT("第%d步保留逐位存量、差分、冻融和通知"), Step),
				Matches(Published, Serial) && SameDelta() && Change.bVisualChanged == Result.bVisualChanged
				&& Change.bTopologyChanged == Result.bTopologyChanged)) { return false; }
			if (Step <= 3)
			{
				const auto Land = Published.GetWaterLandChanges();
				TestTrue(TEXT("仅末次截留及入渗改变湿色；静止步保留增量"), Published.GetWaterLandRevision() == Baseline + 1
					&& Land.Num() == FMath::DivideAndRoundUp(N, BlockSize)
					&& (Land[0] & FWSFEnvironmentSimulator::WaterTintMask) == 2
					&& (Land.Last() & FWSFEnvironmentSimulator::WaterTintMask) == 1);
			}
			if (Step == 3)
			{
				TestTrue(TEXT("连续休眠不复制全图差分与静止快照"), Published.IsWaterSleeping()
					&& Work.GetMirroredBytes() < uint64(N) && Work.GetSolverBytes() >= SIZE_T(N) * sizeof(float));
			}
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FParallelTest, "WarSim.M2.Environment.WaterCycle.Parallel",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)
	bool FParallelTest::RunTest(const FString&)
	{
		// 行宽不整除活动块，第二批回用第一批的空间且只剩一项。行带接缝处既有流入也有流出。
		FWSFBattleField25D Field;
		Field.Initialize(1029, 510, 163.5f);
		const int32 N = Field.GetNumCells();
		FWSFEnvironmentSimulator Serial, Parallel;
		Serial.SetWaterParallelOverride(TOptional<bool>(false));
		Parallel.SetWaterParallelOverride(TOptional<bool>(true));
		Serial.ReserveBuffers(N);
		Parallel.ReserveBuffers(N);
		for (int32 I = 0; I < N; ++I)
		{
			const int32 X = I % Field.GridWidth;
			const int32 Y = I / Field.GridWidth;
			Field.Cells[I].TerrainPaletteIndex = uint8((I / 49) % 4);
			Field.Cells[I].BaseHeight = float((I * 13) % 113) * .1875f;
			if (X >= 75 && X < 415 && Y >= 16 && Y < 237 && (Y < 111 || Y > 144))
			{
				const float Depth = 42.25f + float((I * 31) % 127) * .79f;
				Serial.SetWaterDepth(I, Depth);
				Parallel.SetWaterDepth(I, Depth);
			}
		}

		FWSFWaterCycleConfig Config;
		Config.bEnabled = true;
		Config.InfiltrationScales = { 1.2f, 0.f, .37f };
		Config.Weather.RainMmPerHour = 23.5f;
		Config.Weather.EvaporationMmPerHour = .63f;
		Config.Weather.TimeScale = 1180.f;
		Config.InitialSaturation = .794f;
		Config.RetentionMm = 7.f;
		FWSFWaterBoundary Inlet, Drain;
		Inlet.First = FIntPoint(80, 30);
		Inlet.Last = FIntPoint(83, 32);
		Inlet.FlowM3PerSecond = 12.7f;
		Drain.First = FIntPoint(81, 30);
		Drain.Last = FIntPoint(84, 33);
		Drain.bOutlet = Drain.bLimitLevel = true;
		Drain.WaterLevelCm = 57.4f;
		Drain.FlowM3PerSecond = 6.125f;
		Config.Boundaries = { Inlet, Drain };
		FString Error;
		for (auto* Sim : { &Serial, &Parallel })
		{
			Sim->GetCellElementMutable(639).bWaterDamBarrier = true;
			Sim->GetCellElementMutable(64).SmokeOverlayTicks = 3;
			auto& Fire = Sim->GetCellElementMutable(127);
			Fire.ElementIndex = uint8(EWSFBuiltinElementType::Fire);
			Fire.RemainingTicks = 5;
			if (!Sim->ConfigureWaterCycle(Field, Config, Error)) { AddError(Error); return false; }
		}

		FWSFDeterministicRng SerialRng{753}, ParallelRng{753};
		auto Identical = [&]()
		{
			const auto& A = Serial.HydrologySolver.GetScratchWaterDeltaBuffer();
			const auto& B = Parallel.HydrologySolver.GetScratchWaterDeltaBuffer();
			return SerialRng.State == ParallelRng.State && SerialRng.StreamInc == ParallelRng.StreamInc
				&& Matches(Serial, Parallel) && A.Num() == N && B.Num() == N
				&& FMemory::Memcmp(A.GetData(), B.GetData(), SIZE_T(N) * sizeof(float)) == 0
				&& FMemory::Memcmp(Serial.GetElementCells().GetData(), Parallel.GetElementCells().GetData(),
					SIZE_T(N) * sizeof(FWSFCellElementState)) == 0;
		};
		FWSFBattleEnvironmentState Air;
		for (int32 Step = 0; Step < 10; ++Step)
		{
			Air.AmbientColdness = Step == 2 ? 1.f : Step == 3 ? .3f : 0.f;
			for (auto* Sim : { &Serial, &Parallel })
			{
				Sim->HydrologyConfig.FloodSubSteps = Step == 1 ? 1 : Step == 3 ? 0 : Step == 4 ? 16 : 4;
				if (Step == 5) { Sim->SetWaterWeather(FWSFWaterWeather{}); }
				if (Step == 6)
				{
					Sim->GetCellElementMutable(639).bWaterDamBarrier = false;
					Sim->GetWaterDepthCellsMutable()[N - 1] = 123.125f;
				}
				if (Step == 7)
				{
					Sim->SetWaterWeather(Config.Weather);
					Sim->GetElementCellsMutable()[N - 2].bHydraulicWall = true;
				}
				if (Step == 8)
				{
					// 全图极端混水，验证所有窗口满载和局部差分切回全图的路径。
					auto Water = Sim->GetWaterDepthCellsMutable();
					for (int32 I = 0; I < N; ++I) { Water[I] = 73.f + (I % 41) * .75f; }
				}
			}
			const auto A = Serial.Step5Hz(Field, Air, {}, SerialRng);
			const auto B = Parallel.Step5Hz(Field, Air, {}, ParallelRng);
			if (A.bVisualChanged != B.bVisualChanged || A.bTopologyChanged != B.bTopologyChanged || !Identical())
			{
				AddError(FString::Printf(TEXT("第 %d 刻串并结果、差分或账本不一致"), Step + 1));
				return false;
			}
			const auto& Work = Parallel.GetWaterWorkStats();
			if (Step == 0)
			{
				const auto& Reference = Serial.GetWaterWorkStats();
				TestTrue(TEXT("串行对照没有分派任务"), Reference.WeatherJobs == 1 && Reference.FloodBands == 1 && Reference.HazardJobs == 1);
				TestTrue(TEXT("多窗口、同质段、局部行带和危险块均实际覆盖"),
					Work.WeatherJobs > 128 && Work.WeatherCells == N && Work.WeatherRuns < N
					&& Work.FloodBands > 1 && Work.FloodCells < N && Work.HazardJobs > 1);
			}
			TestEqual(TEXT("全局交换提示只在实际天气作用时为真"), Work.bGlobalExchange, Step != 5 && Step != 6);
		}
		for (auto* Sim : { &Serial, &Parallel })
		{
			if (!Sim->AdvanceWaterPeriod(Field, Air, 137.25f, Error)) { AddError(Error); return false; }
		}
		return TestTrue(TEXT("战略时段同样保持逐位一致"), Identical());
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Terrain/WSFMapWaterPipeline.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMapWaterPipelineTest, "WarSim.M2.Scenario.WaterPipeline",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFMapWaterPipelineTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(259, 257, 200.f);
	FWSFEnvironmentSimulator Direct;
	Direct.EnsureSized(Field.GetNumCells());
	for (int32 I = 0; I < Field.GetNumCells(); ++I)
	{
		Field.Cells[I].BaseHeight = float(I % 23) * .625f;
		if (I % Field.GridWidth == 77) { Direct.SetWaterDepth(I, 45.f); }
	}
	FWSFWaterCycleConfig Setup;
	Setup.bEnabled = true;
	Setup.InitialSaturation = .795f;
	FString Error;
	if (!Direct.ConfigureWaterCycle(Field, Setup, Error)) { AddError(Error); return false; }
	FWSFEnvironmentSimulator Published(Direct);
	Direct.SetWaterParallelOverride(TOptional<bool>(false));
	FWSFMapWaterPipeline Pipeline;
	FWSFBattleEnvironmentState Climate;
	FWSFDeterministicRng Random(1);
	auto Fingerprint = [](const FWSFEnvironmentSimulator& Env)
	{
		FWSFChecksum Sum;
		Env.AppendWaterCycleChecksum(Sum);
		return Sum.Finalize();
	};
	for (int32 Step = 0; Step < 32; ++Step)
	{
		FWSFWaterWeather Weather;
		Weather.RainMmPerHour = Step < 8 ? 30.f : 0.f;
		Weather.EvaporationMmPerHour = Step >= 18 && Step < 24 ? 1.2f : 0.f;
		Weather.TimeScale = 600.f;
		Climate.AmbientColdness = Step >= 11 && Step < 14 ? 1.f : 0.f;
		if (Step == 0 || Step == 8 || Step == 18 || Step == 24)
		{
			Pipeline.ChangeForcing();
			Published.SetWaterWeather(Weather);
			Direct.SetWaterWeather(Weather);
		}
		const uint64 Before = Fingerprint(Published);
		// 用 30/60/120 FPS 和第一批后立即到期模拟丢帧，不在用例中等待真实时间。
		const int32 Frames = Step % 4 == 3 ? 1 : 6 << (Step % 4);
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Pipeline.Prime(Published, Field, Climate, .2 * Frame / Frames);
			if (Frame == 0 && Step == 4)
			{
				Pipeline.Cancel();
				TestFalse(TEXT("换指令丢弃整步"), Pipeline.IsPending());
			}
		}
		if (!TestTrue(TEXT("预计算期间完整读取前一时刻"), Pipeline.IsPending() && Fingerprint(Published) == Before)) { return false; }
		FWSFEnvironmentStepResult Prepared;
		if (!TestTrue(TEXT("按期提交或同步收尾"), Pipeline.Commit(Published, Field, Climate.AmbientWetness, Prepared))) { return false; }
		const auto Result = Direct.Step5Hz(Field, Climate, {}, Random);
		if (!TestTrue(*FString::Printf(TEXT("第%d步水层、收支、冻融、泥泞、代价和通知一致"), Step),
			Fingerprint(Published) == Fingerprint(Direct) && Published.GetMuddyCellCount() == Direct.GetMuddyCellCount()
			&& Published.GetHazardCostRevision() == Direct.GetHazardCostRevision()
			&& Published.IsWaterSleeping() == Direct.IsWaterSleeping()
			&& FMemory::Memcmp(Published.GetCellHazardCosts().GetData(), Direct.GetCellHazardCosts().GetData(),
				Field.GetNumCells() * sizeof(float)) == 0
			&& Result.bVisualChanged == Prepared.bVisualChanged && Result.bTopologyChanged == Prepared.bTopologyChanged)) { return false; }
	}
	const uint64 Final = Fingerprint(Published);
	FWSFEnvironmentStepResult Result;
	Pipeline.Prime(Published, Field, Climate, .15);
	Field.Cells[1].BaseHeight += 1.f;
	TestFalse(TEXT("地床改写不可提交旧水情"), Pipeline.Commit(Published, Field, Climate.AmbientWetness, Result));
	Pipeline.Prime(Published, Field, Climate, .1);
	TestFalse(TEXT("瞬时气候变化不可提交错误预测"), Pipeline.Commit(Published, Field, Climate.AmbientWetness + 2.f, Result));
	// 即使旧版和新版内容相同，也不得跨越编译版本提交。只读地床由任务强持有，释放后应立即归还。
	FWSFMapWaterPipeline::FGroundVersion Frozen = MakeShared<FWSFBattleField25D>(Field);
	TWeakPtr<const FWSFBattleField25D> Borrowed = Frozen;
	Pipeline.Prime(Published, *Frozen, Climate, .15, Frozen);
	Frozen.Reset();
	TestTrue(TEXT("在途任务延长编译地床的生命周期"), Borrowed.IsValid() && Pipeline.IsPending());
	TestFalse(TEXT("同值新版本拒收旧结果"), Pipeline.Commit(Published, Field, Climate.AmbientWetness, Result));
	TestFalse(TEXT("旧编译版本已释放"), Borrowed.IsValid());
	Frozen = MakeShared<FWSFBattleField25D>(Field);
	Borrowed = Frozen;
	Pipeline.Prime(Published, *Frozen, Climate, .15, Frozen);
	Pipeline.Cancel();
	TestTrue(TEXT("临时停顿复用工作区"), Pipeline.HasStorage());
	Pipeline.Prime(Published, *Frozen, Climate, .06, Frozen);
	Frozen.Reset();
	Pipeline.Release();
	Pipeline.Release();
	TestTrue(TEXT("接管时等待在途任务并释放全部独占缓存，不发布半步"),
		!Pipeline.IsPending() && !Pipeline.HasStorage() && !Borrowed.IsValid() && Fingerprint(Published) == Final);
	Pipeline.Prime(Published, Field, Climate, .14);
	TestTrue(TEXT("归还控制后允许重新分配"), Pipeline.IsPending() && Pipeline.HasStorage());
	Pipeline.Cancel();
	Pipeline.Prime(Published, Field, Climate, .14);
	Pipeline.Cancel(true);
	Pipeline.Prime(Published, Field, Climate, .14);
	TestTrue(TEXT("可写访问保留同步路径，取消未发布任何改动"),
		!Pipeline.IsPending() && !Pipeline.HasStorage() && Fingerprint(Published) == Final);
	return !HasAnyErrors();
}

#endif

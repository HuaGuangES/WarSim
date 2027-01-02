// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Hydrology/WSFWaterWorks.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "WSFEnvironmentSimulator.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterWorksTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	struct FReach
	{
		FWSFBattleField25D Field;
		FWSFEnvironmentSimulator Sim;
		FWSFWaterCycleConfig Config;
		FWSFDeterministicRng Random{ 51 };
		FString Error;

		FReach(int32 Width, int32 Height)
		{
			Field.Initialize(Width, Height, 200.f, FVector2f(-400.f, -200.f));
			Sim.ReserveBuffers(Field.GetNumCells());
			Config.bEnabled = true;
			Config.SoilCapacityMm = Config.RetentionMm = 0.f;
			Sim.HydrologyConfig.FloodSubSteps = 1;
		}

		FWSFWaterWork& Add(EWSFWaterWorkKind Kind, FIntPoint A, FIntPoint B, FIntPoint D = FIntPoint(1, 0))
		{
			auto& Item = Config.Works.Items.AddDefaulted_GetRef();
			Item.Id = Config.Works.Items.Num();
			Item.Kind = Kind;
			Item.First = A;
			Item.Last = B;
			Item.Direction = D;
			return Item;
		}

		bool Start() { return Sim.ConfigureWaterCycle(Field, Config, Error); }
		void Step() { Sim.Step5Hz(Field, {}, {}, Random); }
		uint64 Hash() const
		{
			FWSFChecksum Sum;
			Sim.AppendWaterCycleChecksum(Sum);
			return Sum.Finalize();
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlacement, "WarSim.M2.Environment.WaterWorks.Placement", Flags)
	bool FPlacement::RunTest(const FString&)
	{
		FReach S(4, 3);
		FWSFChecksum Old;
		const uint64 Before = Old.Finalize();
		S.Config.Works.AppendChecksum(Old);
		TestTrue(TEXT("空设施不改历史指纹"), Before == Old.Finalize());
		S.Add(EWSFWaterWorkKind::Wall, {0, 0}, {0, 1});
		auto& Gate = S.Add(EWSFWaterWorkKind::Gate, {1, 1}, {1, 1}, {-1, 0});
		TestFalse(TEXT("反向铺设仍与原墙占用同一边"), S.Start());
		Gate.First = Gate.Last = FIntPoint(0, 2);
		TestFalse(TEXT("禁止向场地外排水"), S.Start());
		Gate.Direction = FIntPoint(1, -1);
		TestFalse(TEXT("禁止斜向跳过正交邻格"), S.Start());
		Gate.Direction = FIntPoint(1, 0);
		Gate.Id = 1;
		TestFalse(TEXT("编号重复"), S.Start());
		Gate.Id = 2;
		Gate.bBreached = true;
		TestFalse(TEXT("普通闸门不能处于决口状态"), S.Start());
		Gate.bBreached = false;
		Gate.CapacityM3PerSecond = -1.f;
		TestFalse(TEXT("负流量无效"), S.Start());
		Gate.CapacityM3PerSecond = 0.f;
		auto& Drain = S.Add(EWSFWaterWorkKind::Drain, {1, 0}, {1, 1});
		TestFalse(TEXT("排水沟必须沿通水方向连接"), S.Start());
		Drain.Direction = FIntPoint(0, 1);
		TestTrue(TEXT("闸门与墙分段，排水沟允许与墙共用格子"), S.Start());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrestAndDrain, "WarSim.M2.Environment.WaterWorks.CrestAndDrain", Flags)
	bool FCrestAndDrain::RunTest(const FString&)
	{
		FReach Wall(2, 1);
		Wall.Add(EWSFWaterWorkKind::Wall, {0, 0}, {0, 0}).CrestHeightCm = 100.f;
		Wall.Field.Cells[0].BaseHeight = 810.f;
		Wall.Field.Cells[1].BaseHeight = 830.f;
		Wall.Sim.SetWaterDepth(0, 120.f);
		if (!Wall.Start()) { return false; }
		Wall.Step();
		TestTrue(TEXT("水位齐墙顶时不越墙"), Wall.Sim.IsWaterSleeping() && Wall.Sim.GetWaterDepth(1) == 0.f);
		Wall.Sim.SetWaterDepth(0, 150.f);
		Wall.Step();
		TestTrue(TEXT("仅高于墙顶的 30 厘米水头可驱动漫溢"),
			FMath::IsNearlyEqual(Wall.Sim.GetWaterDepth(1), 5.4f, 1.e-5f)
			&& FMath::Abs(Wall.Sim.GetWaterBudget().ResidualM3) < 1.e-6);

		FReach Drain(3, 1);
		auto& Ditch = Drain.Add(EWSFWaterWorkKind::Drain, {0, 0}, {1, 0});
		Drain.Sim.SetWaterDepth(0, 100.f);
		if (!Drain.Start()) { return false; }
		Drain.Step();
		TestTrue(TEXT("沟内同水头的导水量加倍，一个子步只能向下一格传水"),
			FMath::IsNearlyEqual(Drain.Sim.GetWaterDepth(1), 36.f) && Drain.Sim.GetWaterDepth(2) == 0.f);
		Ditch.CapacityM3PerSecond = 1.f;
		Drain.Sim.SetWaterDepth(0, 0.f);
		Drain.Sim.SetWaterDepth(1, 0.f);
		Drain.Sim.SetWaterDepth(2, 100.f);
		if (!Drain.Start()) { return false; }
		Drain.Step();
		const auto& Budget = Drain.Sim.GetWaterBudget();
		TestTrue(TEXT("尾水倒灌仍按截面限流，沟水仅作内部转移"),
			Drain.Sim.GetWaterDepth(1) == 5.f && Drain.Sim.GetWaterDepth(2) == 95.f
			&& Budget.DrainageM3 == 0.0 && Budget.OutflowM3 == 0.0 && FMath::Abs(Budget.ResidualM3) < 1.e-7);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGate, "WarSim.M2.Environment.WaterWorks.Gate", Flags)
	bool FGate::RunTest(const FString&)
	{
		FReach S(2, 2);
		S.Add(EWSFWaterWorkKind::Gate, {0, 0}, {0, 1}).CapacityM3PerSecond = 1.f;
		S.Sim.HydrologyConfig.FloodSubSteps = 4;
		S.Sim.SetWaterDepth(0, 100.f);
		S.Sim.SetWaterDepth(2, 100.f);
		if (!S.Start()) { return false; }
		S.Step();
		const uint64 Closed = S.Hash();
		TestTrue(TEXT("关闸休眠，非法开度不改变状态"), S.Sim.IsWaterSleeping() && !S.Sim.SetGateOpening(1, 1.1f)
			&& !S.Sim.SetGateOpening(2, 1.f) && Closed == S.Hash());
		TestTrue(TEXT("半开立即改变指纹和唤醒状态"), S.Sim.SetGateOpening(1, .5f)
			&& !S.Sim.IsWaterSleeping() && S.Hash() != Closed);
		S.Step();
		// 1 立方米每秒乘 0.2 秒再乘半开，分到两个面积 4 平米的格子，各增水深 1.25 厘米。
		TestTrue(TEXT("多子步和多并联格均不能放大总额定流量"),
			S.Sim.GetWaterDepth(1) == 1.25f && S.Sim.GetWaterDepth(3) == 1.25f
			&& S.Sim.GetWaterDepth(0) == 98.75f && S.Sim.GetWaterDepth(2) == 98.75f);
		FWSFWaterState Half;
		const uint64 Saved = S.Hash();
		if (!S.Sim.CaptureWaterState(Half) || !S.Sim.SetGateOpening(1, 1.f)) { return false; }
		S.Step();
		TestTrue(TEXT("全开增加额定流量且执行副本不反写初值"),
			S.Sim.GetWaterDepth(1) == 3.75f && S.Config.Works.Items[0].Opening == 0.f);
		TArray<uint8> Bytes;
		FMemoryWriter Writer(Bytes);
		FWSFWaterState::StaticStruct()->SerializeItem(Writer, &Half, nullptr);
		FMemoryReader Reader(Bytes);
		FWSFWaterState Reloaded;
		FWSFWaterState::StaticStruct()->SerializeItem(Reader, &Reloaded, nullptr);
		if (!TestTrue(TEXT("读回水情同时恢复开度与库存"), !Reader.IsError() && Reloaded.Config.Works.Items.Num() == 1
			&& S.Sim.RestoreWaterState(S.Field, Reloaded, S.Error) && S.Hash() == Saved)) { return false; }
		Reloaded.Config.Works.Items[0].Opening = -1.f;
		TestTrue(TEXT("损坏快照不覆盖已有闸态"), !S.Sim.RestoreWaterState(S.Field, Reloaded, S.Error) && S.Hash() == Saved);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FOvertoppingGate, "WarSim.M2.Environment.WaterWorks.OvertoppingGate", Flags)
	bool FOvertoppingGate::RunTest(const FString&)
	{
		// 首组只有闸口。第二组另有一条落差 600 厘米的侧向出口，使两股水同时受源格库存限制。
		for (int32 Width : {2, 3})
		{
			const int32 Source = Width - 2;
			float Closed = 0.f;
			for (float Opening : {0.f, .5f, 1.f})
			{
				FReach S(Width, 1);
				S.Sim.HydrologyConfig.JacobiFlowRate = .4f;
				if (Width == 3) { S.Field.Cells[0].BaseHeight = -500.f; }
				auto& Gate = S.Add(EWSFWaterWorkKind::Gate, {Source, 0}, {Source, 0});
				Gate.CrestHeightCm = 60.f;
				Gate.Opening = Opening;
				Gate.CapacityM3PerSecond = .2f;
				S.Sim.SetWaterDepth(Source, 100.f);
				if (!S.Start()) { AddError(S.Error); return false; }
				S.Step();
				const float Depth = S.Sim.GetWaterDepth(Source + 1);
				if (Opening == 0.f)
				{
					Closed = Depth;
					// 仅漫顶时，单出口按 40 / 2 × 0.4，双出口按 100 × 0.4 × 40 / 640。
					TestTrue(TEXT("关闸后仍允许自然漫顶"), FMath::IsNearlyEqual(Closed, Width == 2 ? 8.f : 2.5f, 1.e-5f));
				}
				// 全开时本刻额外过水 0.2 × 0.2 立方米，对应 4 平方米下游格增加一厘米水深。
				TestTrue(TEXT("漫顶时开闸增量仍受开度和额定流量共同限制"),
					FMath::IsNearlyEqual(Depth - Closed, Opening, 1.e-5f)
					&& FMath::Abs(S.Sim.GetWaterBudget().ResidualM3) < 1.e-6);
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeteredFlow, "WarSim.M2.Environment.WaterWorks.MeteredFlow", Flags)
	bool FMeteredFlow::RunTest(const FString&)
	{
		// 水深 10000 厘米处的单精度步距为 1/1024 厘米。每刻四个子步，流量转成单步水深要乘 1.25。
		for (auto Kind : {EWSFWaterWorkKind::Gate, EWSFWaterWorkKind::Drain})
		{
			for (float Capacity : {.00032f, .0006f, .0012f})
			{
				FReach S(2, 1);
				auto& Work = S.Add(Kind, {0, 0}, {0, 0});
				Work.CrestHeightCm = 12000.f;
				Work.Opening = 1.f;
				Work.CapacityM3PerSecond = Capacity;
				S.Sim.HydrologyConfig.FloodSubSteps = 4;
				S.Sim.SetWaterDepth(0, 10000.f);
				if (!S.Start()) { AddError(S.Error); return false; }
				for (int32 Tick = 0; Tick < 10; ++Tick) { S.Step(); }
				// 每子步 0.0004 和 0.00075 厘米均不能扣除。0.0015 厘米只能扣一个刻度。
				const float Expected = Capacity < .001f ? 0.f : 40.f / 1024.f;
				TestTrue(TEXT("源格未扣水时不交付，限流量向下取整且两端守恒"),
					S.Sim.GetWaterDepth(0) == 10000.f - Expected && S.Sim.GetWaterDepth(1) == Expected
					&& FMath::Abs(S.Sim.GetWaterBudget().ResidualM3) < 1.e-8);
				TestTrue(TEXT("切换为一小时的战略步后按本步流量重新计算"),
					S.Sim.AdvanceWaterPeriod(S.Field, {}, 3600.f, S.Error) && S.Sim.GetWaterDepth(1) > Expected);
			}
		}
		FReach Tail(2, 1);
		Tail.Add(EWSFWaterWorkKind::Drain, {0, 0}, {0, 0}).CapacityM3PerSecond = .0006f;
		Tail.Sim.HydrologyConfig.FloodSubSteps = 4;
		Tail.Field.Cells[0].BaseHeight = 11000.f;
		Tail.Sim.SetWaterDepth(0, 10.f);
		Tail.Sim.SetWaterDepth(1, 10000.f);
		if (!Tail.Start()) { AddError(Tail.Error); return false; }
		Tail.Step();
		TestTrue(TEXT("下游深水格容纳不了一个刻度时不从上游扣水"),
			Tail.Sim.GetWaterDepth(0) == 10.f && Tail.Sim.GetWaterDepth(1) == 10000.f);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCrossBand, "WarSim.M2.Environment.WaterWorks.CrossBand", Flags)
	bool FCrossBand::RunTest(const FString&)
	{
		FReach Serial(128, 128), Parallel(128, 128);
		for (auto* S : { &Serial, &Parallel })
		{
			S->Sim.SetWaterParallelOverride(S == &Parallel);
			S->Sim.HydrologyConfig.FloodSubSteps = 4;
			for (int32 I = 0; I < S->Field.GetNumCells(); ++I)
			{
				S->Sim.SetWaterDepth(I, I < 64 * 128 ? 110.f : 20.f);
			}
			auto& Gate = S->Add(EWSFWaterWorkKind::Gate, {0, 63}, {47, 63}, {0, 1});
			Gate.Opening = .7f;
			Gate.CapacityM3PerSecond = 8.5f;
			S->Add(EWSFWaterWorkKind::Dam, {48, 63}, {95, 63}, {0, 1});
			S->Add(EWSFWaterWorkKind::Wall, {96, 63}, {127, 63}, {0, 1});
			S->Add(EWSFWaterWorkKind::Drain, {2, 64}, {50, 64});
			if (!S->Start()) { return false; }
		}
		for (int32 Step = 0; Step < 10; ++Step)
		{
			if (Step == 2)
			{
				for (auto* S : { &Serial, &Parallel })
				{
					TestTrue(TEXT("仅允许决口一次"), S->Sim.BreachDam(2) && !S->Sim.BreachDam(2) && !S->Sim.BreachDam(3));
				}
			}
			Serial.Step();
			Parallel.Step();
			TestTrue(TEXT("接缝处闸、坝、墙和沟的串并行水情逐步一致"),
				Serial.Hash() == Parallel.Hash() && Serial.Sim.GetWaterWorkStats().FloodBands == 1
				&& Parallel.Sim.GetWaterWorkStats().FloodBands > 1);
		}
		TestTrue(TEXT("决口洪峰只来自库存"), Parallel.Sim.GetWaterDepth(64 * 128 + 72) > 20.f
			&& FMath::Abs(Parallel.Sim.GetWaterBudget().ResidualM3) < .01);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLocalEdges, "WarSim.M2.Environment.WaterWorks.LocalEdges", Flags)
	bool FLocalEdges::RunTest(const FString&)
	{
		// 全湿场覆盖分带接缝，局部湿场检查活动行两端以外的设施。奇数行宽也会留下不完整的活动块。
		constexpr int32 Width = 257, Height = 97;
		for (const bool bLocal : { false, true })
		{
			FReach Sparse(Width, Height), Dense(Width, Height);
			for (auto* S : { &Sparse, &Dense })
			{
				S->Sim.SetWaterParallelOverride(S == &Sparse);
				S->Sim.HydrologyConfig.FloodSubSteps = 4;
				for (int32 Y = 0; Y < Height; ++Y)
				{
					for (int32 X = 0; X < Width; ++X)
					{
						if (bLocal && (X < 90 || X > 124 || Y < 34 || Y > 60)) { continue; }
						const int32 I = S->Field.GetCellIndex(X, Y);
						if (!bLocal) { S->Field.Cells[I].BaseHeight = float(I % 27 - 13) * .125f; }
						S->Sim.SetWaterDepth(I, 80.f + float((X * 71 + Y * 123) % 203) * .25f);
					}
				}
				// 真实设施均在上下相邻格之间。沟内的同一个源格有两条边，闸口穿过全湿场的中间带缝。
				auto& Gate = S->Add(EWSFWaterWorkKind::Gate, {102, 47}, {105, 47}, {0, 1});
				Gate.Opening = .375f;
				Gate.CapacityM3PerSecond = 3.f;
				S->Add(EWSFWaterWorkKind::Dam, {113, 48}, {116, 48}, {0, -1});
				S->Add(EWSFWaterWorkKind::Drain, {106, 37}, {106, 61}, {0, 1}).CapacityM3PerSecond = .95f;
				S->Add(EWSFWaterWorkKind::Wall, {0, 47}, {1, 47}, {0, 1});
				S->Add(EWSFWaterWorkKind::Wall, {Width - 1, 47}, {Width - 1, 47}, {0, 1});
			}
			// 仅在串行对照上补足左右格边。高堰、全开、无限额且没有陡降，压力与普通格边完全相同；
			// 每个源格都接触至少一道闸，因此对照组每个格子都执行完整的设施计算。
			for (int32 X = 0; X < Width - 1; X += 2)
			{
				Dense.Add(EWSFWaterWorkKind::Gate, {X, 0}, {X, Height - 1}).Opening = 1.f;
			}
			Dense.Add(EWSFWaterWorkKind::Gate, {Width - 2, 0}, {Width - 2, Height - 1}).Opening = 1.f;
			if (!TestTrue(TEXT("建立局部设施及逐格设施对照"), Sparse.Start() && Dense.Start())) { return false; }
			for (int32 Tick = 0; Tick < 5; ++Tick)
			{
				if (Tick == 1 && (!Sparse.Sim.SetGateOpening(1, .75f) || !Dense.Sim.SetGateOpening(1, .75f))) { return false; }
				if (Tick == 3 && (!Sparse.Sim.BreachDam(2) || !Dense.Sim.BreachDam(2))) { return false; }
				const auto A = Sparse.Sim.Step5Hz(Sparse.Field, {}, {}, Sparse.Random);
				const auto B = Dense.Sim.Step5Hz(Dense.Field, {}, {}, Dense.Random);
				const auto& Stats = Sparse.Sim.GetWaterWorkStats();
				TestTrue(TEXT("局部设施只按格边分配临时表，完整湿场经过多带，局部湿场不扫描全图"),
					Stats.FacilityBytes > 0 && Stats.FacilityBytes < 8192
					&& (bLocal ? Stats.FloodCells < Width * Height : Stats.FloodBands > 1));
				auto Equal = [](TConstArrayView<float> L, TConstArrayView<float> R)
				{
					return L.Num() == Width * Height && R.Num() == L.Num()
						&& FMemory::Memcmp(L.GetData(), R.GetData(), SIZE_T(L.Num()) * sizeof(float)) == 0;
				};
				if (!TestTrue(TEXT("开闸、决堤前后两条路径的水深、差分、收支和导航逐位一致"),
					Equal(Sparse.Sim.GetWaterDepthCells(), Dense.Sim.GetWaterDepthCells())
					&& Equal(Sparse.Sim.HydrologySolver.GetScratchWaterDeltaBuffer(), Dense.Sim.HydrologySolver.GetScratchWaterDeltaBuffer())
					&& Equal(Sparse.Sim.GetCellHazardCosts(), Dense.Sim.GetCellHazardCosts())
					&& FMemory::Memcmp(&Sparse.Sim.GetWaterBudget(), &Dense.Sim.GetWaterBudget(), sizeof(FWSFWaterBudget)) == 0
					&& A.bTopologyChanged == B.bTopologyChanged && A.bVisualChanged == B.bVisualChanged)) { return false; }
			}
		}
		return !HasAnyErrors();
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

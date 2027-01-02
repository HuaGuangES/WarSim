// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFEnvironmentSimulator.h"
#include "WSFEnvironmentRows.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 对照组显式调用面向外部数组的全图入口。代价表也强制逐格刷新，不依赖候选区是否正确。 */
struct FWSFEnvironmentActivityProbe
{
	static bool NoWritableAliases(const FWSFEnvironmentSimulator& Sim)
	{
		return !Sim.bElementViewExposed && !Sim.bWaterViewExposed && !Sim.bElementRefExposed;
	}

	static void ForceHazards(FWSFEnvironmentSimulator& Sim)
	{
		for (uint8& Flags : Sim.Activity) { Flags |= FWSFEnvironmentSimulator::CheckHazard; }
	}

	/** 测量范围只用局部临时缓存，避免预先给待测的仿真添上扩边标记。 */
	static int32 Count(const FWSFEnvironmentSimulator& Source, const FWSFBattleField25D& Field, bool bWater)
	{
		FWSFEnvironmentSimulator Copy = Source;
		Copy.InspectWritableCells();
		FWSFEnvironmentRows Rows(Field, &Copy.ActiveSpans);
		Copy.GatherActiveRows(Rows, bWater ? FWSFEnvironmentSimulator::WaterOrIce : FWSFEnvironmentSimulator::ElementOrTimer,
			bWater ? FMath::Clamp(Copy.HydrologyConfig.FloodSubSteps, 0, 16) : 1);
		int32 Total = 0;
		for (int32 Y = Rows.First; Y < Rows.End; ++Y)
		{
			const FIntPoint Span = Rows.Range(Y);
			Total += Span.Y - Span.X;
		}
		return Total;
	}
};

namespace WSFEnvironmentActivityTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	struct FPair
	{
		FWSFBattleField25D Field;
		FWSFBattleEnvironmentState Weather;
		FWSFEnvironmentSimulator Local, Full;
		FWSFDeterministicRng LocalRng{7331}, FullRng{7331};
		int32 Tick = 0;

		FPair(int32 Width, int32 Height)
		{
			Field.Initialize(Width, Height);
			for (int32 I = 0; I < Field.GetNumCells(); ++I)
			{
				Field.Cells[I].BaseHeight = 100.f + float((I * 13) % 47) * .25f;
			}
			Local.ReserveBuffers(Field.GetNumCells());
			Full.ReserveBuffers(Field.GetNumCells());
		}

		static bool SameFloats(TConstArrayView<float> A, TConstArrayView<float> B)
		{
			return A.Num() == B.Num() && (A.IsEmpty() || FMemory::Memcmp(
				A.GetData(), B.GetData(), SIZE_T(A.Num()) * sizeof(float)) == 0);
		}

		bool Matches() const
		{
			FWSFChecksum A, B;
			for (const auto& Cell : Local.GetElementCells()) { Cell.AppendChecksum(A); }
			for (const auto& Cell : Full.GetElementCells()) { Cell.AppendChecksum(B); }
			return A.Finalize() == B.Finalize() && LocalRng.State == FullRng.State && LocalRng.StreamInc == FullRng.StreamInc
				&& SameFloats(Local.GetWaterDepthCells(), Full.GetWaterDepthCells())
				&& SameFloats(Local.GetCellHazardCosts(), Full.GetCellHazardCosts())
				&& SameFloats(Local.HydrologySolver.GetScratchWaterDeltaBuffer(), Full.HydrologySolver.GetScratchWaterDeltaBuffer())
				&& Local.GetGroundCoverRevision() == Full.GetGroundCoverRevision()
				&& Local.GetLightSourceRevision() == Full.GetLightSourceRevision()
				&& Local.GetHazardCostRevision() == Full.GetHazardCostRevision()
				&& Local.AreHazardCostsDirty() == Full.AreHazardCostsDirty() && Local.MayHaveSmoke() == Full.MayHaveSmoke();
		}

		bool Step(FAutomationTestBase& Test)
		{
			++Tick;
			const auto Actual = Local.Step5Hz(Field, Weather, {}, LocalRng);
			Full.EnsureSized(Field.GetNumCells());
			bool bWaterVisual = false, bWaterTopology = false, bElementVisual = false, bElementTopology = false;
			if (Full.Toggles.bEnableHydrology)
			{
				Full.HydrologySolver.StepHydrology(Field, Full.GetWaterDepthCellsMutable(), Full.GetElementCellsMutable(),
					Weather, Full.HydrologyConfig, bWaterVisual, bWaterTopology, Full.DefaultDeepWaterThreshold);
			}
			if (Full.Toggles.bEnableElements)
			{
				Full.ElementalSolver.StepElementalAutomata(Field, Full.GetWaterDepthCells(), Full.GetElementCellsMutable(),
					Weather, {}, FullRng, Full.GetElementalStepParams(), bElementVisual, bElementTopology, Full.GetGroundCoverCells());
			}
			FWSFEnvironmentActivityProbe::ForceHazards(Full);
			Full.RefreshHazardCosts(Field);
			if (Actual.bVisualChanged != (bWaterVisual || bElementVisual)
				|| Actual.bTopologyChanged != (bWaterTopology || bElementTopology) || !Matches())
			{
				Test.AddError(FString::Printf(TEXT("第 %d 刻活动范围求解与全图对照不符"), Tick));
				return false;
			}
			return true;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FActiveRowsTest, "WarSim.M2.Environment.ActiveRows", Flags)
	bool FActiveRowsTest::RunTest(const FString&)
	{
		FPair Pair(512, 96);
		auto Count = [&](bool bWater) { return FWSFEnvironmentActivityProbe::Count(Pair.Local, Pair.Field, bWater); };
		TestTrue(TEXT("无水、无元素的干地没有活动行"), Count(true) == 0 && Count(false) == 0);
		if (!Pair.Step(*this)) { return false; }

		Pair.Weather.WindDirection = FVector2f(1.f, 0.f);
		Pair.Weather.WindStrength = 1.f;
		const int32 Edge = Pair.Field.GetCellIndex(63, 42);
		const int32 Water = Pair.Field.GetCellIndex(383, 70);
		for (auto* Sim : { &Pair.Local, &Pair.Full })
		{
			// 第 63 列的火焰恰好跨过候选块边界。同一地图还有相隔很远的水体和独立计时器。
			auto& Fire = Sim->GetCellElementMutable(Edge);
			Fire.ElementIndex = uint8(EWSFBuiltinElementType::Fire);
			Fire.RemainingTicks = 3;
			auto& Oil = Sim->GetCellElementMutable(Edge + 1);
			Oil.ElementIndex = uint8(EWSFBuiltinElementType::FlammableOil);
			Oil.RemainingTicks = 1;
			Sim->GetCellElementMutable(0).ReactionCooldownTicks = 2;
			Sim->GetCellElementMutable(511).SmokeOverlayTicks = 2;
			Sim->SetWaterDepth(Water, 193.f);
			Sim->SetStaticLightSource(Pair.Field, 382, 70, true);
			Sim->SetWaterDamRect(Pair.Field, FVector2f(38550, 7050), FVector2f(38550, 7050), true);
		}
		const int32 WaterCount = Count(true);
		const int32 ElementCount = Count(false);
		TestTrue(TEXT("分离的水体与元素分别局部求解"), WaterCount > 0 && WaterCount < Pair.Field.GetNumCells() / 10
			&& ElementCount > 0 && ElementCount < Pair.Field.GetNumCells() / 10);
		if (!Pair.Step(*this)) { return false; }
		TestTrue(TEXT("漫灌与顺风引燃均越过分块边界"), Pair.Local.GetWaterDepth(Water + 1) > 0.f
			&& Pair.Local.GetCellElement(Edge + 1).ElementIndex == uint8(EWSFBuiltinElementType::Fire));

		for (int32 I = 0; I < 12; ++I)
		{
			Pair.Weather.AmbientColdness = I == 1 ? .95f : I == 2 ? .35f : 0.f;
			for (auto* Sim : { &Pair.Local, &Pair.Full })
			{
				Sim->HydrologyConfig.FloodSubSteps = I == 3 ? 0 : I == 4 ? 25 : 4;
				Sim->Toggles.bEnableHydrology = I != 6;
				Sim->Toggles.bEnableElements = I != 7;
				if (I == 5) { Sim->SetWaterDamRect(Pair.Field, FVector2f(38550, 7050), FVector2f(38550, 7050), false); }
				if (I == 8) { Sim->DefaultDeepWaterThreshold = 3.5f; }
			}
			if (!Pair.Step(*this)) { return false; }
		}
		TestFalse(TEXT("独立计时器到期，火光不算烟幕"), Pair.Local.MayHaveSmoke());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScopedEditsTest, "WarSim.M2.Environment.ScopedEdits", Flags)
	bool FScopedEditsTest::RunTest(const FString&)
	{
		FPair Pair(512, 64);
		auto& Field = Pair.Field;
		auto& Env = Pair.Local;
		auto& Full = Pair.Full;
		const FVector2f Center = Field.CellToWorldCenter(63, 13);
		const int32 IceIndex = Field.GetCellIndex(321, 42);
		const FVector2f IceCenter = Field.CellToWorldCenter(321, 42);
		TArray<FIntPoint> A, B;
		TestFalse(TEXT("干地破冰没有副作用"), Env.ShatterFrozenIceCircle(Field, IceCenter, 100.f, 40.f, A));
		TestFalse(TEXT("无命中不标记导航脏"), Env.AreHazardCostsDirty());
		FWSFCellElementState Frozen;
		Frozen.bFrozenSurface = true;
		Env.SetCellElement(IceIndex, Frozen);
		Full.GetCellElementMutable(IceIndex) = Frozen;
		Env.SetWaterDepth(IceIndex, 86.f);
		Full.SetWaterDepth(IceIndex, 86.f);
		TestTrue(TEXT("破冰事件与完整数组相同"), Env.ShatterFrozenIceCircle(Field, IceCenter, 100.f, 40.f, A)
			&& Full.HydrologySolver.ShatterFrozenIceCircle(Field, Full.GetWaterDepthCells(), Full.GetElementCellsMutable(),
				IceCenter, 100.f, 40.f, B) && A == B && A.Num() == 1);
		const auto Params = Env.GetElementalStepParams();
		TestTrue(TEXT("点火覆盖交界两侧"), Env.ApplySurfaceElementCircle(Field, Center, 110.f,
			EWSFBuiltinElementType::Fire, 4, nullptr, {}, Params, nullptr, {}));
		Full.ElementalSolver.ApplySurfaceElementCircle(Field, Full.GetWaterDepthCells(), Full.GetElementCellsMutable(),
			Center, 110.f, EWSFBuiltinElementType::Fire, 4, nullptr, {}, Params);
		TestTrue(TEXT("点火和破冰不对外暴露整层或局部可写引用"), FWSFEnvironmentActivityProbe::NoWritableAliases(Env));
		if (!Pair.Step(*this)) { return false; }
		// 有水范围直接移到另一角，零子步保持前次差分，恢复子步时先清旧区域。
		for (int32 I = 0; I < Field.GetNumCells(); ++I)
		{
			Env.SetWaterDepth(I, 0.f);
			Full.SetWaterDepth(I, 0.f);
		}
		Env.SetWaterDepth(1, 110.f);
		Full.SetWaterDepth(1, 110.f);
		Env.RefreshHazardCosts(Field);
		Full.RefreshHazardCosts(Field);
		Env.HydrologyConfig.FloodSubSteps = Full.HydrologyConfig.FloodSubSteps = 0;
		if (!Pair.Step(*this)) { return false; }
		Env.HydrologyConfig.FloodSubSteps = Full.HydrologyConfig.FloodSubSteps = 3;
		return Pair.Step(*this) && Pair.Step(*this);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNightGridTest, "WarSim.M2.Environment.NightGrid", Flags)
	bool FNightGridTest::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(129, 31, 93.f, FVector2f(-3620.f, 1234.f));
		FWSFEnvironmentSimulator Env;
		Env.ReserveBuffers(Field.GetNumCells());
		auto& Lighting = Env.WeatherSystem;
		FWSFBattleEnvironmentState Weather;
		Weather.FixedTimeOfDayNormalized = 0.f;
		TArray<FVector2f> Torches;
		TArray<float> Light, Reference;
		auto Compare = [&](bool bMoved, bool bExpectUpdate)
		{
			const uint64 Before = Lighting.GetIlluminationRevision();
			const bool bChanged = Env.ReviewLightSources();
			Lighting.UpdateIlluminationGrid(Field, Env.GetElementCells(), Weather, Torches, 6.f, 520.f, bChanged, bMoved, Light);
			FWSFWeatherSystem::BuildIlluminationGrid(Field, Env.GetElementCells(), Weather, Torches, 6.f, 520.f, Reference);
			return FPair::SameFloats(Light, Reference) && Lighting.GetIlluminationRevision() == Before + uint64(bExpectUpdate);
		};
		Env.SetStaticLightSource(Field, 63, 15, true);
		const FVector2f Center = Field.CellToWorldCenter(64, 15);
		Torches = {Center, Center + FVector2f(30.f, 15.f), Field.CellToWorldCenter(0, 0)};
		TestTrue(TEXT("固定光、边缘和重叠火把与全图逐位一致，静止不重复铺光"), Compare(true, true) && Compare(false, false));
		Torches[0] = Field.CellToWorldCenter(128, 30);
		Torches[1] = Field.CellToWorldCenter(127, 29);
		TestTrue(TEXT("火把移走后恢复固定光照"), Compare(true, true));
		Torches.Reset();
		TestTrue(TEXT("所有火把消失不留下旧光"), Compare(true, true));
		Env.ApplySurfaceElementCircle(Field, Center, 110.f, EWSFBuiltinElementType::Fire, 2, nullptr, {},
			Env.GetElementalStepParams(), nullptr, {});
		TestTrue(TEXT("新燃烧格更新光照"), Compare(false, true));
		FWSFDeterministicRng Rng(88);
		Env.Step5Hz(Field, Weather, {}, Rng);
		TestTrue(TEXT("燃料消耗不改变亮度"), Compare(false, false));
		Env.Step5Hz(Field, Weather, {}, Rng);
		TestTrue(TEXT("燃尽恢复底光"), Compare(false, true));
		auto& External = Env.GetCellElementMutable(10);
		External.bStaticLightSource = true;
		TestTrue(TEXT("直接单格写入也可照亮"), Compare(false, true));
		External.bStaticLightSource = false;
		TestTrue(TEXT("旧引用移除光源"), Compare(false, true));
		auto Cells = Env.GetElementCellsMutable();
		Cells[20].bStaticLightSource = true;
		TestTrue(TEXT("整图视图新增固定光源"), Compare(false, true));
		Weather.FixedTimeOfDayNormalized = .5f;
		TestTrue(TEXT("白昼全亮，不重复铺光"), Compare(false, true) && Compare(false, false));
		Weather.FixedTimeOfDayNormalized = 0.f;
		TestTrue(TEXT("再次入夜重建"), Compare(false, true));
		Field.Initialize(31, 129, 123.f, FVector2f(100.f, 20.f));
		TestTrue(TEXT("同格数更换行宽和原点"), Compare(false, true));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMutableActivityTest, "WarSim.M2.Environment.MutableActivity", Flags)
	bool FMutableActivityTest::RunTest(const FString&)
	{
		FPair Pair(193, 31);
		const int32 Last = Pair.Field.GetNumCells() - 1;
		auto* Single = Pair.Local.TryGetCellElementMutable(Last);
		if (!TestNotNull(TEXT("可取得末尾不足整块的单格"), Single) || !Pair.Step(*this)) { return false; }
		Single->SmokeOverlayTicks = 3;
		Pair.Full.GetCellElementMutable(Last).SmokeOverlayTicks = 3;
		if (!Pair.Step(*this)) { return false; }
		TestTrue(TEXT("已跨过一次刷新，旧单格引用仍能写入烟幕"), Pair.Local.MayHaveSmoke());
		auto Water = Pair.Local.GetWaterDepthCellsMutable();
		auto Elements = Pair.Local.GetElementCellsMutable();
		if (!Pair.Step(*this)) { return false; }
		Water[Last] = 150.f;
		Pair.Full.SetWaterDepth(Last, 150.f);
		Elements[0].bHydraulicWall = true;
		Pair.Full.GetCellElementMutable(0).bHydraulicWall = true;
		Elements[112].bFrozenSurface = true;
		Pair.Full.GetCellElementMutable(112).bFrozenSurface = true;
		Pair.Local.RefreshHazardCosts(Pair.Field, 80.f, 2.f, true);
		FWSFEnvironmentActivityProbe::ForceHazards(Pair.Full);
		Pair.Full.RefreshHazardCosts(Pair.Field, 80.f, 2.f, true);
		TestTrue(TEXT("跨刻直接填表和单次涉水覆盖均生效"), Pair.Matches()
			&& Pair.Local.GetCellHazardCosts()[0] < 0.f && Pair.Local.GetCellHazardCosts()[Last] > 0.f);
		if (!Pair.Step(*this)) { return false; }
		TestFalse(TEXT("直接写入的无水冰面在水文步消融"), Elements[112].bFrozenSurface != 0);

		// 不重新获取视图，整图归零，再在另一行写入计时器。旧危险代价和旧水量差分都必须清掉。
		for (auto& Depth : Water) { Depth = 0.f; }
		for (auto& Cell : Elements) { Cell = {}; }
		for (auto& Depth : Pair.Full.GetWaterDepthCellsMutable()) { Depth = 0.f; }
		for (auto& Cell : Pair.Full.GetElementCellsMutable()) { Cell = {}; }
		Elements[1151].ReactionCooldownTicks = 2;
		Pair.Full.GetCellElementMutable(1151).ReactionCooldownTicks = 2;
		if (!Pair.Step(*this) || !Pair.Step(*this)) { return false; }
		TestTrue(TEXT("清除旧代价并处理新增独立冷却"), Pair.Local.GetCellHazardCosts()[0] == 0.f
			&& Pair.Local.GetCellHazardCosts()[Last] == 0.f && Elements[1151].ReactionCooldownTicks == 0);

		// 同格数变更行宽，旧视图仍然指向同一份线性数据。暴雨还须发现活动区以外刚变低的地形。
		Pair.Field.Initialize(31, 193);
		for (auto& Cell : Pair.Field.Cells) { Cell.BaseHeight = 150.f; }
		Water[31] = 80.f;
		Pair.Full.SetWaterDepth(31, 80.f);
		if (!Pair.Step(*this)) { return false; }
		Pair.Weather.AmbientWetness = .5f;
		Pair.Field.Cells[Last].BaseHeight = 80.f;
		if (!Pair.Step(*this)) { return false; }
		TestTrue(TEXT("暴雨直接在远端低地产生泥地"), Elements[Last].ElementIndex == uint8(EWSFBuiltinElementType::MudBog));
		Pair.Weather.AmbientWetness = 0.f;
		Pair.Field.Initialize(64, 3);
		if (!Pair.Step(*this)) { return false; }
		Pair.Field.Initialize(151, 50);
		return Pair.Step(*this);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

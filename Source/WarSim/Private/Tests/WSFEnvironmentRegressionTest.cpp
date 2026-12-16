// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Demo/WSFDemoBattleScenarioBuilder.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFEnvironmentSimulator.h"
#include "Tags/WSFEnvironmentTags.h"

namespace WSFEnvironmentRegression
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	/** 使用等高单行网格，隔离坡度、地表可燃性与斜向邻格对演算结果的影响。 */
	struct FScene
	{
		FWSFBattleField25D Field;
		FWSFEnvironmentSimulator Sim;
		FWSFBattleEnvironmentState Weather;
		FWSFDeterministicRng Random{ 123 };

		explicit FScene(int32 Width = 2)
		{
			Field.Initialize(Width, 1, 100.0f, FVector2f::ZeroVector);
			Sim.ReserveBuffers(Width);
		}

		FWSFEnvironmentStepResult Step()
		{
			return Sim.Step5Hz(Field, Weather, {}, Random);
		}

		void SetElement(int32 Index, EWSFBuiltinElementType Type, uint16 Ticks)
		{
			FWSFCellElementState& Cell = Sim.GetCellElementMutable(Index);
			Cell.ElementIndex = static_cast<uint8>(Type);
			Cell.RemainingTicks = Ticks;
		}

		void SetDownwindOil(int32 OilIndex)
		{
			Weather.WindDirection = FVector2f(OilIndex == 0 ? -1.0f : 1.0f, 0.0f);
			Weather.WindStrength = 1.0f;
			SetElement(1 - OilIndex, EWSFBuiltinElementType::Fire, 10);
			SetElement(OilIndex, EWSFBuiltinElementType::FlammableOil, 1);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentResizeTest, "WarSim.M2.Environment.Resize", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentResizeTest::RunTest(const FString& Parameters)
{
	for (int32 Width : { 1, 3 })
	{
		// 旧场地先产生一笔流入和一次点火，再更换外部数据，刻意保留求解器工作区。
		WSFEnvironmentRegression::FScene Old;
		Old.SetDownwindOil(1);
		Old.Step();
		TestEqual(TEXT("旧场地已产生点火请求"), Old.Sim.GetCellElement(1).ElementIndex,
			static_cast<uint8>(EWSFBuiltinElementType::Fire));
		Old.Sim.Toggles.bEnableElements = false;
		Old.Sim.SetWaterDepth(Old.Field, 1, 0, 100.0f);
		Old.Step();

		WSFEnvironmentRegression::FScene Fresh(Width);
		Fresh.Sim.HydrologySolver = MoveTemp(Old.Sim.HydrologySolver);
		Fresh.Sim.ElementalSolver = MoveTemp(Old.Sim.ElementalSolver);
		Fresh.Step();
		for (int32 X = 0; X < Width; ++X)
		{
			TestEqual(TEXT("新场地不继承水量增量"), Fresh.Sim.GetWaterDepth(X), 0.0f);
			TestFalse(TEXT("新场地不继承待点火记录"), Fresh.Sim.GetCellElement(X).HasActiveElement());
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentTopologyTest, "WarSim.M2.Environment.Topology", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentTopologyTest::RunTest(const FString& Parameters)
{
	for (float Offset : { 0.0f, 10.0f })
	{
		WSFEnvironmentRegression::FScene Scene;
		Scene.Sim.DefaultDeepWaterThreshold = 120.0f + Offset;
		Scene.Sim.SetWaterDepth(Scene.Field, 0, 0, 119.99f + Offset);
		Scene.Sim.SetWaterDepth(Scene.Field, 1, 0, 120.03f + Offset);
		Scene.Sim.RefreshHazardCosts(Scene.Field);
		TestTrue(TEXT("初始浅水可通行"), Scene.Sim.GetCellHazardCosts()[0] >= 0.0f);
		TestTrue(TEXT("微小水量变化跨过禁行线也应刷新流场"), Scene.Step().bTopologyChanged);
		TestTrue(TEXT("漫灌后禁行"), Scene.Sim.GetCellHazardCosts()[0] < 0.0f);
		TestFalse(TEXT("同侧微小水量变化不反复重建流场"), Scene.Step().bTopologyChanged);
	}
	for (EWSFBuiltinElementType Type : { EWSFBuiltinElementType::DenseSmoke, EWSFBuiltinElementType::FlammableOil })
	{
		WSFEnvironmentRegression::FScene Scene(1);
		Scene.SetElement(0, Type, 1);
		Scene.Sim.RefreshHazardCosts(Scene.Field);
		TestTrue(TEXT("活跃元素增加代价"), Scene.Sim.GetCellHazardCosts()[0] > 0.0f);
		TestTrue(TEXT("元素消散通知导航"), Scene.Step().bTopologyChanged);
		TestEqual(TEXT("地表代价恢复"), Scene.Sim.GetCellHazardCosts()[0], 0.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentOilTest, "WarSim.M2.Environment.OilOrder", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentOilTest::RunTest(const FString& Parameters)
{
	// 强顺风下火油必燃。两个场景只改变扫描先后，随机流应各消耗一次。
	WSFEnvironmentRegression::FScene Left;
	WSFEnvironmentRegression::FScene Right;
	Left.SetDownwindOil(0);
	Right.SetDownwindOil(1);
	Left.Step();
	Right.Step();
	const uint8 Fire = static_cast<uint8>(EWSFBuiltinElementType::Fire);
	TestEqual(TEXT("先扫描火油"), Left.Sim.GetCellElement(0).ElementIndex, Fire);
	TestEqual(TEXT("先扫描火源"), Right.Sim.GetCellElement(1).ElementIndex, Fire);
	TestEqual(TEXT("镜像场景随机流一致"), Left.Random.NextUInt32(), Right.Random.NextUInt32());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentSmokeTest, "WarSim.M2.Environment.SmokeLifetime", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentSmokeTest::RunTest(const FString& Parameters)
{
	WSFEnvironmentRegression::FScene Scene(1);
	auto* Matrix = NewObject<UWSFElementReactionMatrix>();
	auto* Terrain = NewObject<UWSFTerrainProfile>();
	TArray<TObjectPtr<UWSFTerrainProfile>> Palette{ Terrain };
	FWSFElementReactionRule& Rule = Matrix->ReactionRules.AddDefaulted_GetRef();
	Rule.IncomingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::Fire);
	Rule.TargetSurfaceOrTerrainTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::FlammableOil);
	Terrain->TerrainTag = Rule.TargetSurfaceOrTerrainTag;
	Rule.bCreatesSmokeOcclusion = true;
	Rule.ResultDurationTicks = 2;
	const FVector2f Center = Scene.Field.CellToWorldCenter(0, 0);
	auto Blocked = [&]()
	{
		return FWSFWeatherSystem::IsSightBlockedBySmoke(Scene.Field, Scene.Sim.GetElementCells(), Center, Center);
	};
	for (bool bOil : { false, true })
	{
		if (bOil)
		{
			Scene.SetElement(0, EWSFBuiltinElementType::FlammableOil, 8);
		}
		TestTrue(TEXT("触发无结果元素的遮蔽反应"), FWSFElementalSurfaceSolver::ApplySurfaceElementCircle(
			Scene.Field, Scene.Sim.GetWaterDepthCells(), Scene.Sim.GetElementCellsMutable(), Center, 40.0f,
			EWSFBuiltinElementType::Fire, 10, Matrix, Palette));
		TestTrue(TEXT("遮蔽即时生效"), Blocked());
		Scene.Step();
		TestTrue(TEXT("首刻仍遮蔽"), Blocked());
		Scene.Step();
		TestFalse(TEXT("到期恢复视线"), Blocked());
		if (bOil)
		{
			TestEqual(TEXT("独立烟幕不覆盖地表燃料"), Scene.Sim.GetCellElement(0).RemainingTicks, uint16(6));
		}
	}

	// 非内置元素经技能时间轴单独匹配反应矩阵，验证该入口不会遗留永久遮蔽位。
	using FDemo = FWSFDemoBattleScenarioBuilder;
	FWSFDemoScenarioPackage Scenario;
	FDemo::BuildBowangRiverValleyScenario(GetTransientPackage(), Scenario, 20809);
	FWSFElementReactionRule& SkillRule = Matrix->ReactionRules.AddDefaulted_GetRef();
	SkillRule.IncomingElementTag = FGameplayTag::RequestGameplayTag(TEXT("WarSim.Element.FreezeIce"));
	const FIntPoint Ford = Scenario.BattleField.WorldToCell(Scenario.CentralFordWorld2D);
	const int32 FordIndex = Scenario.BattleField.GetCellIndex(Ford.X, Ford.Y);
	SkillRule.TargetSurfaceOrTerrainTag = Scenario.InitContext.TerrainPalette[
		Scenario.BattleField.Cells[FordIndex].TerrainPaletteIndex]->TerrainTag;
	SkillRule.bCreatesSmokeOcclusion = true;
	SkillRule.ResultDurationTicks = 3;

	FWSFBattleSimulation Battle;
	Battle.InitializeBattle(Scenario.InitContext, Scenario.BattleField, Scenario.TroopTable, Scenario.HeroTable, Matrix);
	FDemo::ApplyBowangEnvironmentSetup(Battle);
	Battle.SetOpponentAIDirector(nullptr);
	TestTrue(TEXT("战前施放技能"), Battle.TryCastHeroSkill(FWSFHeroId(FDemo::LeftStrategistHeroValue),
		FDemo::StrategistSlot_FreezeRiver, Scenario.CentralFordWorld2D));
	TestTrue(TEXT("进入战斗"), Battle.StartCombat());
	bool bObservedSmoke = false;
	for (int32 Frame = 0; Frame < 36; ++Frame)
	{
		Battle.StepFixedTick(1.0f / 30.0f);
		bObservedSmoke |= Battle.GetCellElement(Ford.X, Ford.Y).IsSmokeObscured();
	}
	TestTrue(TEXT("技能反应产生烟幕"), bObservedSmoke);
	TestFalse(TEXT("技能烟幕到期消散"), Battle.GetCellElement(Ford.X, Ford.Y).IsSmokeObscured());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentQuenchTest, "WarSim.M2.Environment.Quench", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentQuenchTest::RunTest(const FString& Parameters)
{
	WSFEnvironmentRegression::FScene Scene(1);
	FWSFBattleSimulation Battle;
	Battle.InitializeBattle({}, Scene.Field, {}, {});
	FWSFEnvironmentSimulator& Sim = Battle.GetEnvironmentSimulator();
	Sim.HydrologyConfig.FireQuenchWaterDepth = 40.0f;
	Sim.ElementalParams.QuenchSteamTicks = 7;
	for (float Depth : { 30.0f, 40.0f, 50.0f })
	{
		for (bool bImmediate : { true, false })
		{
			Sim.SetWaterDepth(Scene.Field, 0, 0, bImmediate ? Depth : 0.0f);
			Battle.ApplySurfaceElementCircle(Scene.Field.CellToWorldCenter(0, 0), 40.0f, EWSFBuiltinElementType::Fire, 20);
			if (!bImmediate)
			{
				Sim.SetWaterDepth(Scene.Field, 0, 0, Depth);
				Sim.Step5Hz(Scene.Field, Scene.Weather, {}, Scene.Random);
			}
			const auto& Cell = Sim.GetCellElement(0);
			const bool bQuench = Depth > 40.0f;
			TestEqual(TEXT("即时点火和漫灌使用相同阈值"), Cell.ElementIndex,
				static_cast<uint8>(bQuench ? EWSFBuiltinElementType::DenseSmoke : EWSFBuiltinElementType::Fire));
			if (bQuench)
			{
				TestEqual(TEXT("蒸汽持续时间来自配置"), Cell.RemainingTicks, uint16(7));
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentRectTest, "WarSim.M2.Environment.HydraulicRect", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentRectTest::RunTest(const FString& Parameters)
{
	for (auto Write : { &FWSFEnvironmentSimulator::SetWaterDamRect, &FWSFEnvironmentSimulator::SetHydraulicWallRect })
	{
		WSFEnvironmentRegression::FScene Scene;
		auto Set = [&](FVector2f A, FVector2f B) { return (Scene.Sim.*Write)(Scene.Field, A, B, true); };
		TestFalse(TEXT("左侧外切"), Set({-50, 0}, {0, 100}));
		TestFalse(TEXT("右侧外切"), Set({200, 0}, {250, 100}));
		TestFalse(TEXT("下侧外切"), Set({0, -10}, {200, 0}));
		TestFalse(TEXT("上侧外切"), Set({0, 100}, {200, 110}));
		TestFalse(TEXT("最大边界点在场外"), Set({200, 50}, {200, 50}));
		TestTrue(TEXT("反向矩形只覆盖相交部分"), Set({100, 100}, {-50, -50}));
		TestTrue(TEXT("最小边界包含在场内"), Scene.Sim.GetCellElement(0).HasHydraulicStructure());
		TestFalse(TEXT("右端点不多占一格"), Scene.Sim.GetCellElement(1).HasHydraulicStructure());
		TestTrue(TEXT("场内单点可写"), Set({100, 50}, {100, 50}));
	}
	return true;
}


// 结冰限制既约束自然降温，也约束矩阵直接写入，避免深水在一次施法后变为永久通路。
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentFreezeLimitTest, "WarSim.M2.Environment.FreezeLimit", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentFreezeLimitTest::RunTest(const FString& Parameters)
{
	for (float Depth : { 5.0f, 6.0f, 99.0f, 100.0f, 101.0f, 200.0f })
	{
		WSFEnvironmentRegression::FScene Scene(1);
		Scene.Sim.HydrologyConfig.MaxFreezableDepth = 100.0f;
		Scene.Weather.AmbientColdness = 0.9f;
		Scene.Sim.SetWaterDepth(Scene.Field, 0, 0, Depth);
		Scene.Step();
		const bool bExpected = Depth > 5.0f && Depth < 100.0f;
		TestEqual(TEXT("自然结冰深度开区间"), Scene.Sim.GetCellElement(0).bFrozenSurface != 0, bExpected);

		FWSFElementReactionRule Rule;
		Rule.bFreezesWater = true;
		FWSFCellElementState Cell;
		FWSFElementalSurfaceSolver::ApplyReaction(Cell, 0, Depth, Scene.Sim.GetElementalStepParams(), Rule, 1, nullptr);
		TestEqual(TEXT("矩阵遵循同一深度上限"), Cell.bFrozenSurface != 0, bExpected);
	}

	// 宿主浅滩约 35 cm。将上限降到 20 cm，验证技能未匹配规则时不能绕过水文限制。
	using FDemo = FWSFDemoBattleScenarioBuilder;
	FWSFDemoScenarioPackage Scenario;
	FDemo::BuildBowangRiverValleyScenario(GetTransientPackage(), Scenario, 20809);
	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Scenario.InitContext, Scenario.BattleField, Scenario.TroopTable, Scenario.HeroTable);
	FDemo::ApplyBowangEnvironmentSetup(Sim);
	Sim.GetEnvironmentSimulator().HydrologyConfig.MaxFreezableDepth = 20.0f;
	TestTrue(TEXT("施放寒潮"), Sim.TryCastHeroSkill(FWSFHeroId(FDemo::LeftStrategistHeroValue),
		FDemo::StrategistSlot_FreezeRiver, Scenario.CentralFordWorld2D));
	Sim.StartCombat();
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		Sim.StepFixedTick(1.0f / 30.0f);
	}
	const FIntPoint Ford = Scenario.BattleField.WorldToCell(Scenario.CentralFordWorld2D);
	TestTrue(TEXT("目标浅滩超过自定义上限"), Sim.GetEnvironmentSimulator().GetWaterDepth(Sim.GetBattleField(), Ford.X, Ford.Y) > 20.0f);
	TestFalse(TEXT("技能回退不能强制冻结深水"), Sim.GetCellElement(Ford.X, Ford.Y).bFrozenSurface != 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentIceBreakTest, "WarSim.M2.Environment.IceBreak", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentIceBreakTest::RunTest(const FString& Parameters)
{
	WSFEnvironmentRegression::FScene Scene(1);
	TArray<FIntPoint> Risks;
	for (float Depth : { 40.0f, 35.0f, 120.0f })
	{
		Scene.Sim.SetWaterDepth(Scene.Field, 0, 0, Depth);
		Scene.Sim.GetCellElementMutable(0).bFrozenSurface = 1;
		auto Shatter = [&]()
		{
			return FWSFHydrologySolver::ShatterFrozenIceCircle(Scene.Field, Scene.Sim.GetWaterDepthCells(),
				Scene.Sim.GetElementCellsMutable(), Scene.Field.CellToWorldCenter(0, 0), 40.0f, 40.0f, Risks);
		};
		TestTrue(TEXT("浅水和深水破冰均报告变化"), Shatter());
		TestTrue(TEXT("破冰后恢复液态"), Scene.Sim.HasLiquidWater(0));
		TestEqual(TEXT("水深达到阈值才上报风险"), Risks.Num(), Depth >= 40.0f ? 1 : 0);
		TestFalse(TEXT("同一冰面不重复破碎"), Shatter());
		TestTrue(TEXT("重复调用清空风险列表"), Risks.IsEmpty());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentLightTest, "WarSim.M2.Environment.StaticLight", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentLightTest::RunTest(const FString& Parameters)
{
	WSFEnvironmentRegression::FScene Scene(3);
	FWSFBattleInitContext Context;
	Context.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Context, Scene.Field, {}, {});
	FWSFEnvironmentSimulator& Env = Sim.GetEnvironmentSimulator();
	const FVector2f Center = Scene.Field.CellToWorldCenter(1, 0);
	for (bool bEnabled : { true, false })
	{
		const uint32 Before = Env.GetLightSourceRevision();
		Env.SetStaticLightSource(Scene.Field, 1, 0, bEnabled);
		Env.SetStaticLightSource(Scene.Field, 1, 0, bEnabled);
		TestEqual(TEXT("重复写入只改变一次版本"), Env.GetLightSourceRevision(), Before + 1);
		Sim.StepFixedTick(1.0f / 30.0f);
		TestEqual(TEXT("无单位移动时缓存随光源更新"), Sim.IsWorldPosIlluminated(Center), bEnabled);
		TestEqual(TEXT("边缘格同步更新"), Sim.GetCellLight(0) > 0.0f, bEnabled);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentWindToggleTest, "WarSim.M2.Environment.WindToggle", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentWindToggleTest::RunTest(const FString& Parameters)
{
	using FDemo = FWSFDemoBattleScenarioBuilder;
	for (bool bEnabled : { false, true })
	{
		FWSFDemoScenarioPackage Scene;
		FDemo::BuildBowangRiverValleyScenario(GetTransientPackage(), Scene, 20809);
		FWSFBattleSimulation Sim;
		Sim.InitializeBattle(Scene.InitContext, Scene.BattleField, Scene.TroopTable, Scene.HeroTable, Scene.ReactionMatrix);
		FDemo::ApplyBowangEnvironmentSetup(Sim);
		Sim.GetEnvironmentSimulator().Toggles.bEnableWeather = bEnabled;
		const FWSFBattleEnvironmentState Before = Sim.GetEnvironment();
		TestTrue(TEXT("施放借东风"), Sim.TryCastHeroSkill(FWSFHeroId(FDemo::LeftStrategistHeroValue),
			FDemo::StrategistSlot_BorrowEastWind, Scene.CentralFordWorld2D));
		Sim.StartCombat();
		Sim.StepFixedTick(1.0f / 30.0f);
		TestEqual(TEXT("天气开关控制风力"), Sim.GetEnvironment().WindStrength, bEnabled ? 1.0f : Before.WindStrength);
		if (!bEnabled)
		{
			TestTrue(TEXT("关闭天气保留风向"), Sim.GetEnvironment().WindDirection == Before.WindDirection);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentWeatherTagsTest, "WarSim.M2.Environment.WeatherTags", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentWeatherTagsTest::RunTest(const FString& Parameters)
{
	for (float Time : { 0.0f, 0.5f })
	{
		FWSFBattleEnvironmentState Native;
		Native.FixedTimeOfDayNormalized = Time;
		Native.AmbientWetness = 0.9f;
		FWSFBattleEnvironmentState Custom = Native;
		for (bool bSnow : { true, false, true })
		{
			const FGameplayTag Alias = FGameplayTag::RequestGameplayTag(bSnow
				? TEXT("WarSim.Weather.FreezingSnow") : TEXT("WarSim.Weather.HeavyRain"));
			FWSFWeatherSystem::ApplyWeatherTagTransition(Native, bSnow ? WSFTags::Weather::FreezingSnow.GetTag() : WSFTags::Weather::HeavyRain.GetTag());
			FWSFWeatherSystem::ApplyWeatherTagTransition(Custom, Alias);
			TestTrue(TEXT("保留宿主标签"), Custom.WeatherTag == Alias);
			TestEqual(TEXT("湿度一致"), Custom.AmbientWetness, Native.AmbientWetness);
			TestEqual(TEXT("寒冷度一致"), Custom.AmbientColdness, Native.AmbientColdness);
			TestEqual(TEXT("视野倍率一致"), Custom.GlobalVisionMultiplier, Native.GlobalVisionMultiplier);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentBurnoutTest, "WarSim.M2.Environment.Burnout", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentBurnoutTest::RunTest(const FString& Parameters)
{
	for (bool bScorch : { false, true })
	{
		WSFEnvironmentRegression::FScene Scene(1);
		FWSFElementReactionRule Rule;
		Rule.ResultingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::Fire);
		Rule.ResultDurationTicks = 2;
		Rule.bScorchesTerrainOnBurnout = bScorch;
		FWSFElementalSurfaceSolver::ApplyReaction(Scene.Sim.GetCellElementMutable(0), 0, 0.0f, Scene.Sim.GetElementalStepParams(), Rule, 1, nullptr);
		Scene.Step();
		TestFalse(TEXT("火焰仍在燃烧时不提前焦化"), Scene.Sim.GetCellElement(0).bScorchedInert != 0);
		Scene.Step();
		TestEqual(TEXT("燃尽才按规则决定焦土"), Scene.Sim.GetCellElement(0).bScorchedInert != 0, bScorch);
	}
	return true;
}

namespace WSFEnvironmentRegression
{
	/** 两支单兵方阵相距 1600 cm，位于默认雾天视距之外、晴天射程之内。 */
	struct FObserverScene
	{
		FWSFBattleField25D Field;
		FWSFBattleSimulation Sim;
		FWSFFactionId Left{ 1 };
		FWSFFactionId Right{ 2 };
		FVector2f Origin;
		FVector2f Target;

		explicit FObserverScene(UWSFElementReactionMatrix* Matrix = nullptr)
		{
			Field.Initialize(32, 20, 100.0f, FVector2f(-1600.0f, -1000.0f));
			Origin = Field.CellToWorldCenter(5, 10);
			Target = Field.CellToWorldCenter(21, 10);
			const FName Archers(TEXT("EnvironmentArchers"));
			const FName Infantry(TEXT("EnvironmentInfantry"));
			TMap<FName, FWSFTroopTableRow> Troops;
			FWSFTroopTableRow& ArcherRow = Troops.Add(Archers);
			ArcherRow.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
			ArcherRow.AttackRange = 2000.0f;
			ArcherRow.AttackInterval = 0.5f;
			ArcherRow.MoveSpeed = 20.0f;
			Troops.Add(Infantry).MoveSpeed = 20.0f;

			FWSFBattleInitContext Context;
			Context.LeftSideFactionId = Left;
			Context.RightSideFactionId = Right;
			Context.Environment.FixedTimeOfDayNormalized = 0.5f;
			Context.ParticipatingSquads.Add({ FWSFSquadId(1), Left, Archers, 1, Origin, 0.0f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(2), Right, Infantry, 1, Target, 180.0f });
			Sim.InitializeBattle(Context, Field, Troops, {}, Matrix);
			Sim.SetOpponentAIDirector(nullptr);
			Sim.StartCombat();
			Sim.IssueMacroCommand(Left, EWSFMacroCommandType::HoldAndBrace);
			Sim.IssueMacroCommand(Right, EWSFMacroCommandType::HoldAndBrace);
		}

		void Advance(int32 Frames)
		{
			for (int32 Frame = 0; Frame < Frames; ++Frame)
			{
				Sim.StepFixedTick(1.0f / 30.0f);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentDayVisionTest, "WarSim.M2.Environment.DayVision", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentDayVisionTest::RunTest(const FString& Parameters)
{
	WSFEnvironmentRegression::FObserverScene Scene;
	FWSFBattleSimulation& Sim = Scene.Sim;
	TestTrue(TEXT("晴天远处可见"), Sim.IsPositionVisibleToFaction(Scene.Target, Scene.Left));
	Sim.SandboxSetWeatherAndWind(WSFTags::Weather::DenseFog, FVector2f(1, 0), 0, 0, 0);
	TestTrue(TEXT("白昼光照仍在"), Sim.IsWorldPosIlluminated(Scene.Target));
	TestEqual(TEXT("浓雾视距为基础值的一半"), Sim.GetDayVisionRadius(), 1500.0f);
	Sim.SandboxSetTimeOfDayNormalized(WSFTimeOfDayNormalized::Midnight);
	TestEqual(TEXT("浓雾切到夜间采用夜间倍率"), Sim.GetEnvironment().GlobalVisionMultiplier, 0.35f);
	Sim.SandboxSetTimeOfDayNormalized(0.5f);
	TestEqual(TEXT("切回白昼仍保留浓雾"), Sim.GetDayVisionRadius(), 1500.0f);
	TestFalse(TEXT("白昼光照不穿透浓雾"), Sim.IsPositionVisibleToFaction(Scene.Target, Scene.Left));
	Scene.Advance(9);
	TestFalse(TEXT("远处敌队不再可见"), Sim.GetSquads()[1].bVisibleToEnemy);
	TestTrue(TEXT("浓雾下无法锁定远处单位"), Sim.GetProjectiles().IsEmpty());
	Sim.GetRuleConfigMutable()->DayVisionRadius = 4000.0f;
	Scene.Advance(9);
	TestTrue(TEXT("调大基础视距后重新发现目标"), Sim.GetSquads()[1].bVisibleToEnemy);
	TestFalse(TEXT("进入可见范围后恢复远程攻击"), Sim.GetProjectiles().IsEmpty());
	Sim.SandboxSetWeatherAndWind(WSFTags::Weather::Clear, FVector2f(1, 0), 0, 0, 0);
	TestFalse(TEXT("放晴后取消白昼视距限制"), Sim.IsDayVisionLimited());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentReactionImpactTest, "WarSim.M2.Environment.ReactionImpact", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentReactionImpactTest::RunTest(const FString& Parameters)
{
	auto* Matrix = NewObject<UWSFElementReactionMatrix>();
	FWSFElementReactionRule& Rule = Matrix->ReactionRules.AddDefaulted_GetRef();
	Rule.IncomingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::Fire);
	Rule.TargetSurfaceOrTerrainTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::FlammableOil);
	Rule.InstantDamage = 7.0f;
	Rule.MoraleShock = 4.0f;

	WSFEnvironmentRegression::FObserverScene Scene(Matrix);
	FWSFBattleSimulation& Sim = Scene.Sim;
	const FWSFUnitSoA& Units = Sim.GetUnits();
	const FVector2f Center = Scene.Field.CellToWorldCenter(Scene.Field.WorldToCell(Units.Pos2D[0]));
	const float Health = Units.Health[0];
	const float OtherHealth = Units.Health[1];
	const float Morale = Sim.GetSquads()[0].CurrentMorale;
	auto React = [&]()
	{
		Sim.ApplySurfaceElementCircle(Center, 40.0f, EWSFBuiltinElementType::FlammableOil, 30);
		Sim.ApplySurfaceElementCircle(Center, 40.0f, EWSFBuiltinElementType::Fire, 30);
	};
	React();
	TestEqual(TEXT("即时伤害只扣一次"), Units.Health[0], Health - 7.0f);
	TestEqual(TEXT("士气按命中比例结算"), Sim.GetSquads()[0].CurrentMorale, Morale - 4.0f);
	TestEqual(TEXT("未命中格不受影响"), Units.Health[1], OtherHealth);
	Sim.ApplySurfaceElementCircle(Center, 40.0f, EWSFBuiltinElementType::Fire, 30);
	TestEqual(TEXT("冷却期间不重复派发即时效果"), Units.Health[0], Health - 7.0f);
	const FIntPoint HitCell = Scene.Field.WorldToCell(Center);
	TestEqual(TEXT("冷却中的矩阵命中不回退为普通点火"), Sim.GetCellElement(HitCell.X, HitCell.Y).ElementIndex,
		static_cast<uint8>(EWSFBuiltinElementType::FlammableOil));

	// 另起一局验证致死事件与周期灼烧共用伤亡账本，避免重复扣减编制。
	Rule.InstantDamage = 100000.0f;
	WSFEnvironmentRegression::FObserverScene Fatal(Matrix);
	const FVector2f FatalCenter = Fatal.Field.CellToWorldCenter(Fatal.Field.WorldToCell(Fatal.Sim.GetUnits().Pos2D[0]));
	Fatal.Sim.ApplySurfaceElementCircle(FatalCenter, 40.0f, EWSFBuiltinElementType::FlammableOil, 30);
	Fatal.Sim.ApplySurfaceElementCircle(FatalCenter, 40.0f, EWSFBuiltinElementType::Fire, 30);
	TestFalse(TEXT("致死反应立即标记死亡"), Fatal.Sim.GetUnits().bAlive[0] != 0);
	TestEqual(TEXT("死亡同步编制人数"), Fatal.Sim.GetSquads()[0].AliveCount, 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentWaterPolicyTest, "WarSim.M2.Environment.WaterPolicy", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentWaterPolicyTest::RunTest(const FString& Parameters)
{
	// 水深不变时，施加烟幕只能改变危险代价，不能改变通行性或重置涉水倍率。
	WSFEnvironmentRegression::FScene Scene(1);
	FWSFBattleSimulation Battle;
	Battle.InitializeBattle({}, Scene.Field, {}, {});
	FWSFEnvironmentSimulator& Env = Battle.GetEnvironmentSimulator();
	Env.DefaultLiquidWadingCostScale = 3.0f;
	Env.SetWaterDepth(0, 110.0f);
	for (float Threshold : { 100.0f, 110.0f, 150.0f })
	{
		Env.DefaultDeepWaterThreshold = Threshold;
		Env.RefreshHazardCosts(Scene.Field);
		const bool bBlocked = Threshold <= 110.0f;
		TestEqual(TEXT("环境默认查询使用当前禁行线"), Env.IsCellDeepLiquidWater(0), bBlocked);
		TestEqual(TEXT("地面通行与水文一致"), Battle.IsCellBlockedForGround(0, 0), bBlocked);
		Battle.ApplySurfaceElementCircle(Scene.Field.CellToWorldCenter(0, 0), 45.0f, EWSFBuiltinElementType::DenseSmoke, 5);
		const float Expected = bBlocked ? -1.0f : 110.0f / Threshold * 3.0f + Env.ActiveElementPathHazardPenalty;
		TestEqual(TEXT("元素刷新保留禁行线及涉水倍率"), Env.GetCellHazardCosts()[0], Expected, KINDA_SMALL_NUMBER);
		Env.Step5Hz(Scene.Field, Scene.Weather, {}, Scene.Random);
		TestEqual(TEXT("周期与即时刷新结果一致"), Env.GetCellHazardCosts()[0], Expected, KINDA_SMALL_NUMBER);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentHostTagTest, "WarSim.M2.Environment.HostTagPriority", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentHostTagTest::RunTest(const FString& Parameters)
{
	// 用真实技能进入轨道执行器。故意先登记兜底规则，验证宿主标签不会在转换内置编号时丢失。
	using FDemo = FWSFDemoBattleScenarioBuilder;
	for (int32 Level = 0; Level <= 2; ++Level)
	{
		FWSFDemoScenarioPackage Scenario;
		FDemo::BuildBowangRiverValleyScenario(GetTransientPackage(), Scenario, 20809);
		const FIntPoint Ford = Scenario.BattleField.WorldToCell(Scenario.CentralFordWorld2D);
		const int32 Index = Scenario.BattleField.GetCellIndex(Ford);
		const FGameplayTag TerrainTag = Scenario.InitContext.TerrainPalette[Scenario.BattleField.Cells[Index].TerrainPaletteIndex]->TerrainTag;
		auto* Matrix = NewObject<UWSFElementReactionMatrix>();
		auto AddRule = [&](FGameplayTag Incoming, int32 Duration)
		{
			FWSFElementReactionRule& Rule = Matrix->ReactionRules.AddDefaulted_GetRef();
			Rule.IncomingElementTag = Incoming;
			Rule.TargetSurfaceOrTerrainTag = TerrainTag;
			Rule.ResultingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::DenseSmoke);
			Rule.ResultDurationTicks = Duration;
		};
		AddRule(FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::FlammableOil), 10);
		if (Level >= 1)
		{
			AddRule(FGameplayTag::RequestGameplayTag(TEXT("WarSim.Element")), 11);
		}
		if (Level == 2)
		{
			AddRule(FGameplayTag::RequestGameplayTag(TEXT("WarSim.Element.Oil")), 12);
		}
		FWSFBattleSimulation Battle;
		Battle.InitializeBattle(Scenario.InitContext, Scenario.BattleField, Scenario.TroopTable, Scenario.HeroTable, Matrix);
		FDemo::ApplyBowangEnvironmentSetup(Battle);
		TestTrue(TEXT("施放铺油技能"), Battle.TryCastHeroSkill(FWSFHeroId(FDemo::LeftStrategistHeroValue),
			FDemo::StrategistSlot_LayFireOil, Scenario.CentralFordWorld2D));
		Battle.StartCombat();
		Battle.StepFixedTick(1.0f / 30.0f);
		const auto& Cell = Battle.GetCellElement(Ford);
		TestEqual(TEXT("宿主精确、父级、内置标签依次回退"), int32(Cell.RemainingTicks), 10 + Level);
		TestEqual(TEXT("已触发矩阵反应"), int32(Cell.ReactionCooldownTicks), 2);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentExplicitSmokeTest, "WarSim.M2.Environment.ExplicitSmoke", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentExplicitSmokeTest::RunTest(const FString& Parameters)
{
	for (const auto Type : { EWSFBuiltinElementType::Fire, EWSFBuiltinElementType::MudBog, EWSFBuiltinElementType::FlammableOil })
	{
		WSFEnvironmentRegression::FScene Scene(1);
		FWSFElementReactionRule Rule;
		Rule.ResultingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(Type);
		Rule.ResultDurationTicks = 5;
		Rule.bCreatesSmokeOcclusion = true;
		const FVector2f Center = Scene.Field.CellToWorldCenter(0, 0);
		auto Blocked = [&]()
		{
			return FWSFWeatherSystem::IsSightBlockedBySmoke(Scene.Field, Scene.Sim.GetElementCells(), Center, Center);
		};
		FWSFElementalSurfaceSolver::ApplyReaction(Scene.Sim.GetCellElementMutable(0), 0, 0.0f,
			Scene.Sim.GetElementalStepParams(), Rule, 1, nullptr);
		// 暴雨会缩短燃料寿命、延长泥沼寿命，显式烟幕均应恰好持续五刻。
		Scene.Weather.AmbientWetness = 0.9f;
		for (int32 Tick = 0; Tick < 5; ++Tick)
		{
			TestTrue(TEXT("显式烟幕在持续期内阻断视线"), Blocked());
			Scene.Step();
		}
		TestFalse(TEXT("烟幕按独立计时消散"), Blocked());

		// 不设置显式烟幕时，普通火光本身不能遮断视线。手动清场同时撤销叠加烟幕。
		Scene.Sim.ReserveBuffers(1);
		auto& Cell = Scene.Sim.GetCellElementMutable(0);
		Rule.bCreatesSmokeOcclusion = false;
		FWSFElementalSurfaceSolver::ApplyReaction(Cell, 0, 0.0f, Scene.Sim.GetElementalStepParams(), Rule, 1, nullptr);
		TestFalse(TEXT("普通地表不附加烟幕"), Blocked());
		Cell.ApplySmokeOverlay(5, 1);
		FWSFElementalSurfaceSolver::ApplySurfaceElementCircle(Scene.Field, Scene.Sim.GetWaterDepthCells(),
			Scene.Sim.GetElementCellsMutable(), Center, 40.0f, EWSFBuiltinElementType::None, 0);
		TestFalse(TEXT("清除地表时同步撤销显式烟幕"), Blocked());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentMatrixQuenchTest, "WarSim.M2.Environment.MatrixQuench", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentMatrixQuenchTest::RunTest(const FString& Parameters)
{
	for (float Depth : { 40.0f, 50.0f })
	{
		WSFEnvironmentRegression::FScene Scene(1);
		Scene.Sim.HydrologyConfig.FireQuenchWaterDepth = 40.0f;
		Scene.Sim.ElementalParams.QuenchSteamTicks = 7;
		Scene.Sim.SetWaterDepth(0, Depth);
		FWSFElementReactionRule Rule;
		Rule.ResultingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::Fire);
		Rule.InstantDamage = 3.0f;
		Rule.bScorchesTerrainOnBurnout = true;
		TArray<FWSFElementReactionEvent> Events;
		auto& Cell = Scene.Sim.GetCellElementMutable(0);
		FWSFElementalSurfaceSolver::ApplyReaction(Cell, 0, Depth, Scene.Sim.GetElementalStepParams(), Rule, 5, &Events);
		TestEqual(TEXT("矩阵点火即时遵守灭火线"), Cell.IsLuminous(), Depth <= 40.0f);
		TestEqual(TEXT("匹配的即时事件只提交一次"), Events.Num(), 1);
		if (Depth > 40.0f)
		{
			TestEqual(TEXT("水下立即生成蒸汽"), Cell.ElementIndex, uint8(EWSFBuiltinElementType::DenseSmoke));
			TestEqual(TEXT("沿用配置蒸汽时长"), int32(Cell.RemainingTicks), 7);
			Scene.Step();
			TestEqual(TEXT("下一刻正常衰减，不重复灭火"), int32(Cell.RemainingTicks), 6);
			TestFalse(TEXT("灭火不留下焦土"), Cell.bScorchedInert != 0);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentIndexTest, "WarSim.M2.Environment.IndexBounds", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentIndexTest::RunTest(const FString& Parameters)
{
	WSFEnvironmentRegression::FScene Scene;
	const int32 InvalidIndices[] = { MIN_int32, INDEX_NONE, 2, MAX_int32 };
	for (int32 Index : InvalidIndices)
	{
		Scene.Sim.SetWaterDepth(Index, 88.0f);
		TestNull(TEXT("无效格号不返回可写元素"), Scene.Sim.TryGetCellElementMutable(Index));
		Scene.Sim.GetCellElementMutable(Index).bFrozenSurface = 1;
		TestEqual(TEXT("非法写入不扩容水深层"), Scene.Sim.GetWaterDepthCells().Num(), 2);
		TestEqual(TEXT("非法写入不扩容元素层"), Scene.Sim.GetElementCells().Num(), 2);
	}
	Scene.Sim.SetWaterDepth(1, 30.0f);
	TestEqual(TEXT("末格仍可写"), Scene.Sim.GetWaterDepth(1), 30.0f);
	TestFalse(TEXT("非法写入未污染合法格"), Scene.Sim.GetCellElement(0).bFrozenSurface != 0);
	FWSFBattleSimulation Battle;
	Battle.InitializeBattle({}, Scene.Field, {}, {});
	Battle.GetCellElementMutable(-1, 1).bHydraulicWall = 1;
	TestFalse(TEXT("超界坐标不得线性折返到有效格"), Battle.GetCellElement(1, 0).HasHydraulicStructure());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEnvironmentSubStepsTest, "WarSim.M2.Environment.FloodSubSteps", WSFEnvironmentRegression::Flags)

bool FWSFEnvironmentSubStepsTest::RunTest(const FString& Parameters)
{
	auto Run = [](int32 Steps)
	{
		WSFEnvironmentRegression::FScene Scene(8);
		Scene.Sim.HydrologyConfig.FloodSubSteps = Steps;
		Scene.Sim.SetWaterDepth(0, 100.0f);
		Scene.Step();
		return Scene.Sim.GetWaterDepth(0);
	};
	TestEqual(TEXT("负数关闭漫灌"), Run(-1), Run(0));
	TestTrue(TEXT("第十六步仍有水量变化"), Run(15) > Run(16));
	TestEqual(TEXT("越界值按十六步执行"), Run(64), Run(16));
	return true;
}

#endif

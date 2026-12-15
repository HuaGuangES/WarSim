// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Demo/WSFDemoBattleScenarioBuilder.h"
#include "Simulation/WSFBattleSimulation.h"
#include "UObject/Package.h"
#include "Weather/WSFWeatherSystem.h"

namespace WSFVisibilityTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	static void Advance(FWSFBattleSimulation& Sim, int32 Frames)
	{
		for (int32 Frame = 0; Frame < Frames; ++Frame)
		{
			Sim.StepFixedTick(1.0f / 30.0f);
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFThawAndBreachTest, "WarSim.M2.ThawAndBreach", WSFVisibilityTests::Flags)

bool FWSFThawAndBreachTest::RunTest(const FString& Parameters)
{
	// 使用真实的战前寒潮与战中决堤时间轴，避免仅验证天气标签或拆坝标志。
	using FDemo = FWSFDemoBattleScenarioBuilder;
	FWSFDemoScenarioPackage Scenario;
	FDemo::BuildBowangRiverValleyScenario(GetTransientPackage(), Scenario, 20809);
	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Scenario.InitContext, Scenario.BattleField, Scenario.TroopTable, Scenario.HeroTable, Scenario.ReactionMatrix);
	FDemo::ApplyBowangEnvironmentSetup(Sim);
	Sim.SetOpponentAIDirector(nullptr);
	const FWSFHeroId Strategist(FDemo::LeftStrategistHeroValue);
	TestTrue(TEXT("战前施放寒潮"), Sim.TryCastHeroSkill(Strategist, FDemo::StrategistSlot_FreezeRiver, Scenario.CentralFordWorld2D));
	TestTrue(TEXT("进入战斗"), Sim.StartCombat());
	WSFVisibilityTests::Advance(Sim, 12);
	TestTrue(TEXT("无邻近火源的水库已冻结"), Sim.GetCellElement(60, 45).bFrozenSurface != 0);
	TestTrue(TEXT("木坝完好"), Sim.GetCellElement(60, 44).bWaterDamBarrier != 0);
	TestTrue(TEXT("对北坝施放决堤"), Sim.TryCastHeroSkill(Strategist, FDemo::StrategistSlot_BreachDamFlood, Scenario.NorthernDamWorld2D));
	WSFVisibilityTests::Advance(Sim, 24);
	TestFalse(TEXT("回暖后水库解冻"), Sim.GetCellElement(60, 45).bFrozenSurface != 0);
	TestFalse(TEXT("木坝已拆除"), Sim.GetCellElement(60, 44).bWaterDamBarrier != 0);
	TestTrue(TEXT("解冻的上游水量实际进入下游浅滩"),
		Sim.GetEnvironmentSimulator().GetWaterDepth(Sim.GetBattleField(), 60, 43) > 35.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTorchSmokeTest, "WarSim.M2.TorchAndSmokeVisibility", WSFVisibilityTests::Flags)

bool FWSFTorchSmokeTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(32, 20, 100.0f, FVector2f(-1600.0f, -1000.0f));
	const FVector2f Origin = Field.CellToWorldCenter(5, 10);
	const FVector2f Target = Field.CellToWorldCenter(21, 10);
	const FVector2f Smoke = Field.CellToWorldCenter(9, 10);
	const FWSFFactionId Left(1);
	const FWSFFactionId Right(2);
	const FName Archers(TEXT("VisibilityArchers"));
	const FName Infantry(TEXT("VisibilityInfantry"));
	TMap<FName, FWSFTroopTableRow> Troops;
	FWSFTroopTableRow& ArcherRow = Troops.Add(Archers);
	ArcherRow.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
	ArcherRow.AttackRange = 2000.0f;
	ArcherRow.AttackInterval = 0.5f;
	ArcherRow.MoveSpeed = 20.0f;
	Troops.Add(Infantry).MoveSpeed = 20.0f;
	FWSFBattleInitContext Ctx;
	Ctx.LeftSideFactionId = Left;
	Ctx.RightSideFactionId = Right;
	Ctx.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
	Ctx.Environment.GlobalVisionMultiplier = 0.45f;
	Ctx.ParticipatingSquads.Add({ FWSFSquadId(1), Left, Archers, 1, Origin, 0.0f });
	Ctx.ParticipatingSquads.Add({ FWSFSquadId(2), Right, Infantry, 1, Target, 180.0f });
	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Ctx, Field, Troops, {});
	Sim.SetOpponentAIDirector(nullptr);
	Sim.StartCombat();
	Sim.IssueMacroCommand(Left, EWSFMacroCommandType::HoldAndBrace);
	Sim.IssueMacroCommand(Right, EWSFMacroCommandType::HoldAndBrace);
	WSFVisibilityTests::Advance(Sim, 9);
	TestFalse(TEXT("远处无火把的敌人初始不可见"), Sim.GetSquads()[1].bVisibleToEnemy);
	TestTrue(TEXT("黑暗中无射击"), Sim.GetProjectiles().IsEmpty());
	TestTrue(TEXT("近身位置处于本方夜视范围"), Sim.IsPositionVisibleToFaction(Origin + FVector2f(100.0f, 0.0f), Left));

	// 友军火把照亮相隔三格的敌人。烟带在射线四分之一处，过去只查首、中、尾三格会漏掉。
	FWSFTroopTableRow TorchRow = Troops.FindChecked(Infantry);
	TorchRow.bCarriesTorchAtNight = true;
	Sim.SpawnSquad({ FWSFSquadId(3), Left, Infantry, 1, Field.CellToWorldCenter(21, 13), 0.0f }, TorchRow);
	TestTrue(TEXT("持炬者照亮未持炬目标的格子"), Sim.GetCellLight(Field.GetCellIndex(21, 10)) > 0.0f);
	TestTrue(TEXT("受光敌军可见"), Sim.GetSquads()[1].bVisibleToEnemy);
	TestFalse(TEXT("火把范围外仍为暗格"), Sim.IsWorldPosIlluminated(Field.CellToWorldCenter(21, 7)));
	Sim.ApplySurfaceElementCircle(Smoke, 45.0f, EWSFBuiltinElementType::DenseSmoke, 40);
	TestTrue(TEXT("反向跨格视线同样被拦截"), FWSFWeatherSystem::IsSightBlockedBySmoke(
		Field, Sim.GetEnvironmentSimulator().GetElementCells(), Target, Origin));
	WSFVisibilityTests::Advance(Sim, 9);
	TestTrue(TEXT("目标已受光但浓烟阻断射击"), Sim.GetProjectiles().IsEmpty());
	Sim.ApplySurfaceElementCircle(Smoke, 45.0f, EWSFBuiltinElementType::None, 0);
	WSFVisibilityTests::Advance(Sim, 1);
	TestFalse(TEXT("清烟后立即恢复索敌和射击"), Sim.GetProjectiles().IsEmpty());
	Sim.ApplySurfaceElementCircle(Smoke, 45.0f, EWSFBuiltinElementType::DenseSmoke, 40);
	WSFVisibilityTests::Advance(Sim, 1);
	TestEqual(TEXT("冷却中的旧目标也应失去锁定"), Sim.GetUnits().LastTargetUnitIndex[0], INDEX_NONE);
	return true;
}

#endif

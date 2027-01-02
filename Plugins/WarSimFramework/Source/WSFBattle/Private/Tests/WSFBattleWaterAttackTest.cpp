// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Hydrology/WSFWaterWorks.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattleWaterAttackTest, "WarSim.M2.Battle.Environment.WaterAttack",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFBattleWaterAttackTest::RunTest(const FString&)
{
	FWSFBattleField25D Field;
	Field.Initialize(4, 2, 200.f, FVector2f(-400.f, -200.f));
	FWSFBattleSimulation Battle;
	if (!TestTrue(TEXT("空场地可装配水攻"), Battle.InitializeBattle(FWSFBattleInitContext(), Field, {}, {})))
	{
		return false;
	}
	FWSFEnvironmentSimulator& Env = Battle.GetEnvironmentSimulator();
	Env.Toggles.bEnableTerrainDeform = true;
	Env.HydrologyConfig.FloodSubSteps = 1;
	FWSFWaterCycleConfig Config;
	Config.bEnabled = true;
	Config.SoilCapacityMm = Config.RetentionMm = 0.f;
	// 两段同处 X=0，各长两米，从东侧反向定义。决堤范围落在其中一段才会让该段泄洪。
	for (int32 Row = 0; Row < 2; ++Row)
	{
		auto& Dam = Config.Works.Items.AddDefaulted_GetRef();
		Dam.Id = Row + 1;
		Dam.Kind = EWSFWaterWorkKind::Dam;
		Dam.First = Dam.Last = FIntPoint(2, Row);
		Dam.Direction = FIntPoint(-1, 0);
		Env.SetWaterDepth(4 * Row, 100.f);
		Env.SetWaterDepth(4 * Row + 1, 100.f);
	}
	FString Error;
	if (!Env.ConfigureWaterCycle(Battle.GetBattleField(), Config, Error)) { return false; }
	FWSFDeterministicRng Random(18);
	Env.Step5Hz(Battle.GetBattleField(), {}, {}, Random);
	FWSFWaterState Baseline;
	if (!TestTrue(TEXT("蓄水静止并保留战前回退点"), Env.IsWaterSleeping() && Env.CaptureWaterState(Baseline))) { return false; }
	const uint32 Revision = Battle.GetTerrainRenderRevision();
	Battle.BreachObstacleRect(FVector2f(20.f, -120.f), FVector2f(60.f, -80.f));
	TestTrue(TEXT("只打到相邻格的内部不影响坝边"), Env.IsWaterSleeping() && Battle.GetTerrainRenderRevision() == Revision);
	Battle.BreachObstacleRect(FVector2f(10.f, -80.f), FVector2f(-10.f, -120.f));
	const auto& Works = Env.GetWaterCycleConfig().Works.Items;
	TestTrue(TEXT("命中第一段后唤醒水面，指令当刻不造水"), !Env.IsWaterSleeping() && Works[0].bBreached
		&& !Works[1].bBreached && Battle.GetTerrainRenderRevision() == Revision + 1 && Env.GetWaterDepth(2) == 0.f);
	Battle.BreachObstacleRect(FVector2f(-10.f, -120.f), FVector2f(10.f, -80.f));
	TestTrue(TEXT("重复决口无效"), Battle.GetTerrainRenderRevision() == Revision + 1);
	Env.Step5Hz(Battle.GetBattleField(), {}, {}, Random);
	TestTrue(TEXT("下一个子步洪峰仅通过决口，来源可追溯至上游库存"),
		Env.GetWaterDepth(2) > 0.f && Env.GetWaterDepth(6) == 0.f && Env.GetWaterDepth(1) < 100.f
		&& Env.GetWaterBudget().ExternalM3 == 0.0 && FMath::Abs(Env.GetWaterBudget().ResidualM3) < 1.e-6);
	TestTrue(TEXT("取消战斗可从原始水情恢复，战斗副本未污染城池"),
		!Baseline.Config.Works.Items[0].bBreached && Env.RestoreWaterState(Battle.GetBattleField(), Baseline, Error)
		&& !Env.GetWaterCycleConfig().Works.Items[0].bBreached && Env.GetWaterDepth(2) == 0.f);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

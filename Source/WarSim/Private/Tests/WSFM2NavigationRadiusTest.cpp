// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2NavigationRadiusTest,
	"WarSim.M2.NavigationRadius",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFM2NavigationRadiusTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(20, 11, 100.0f, FVector2f::ZeroVector);
	FWSFBattleInitContext Context;
	const FWSFFactionId Left(1);
	const FWSFFactionId Right(2);
	Context.LeftSideFactionId = Left;
	Context.RightSideFactionId = Right;
	Context.Environment.FixedTimeOfDayNormalized = 0.5f;

	// 移动类型、坡度限制完全相同，只改变碰撞半径。第三支军团验证同规格复用。
	TMap<FName, FWSFTroopTableRow> Troops;
	Troops.FindOrAdd(TEXT("Small")).CollisionRadius = 30.0f;
	Troops.FindOrAdd(TEXT("Large")).CollisionRadius = 60.0f;
	Context.ParticipatingSquads.Add({FWSFSquadId(1), Left, TEXT("Small"), 1, Field.CellToWorldCenter(3, 3), 0.0f});
	Context.ParticipatingSquads.Add({FWSFSquadId(2), Left, TEXT("Large"), 1, Field.CellToWorldCenter(3, 5), 0.0f});
	Context.ParticipatingSquads.Add({FWSFSquadId(3), Left, TEXT("Small"), 1, Field.CellToWorldCenter(3, 7), 0.0f});
	Context.ParticipatingSquads.Add({FWSFSquadId(4), Right, TEXT("Small"), 1, Field.CellToWorldCenter(16, 5), 180.0f});

	FWSFBattleSimulation Sim;
	Sim.SetOpponentAIDirector(nullptr);
	Sim.InitializeBattle(Context, Field, Troops, {});
	FWSFObstacleField25D& Obstacles = Sim.GetObstacleFieldMutable();
	// 门洞宽 110cm，墙厚 10cm。门两侧格心均可站立，唯有跨格时才会碰到邻桶中的门框。
	for (const float Y : {247.5f, 852.5f})
	{
		Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
			Field, FVector2f(1000.0f, Y), FVector2f(5.0f, 247.5f)));
	}
	const FVector2f A = Field.CellToWorldCenter(9, 5);
	const FVector2f B = Field.CellToWorldCenter(10, 5);
	FWSFMovementBodySpec Body;
	Body.Radius = 60.0f;
	TestTrue(TEXT("门两端均可站立"), Obstacles.IsFree(Field, A, Body) && Obstacles.IsFree(Field, B, Body));
	TestFalse(TEXT("宽体无法穿门"), Obstacles.IsCorridorClear(Field, A, B, Body));
	Body.Radius = 30.0f;
	TestTrue(TEXT("窄体可以穿门"), Obstacles.IsCorridorClear(Field, A, B, Body));

	Sim.StartCombat();
	Sim.StepFixedTick(1.0f / 30.0f);
	const FWSFFlowField25D& Small = Sim.GetSquadFlowField(FWSFSquadId(1));
	const FWSFFlowField25D& Large = Sim.GetSquadFlowField(FWSFSquadId(2));
	TestTrue(TEXT("相同体型共享流场"), &Small == &Sim.GetSquadFlowField(FWSFSquadId(3)));
	TestTrue(TEXT("不同体型独立寻路"), &Small != &Large);
	TestTrue(TEXT("窄体能从门左侧抵达敌军"), Small.IsCellReachable(9, 5));
	TestTrue(TEXT("宽体在门右侧有合法目标"), Large.IsCellReachable(10, 5));
	TestFalse(TEXT("宽体不会被引向过窄的门洞"), Large.IsCellReachable(9, 5));
	TestFalse(TEXT("宽体不能贴地图边界站立"), Large.IsCellReachable(19, 5));
	return true;
}

#endif

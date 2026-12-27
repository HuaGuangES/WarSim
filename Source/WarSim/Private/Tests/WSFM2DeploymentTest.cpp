// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2DeploymentClearanceTest,
	"WarSim.M2.DeploymentSlotClearance",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFM2DeploymentClearanceTest::RunTest(const FString& Parameters)
{
	// 三人横列，正向朝向 +X，末位成员位于锚点右侧 100 厘米。
	FWSFBattleField25D Field;
	Field.Initialize(30, 12, 100.0f, FVector2f::ZeroVector);
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	const FWSFSquadId SquadId(1);
	const FVector2f Start(350.0f, 550.0f);
	const FVector2f Target(850.0f, 550.0f);
	const FName RowName(TEXT("DeploymentTest"));
	TMap<FName, FWSFTroopTableRow> Troops;
	FWSFTroopTableRow& Row = Troops.Add(RowName);
	Row.CollisionRadius = 25.0f;
	Row.FormationSlotSpacing = 100.0f;
	Context.ParticipatingSquads.Add({SquadId, Context.LeftSideFactionId, RowName, 3, Start, 0.0f});
	Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, RowName, 1, FVector2f(2650.0f, 550.0f), 180.0f});
	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Context, Field, Troops, {});
	const FWSFUnitSoA& Units = Sim.GetUnits();
	const FWSFSquadRuntime& Squad = Sim.GetSquads()[0];
	const auto InitialPositions = Units.Pos2D;
	const auto InitialPrevious = Units.PrevPos2D;

	// 障碍偏离末位槽心 20 厘米，仅碰撞圆盘与其相交。点查询和锚点查询均无法发现。
	FWSFObstacleField25D& Obstacles = Sim.GetObstacleFieldMutable();
	const FWSFObstacleId Post = Obstacles.AddObstacle(Field,
		FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Target + FVector2f(20.0f, 100.0f), 8.0f));
	TestFalse(TEXT("末位圆盘受阻时拒绝整队移动"), Sim.SetSquadDeploymentPosition(SquadId, Target));
	TestTrue(TEXT("失败后锚点、前排和前帧位置均保持不变"),
		Squad.AnchorPos2D == Start && Units.Pos2D == InitialPositions && Units.PrevPos2D == InitialPrevious);
	Obstacles.RemoveObstacle(Field, Post);

	// 战前修改环境后，不等流场刷新便立即重新尝试部署。
	const FVector2f Wall = Target + FVector2f(0.0f, 100.0f);
	Sim.GetEnvironmentSimulator().SetHydraulicWallRect(Field, Wall, Wall, true);
	TestFalse(TEXT("末位落在水工禁行格时拒绝布阵"), Sim.SetSquadDeploymentPosition(SquadId, Target));
	Sim.GetEnvironmentSimulator().SetHydraulicWallRect(Field, Wall, Wall, false);
	TestTrue(TEXT("移除阻挡后可部署"), Sim.SetSquadDeploymentPosition(SquadId, Target));
	TestTrue(TEXT("部署后末位位置正确且不产生瞬移速度"),
		Units.Pos2D[2].Equals(Wall, 0.001f) && Units.PrevPos2D[2] == Units.Pos2D[2] && Units.Vel2D[2].IsZero());

	// 在锋矢阵末位设置障碍，确保失败时没有提前写回新阵型或槽位表。
	FWSFSquadRuntime Wedge = Squad;
	Wedge.Formation = EWSFFormationType::ChargeWedge;
	Wedge.RebuildFormationSlots();
	const auto OriginalOffsets = Squad.LocalSlotOffsets;
	const auto OriginalIndices = Units.SlotIndexInSquad;
	const auto DeployedPositions = Units.Pos2D;
	const FWSFObstacleId Blocker = Obstacles.AddObstacle(Field,
		FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, Target + Wedge.LocalSlotOffsets.Last(), 8.0f));
	TestFalse(TEXT("战前变阵同样检查末位净空"), Sim.SetSquadFormation(SquadId, Wedge.Formation));
	TestTrue(TEXT("变阵失败保留原阵型、槽位及所有位置"), Squad.Formation == EWSFFormationType::CloseLine
		&& Squad.LocalSlotOffsets == OriginalOffsets && Units.SlotIndexInSquad == OriginalIndices
		&& Units.Pos2D == DeployedPositions);
	Obstacles.RemoveObstacle(Field, Blocker);
	TestTrue(TEXT("解除阻挡后可切换锋矢阵"), Sim.SetSquadFormation(SquadId, Wedge.Formation));
	return true;
}

#endif

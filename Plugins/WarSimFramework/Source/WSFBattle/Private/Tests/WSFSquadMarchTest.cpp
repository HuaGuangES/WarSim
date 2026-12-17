// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFSquadMarch.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 不加载关卡或表现资源，在空战场直接验证布阵指令与正式运动学的连接。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSquadMarchTest, "WarSim.M2.Battle.DeploymentMarch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSquadMarchTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(31, 13, 100, FVector2f(-1550, -650));
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	const FName Name(TEXT("March"));
	const FWSFSquadId First(1), Second(2);
	Context.ParticipatingSquads.Add({ First, Context.LeftSideFactionId, Name, 1, FVector2f(-600, 0), 0 });
	Context.ParticipatingSquads.Add({ Second, Context.LeftSideFactionId, Name, 1, FVector2f(0, 0), 0 });
	FWSFBattleSimulation Battle;
	if (!TestTrue(TEXT("同阵营独立部署"), Battle.InitializeBattle(Context, Field, {{ Name, FWSFTroopTableRow() }}, {})))
	{
		return false;
	}

	constexpr float Dt = 1.0f / 30;
	FWSFSquadMarch Orders[2];
	const FVector2f Goal(900, 0);
	TestTrue(TEXT("下达第一道军令"), Battle.PlanSquadMarch(First, Goal, Orders[0]));
	TestFalse(TEXT("越界目标保留原指令"), Battle.PlanSquadMarch(First, FVector2f(2500, 0), Orders[0]));
	TestFalse(TEXT("拒绝未初始化指令"), Battle.StepDeploymentMarch(MakeArrayView(Orders), Dt));
	Battle.PlanSquadMarch(First, Goal, Orders[1]);
	TestFalse(TEXT("拒绝同帧重复军令"), Battle.StepDeploymentMarch(MakeArrayView(Orders), Dt));
	auto One = MakeArrayView(Orders, 1);
	TestFalse(TEXT("无效步长"), Battle.StepDeploymentMarch(One, 0));
	const auto& Units = Battle.GetUnits();
	TestTrue(TEXT("拒绝时没有部分位移"), Units.Pos2D[0] == FVector2f(-600, 0));

	// 指令下达后才增加屏障。临时无路保留目标，开路后无需重新发令。
	auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f(-300, 0),
		FVector2f(40, 650), 0, -100, 300);
	const auto Id = Battle.GetObstacleFieldMutable().AddObstacle(Field, Wall);
	if (!TestTrue(TEXT("障碍变更后重新规划"), Battle.StepDeploymentMarch(One, Dt)))
	{
		return false;
	}
	TestFalse(TEXT("封路后不可达"), Orders[0].GetMembers()[0].Route.IsSuccess());
	Battle.GetObstacleFieldMutable().SetObstacleEnabled(Field, Id, false);
	bool bPushed = false;
	for (int32 I = 0; I < 100; ++I)
	{
		Battle.StepDeploymentMarch(One, Dt);
		bPushed |= Orders[0].GetMembers()[0].bPushed;
	}
	TestTrue(TEXT("未下令的友军仍受推挤"), bPushed && Units.Pos2D[1].SizeSquared() > 1);
	TestTrue(TEXT("被动推挤同步友军中心"), Battle.GetSquads()[1].AnchorPos2D.Equals(Units.Pos2D[1], 0.1f));
	TestTrue(TEXT("被动推挤保留友军目标"), Battle.GetSquads()[1].TargetAnchorPos2D == FVector2f::ZeroVector);
	TestTrue(TEXT("位置快照来自战局"), Orders[0].GetMembers()[0].Position == Units.Pos2D[0]);
	TestEqual(TEXT("不消耗战斗时间"), Battle.GetElapsedCombatSeconds(), 0.0f);

	Battle.PlanSquadMarch(Second, FVector2f(200, 400), Orders[1]);
	TestTrue(TEXT("同帧处理两个军团"), Battle.StepDeploymentMarch(MakeArrayView(Orders), Dt));
	TestTrue(TEXT("切换到交战阶段"), Battle.StartCombat());
	TestFalse(TEXT("交战后禁止布阵期位移"), Battle.StepDeploymentMarch(One, Dt));
	TestFalse(TEXT("交战后禁止布阵期指令"), Battle.PlanSquadMarch(First, Goal, Orders[0]));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

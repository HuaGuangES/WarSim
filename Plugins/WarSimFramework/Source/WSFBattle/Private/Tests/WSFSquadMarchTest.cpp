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

/** 布阵时队伍沿纵向进场，再在行军途中临时封路，检查最终阵型及预览使用的进场方向。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchHeadingTest, "WarSim.M2.Battle.MarchHeading",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFMarchHeadingTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(61, 51, 100, FVector2f(-3050, -2550));
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	const FName Name(TEXT("March"));
	const FWSFSquadId Id(1);
	Context.ParticipatingSquads.Add({Id, Context.LeftSideFactionId, Name, 3, FVector2f(-1400, -1300), 0});
	FWSFTroopTableRow Troop;
	auto* Behavior = NewObject<UWSFBehaviorProfile>();
	Behavior->SetupEscort();
	Troop.BehaviorProfile = Behavior;
	auto* Formation = NewObject<UWSFFormationProfile>();
	Formation->Layout = EWSFSlotLayout::Line;
	auto* Group = NewObject<UWSFGroupDefinition>();
	Group->LeaderSquadNumber = 1;
	Group->Squads.Add({1, FVector2D::ZeroVector, Formation});
	FWSFBattleSimulation Battle;
	FString Error;
	if (!TestTrue(TEXT("创建带领袖的横阵"), Battle.InitializeBattle(Context, Field, {{Name, Troop}}, {})
		&& Battle.ConfigureGroup(*Group, Error)))
	{
		return false;
	}
	const auto& Units = Battle.GetUnits();
	const auto& Squad = Battle.GetSquads()[0];
	const FVector2f Goal = Units.Pos2D[0] + FVector2f(0, 1600);
	FWSFSquadMarch Preview;
	if (!TestTrue(TEXT("仅预览不改变队伍朝向"), Battle.PlanSquadMarch(Id, Goal, Preview) && Squad.FacingRad == 0.0f
		&& FMath::IsNearlyEqual(Preview.GetArrivalHeading(), UE_HALF_PI, 0.001f)))
	{
		return false;
	}
	if (!TestTrue(TEXT("正式发令采用同一组进场槽位"), Battle.RequestSquadMarch(Id, Goal)
		&& Battle.GetSquadMarch(Id)->GetArrivalHeading() == Preview.GetArrivalHeading()))
	{
		return false;
	}
	for (int32 I = 0; I < 420; ++I)
	{
		Battle.StepFixedTick(1.0f / 30.0f);
	}
	for (const auto& Row : Battle.GetSquadMarch(Id)->GetMembers())
	{
		TestTrue(TEXT("停稳后仍面向进场方向，横排在领袖身后"), Row.IsArrived()
			&& (Row.UnitIndex == 0 || FMath::IsNearlyEqual(Row.Position.Y, Goal.Y - Formation->RowSpacing, 0.2f)));
	}
	TestTrue(TEXT("原地改令不旋回部署轴"), Battle.RequestSquadMarch(Id, Goal)
		&& Squad.FacingRad == Preview.GetArrivalHeading());
	const FVector2f Next = Goal + FVector2f(2700, 0);
	if (!TestTrue(TEXT("同队向正东继续前进"), Battle.RequestSquadMarch(Id, Next)))
	{
		return false;
	}
	const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Goal + FVector2f(1350, 0),
		FVector2f(80, 600), 0, -100, 300);
	Battle.GetObstacleFieldMutable().AddObstacle(Field, Wall);
	Battle.StepFixedTick(1.0f / 30.0f);
	const auto& Route = Battle.GetSquadMarch(Id)->GetMembers()[0].Route;
	if (!TestTrue(TEXT("封路后按绕行折线规划"), Route.IsSuccess() && Route.Waypoints.Num() > 1))
	{
		return false;
	}
	const auto End = (Next - Route.Waypoints.Last(1)).GetSafeNormal();
	const FVector2f Facing(WSFFloatMath::CosRad(Squad.FacingRad), WSFFloatMath::SinRad(Squad.FacingRad));
	TestTrue(TEXT("槽位沿最后进场路段旋转，不沿起终点连线"), FMath::Abs(Facing.Y) > 0.1f
		&& FVector2f::DotProduct(Facing, End) > 0.999f);
	const float Before = Squad.FacingRad;
	TestFalse(TEXT("拒绝无效位置"), Battle.RequestSquadMarch(Id, FVector2f(-5000, 0)));
	TestTrue(TEXT("失败后军令和角度都不变"), Battle.GetSquadMarch(Id)->GetGoal() == Next && Squad.FacingRad == Before);

	TestTrue(TEXT("无领袖时同样按进场方向排布"), Battle.SetGroupLeader(Id, INDEX_NONE)
		&& Battle.RequestSquadMarch(Id, Squad.AnchorPos2D - FVector2f(0, 800))
		&& FMath::IsNearlyEqual(Squad.FacingRad, -UE_HALF_PI, 0.001f));
	return true;
}

/** 战中未接敌的军团仍能按行进方向结阵。向后脱离接触时不让后排越过前排。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatArrivalTest, "WarSim.M2.Battle.CombatArrival",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCombatArrivalTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(61, 41, 100, FVector2f(-3050, -2050));
	const FWSFSquadId First(1), Second(2);
	const FName Name(TEXT("March"));
	for (const bool bLeader : {true, false})
	{
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.ParticipatingSquads.Add({First, Context.LeftSideFactionId, Name, 1, FVector2f(-500, -500), 0});
		Context.ParticipatingSquads.Add({Second, Context.LeftSideFactionId, Name, 1, FVector2f(-500, 500), 0});
		Context.ParticipatingSquads.Add({FWSFSquadId(3), Context.RightSideFactionId, Name, 1, FVector2f(-360, -500), 180});
		auto* Behavior = NewObject<UWSFBehaviorProfile>();
		Behavior->SetupEscort();
		FWSFTroopTableRow Troop;
		Troop.BehaviorProfile = Behavior;
		Troop.AttackRange = 160.0f;
		FWSFBattleSimulation Battle;
		if (!Battle.InitializeBattle(Context, Field, {{Name, Troop}}, {}))
		{
			return false;
		}
		for (const auto Id : {First, Second})
		{
			auto* Group = NewObject<UWSFGroupDefinition>();
			Group->LeaderSquadNumber = bLeader ? Id.GetIndex() : 0;
			Group->Squads.Add({Id.Value, FVector2D::ZeroVector, NewObject<UWSFFormationProfile>()});
			FString Error;
			if (!TestTrue(TEXT("分别建立独立军团"), Battle.ConfigureGroup(*Group, Error)))
			{
				return false;
			}
		}
		const TArray<FWSFSquadId> Both = {First, Second};
		if (!TestTrue(TEXT("交战首帧下达联合军令"), Battle.StartCombat() && Battle.RequestSquadsMarch(Both, FVector2f(-1800, 0))))
		{
			return false;
		}
		const auto* Retreat = Battle.GetSquadMarch(First);
		const auto* Travel = Battle.GetSquadMarch(Second);
		TestTrue(TEXT("已贴敌的军团保持正面后撤"), Retreat && FMath::IsNearlyZero(Retreat->GetArrivalHeading()));
		TestTrue(TEXT("同批未贴敌的军团按自己的进场方向转身"), Travel && WSFFloatMath::CosRad(Travel->GetArrivalHeading()) < -0.9f);
	}
	return true;
}

/** 交换框选顺序、尝试无效目标及单独改令，检查一批军令是否完整提交和相互隔离。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFJointMarchTest, "WarSim.M2.Battle.JointMarch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFJointMarchTest::RunTest(const FString& Parameters)
{
	FWSFBattleField25D Field;
	Field.Initialize(51, 35, 100, FVector2f(-2550, -1750));
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	const FName Name(TEXT("March"));
	const FWSFSquadId First(1), Second(2), Enemy(3);
	Context.ParticipatingSquads.Add({First, Context.LeftSideFactionId, Name, 3, FVector2f(-1200, -700), 0});
	Context.ParticipatingSquads.Add({Second, Context.LeftSideFactionId, Name, 5, FVector2f(-1200, 700), 0});
	Context.ParticipatingSquads.Add({Enemy, Context.RightSideFactionId, Name, 1, FVector2f(2100, 0), 180});
	FWSFBattleSimulation Battle;
	const TArray<FWSFSquadId> Both = {First, Second};
	const FVector2f Goal(900, 0);
	if (!TestTrue(TEXT("多支友军接受同一集结点"),
		Battle.InitializeBattle(Context, Field, {{Name, FWSFTroopTableRow()}}, {}) && Battle.RequestSquadsMarch(Both, Goal)
		&& Battle.GetSquadMarch(First) && Battle.GetSquadMarch(Second)))
	{
		return false;
	}

	const auto Left = Battle.GetSquadMarch(First)->GetGoal();
	const auto Right = Battle.GetSquadMarch(Second)->GetGoal();
	TestTrue(TEXT("保持两队原有次序"), Left.Y < Right.Y);
	const auto& Units = Battle.GetUnits();
	for (const auto& A : Battle.GetSquadMarch(First)->GetMembers())
	{
		for (const auto& B : Battle.GetSquadMarch(Second)->GetMembers())
		{
			TestTrue(TEXT("两军团最终圆盘互不重叠"), FVector2f::DistSquared(Left + A.Offset, Right + B.Offset)
				> FMath::Square(Units.Radius[A.UnitIndex] + Units.Radius[B.UnitIndex]));
		}
	}

	const TArray<FWSFSquadId> Reversed = {Second, First};
	const TArray<FWSFSquadId> Duplicate = {First, First};
	const TArray<FWSFSquadId> Mixed = {First, Enemy};
	TestTrue(TEXT("反向选择时两队不换位"), Battle.RequestSquadsMarch(Reversed, Goal)
		&& Battle.GetSquadMarch(First)->GetGoal() == Left && Battle.GetSquadMarch(Second)->GetGoal() == Right);
	TestFalse(TEXT("拒绝重复军团"), Battle.RequestSquadsMarch(Duplicate, FVector2f::ZeroVector));
	TestFalse(TEXT("拒绝混合阵营"), Battle.RequestSquadsMarch(Mixed, FVector2f::ZeroVector));
	TestFalse(TEXT("墙角无法容纳整批军团"), Battle.RequestSquadsMarch(Both, FVector2f(2549, 1749)));
	TestTrue(TEXT("拒绝时全部保留旧令"), Battle.GetSquadMarch(First)->GetGoal() == Left
		&& Battle.GetSquadMarch(Second)->GetGoal() == Right && !Battle.GetSquadMarch(Enemy));
	TestTrue(TEXT("单独改令不影响同批友军"), Battle.RequestSquadMarch(First, FVector2f(-400, -800))
		&& Battle.GetSquadMarch(Second)->GetGoal() == Right);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

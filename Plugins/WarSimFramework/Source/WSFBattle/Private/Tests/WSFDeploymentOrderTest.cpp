// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFBattleWorldSubsystem.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tags/WSFUnitTags.h"

/**
 * @file WSFDeploymentOrderTest.cpp
 * @brief 在独立仿真与游戏世界中分别验证军令的归属、逻辑步、通行版本和阶段交接。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFDeploymentOrderTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
	constexpr float Dt = 1.0f / 30.0f;

	/** 一支持炬军团横穿平地，起点与终点光照范围不相交。 */
	struct FDeployment
	{
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		FName RowName = TEXT("March");
		FWSFTroopTableRow Row;
		FWSFSquadId First{1};
		FWSFSquadId Second{2};
		FVector2f Start{-1200, 0};
		FVector2f Goal{1200, 0};

		explicit FDeployment(int32 Count = 1)
		{
			Field.Initialize(51, 25, 100, FVector2f(-2550, -1250));
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.Environment.FixedTimeOfDayNormalized = 0.0f;
			Row.bCarriesTorchAtNight = true;
			Row.FormationSlotSpacing = 210;
			Row.MovementTypeTag = WSFTags::MoveType::Infantry;
			Context.ParticipatingSquads.Add({ First, Context.LeftSideFactionId, RowName, Count, Start, 0 });
		}

		bool Initialize(FWSFBattleSimulation& Sim) const
		{
			return Sim.InitializeBattle(Context, Field, {{ RowName, Row }}, {});
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentClockTest,
	"WarSim.M2.Battle.DeploymentClock", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentClockTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* System = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestNotNull(TEXT("战术世界子系统"), System) || !TestTrue(TEXT("初始化会话"),
		System->StartNewBattleSession(Scene.Context, Scene.Field, {{ Scene.RowName, Scene.Row }}, {})))
	{
		return false;
	}
	auto& Sim = System->GetSimulation();
	FWSFSquadMarch External;
	TestTrue(TEXT("空命令列表也可刷新布阵"), Sim.RefreshDeploymentMarches());
	TestTrue(TEXT("允许单独预览路线"), Sim.PlanSquadMarch(Scene.First, Scene.Goal, External));
	TestFalse(TEXT("世界托管时拒绝外部批次"), Sim.StepDeploymentMarch(MakeArrayView(&External, 1), Dt));
	if (!TestTrue(TEXT("接受行军"), Sim.RequestSquadMarch(Scene.First, Scene.Goal)))
	{
		return false;
	}

	// 合帧中的第一个逻辑步请求暂停，不能多执行一步，也不能提前扣除剩余逻辑帧。
	const auto& Units = Sim.GetUnits();
	int32 Steps = 0;
	System->OnBattleStep.AddLambda([&]()
	{
		if (++Steps == 1)
		{
			System->SetBattlePaused(true);
		}
	});
	TestFalse(TEXT("运行中不能插入暂停单步"), System->StepPausedBattle());
	System->Tick(4 * Dt);
	TestEqual(TEXT("回调及时暂停"), Steps, 1);
	TestEqual(TEXT("未预扣帧"), System->GetStepAccumulator().CurrentTickIndex, int64(1));
	const FVector2f AfterOne = Units.Pos2D[0];
	TestTrue(TEXT("自动推进保留插值起点"), Units.PrevPos2D[0] == Scene.Start && AfterOne.X > Scene.Start.X);
	TestTrue(TEXT("布阵不覆盖行军动作"), Units.AnimState[0] == EWSFUnitAnimState::March);
	System->Tick(3 * Dt);
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("暂停拒绝额外驱动"), Units.Pos2D[0] == AfterOne);
	TestTrue(TEXT("暂停显式单步"), System->StepPausedBattle());
	TestEqual(TEXT("单步也发布通知"), Steps, 2);
	TestTrue(TEXT("单步不恢复播放"), System->IsBattlePaused() && Units.PrevPos2D[0] == AfterOne && Units.Pos2D[0].X > AfterOne.X);
	TestEqual(TEXT("暂停显示实际终点"), System->GetRenderInterpolationAlpha(), 1.0f);
	System->SetBattleTimeScale(2.0f);
	System->Tick(Dt);
	TestEqual(TEXT("恢复后按双倍速推进"), Steps, 4);
	TestEqual(TEXT("布阵不消耗战斗时间"), Sim.GetElapsedCombatSeconds(), 0.0f);

	for (int32 I = 0; I < 150; ++I)
	{
		System->Tick(Dt);
	}
	const auto* March = Sim.GetSquadMarch(Scene.First);
	TestTrue(TEXT("保留到达快照"), March && March->GetMembers()[0].IsArrived());
	TestFalse(TEXT("离开起点后不再照亮"), Sim.IsWorldPosIlluminated(Scene.Start));
	TestTrue(TEXT("持炬者照亮终点"), Sim.IsWorldPosIlluminated(Scene.Goal));
	TestFalse(TEXT("敌方不再看见起点"), Sim.IsPositionVisibleToFaction(Scene.Start, Scene.Context.RightSideFactionId));
	TestTrue(TEXT("敌方能看见终点"), Sim.IsPositionVisibleToFaction(Scene.Goal, Scene.Context.RightSideFactionId));

	// 在接收逻辑步通知时卸载场景，不能让剩余帧继续写入已清空的会话。
	const int32 BeforeEnd = Steps;
	System->OnBattleStep.AddLambda([System]() { System->EndBattleSession(); });
	System->Tick(3 * Dt);
	TestEqual(TEXT("结束回调中断合帧"), Steps, BeforeEnd + 1);
	TestFalse(TEXT("会话结束"), System->IsBattleActive());
	TestTrue(TEXT("清除军令和单位"), !Sim.GetSquadMarch(Scene.First) && Sim.GetUnits().NumUnits == 0);
	TestEqual(TEXT("战局时钟归零"), System->GetStepAccumulator().CurrentTickIndex, int64(0));
	TestFalse(TEXT("已结束无法单步"), System->StepPausedBattle());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentLifetimeTest,
	"WarSim.M2.Battle.DeploymentLifetime", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentLifetimeTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene(6);
	FWSFBattleSimulation Sim;
	FWSFSquadMarch Old;
	if (!Scene.Initialize(Sim) || !Sim.PlanSquadMarch(Scene.First, Scene.Goal, Old))
	{
		return false;
	}

	// 目标锚点位于边界内，但横向展开的部分成员已经无法站立。
	const FVector2f Edge(2500, 0);
	TestFalse(TEXT("外部批次同样检查全部槽位"), Sim.PlanSquadMarch(Scene.First, Edge, Old));
	TestTrue(TEXT("战局受理有效目标"), Sim.RequestSquadMarch(Scene.First, Scene.Goal));
	FString Reason;
	TestFalse(TEXT("不能部分接受越界目标"), Sim.RequestSquadMarch(Scene.First, Edge, &Reason));
	const auto* March = Sim.GetSquadMarch(Scene.First);
	if (!TestTrue(TEXT("拒绝时保留旧令并解释原因"), March && March->GetGoal() == Scene.Goal && !Reason.IsEmpty()))
	{
		return false;
	}
	TestFalse(TEXT("拒绝两种步进混用"), Sim.StepDeploymentMarch(MakeArrayView(&Old, 1), Dt));
	if (!TestTrue(TEXT("变换阵型"), Sim.SetSquadFormation(Scene.First, EWSFFormationType::ChargeWedge)))
	{
		return false;
	}
	for (int32 I = 0; I < 300; ++I)
	{
		Sim.StepFixedTick(Dt);
	}
	March = Sim.GetSquadMarch(Scene.First);
	if (!TestTrue(TEXT("变阵保留目标"), March && March->GetMembers().Num() == 6))
	{
		return false;
	}
	bool bChanged = false;
	for (int32 I = 0; I < 6; ++I)
	{
		const auto& Member = March->GetMembers()[I];
		bChanged |= !Member.Offset.Equals(Old.GetMembers()[I].Offset, 0.1f);
		TestTrue(TEXT("以新槽位判定到达"), Member.IsArrived() && Member.Position.Equals(
			Scene.Goal + Sim.GetSquads()[0].LocalSlotOffsets[I], 0.1f));
	}
	TestTrue(TEXT("新旧阵型不同"), bChanged);
	TestTrue(TEXT("取消当前指令"), Sim.CancelSquadMarch(Scene.First));
	TestFalse(TEXT("旧阵型的外部军令失效"), Sim.StepDeploymentMarch(MakeArrayView(&Old, 1), Dt));
	TestTrue(TEXT("重新部署前保留独立批次"), Sim.PlanSquadMarch(Scene.First, Scene.Start, Old));
	TestTrue(TEXT("选择新目标"), Sim.RequestSquadMarch(Scene.First, Scene.Start));
	TestFalse(TEXT("非法重新部署"), Sim.SetSquadDeploymentPosition(Scene.First, Scene.Goal));
	TestNotNull(TEXT("失败部署保留原令"), Sim.GetSquadMarch(Scene.First));
	TestTrue(TEXT("有效重新部署"), Sim.SetSquadDeploymentPosition(Scene.First, Scene.Start));
	TestNull(TEXT("成功部署取消旧令"), Sim.GetSquadMarch(Scene.First));
	TestFalse(TEXT("重新部署使外部军令失效"), Sim.StepDeploymentMarch(MakeArrayView(&Old, 1), Dt));
	TestTrue(TEXT("重开前重新规划"), Sim.PlanSquadMarch(Scene.First, Scene.Goal, Old));
	TestTrue(TEXT("重新初始化"), Scene.Initialize(Sim));
	TestFalse(TEXT("重开后旧局相同编号不能复用"), Sim.StepDeploymentMarch(MakeArrayView(&Old, 1), Dt));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentBatchTest,
	"WarSim.M2.Battle.DeploymentBatch", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentBatchTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	const FVector2f Offset(0, 500);
	Scene.Context.ParticipatingSquads.Add({ Scene.Second, Scene.Context.LeftSideFactionId,
		Scene.RowName, 1, Scene.Start + Offset, 0 });
	FWSFBattleSimulation Sim;
	FWSFSquadMarch Preview;
	if (!TestTrue(TEXT("两军同行"), Scene.Initialize(Sim)
		&& Sim.PlanSquadMarch(Scene.Second, Scene.Goal + Offset, Preview)
		&& Sim.RequestSquadMarch(Scene.First, Scene.Goal)
		&& Sim.RequestSquadMarch(Scene.Second, Scene.Goal + Offset)))
	{
		return false;
	}

	const auto& Units = Sim.GetUnits();
	Sim.StepFixedTick(Dt);
	const auto FirstPosition = Units.Pos2D[0];
	TestTrue(TEXT("并排行军只推进一次"), FirstPosition.X > Scene.Start.X
		&& Units.Pos2D[1].Equals(FirstPosition + Offset, 0.01f)
		&& Units.PrevPos2D[0] == Scene.Start && Units.PrevPos2D[1] == Scene.Start + Offset);
	TestTrue(TEXT("撤销第一军团指令"), Sim.CancelSquadMarch(Scene.First));
	Sim.StepFixedTick(Dt);
	const auto* Second = Sim.GetSquadMarch(Scene.Second);
	TestTrue(TEXT("只保留第二军团位移和快照"), !Sim.GetSquadMarch(Scene.First) && Units.Pos2D[0] == FirstPosition
		&& Units.Pos2D[1].X > FirstPosition.X && Second && Second->GetMembers()[0].Position == Units.Pos2D[1]);
	TestTrue(TEXT("撤销最后一道军令"), Sim.CancelSquadMarch(Scene.Second));
	TestFalse(TEXT("不能执行自动行军前的预览"), Sim.StepDeploymentMarch(MakeArrayView(&Preview, 1), Dt));
	TestTrue(TEXT("重新规划后恢复独立步进"), Sim.PlanSquadMarch(Scene.Second, Scene.Goal + Offset, Preview)
		&& Sim.StepDeploymentMarch(MakeArrayView(&Preview, 1), Dt));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentNavigationTest,
	"WarSim.M2.Battle.DeploymentNavigation", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentNavigationTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	auto* Blocked = NewObject<UWSFTerrainProfile>();
	Blocked->TraversalCostByMoveType.Add(Scene.Row.MovementTypeTag, -1.0f);
	Scene.Context.TerrainPalette.Add(NewObject<UWSFTerrainProfile>());
	Scene.Context.TerrainPalette.Add(Blocked);
	FWSFBattleSimulation Sim;
	if (!Scene.Initialize(Sim))
	{
		return false;
	}
	auto SetStrip = [&Sim](uint8 Terrain)
	{
		auto& Field = Sim.GetBattleFieldMutable();
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			Field.GetCellMutable(25, Y).TerrainPaletteIndex = Terrain;
		}
	};
	auto HasRoute = [&]()
	{
		const auto* March = Sim.GetSquadMarch(Scene.First);
		return March && March->GetMembers()[0].Route.IsSuccess();
	};
	SetStrip(1);
	TestTrue(TEXT("暂时无路仍接受军令"), Sim.RequestSquadMarch(Scene.First, Scene.Goal));
	TestFalse(TEXT("禁行地表隔断"), HasRoute());
	SetStrip(0);
	TestTrue(TEXT("编辑地表立即标记旧流场"), Sim.IsSquadMarchDirty(Scene.First));
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("恢复地表后自动续行"), HasRoute() && Sim.GetUnits().Pos2D[0].X > Scene.Start.X);
	SetStrip(1);
	TestTrue(TEXT("暂停期间可刷新"), Sim.RefreshDeploymentMarches());
	TestFalse(TEXT("暂停也能立即识别断路"), HasRoute());
	Blocked->TraversalCostByMoveType.Add(Scene.Row.MovementTypeTag, 1.0f);
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("地表代价热更新后续行"), HasRoute());

	// 水深编辑只改变环境，不能依赖障碍场的修订号。相同通行代价的重复刷新不应重算路线。
	auto& Env = Sim.GetEnvironmentSimulator();
	const auto& Field = Sim.GetBattleField();
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		Env.SetWaterDepth(Field, 25, Y, 600);
	}
	TestTrue(TEXT("水深变更使导航待刷新"), Sim.IsSquadMarchDirty(Scene.First));
	Sim.StepFixedTick(Dt);
	TestFalse(TEXT("深水截断路线"), HasRoute());
	const uint64 Revision = Env.GetHazardCostRevision();
	Env.SetWaterDepth(Field, 25, 0, 800);
	Env.RefreshHazardCosts(Field);
	TestEqual(TEXT("禁行状态未变时不增加代价版本"), Env.GetHazardCostRevision(), Revision);
	TestFalse(TEXT("不重复失效"), Sim.IsSquadMarchDirty(Scene.First));
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		Env.SetWaterDepth(Field, 25, Y, 0);
	}
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("退水后原令可继续"), HasRoute());

	const auto Gate = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f::ZeroVector,
		FVector2f(40, 1250), 0, -100, 300);
	auto& Obstacles = Sim.GetObstacleFieldMutable();
	const auto Handle = Obstacles.AddObstacle(Field, Gate);
	TestTrue(TEXT("关门后旧流场不可展示"), Sim.IsSquadMarchDirty(Scene.First));
	TestTrue(TEXT("关门后重规划"), Sim.RefreshDeploymentMarches());
	TestFalse(TEXT("门关闭时保留目标"), HasRoute());
	Obstacles.SetObstacleEnabled(Field, Handle, false);
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("开门后自动恢复"), HasRoute() && !Sim.IsSquadMarchDirty(Scene.First));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentTransitionTest,
	"WarSim.M2.Battle.DeploymentTransition", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentTransitionTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	Scene.Context.ParticipatingSquads.Add({ Scene.Second, Scene.Context.RightSideFactionId, Scene.RowName, 1, Scene.Goal, 180 });
	FWSFBattleSimulation Sim;
	if (!Scene.Initialize(Sim) || !Sim.RequestSquadMarch(Scene.First, FVector2f(-2200, 0)))
	{
		return false;
	}
	Sim.StepFixedTick(Dt);
	const auto& Units = Sim.GetUnits();
	const auto& Squad = Sim.GetSquads()[0];
	const float AtStart = Units.Pos2D[0].X;
	TestTrue(TEXT("开战前向后行军"), AtStart < Scene.Start.X && Squad.TargetAnchorPos2D.X < AtStart);
	TestTrue(TEXT("途中开战"), Sim.StartCombat());
	TestNull(TEXT("开战使行军指令失效"), Sim.GetSquadMarch(Scene.First));
	TestTrue(TEXT("交战目标从实际重心起算"), Squad.TargetAnchorPos2D == Squad.AnchorPos2D);
	for (int32 I = 0; I < 15; ++I)
	{
		Sim.StepFixedTick(Dt);
	}
	TestTrue(TEXT("全军推进不继承布阵后撤目标"), Units.Pos2D[0].X > AtStart);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

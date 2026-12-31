// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFBattleWorldSubsystem.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Tags/WSFBattleTags.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentManagedClockTest,
	"WarSim.M2.Battle.DeploymentManagedClock", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentManagedClockTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	Scene.Context.ParticipatingSquads.Add({ Scene.Second, Scene.Context.RightSideFactionId, Scene.RowName, 1, Scene.Goal, 180 });
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* System = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!System || !System->StartNewBattleSession(Scene.Context, Scene.Field, {{ Scene.RowName, Scene.Row }}, {}))
	{
		return false;
	}

	auto& Sim = System->GetSimulation();
	int32 Events = 0;
	const auto Ticket = System->OnBattleStep.AddLambda([&Events]() { ++Events; });
	System->SetBattlePaused(true);
	if (!TestTrue(TEXT("无行军令时直接开战"), System->BeginCombatPhase()))
	{
		return false;
	}
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("原生步进不能绕过暂停"), Sim.GetElapsedCombatSeconds() == 0 && Events == 0
		&& System->GetStepAccumulator().CurrentTickIndex == 0);
	TestTrue(TEXT("通过子系统单步，时间与事件同步"), System->StepPausedBattle() && Events == 1
		&& Sim.GetElapsedCombatSeconds() == Dt && System->GetStepAccumulator().CurrentTickIndex == 1);
	System->SetBattlePaused(false);
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("播放期间也不接受第二个时钟"), Sim.GetElapsedCombatSeconds() == Dt && Events == 1);
	System->OnBattleStep.Remove(Ticket);

	FWSFBattleSimulation Independent;
	if (!Scene.Initialize(Independent) || !Independent.StartCombat())
	{
		return false;
	}
	Independent.StepFixedTick(Dt);
	TestEqual(TEXT("独立仿真可直接步进"), Independent.GetElapsedCombatSeconds(), Dt);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentPreviewTest,
	"WarSim.M2.Battle.DeploymentPreview", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentPreviewTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	auto* Surface = NewObject<UWSFTerrainProfile>();
	Surface->TraversalCostByMoveType.Add(Scene.Row.MovementTypeTag, -1.0f);
	Scene.Context.TerrainPalette.Add(NewObject<UWSFTerrainProfile>());
	Scene.Context.TerrainPalette.Add(Surface);
	FWSFBattleSimulation Sim;
	const FWSFBattleSimulation& ReadOnly = Sim;
	FWSFSquadMarch Preview;
	if (!Scene.Initialize(Sim) || !Sim.PlanSquadMarch(Scene.First, Scene.Start, Preview)
		|| !Sim.RequestSquadMarch(Scene.First, Scene.Start))
	{
		return false;
	}

	const auto& Field = Sim.GetBattleField();
	const FIntPoint Cell = Field.WorldToCell(Scene.Goal);
	const int32 Index = Field.GetCellIndex(Cell.X, Cell.Y);
	auto& Env = Sim.GetEnvironmentSimulator();
	auto RejectAndKeep = [&]()
	{
		return !ReadOnly.PlanSquadMarch(Scene.First, Scene.Goal, Preview)
			&& !Sim.PlanSquadMarch(Scene.First, Scene.Goal, Preview)
			&& !Sim.RequestSquadMarch(Scene.First, Scene.Goal)
			&& Preview.GetGoal() == Scene.Start && Sim.GetSquadMarch(Scene.First)->GetGoal() == Scene.Start;
	};
	Env.SetWaterDepth(Index, 600);
	TestTrue(TEXT("目标刚被淹没，预览与正式下令都保留旧目标"), RejectAndKeep());
	Env.SetWaterDepth(Index, 0);
	Sim.GetBattleFieldMutable().GetCellMutable(Cell).TerrainPaletteIndex = 1;
	TestTrue(TEXT("同帧变为禁行地表"), RejectAndKeep());
	Surface->TraversalCostByMoveType.Add(Scene.Row.MovementTypeTag, 1.0f);
	TestTrue(TEXT("旧调色板不能用于只读预览"), !ReadOnly.PlanSquadMarch(Scene.First, Scene.Goal, Preview));
	TestTrue(TEXT("刷新后只读、可写与正式入口一致"), Sim.PlanSquadMarch(Scene.First, Scene.Goal, Preview)
		&& ReadOnly.PlanSquadMarch(Scene.First, Scene.Goal, Preview) && Sim.RequestSquadMarch(Scene.First, Scene.Goal));

	// 只修改默认参数，不再写水深。整条水带应同步切换为深水，原军令保留并等待恢复。
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		Env.SetWaterDepth(Field, 25, Y, 80);
	}
	const int32 Middle = Field.GetCellIndex(25, 12);
	TestTrue(TEXT("浅水仍可通过"), Sim.RefreshDeploymentMarches() && !Sim.GetSquadMarch(Scene.First)->GetMembers()[0].IsBlocked());
	const float Wading = Env.GetCellHazardCosts()[Middle];
	Env.DefaultLiquidWadingCostScale *= 2;
	TestTrue(TEXT("涉水倍率修改后重新生成代价"), Sim.IsSquadMarchDirty(Scene.First)
		&& Sim.RefreshDeploymentMarches() && Env.GetCellHazardCosts()[Middle] == 2 * Wading);
	Env.DefaultDeepWaterThreshold = 60;
	TestTrue(TEXT("环境已判深水，行军快照失效"), Env.IsCellDeepLiquidWater(Middle) && Sim.IsSquadMarchDirty(Scene.First));
	TestTrue(TEXT("预览与正式命令都识别新的深水阻断"), Sim.PlanSquadMarch(Scene.First, Scene.Goal, Preview)
		&& Preview.GetMembers()[0].IsBlocked() && Sim.RefreshDeploymentMarches()
		&& Sim.GetSquadMarch(Scene.First)->GetMembers()[0].IsBlocked());
	Env.DefaultDeepWaterThreshold = 120;
	TestTrue(TEXT("阈值恢复后原令续行"), Sim.RefreshDeploymentMarches() && !Sim.GetSquadMarch(Scene.First)->GetMembers()[0].IsBlocked());
	const auto Revision = Env.GetHazardCostRevision();
	Env.ActiveElementPathHazardPenalty += 1;
	TestTrue(TEXT("无活跃元素时刷新不引起多余的路线失效"), Env.AreHazardCostsDirty()
		&& Sim.RefreshDeploymentMarches() && !Env.AreHazardCostsDirty() && Env.GetHazardCostRevision() == Revision);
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFObstacleGroundPlacementTest,
	"WarSim.M2.Battle.ObstacleGroundPlacement", WSFDeploymentOrderTests::Flags)

bool FWSFObstacleGroundPlacementTest::RunTest(const FString&)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	Scene.Context.ParticipatingSquads.Add({Scene.Second, Scene.Context.RightSideFactionId, Scene.RowName, 1, Scene.Goal, 180});
	for (auto& Cell : Scene.Field.Cells) { Cell.BaseHeight = 500.f; }
	FWSFBattleSimulation Sim;
	if (!TestTrue(TEXT("初始化高台战局"), Scene.Initialize(Sim))) { return false; }

	// 输入仍是默认的 0 到 300 厘米。预检须使用提交后的 500 到 750 厘米，否则会把单位压在障碍内。
	const auto& Units = Sim.GetUnits();
	const auto& Obstacles = Sim.GetObstacleField();
	const auto Revision = Obstacles.GetGeometryRevision();
	const auto Before = Units.Pos2D;
	FWSFObstacleShape25D Candidate;
	Candidate.Center2D = Before[0];
	Candidate.GroundHeightCm = 250.f;
	Candidate.Radius = 5000.f;
	TestFalse(TEXT("高台全封闭时拒绝贴地障碍"), Sim.TryPlaceObstacle(Candidate));
	TestTrue(TEXT("失败不移动单位或发布障碍"), Units.Pos2D == Before && Obstacles.GetNumObstacles() == 0
		&& Obstacles.GetGeometryRevision() == Revision);

	Candidate.Radius = 110.f;
	if (!TestTrue(TEXT("缩小障碍后可以腾出合法出口"), Sim.TryPlaceObstacle(Candidate))) { return false; }
	FWSFNavTerrainCostProfile Costs;
	const auto Body = Sim.GetMovementBody(0, Costs);
	TestTrue(TEXT("只移动被覆盖者，当前位置和插值起点都已离开新障碍"), Units.Pos2D[1] == Before[1]
		&& Units.Pos2D[0] == Units.PrevPos2D[0] && !Obstacles.IsFree(Sim.GetBattleField(), Before[0], Body)
		&& Obstacles.IsFree(Sim.GetBattleField(), Units.Pos2D[0], Body));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFObstacleGroundTickTest,
	"WarSim.M2.Battle.ObstacleGroundTick", WSFDeploymentOrderTests::Flags)

bool FWSFObstacleGroundTickTest::RunTest(const FString&)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	Scene.Context.ParticipatingSquads.Add({Scene.Second, Scene.Context.RightSideFactionId, Scene.RowName, 1, Scene.Goal, 180});
	FWSFBattleSimulation Sim;
	if (!TestTrue(TEXT("初始化无行军令战局"), Scene.Initialize(Sim))) { return false; }
	Sim.SetOpponentAIDirector(nullptr);
	FWSFObstacleShape25D Shape;
	Shape.GroundHeightCm = 250.f;
	const auto Handle = Sim.GetObstacleFieldMutable().AddObstacle(Sim.GetBattleField(), Shape);
	const auto& Obstacles = Sim.GetObstacleField();
	const auto& Field = Sim.GetBattleField();

	// 整场等量抬高，排除陡坡屏障本身造成不可达的可能。两次取得写引用也只需重建一次。
	auto Raise = [&](float Height)
	{
		const auto Revision = Obstacles.GetGeometryRevision();
		for (auto& Cell : Sim.GetBattleFieldMutable().Cells) { Cell.BaseHeight = Height; }
		Sim.GetBattleFieldMutable().GetCellMutable(25, 12).BaseHeight = Height;
		Sim.StepFixedTick(0.f);
		TestEqual(TEXT("无效步不提前发布几何"), Obstacles.GetGeometryRevision(), Revision);
		Sim.StepFixedTick(Dt);
		const auto* Updated = Obstacles.FindObstacle(Handle);
		TestTrue(TEXT("无行军令也在第一步同步一次障碍底顶"), Obstacles.GetGeometryRevision() == Revision + 1
			&& Updated && Updated->BottomZ == Height && Updated->TopZ == Height + Shape.GroundHeightCm);
		FWSFSpatialRayHit3D Hit;
		TestTrue(TEXT("高处射线命中原句柄且两军眼线被挡"), Obstacles.RaycastShapes3D(
			{-200.f, 0.f, Height + 100.f}, {200.f, 0.f, Height + 100.f},
			WSFToObstacleMask(EWSFObstacleCollisionLayer::Vision), Hit) && Hit.HitObstacleId == Handle
			&& !Sim.HasUnitSight(0, 1));
	};
	Raise(500.f);
	if (!TestTrue(TEXT("无预设行军令开战"), Sim.StartCombat())) { return false; }
	Raise(1000.f);
	const auto& Flow = Sim.GetSquadFlowField(Scene.First);
	TestTrue(TEXT("首个交战步的流场已经采用新高程"), Flow.IsValidForField(Field)
		&& !Flow.IsWorldPosReachable(Field, Shape.Center2D) && Flow.IsWorldPosReachable(Field, {400.f, 0.f}));
	const auto Revision = Obstacles.GetGeometryRevision();
	Sim.StepFixedTick(Dt);
	TestEqual(TEXT("下一步没有编辑时不重建"), Obstacles.GetGeometryRevision(), Revision);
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

/** 检查自动接敌的物理边界，以及没有战术编组的普通军团能否在交战中按令行动。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatMarchOrderTest,
	"WarSim.M2.Battle.CombatMarchOrder", WSFDeploymentOrderTests::Flags)

bool FWSFCombatMarchOrderTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = 0.5f;
	Scene.Context.ParticipatingSquads[0].DeployOffset2D = FVector2f(-300, 0);
	Scene.Context.ParticipatingSquads.Add({ Scene.Second, Scene.Context.RightSideFactionId, Scene.RowName, 1, FVector2f(300, 0), 180 });
	FWSFBattleSimulation Sim;
	if (!Scene.Initialize(Sim))
	{
		return false;
	}
	const auto& Field = Sim.GetBattleField();
	const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f::ZeroVector,
		FVector2f(40, 1250), 0, -100, 300);
	const auto Handle = Sim.GetObstacleFieldMutable().AddObstacle(Field, Wall);
	Sim.StepFixedTick(Dt);
	TestFalse(TEXT("隔墙不触发接敌"), Sim.HasEnemyContact(Scene.First, 800));
	TestTrue(TEXT("开门"), Sim.SetDeploymentObstacleEnabled(Handle, false));
	TestFalse(TEXT("距离不足不触发"), Sim.HasEnemyContact(Scene.First, 599));
	TestTrue(TEXT("通路内按成员实际距离接敌"), Sim.HasEnemyContact(Scene.First, 601));
	if (!TestTrue(TEXT("交战接受军团目标"), Sim.StartCombat() && Sim.RequestSquadMarch(Scene.First, Scene.Start)))
	{
		return false;
	}
	for (int32 Step = 0; Step < 15; ++Step)
	{
		Sim.StepFixedTick(Dt);
	}
	const auto& Units = Sim.GetUnits();
	TestTrue(TEXT("受令军团后撤，对面仍自主推进"), Units.Pos2D[0].X < -330 && Units.Pos2D[1].X < 270);
	TestTrue(TEXT("鸣金撤销尚未完成的军令"), Sim.IssueMacroCommand(Scene.Context.LeftSideFactionId,
		EWSFMacroCommandType::SoundRetreat, true) && !Sim.GetSquadMarch(Scene.First));
	TestFalse(TEXT("撤退时不能反向改令"), Sim.RequestSquadMarch(Scene.First, Scene.Goal));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFInitialFormationTest,
	"WarSim.M2.Battle.DeploymentFormation", WSFDeploymentOrderTests::Flags)

bool FWSFInitialFormationTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene(2);
	Scene.Row.CollisionRadius = 40;
	Scene.Row.FormationSlotSpacing = 70;
	Scene.Context.bStrictDeployment = true;
	auto& First = Scene.Context.ParticipatingSquads[0];
	First.InitialFormation = EWSFFormationType::LooseSkirmish;
	First.InitialFacingYaw = 90;
	FWSFBattleSimulation Sim;
	if (!TestTrue(TEXT("以最终疏阵入场"), Scene.Initialize(Sim)))
	{
		return false;
	}
	const auto& Units = Sim.GetUnits();
	TestEqual(TEXT("重叠检查使用最终槽位"), Sim.GetInitialOverlapCount(), 0);
	TestEqual(TEXT("间距随疏阵与朝向旋转"), FMath::Abs(Units.Pos2D[0].X - Units.Pos2D[1].X), 101.5f, 0.01f);
	TestTrue(TEXT("初始快照以部署坐标为准"), Units.PrevPos2D == Units.Pos2D);

	// 锚点在图内，向左展开的士兵却只有不足一个半径的净空。失败时不能提前替换旧战局。
	First.DeployOffset2D.X = Scene.Field.Origin2D.X + 60;
	TestFalse(TEXT("拒绝越界的实际槽位"), Scene.Initialize(Sim));
	TestTrue(TEXT("保留旧的合法部署"), Sim.GetSquads()[0].AnchorPos2D == Scene.Start);
	First.InitialSoldierCount = 1;
	First.DeployOffset2D.X = Scene.Field.Origin2D.X + 41;
	TestTrue(TEXT("半径净空足够即保留原位置"), Scene.Initialize(Sim) && Units.Pos2D[0] == First.DeployOffset2D);
	First.DeployOffset2D.X = Scene.Field.Origin2D.X + 10;
	TestFalse(TEXT("严格模式拒绝贴边"), Scene.Initialize(Sim));
	Scene.Context.bStrictDeployment = false;
	TestTrue(TEXT("旧宿主仍使用兼容内缩"), Scene.Initialize(Sim) && Units.Pos2D[0].X == Scene.Field.Origin2D.X + 45);

	First.DeployOffset2D = Scene.Start;
	First.InitialSoldierCount = 2;
	First.InitialFormation = EWSFFormationType::CloseLine;
	TestTrue(TEXT("旧快照仍可查询初始重叠"), Scene.Initialize(Sim) && Sim.GetInitialOverlapCount() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentCasualtyTest,
	"WarSim.M2.Battle.DeploymentCasualty", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentCasualtyTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene(3);
	Scene.Row.FormationSlotSpacing = 110;
	auto& Hero = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
	Hero.HeroId = FWSFHeroId(10);
	Hero.FactionId = Scene.Context.RightSideFactionId;
	Hero.HeroRowName = TEXT("Officer");
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->ManaCost = 0;
	Skill->bInfiniteCastRange = true;
	Skill->AllowedPhaseTags.AddTag(WSFTags::Phase::PreBattle.GetTag());
	auto& Hit = Skill->HitboxTrack.AddDefaulted_GetRef();
	Hit.BaseDamage = 50000;
	Hit.BoxExtentsOrRadiusAngle = FVector2f(8, 0);
	Hero.EquippedSkillIds.Add(Skill->GetPrimaryAssetId());
	Scene.Context.ResolvedSkills.Add(Skill->GetPrimaryAssetId(), Skill);

	// 首位和中间成员分别阵亡。暂停下立即改令、手动刷新和直接开战都不能依赖下一逻辑步。
	FWSFBattleSimulation Sim;
	for (const int32 Fallen : {0, 1})
	{
		for (int32 Mode = 0; Mode < 3; ++Mode)
		{
			if (!TestTrue(TEXT("建立战前军团"), Scene.Initialize(Sim)
				&& (Mode == 2 || Sim.RequestSquadMarch(Scene.First, Scene.Goal))))
			{
				return false;
			}
			const auto& Squad = Sim.GetSquads()[0];
			const auto& Units = Sim.GetUnits();
			const uint64 Revision = Squad.DeploymentRevision;
			if (!TestTrue(TEXT("单次技能精确减员"), Sim.TryCastHeroSkill(Hero.HeroId, 0, Units.Pos2D[Fallen])
				&& !Units.bAlive[Fallen] && Squad.AliveCount == 2))
			{
				return false;
			}
			if (Mode != 2)
			{
				const auto Goal = Mode == 0 ? Scene.Goal + FVector2f(0, 300) : Scene.Goal;
				TestTrue(TEXT("阵亡后立即改令或刷新"), Mode == 0
					? Sim.RequestSquadMarch(Scene.First, Goal) : Sim.RefreshDeploymentMarches());
				const auto* March = Sim.GetSquadMarch(Scene.First);
				if (!TestTrue(TEXT("军令立即排除阵亡成员"), March && March->GetGoal() == Goal && March->GetMembers().Num() == 2))
				{
					return false;
				}
				TestEqual(TEXT("首名存活者接替零号位"), March->GetMembers()[0].UnitIndex, 1 - Fallen);
			}
			TestTrue(TEXT("开战时阵型版本与人数同步"), Sim.StartCombat() && Squad.DeploymentRevision > Revision
				&& Squad.LocalSlotOffsets.Num() == 2);
			TestTrue(TEXT("两个存活成员各有槽位"), Units.SlotIndexInSquad[1 - Fallen] == 0 && Units.SlotIndexInSquad[2] == 1);
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDeploymentPassingTest,
	"WarSim.M2.Battle.DeploymentPassing", WSFDeploymentOrderTests::Flags)

bool FWSFDeploymentPassingTest::RunTest(const FString& Parameters)
{
	using namespace WSFDeploymentOrderTests;
	FDeployment Scene;
	Scene.Row.CollisionRadius = 40;
	Scene.Context.ParticipatingSquads[0].DeployOffset2D = FVector2f(-350, 0);
	Scene.Context.ParticipatingSquads.Add({Scene.Second, Scene.Context.LeftSideFactionId, Scene.RowName, 1, FVector2f(350, 0), 180});
	FWSFBattleSimulation Sim;
	auto Start = [&](bool bReverse, bool bMirror = false)
	{
		const FVector2f Goal(bMirror ? -800 : 800, 0);
		Scene.Context.ParticipatingSquads[0].DeployOffset2D.X = bMirror ? 350 : -350;
		Scene.Context.ParticipatingSquads[1].DeployOffset2D.X = bMirror ? -350 : 350;
		return Scene.Initialize(Sim)
			&& Sim.RequestSquadMarch(bReverse ? Scene.Second : Scene.First, bReverse ? -Goal : Goal)
			&& Sim.RequestSquadMarch(bReverse ? Scene.First : Scene.Second, bReverse ? Goal : -Goal);
	};
	auto BothArrived = [&]()
	{
		return Sim.GetSquadMarch(Scene.First)->GetMembers()[0].IsArrived()
			&& Sim.GetSquadMarch(Scene.Second)->GetMembers()[0].IsArrived();
	};

	// 对穿时的每一帧都应与命令提交顺序无关，不允许依靠重叠穿过对方。
	TArray<FVector2f> Trace;
	for (bool bReverse : {false, true})
	{
		if (!TestTrue(TEXT("正面对行"), Start(bReverse)))
		{
			return false;
		}
		for (int32 Step = 0; Step < 240; ++Step)
		{
			Sim.StepFixedTick(Dt);
			const auto& Positions = Sim.GetUnits().Pos2D;
			if (!bReverse)
			{
				Trace.Append(Positions);
			}
			else if (Positions[0] != Trace[Step * 2] || Positions[1] != Trace[Step * 2 + 1])
			{
				AddError(TEXT("发令顺序改变了避让轨迹"));
				return false;
			}
			if (FVector2f::DistSquared(Positions[0], Positions[1]) < FMath::Square(79.99f))
			{
				AddError(TEXT("会车过程中出现重叠"));
				return false;
			}
		}
		TestTrue(TEXT("开阔地双方都能到达"), BothArrived());
	}

	if (!TestTrue(TEXT("镜像位置与目标"), Start(false, true)))
	{
		return false;
	}
	for (int32 Step = 0; Step < 240; ++Step)
	{
		Sim.StepFixedTick(Dt);
		const auto& Positions = Sim.GetUnits().Pos2D;
		if (!Positions[0].Equals(-Trace[Step * 2], 0.01f) || !Positions[1].Equals(-Trace[Step * 2 + 1], 0.01f))
		{
			AddError(TEXT("镜像场地的让行方向或时序与原轨迹不一致"));
			return false;
		}
	}
	TestTrue(TEXT("镜像场地双方都能到达"), BothArrived());

	// 100 厘米宽的通道只能容纳一人。静态规划均可达，互锁后须显示受阻，拆墙后原令继续执行。
	if (!TestTrue(TEXT("准备单行通道"), Start(false)))
	{
		return false;
	}
	TArray<FWSFObstacleId> Walls;
	for (float Y : {-100.0f, 100.0f})
	{
		const auto Box = FWSFObstacleShape25D::MakeGroundRelativeBox(
			Scene.Field, FVector2f(0, Y), FVector2f(1400, 50), 0, -100, 300);
		Walls.Add(Sim.GetObstacleFieldMutable().AddObstacle(Scene.Field, Box));
	}
	for (int32 Step = 0; Step < 150; ++Step)
	{
		Sim.StepFixedTick(Dt);
		const auto& Positions = Sim.GetUnits().Pos2D;
		if (FMath::Abs(Positions[0].Y) > 10.01f || FMath::Abs(Positions[1].Y) > 10.01f
			|| Positions[0].X > Positions[1].X)
		{
			AddError(TEXT("无法让行时不得越过墙壁或迎面穿透"));
			return false;
		}
	}
	for (FWSFSquadId Id : {Scene.First, Scene.Second})
	{
		const auto& Member = Sim.GetSquadMarch(Id)->GetMembers()[0];
		TestTrue(TEXT("静态有路但持续受阻"), Member.Route.IsSuccess() && Member.IsBlocked());
	}
	for (const auto Id : Walls)
	{
		Sim.GetObstacleFieldMutable().SetObstacleEnabled(Scene.Field, Id, false);
	}
	for (int32 Step = 0; Step < 240; ++Step)
	{
		Sim.StepFixedTick(Dt);
	}
	TestTrue(TEXT("解除阻挡后双方按原令到达"), BothArrived());
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

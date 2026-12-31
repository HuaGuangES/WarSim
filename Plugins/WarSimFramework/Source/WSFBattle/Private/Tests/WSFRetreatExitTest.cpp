// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFRetreatTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	constexpr float Dt = 1.f / 30.f;

	/** 长宽不同、原点远离世界零点，避免把阵营编号、世界轴正负或半宽误当成来路。 */
	struct FScene
	{
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		FWSFTroopTableRow Troop;
		FWSFFactionId Own, Other;
		FVector2f Point, Inward, Side;

		FScene(EWSFRetreatEdge Edge, bool bLeft)
		{
			Field.Initialize(33, 25, 100.f, {4100.f, -7200.f});
			Context.LeftSideFactionId = FWSFFactionId(7);
			Context.RightSideFactionId = FWSFFactionId(19);
			Own = bLeft ? Context.LeftSideFactionId : Context.RightSideFactionId;
			Other = bLeft ? Context.RightSideFactionId : Context.LeftSideFactionId;
			const bool bVertical = Edge == EWSFRetreatEdge::NegativeY || Edge == EWSFRetreatEdge::PositiveY;
			const bool bPositive = Edge == EWSFRetreatEdge::PositiveX || Edge == EWSFRetreatEdge::PositiveY;
			const float Sign = bPositive ? -1.f : 1.f;
			Inward = bVertical ? FVector2f(0.f, Sign) : FVector2f(Sign, 0.f);
			Side = { -Inward.Y, Inward.X };
			Point = bVertical ? Field.CellToWorldCenter(16, bPositive ? 24 : 0)
				: Field.CellToWorldCenter(bPositive ? 32 : 0, 12);
			auto& Exit = bLeft ? Context.LeftRetreatExit : Context.RightRetreatExit;
			Exit.Edge = Edge;
			Exit.Point2D = Point;
			Context.ParticipatingSquads.Add({FWSFSquadId(1), Own, TEXT("Own"), 1, Point + Inward * 1500.f, 0.f});
			Context.ParticipatingSquads.Add({FWSFSquadId(2), Other, TEXT("Other"), 1, Point + Inward * 2200.f + Side * 900.f, 180.f});
			Troop.CollisionRadius = 30.f;
			Troop.AttackDamage = 0.f;
		}

		bool Initialize(FWSFBattleSimulation& Sim) const
		{
			FWSFTroopTableRow Guard;
			Guard.MoveSpeed = Guard.AttackDamage = 0.f;
			Sim.SetOpponentAIDirector(nullptr);
			return Sim.InitializeBattle(Context, Field, {{TEXT("Own"), Troop}, {TEXT("Other"), Guard}}, {});
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEdges, "WarSim.M2.Battle.Retreat.Edges", Flags)

	bool FEdges::RunTest(const FString&)
	{
		FWSFBattleSimulation Sim;
		for (const auto Edge : {EWSFRetreatEdge::NegativeX, EWSFRetreatEdge::PositiveX,
			EWSFRetreatEdge::NegativeY, EWSFRetreatEdge::PositiveY})
		{
			// 故意交换左右阵营和世界轴的对应关系。同一仿真实例反复开局，前一局的出口不能残留。
			const bool bLeft = Edge == EWSFRetreatEdge::PositiveX || Edge == EWSFRetreatEdge::NegativeY;
			FScene Scene(Edge, bLeft);
			Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef().FactionId = Scene.Own;
			if (!TestTrue(TEXT("四边来路均能入战"), Scene.Initialize(Sim) && Sim.GetHeroes().Num() == 1)) { return false; }
			const auto& Units = Sim.GetUnits();
			const int32 Hero = Sim.GetHeroes()[0].UnitSoAIndex;
			TestTrue(TEXT("武将按来路部署在本方阵心前方"), Units.Pos2D[Hero].Equals(Units.Pos2D[0] + Scene.Inward * 220.f, .01f));
			TestFalse(TEXT("不能跨越本方布阵纵深"), Sim.SetSquadDeploymentPosition(FWSFSquadId(1), Scene.Point + Scene.Inward * 1900.f));
			const auto Start = Scene.Point + Scene.Inward * 100.f - Scene.Side * 900.f;
			if (!TestTrue(TEXT("沿己方入口所在边可以重新布阵"), Sim.SetSquadDeploymentPosition(FWSFSquadId(1), Start)
				&& Sim.StartCombat() && Sim.IssueMacroCommand(Scene.Own, EWSFMacroCommandType::SoundRetreat, true))) { return false; }
			Sim.StepFixedTick(Dt);
			TestTrue(TEXT("同边但远离出口时不得原地撤出"), Units.bAlive[0] && !Units.bWithdrawn[0]);
			for (int32 I = 0; I < 360 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I) { Sim.StepFixedTick(Dt); }
			TestTrue(TEXT("士兵与武将均从指定局部出口安全撤出"), Sim.GetPhase() == EWSFBattlePhase::Settlement
				&& Units.bWithdrawn[0] && Units.bWithdrawn[Hero] && !Units.bWithdrawn[1]
				&& FVector2f::Distance(Units.Pos2D[0], Scene.Point) <= 370.f
				&& FVector2f::Distance(Units.Pos2D[Hero], Scene.Point) <= 370.f
				&& Sim.GetSettlementResult().WinnerFactionId == Scene.Other
				&& Sim.GetSettlementResult().CapturedHeroCandidates.IsEmpty());
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDetour, "WarSim.M2.Battle.Retreat.Detour", Flags)

	bool FDetour::RunTest(const FString&)
	{
		FScene Scene(EWSFRetreatEdge::NegativeY, true);
		TArray<FVector2f> Reference;
		for (int32 Run = 0; Run < 2; ++Run)
		{
			FWSFBattleSimulation Sim;
			if (!TestTrue(TEXT("初始化绕障场地"), Scene.Initialize(Sim))) { return false; }
			auto& Obstacles = Sim.GetObstacleFieldMutable();
			// 横墙左端接地图边界，只能向右绕行。先把真正的出口堵死，再开启验证旧流场失效。
			Obstacles.AddObstacle(Scene.Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
				Scene.Field, Scene.Point + FVector2f(-650.f, 750.f), {1000.f, 20.f}));
			const auto Gate = Obstacles.AddObstacle(Scene.Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(
				Scene.Field, Scene.Point, 70.f));
			if (!TestTrue(TEXT("开始鸣金"), Sim.StartCombat()
				&& Sim.IssueMacroCommand(Scene.Own, EWSFMacroCommandType::SoundRetreat, true))) { return false; }
			for (int32 I = 0; I < 30; ++I) { Sim.StepFixedTick(Dt); }
			const auto& Units = Sim.GetUnits();
			TestTrue(TEXT("封门期间不会穿墙或撤出"), Units.bAlive[0] && Units.Pos2D[0] == Scene.Point + Scene.Inward * 1500.f);
			Obstacles.SetObstacleEnabled(Scene.Field, Gate, false);
			TArray<FVector2f> Path;
			bool bDetour = false;
			for (int32 I = 0; I < 360 && Units.bAlive[0]; ++I)
			{
				Sim.StepFixedTick(Dt);
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetMovementBody(0, Costs);
				const auto P = Units.Pos2D[0];
				Path.Add(P);
				bDetour |= P.X > Scene.Point.X + 350.f;
				if (!TestTrue(TEXT("绕行逐步保持真实半径净空"), Obstacles.IsFree(Scene.Field, P, Body))) { return false; }
			}
			TestTrue(TEXT("开门后从横墙右侧绕达出口"), bDetour && Units.bWithdrawn[0] && Sim.GetTotalAliveSoldiers(Scene.Own) == 1);
			if (Run) { TestTrue(TEXT("相同输入逐帧轨迹完全一致"), Path == Reference); }
			else { Reference = MoveTemp(Path); }
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRouting, "WarSim.M2.Battle.Retreat.Routing", Flags)

	bool FRouting::RunTest(const FString&)
	{
		FScene Scene(EWSFRetreatEdge::PositiveY, false);
		Scene.Troop.BaseMorale = 1.f;
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("初始化低士气队伍"), Scene.Initialize(Sim) && Sim.StartCombat())) { return false; }
		// 错误入口在开局预检阶段拒绝，不得替换正在进行的战局。
		Scene.Context.RightRetreatExit.Point2D = Scene.Field.Origin2D - FVector2f(1.f, 0.f);
		TestFalse(TEXT("场外出口被拒绝"), Scene.Initialize(Sim));
		TestTrue(TEXT("预检失败保留原战局"), Sim.GetPhase() == EWSFBattlePhase::CombatActive);
		Sim.StepFixedTick(Dt);
		TestTrue(TEXT("未鸣金也按原来路溃逃"), Sim.GetPhase() == EWSFBattlePhase::Pursuit
			&& Sim.GetSquads()[0].bIsRouting && Sim.GetUnits().Vel2D[0].Y > 0.f);
		for (int32 I = 0; I < 240 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I) { Sim.StepFixedTick(Dt); }
		const auto& Result = Sim.GetSettlementResult();
		TestTrue(TEXT("溃军从指定边退出后提前结束追击并保留幸存者"), Sim.GetPhase() == EWSFBattlePhase::Settlement
			&& Sim.GetUnits().bWithdrawn[0] && Result.WinnerFactionId == Scene.Other
			&& Result.EndReason == EWSFBattleEndReason::PursuitEnded && Result.SquadOutcomes.Num() == 2
			&& Result.SquadOutcomes[0].SurvivingCount == 1 && Result.SquadOutcomes[0].KilledCount == 0);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

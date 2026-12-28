// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/WSFBattleAIDirector.h"
#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFEncounterRoster.h"
#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFCampaignSimulation.h"

/** 无关卡的战略遭遇装配。以实际兵种表、玩家阵营和战略句柄验证战术输入及战报回写。 */
namespace WSFEncounterAssemblyTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterTroopSource, "WarSim.M2.Scenario.EncounterTroopSource", Flags)

	bool FEncounterTroopSource::RunTest(const FString&)
	{
		FWSFScenarioPlan Plan;
		auto* Preset = NewObject<UWSFBattleScenarioAsset>();
		Plan.Retain(Preset);
		Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
		Preset->FieldAsset->Field.Initialize(32, 16, 100, FVector2f(-1600, -800));
		Preset->bAllowFallbackVisuals = true;
		const FName RowName(TEXT("Line"));
		Plan.Context.ParticipatingSquads.Add({FWSFSquadId(3), FWSFFactionId(8), RowName, 4});
		auto* TableA = NewObject<UDataTable>(Preset);
		TableA->RowStruct = FWSFTroopTableRow::StaticStruct();
		TableA->AddRow(RowName, FWSFTroopTableRow());
		Preset->TroopTable = TableA;
		auto* TableB = NewObject<UDataTable>(Preset);
		TableB->RowStruct = FWSFTroopTableRow::StaticStruct();

		FString Error;
		TestFalse(TEXT("未提供遭遇表时拒绝借用预设表"), Plan.ResolveEncounterTroops(nullptr, Preset, Error));
		TestTrue(TEXT("遭遇空表缺行时定位到该表"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()) && Error.Contains(RowName.ToString()));
		FWSFTroopTableRow Row;
		Row.CollisionRadius = 25.0f;
		TableB->AddRow(RowName, Row);
		TestTrue(TEXT("同名兵种只用遭遇表中的行"), Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Plan.Troops.FindChecked(RowName).CollisionRadius == 25.0f);

		Preset->bAllowFallbackVisuals = false;
		TestTrue(TEXT("预设要求正式表现时错误指向实际遭遇表"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()) && Error.Contains(TEXT("Line.VisualAsset")));
		Preset->TroopTable = nullptr;
		TestTrue(TEXT("预设表为空仍能报告表现错误"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()));
		Preset->bAllowFallbackVisuals = true;
		TestTrue(TEXT("预设无需重复提供战略兵种表"), Plan.ResolveEncounterTroops(TableB, Preset, Error));
		// 取大于战场宽度的半径，避免导表规范化最小半径后掩盖本应失败的地表兼容性检查。
		Row.CollisionRadius = 5000.0f;
		TableB->AddRow(TEXT("Invalid"), Row);
		Plan.Context.ParticipatingSquads.Add({FWSFSquadId(4), FWSFFactionId(9), TEXT("Invalid"), 2});
		TestTrue(TEXT("后一支军团非法时保留上次成功解析的名单"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()) && Error.Contains(TEXT("Invalid.CollisionRadius"))
			&& Plan.Troops.Num() == 1 && Plan.Troops.Contains(RowName));
		return true;
	}

	/** 只记录仿真实际调用的指挥阵营，避免依赖默认策略本步是否恰好发令。 */
	struct FOrderProbe final : IWSFBattleAIDirector
	{
		FWSFFactionId Controlled;
		virtual void EvaluateAndIssueOrders(FWSFBattleSimulation&, FWSFFactionId Faction, float) override
		{
			Controlled = Faction;
		}
	};

	static FWSFCampaignState MakeEncounter(FWSFArmyId PlayerArmy, FWSFArmyId EnemyArmy,
		FWSFFactionId Player, FWSFFactionId Enemy)
	{
		FWSFCampaignState State;
		State.Clock.PhaseOfDay = 0;
		FWSFGraphNode Node;
		Node.NodeId = FWSFGraphNodeId(1);
		Node.OwnerGroupId = Player.Value;
		State.Graph.AddOrUpdateNode(Node);
		auto& City = State.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
		City.Grid.Initialize(4, 4);
		for (const bool bPlayer : {true, false})
		{
			auto& Army = State.Armies.AddDefaulted_GetRef();
			Army.Id = bPlayer ? PlayerArmy : EnemyArmy;
			Army.Faction = bPlayer ? Player : Enemy;
			Army.Station = City.Id;
			Army.TroopRow = bPlayer ? TEXT("Home") : TEXT("Away");
			Army.Soldiers = bPlayer ? 8 : 5;
			auto& Hero = Army.Heroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(bPlayer ? 20 : 30, 4);
			Hero.FactionId = Army.Faction;
			Hero.HeroRowName = TEXT("Leader");
		}
		return State;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterPlayerSide, "WarSim.M2.Scenario.EncounterPlayerSide", Flags)

	bool FEncounterPlayerSide::RunTest(const FString&)
	{
		const FWSFFactionId Player(8, 4);
		const FWSFFactionId Enemy(3, 2);
		TArray<FWSFEncounterDetachment> Layout;
		for (const float Y : {-200.0f, 200.0f})
		{
			auto& Part = Layout.AddDefaulted_GetRef();
			Part.Source = TEXT("Home");
			Part.Troop = TEXT("Line");
			Part.Offset = FVector2f(100, Y);
		}

		for (const bool bPlayerOriginallyRight : {false, true})
		{
			const FWSFArmyId PlayerArmy(bPlayerOriginallyRight ? 7 : 1, 6);
			const FWSFArmyId EnemyArmy(bPlayerOriginallyRight ? 1 : 7, 2);
			FWSFCampaignSimulation Campaign;
			FWSFBattleInitContext Context;
			if (!TestTrue(TEXT("同据点接敌时战略按军团编号排序"), Campaign.Initialize(MakeEncounter(PlayerArmy, EnemyArmy, Player, Enemy))
				&& Campaign.PrepareBattle(Context) && Context.RightSideFactionId == (bPlayerOriginallyRight ? Player : Enemy)))
			{
				return false;
			}

			// 旁观者与右军同槽不同代，不能按槽号误接管。战略阵营与出场顺序均须保留。
			auto Spectator = Context;
			FWSFEncounterRoster Roster;
			TestTrue(TEXT("非参战玩家不触发换边"), Roster.Expand(Spectator, {}, FWSFFactionId(Context.RightSideFactionId.Value, 99))
				&& Spectator.LeftSideFactionId == Context.LeftSideFactionId
				&& Spectator.ParticipatingSquads[0].SquadId == Context.ParticipatingSquads[0].SquadId
				&& Spectator.ParticipatingHeroes[0].HeroId == Context.ParticipatingHeroes[0].HeroId);

			if (!TestTrue(TEXT("参战玩家先映射左方再展开分队"), Roster.Expand(Context, Layout, Player)
				&& Context.LeftSideFactionId == Player && Context.RightSideFactionId == Enemy
				&& Context.ParticipatingSquads.Num() == 3 && Context.ParticipatingHeroes.Num() == 2))
			{
				return false;
			}
			const auto& Left = Context.ParticipatingSquads[0];
			const auto& Right = Context.ParticipatingSquads[2];
			TestTrue(TEXT("玩家主队保留世代并应用左侧偏移"), Left.SquadId == FWSFSquadId(PlayerArmy.Value, PlayerArmy.Generation)
				&& Left.FactionId == Player && Left.DeployOffset2D == FVector2f(-500, -200) && Left.InitialFacingYaw == 0);
			TestTrue(TEXT("敌军从右方朝向左侧"), Right.SquadId == FWSFSquadId(EnemyArmy.Value, EnemyArmy.Generation)
				&& Right.FactionId == Enemy && Right.DeployOffset2D == FVector2f(600, 0) && Right.InitialFacingYaw == 180);
			TestTrue(TEXT("武将保留原身份并跟随所属阵营"), Context.ParticipatingHeroes[0].HeroId == FWSFHeroId(20, 4)
				&& Context.ParticipatingHeroes[0].FactionId == Player && Context.ParticipatingHeroes[1].FactionId == Enemy);

			FWSFBattleField25D Field;
			Field.Initialize(40, 24, 100, FVector2f(-2000, -1200));
			// 主将位于己方阵心前方，默认 900 厘米夜视可以覆盖敌方锚点。
			// 固定夜间视距倍率，确保双方均能观察自己，且看不到对方的部署锚点。
			Context.Environment.GlobalVisionMultiplier = 0.45f;
			FWSFBattleSimulation Battle;
			const TMap<FName, FWSFTroopTableRow> Troops{{TEXT("Line"), FWSFTroopTableRow()}, {TEXT("Away"), FWSFTroopTableRow()}};
			if (!TestTrue(TEXT("使用战略快照开战"), Battle.InitializeBattle(Context, Field, Troops, {}) && Battle.StartCombat()))
			{
				return false;
			}
			const auto Observer = Battle.GetLeftFactionId();
			TestTrue(TEXT("战略时刻和玩家身份进入战术层"), Battle.GetEnvironment().IsNightBattle() && Observer == Player);
			TestTrue(TEXT("默认观察者看见己方"), Battle.IsPositionVisibleToFaction(Left.DeployOffset2D, Observer));
			TestFalse(TEXT("限视下看不到敌方锚点"), Battle.IsPositionVisibleToFaction(Right.DeployOffset2D, Observer));
			TestTrue(TEXT("同一位置对敌方自己可见"), Battle.IsPositionVisibleToFaction(Right.DeployOffset2D, Enemy));
			auto Director = MakeUnique<FOrderProbe>();
			const auto* Probe = Director.Get();
			Battle.SetOpponentAIDirector(MoveTemp(Director));
			Battle.StepFixedTick(1.0f / 30.0f);
			TestTrue(TEXT("自动指挥只收到敌军阵营"), Probe->Controlled == Enemy);

			FWSFBattleResult Report;
			Report.EndReason = EWSFBattleEndReason::Rout;
			Report.WinnerFactionId = Player;
			for (const auto& Squad : Context.ParticipatingSquads)
			{
				auto& Outcome = Report.SquadOutcomes.AddDefaulted_GetRef();
				Outcome.SquadId = Squad.SquadId;
				Outcome.KilledCount = Squad.FactionId == Player ? 1 : Squad.InitialSoldierCount;
				Outcome.SurvivingCount = Squad.InitialSoldierCount - Outcome.KilledCount;
			}
			FWSFBattleResult Merged;
			const int64 Serial = Campaign.GetState().Encounter.Serial;
			TestTrue(TEXT("两支分队伤亡按原军团句柄回写"), Roster.Merge(Report, Merged)
				&& Campaign.ResolveBattle(Serial, Merged) && Campaign.FindArmy(PlayerArmy) && Campaign.FindArmy(EnemyArmy)
				&& Campaign.FindArmy(PlayerArmy)->Soldiers == 6 && Campaign.FindArmy(EnemyArmy)->Soldiers == 0);
		}
		return true;
	}
}

#endif

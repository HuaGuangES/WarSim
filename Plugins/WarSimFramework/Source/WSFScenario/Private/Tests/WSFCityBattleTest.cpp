// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFCityBattle.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainProfile.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityBattleTest, "WarSim.M2.Scenario.CityBattle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityBattleTest::RunTest(const FString&)
{
	// 非居中场地。建设区跨越 64 格分块边界，攻击方沿 Y 轴抵达。第三城距战场更近，
	// 但战败者应优先回到来路安全据点。两个据点共享底图，验证资产与城市差量隔离。
	FString Error;
	FWSFScenarioPlan Plan;
	auto* Preset = NewObject<UWSFBattleScenarioAsset>();
	Plan.Retain(Preset);
	Preset->bAllowFallbackVisuals = true;
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Preset);
	Preset->FieldAsset = Asset;
	Asset->Field.Initialize(128, 128, 100, FVector2f(1300, -2100));
	Asset->Field.GetCellMutable(63, 63).BaseHeight = 32;
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	// 首格中央有树，默认退路被堵。要求在同一条边平移出口与阵位。
	Asset->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	auto* Tree = Asset->Vegetation.Library->Find(TEXT("Tree"));
	Tree->DensityPerCell = 1;
	Tree->MinScale = Tree->MaxScale = 1;
	Tree->RadiusCm = 100;
	auto& TreeLayer = Asset->Vegetation.Layers.AddDefaulted_GetRef();
	TreeLayer.TypeId = Tree->Id;
	TreeLayer.Density.SetNumZeroed(Asset->Field.GetNumCells());
	TreeLayer.Density[64] = 255;
	Asset->Layers.bChunked = true;
	Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = 128;
	Asset->Layers.DetailCm.Init(3, 128 * 128);
	auto* Troops = NewObject<UDataTable>(Preset);
	Preset->TroopTable = Troops;
	Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
	Troops->AddRow(TEXT("Line"), FWSFTroopTableRow());

	FWSFCampaignState State;
	State.Clock.SecondsPerPhase = 1;
	FWSFScenarioSettlement Site;
	Site.CityPreset = Preset;
	Site.GridSize = FIntPoint(6, 6);
	for (int32 I = 0; I < 3; ++I)
	{
		FWSFGraphNode Node;
		Node.NodeId = FWSFGraphNodeId(I + 1);
		Node.OwnerGroupId = I == 1 ? 2 : 1;
		Node.MapPos2D = I == 0 ? FVector2f(0, -100) : FVector2f(I == 1 ? 0 : 10, 0);
		State.Graph.AddOrUpdateNode(Node);
		auto& City = State.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
		City.Grid.Initialize(6, 6);
		City.Materials = 100;
		Site.Node = Node;
		if (!FWSFCityBattle::Bind(City, Site, Error)) { AddError(Error); return false; }
	}
	Site.Node = State.Graph.GetNodes()[1];
	FWSFGraphEdge Road;
	Road.EdgeId = 1;
	Road.NodeA = State.Graph.GetNodes()[0].NodeId;
	Road.NodeB = Site.Node.NodeId;
	State.Graph.AddOrUpdateEdge(Road);
	const auto Target = State.Cities[1].Id;
	for (int32 I = 0; I < 2; ++I)
	{
		auto& Army = State.Armies.AddDefaulted_GetRef();
		Army.Id = FWSFArmyId(I + 1);
		Army.Faction = FWSFFactionId(I + 1);
		Army.Station = State.Cities[I].Id;
		Army.TroopRow = TEXT("Line");
		Army.Soldiers = 12;
		Army.Grain = 10;
		Army.Speed = 150;
		if (!I) { Army.Destination = Target; }
	}
	FWSFCampaignSimulation Campaign, Saved;
	FWSFConstructionSpec Spec;
	Spec.Type = TEXT("Store");
	Spec.Size = FIntPoint(2, 1);
	Spec.Phases = 1;
	if (!TestTrue(TEXT("按旋转足迹开工"), Campaign.Initialize(State)
		&& Campaign.Build(Target, Spec, FIntPoint(2, 2), 1) == 1)) { return false; }
	const auto& Foundation = Campaign.FindCity(Target)->Ground;
	TestTrue(TEXT("两格共用地基，其余格和另一座城市不变"), Foundation.Cleared[14] && Foundation.Cleared[20]
		&& !Foundation.Cleared[15] && Foundation.Levels[14] == 1 && Foundation.Levels[20] == 1
		&& !Campaign.GetState().Cities[0].Ground.Cleared[14]);
	Campaign.Advance(1);
	TArray<uint8> Before, After;
	if (!TestTrue(TEXT("城内接敌挂起，三版存档恢复来路"), Campaign.HasEncounter() && Campaign.Save(Before)
		&& Before[4] == 3 && Saved.Load(Before) && Saved.GetState().Armies[0].ArrivalFrom == State.Cities[0].Id))
	{
		return false;
	}
	const auto* City = FWSFCityBattle::Encounter(Saved);
	FWSFCityBattle Scene;
	auto& Context = Plan.Context;
	FWSFEncounterRoster Roster;
	if (!City || !Saved.PrepareBattle(Context) || !Roster.Expand(Context, {}, FWSFFactionId(2))
		|| !Scene.Prepare(*City, Site, Plan, Error) || !Plan.PrepareEncounterField(Scene.Preset, Error)
		|| !Plan.ResolveEncounterTroops(Troops, Scene.Preset, Error))
	{
		AddError(TEXT("城市装配失败 ") + Error);
		return false;
	}
	const auto& Field = Scene.Preset->FieldAsset->Field;
	const int32 Index = Field.GetCellIndex(63, 63);
	TestTrue(TEXT("整平只写临时副本"), Field.Cells[Index].BaseHeight == 1 && Asset->Field.Cells[Index].BaseHeight == 32
		&& Scene.Preset->FieldAsset->Layers.DetailCm[Index] == 0 && Asset->Layers.DetailCm[Index] == 3);
	TestTrue(TEXT("实际建筑跨区且包围盒与地基一致"), Plan.CityStructures.Num() == 1
		&& Plan.CityStructures[0].HalfExtents2D == FVector2f(200, 400)
		&& Plan.CityStructures[0].BottomZ == 1 && Plan.CityStructures[0].Center2D == FVector2f(7500, 4300));
	FWSFBattleSimulation Battle;
	if (!FWSFCityBattle::DeployFromRoads(Saved, Plan, Field)
		|| !Battle.InitializeBattle(Context, Field, Plan.Troops, Plan.Heroes, Scene.Preset->ReactionMatrix)
		|| !Plan.Deploy(Battle, Error))
	{
		AddError(TEXT("城市部署失败 ") + Error);
		return false;
	}
	TestTrue(TEXT("玩家侧换位不改变来路"), Context.RightRetreatExit.Edge == EWSFRetreatEdge::NegativeY
		&& Context.LeftRetreatExit.Edge == EWSFRetreatEdge::PositiveY
		&& Context.ParticipatingSquads[1].DeployOffset2D.Y < 0 && Context.ParticipatingSquads[1].InitialFacingYaw == 90);
	FWSFTacticalPathfinder25D Pathfinder;
	FWSFNavTerrainCostProfile Costs;
	const auto Body = Battle.GetMovementBody(0, Costs);
	TestTrue(TEXT("树干占用默认出口时沿原边寻找净空"), !Battle.GetObstacleField().IsFree(Field, {7700, -2050}, Body)
		&& Context.RightRetreatExit.Point2D.X != 7700 && Context.RightRetreatExit.Point2D.Y == -2050
		&& Battle.GetObstacleField().IsFree(Field, Context.RightRetreatExit.Point2D, Body));
	FWSFTacticalRoute25D Route;
	const auto Params = FWSFTacticalPathParams::FromFlowFieldParams({}, 20);
	TestTrue(TEXT("真实障碍阻断直行，端点仍可跨区绕行"), Pathfinder.PlanRoute(Battle.GetBattleField(), Battle.GetObstacleField(),
		Field.CellToWorldCenter(62, 4), Field.CellToWorldCenter(62, 123), Params, Route)
		&& Route.Outcome == EWSFTacticalPathOutcome::PathFound && Route.Waypoints.Num() > 1);

	// 守军只留一个士兵，便于分别封住出口、士兵槽位和武将落点，排除阵型本身的影响。
	enum class EBlock { Exit, Soldier, Hero, WholeEdge };
	for (const auto Block : {EBlock::Exit, EBlock::Soldier, EBlock::Hero, EBlock::WholeEdge})
	{
		FWSFScenarioPlan Trial;
		auto& Input = Trial.Context;
		FWSFEncounterRoster TrialRoster;
		if (!Saved.PrepareBattle(Input) || !TrialRoster.Expand(Input, {}, FWSFFactionId(2))
			|| !Trial.PrepareEncounterField(Scene.Preset, Error)) { AddError(Error); return false; }
		Input.ParticipatingSquads[0].InitialSoldierCount = 1;
		if (!Trial.ResolveEncounterTroops(Troops, Scene.Preset, Error)) { AddError(Error); return false; }
		if (Block == EBlock::Hero)
		{
			auto& Hero = Input.ParticipatingHeroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(1);
			Hero.FactionId = Input.LeftSideFactionId;
			Hero.HeroRowName = TEXT("Lead");
			Trial.Heroes.Add(Hero.HeroRowName, FWSFHeroTableRow());
			Trial.CityStructures.Add(FWSFObstacleShape25D::MakeGroundRelativeCircle(Field, {7700, 10290}, 70.f));
		}
		else
		{
			auto& Region = Trial.WaterRegions.AddDefaulted_GetRef();
			const int32 Row = Block == EBlock::Soldier ? 126 : 127;
			Region.First = {Block == EBlock::WholeEdge ? 0 : 62, Row};
			Region.Last = {Block == EBlock::WholeEdge ? 127 : 65, Row};
			Region.Depth = 200.f;
		}
		const bool bPlaced = FWSFCityBattle::DeployFromRoads(Saved, Trial, Field);
		if (Block == EBlock::WholeEdge)
		{
			TestFalse(TEXT("整条退路都是深水时拒绝部署，不跨边寻找出口"), bPlaced);
			continue;
		}
		FWSFBattleSimulation TrialBattle;
		if (!TestTrue(TEXT("深水或武将障碍触发同边平移，并通过正式逐人校验"), bPlaced
			&& Input.LeftRetreatExit.Edge == EWSFRetreatEdge::PositiveY && Input.LeftRetreatExit.Point2D.X != 7700
			&& Input.LeftRetreatExit.Point2D.X == Input.ParticipatingSquads[0].DeployOffset2D.X
			&& TrialBattle.InitializeBattle(Input, Field, Trial.Troops, Trial.Heroes, Scene.Preset->ReactionMatrix)
			&& Trial.Deploy(TrialBattle, Error))) { return false; }
		FWSFNavTerrainCostProfile TrialCosts;
		const auto TrialBody = TrialBattle.GetMovementBody(0, TrialCosts);
		TestTrue(TEXT("挪动后实际撤离点可通行"),
			TrialBattle.GetObstacleField().IsFree(Field, Input.LeftRetreatExit.Point2D, TrialBody));
	}
	TestTrue(TEXT("装配未提交任何城市变化"), Saved.Save(After) && Before == After);

	FWSFBattleResult Report;
	Report.EndReason = EWSFBattleEndReason::Rout;
	Report.WinnerFactionId = FWSFFactionId(2);
	for (const auto& Squad : Context.ParticipatingSquads)
	{
		auto& Outcome = Report.SquadOutcomes.AddDefaulted_GetRef();
		Outcome.SquadId = Squad.SquadId;
		Outcome.SurvivingCount = Squad.InitialSoldierCount;
	}
	const int64 Serial = Saved.GetState().Encounter.Serial;
	FWSFCityBattleChanges Changes{Target, TEXT("stale"), {91, 13, 91}};
	TestTrue(TEXT("错版战报整体拒绝"), !Saved.ResolveBattle(Serial, Report, &Changes) && Saved.Save(After) && Before == After);
	Changes.Layout = City->Ground.Layout;
	TestTrue(TEXT("胜负和植被清除仅结算一次"), Saved.ResolveBattle(Serial, Report, &Changes)
		&& !Saved.ResolveBattle(Serial, Report, &Changes) && Saved.Save(After) && Campaign.Load(After));
	TestTrue(TEXT("幸存者退回原路而非最近城市"), Campaign.GetState().Armies[0].Station == State.Cities[0].Id
		&& Campaign.GetState().Armies[0].Soldiers == 12);
	TestTrue(TEXT("按城持久化清除集合，拆除保留地基"), Campaign.FindCity(Target)->Ground.Removed == TArray<uint64>({13, 91})
		&& Campaign.GetState().Cities[0].Ground.Removed.IsEmpty() && Campaign.Demolish(Target, 1)
		&& Campaign.FindCity(Target)->Ground.Cleared[14] && Campaign.FindCity(Target)->Ground.Levels[20] == 1);
	++Site.LayoutVersion;
	TestFalse(TEXT("底图升级需要显式迁移"), Scene.Prepare(*Campaign.FindCity(Target), Site, Plan, Error));
	return true;
}

#endif

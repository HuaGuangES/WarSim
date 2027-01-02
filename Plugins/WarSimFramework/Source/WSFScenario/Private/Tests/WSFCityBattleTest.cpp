// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFCityBattle.h"
#include "Determinism/WSFChecksum.h"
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

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityWaterTest, "WarSim.M2.Scenario.CityWater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityWaterTest::RunTest(const FString&)
{
	// 两座城共用同一份场地和天气，只让其中一座被观察。第一格是旧预设的初始水区，
	// 第二格的缓存主编号故意过期，离线入渗应与战术装配一样由底色重新推导。
	TStrongObjectPtr<UWSFBattleScenarioAsset> Rules(NewObject<UWSFBattleScenarioAsset>());
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Rules.Get());
	Rules->FieldAsset = Asset;
	Asset->Field.Initialize(32, 24, 100.f, FVector2f(300.f, -800.f));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	Asset->Field.Cells[1].SetVisualBase(1);
	Asset->Field.Cells[1].TerrainPaletteIndex = 0;
	auto& Config = Asset->WaterCycle;
	Config.bEnabled = true;
	Config.SoilCapacityMm = 60.f;
	Config.InitialSaturation = .25f;
	Config.DrainageMmPerHour = 0.f;
	Config.Weather.RainMmPerHour = 2.f;
	Config.Weather.TimeScale = 7.f;
	Config.InfiltrationScales = {1.f, 0.f};
	auto& Region = Rules->WaterRegions.AddDefaulted_GetRef();
	Region.First = Region.Last = FIntPoint(0, 0);
	Region.Depth = 20.f;
	FWSFCampaignState Initial;
	Initial.Clock.SecondsPerPhase = 1.f;
	Initial.Clock.PhasesPerDay = 4;
	FWSFScenarioSettlement Site;
	Site.CityPreset = Rules.Get();
	FString Error;
	for (int32 I = 1; I <= 2; ++I)
	{
		Site.Node.NodeId = FWSFGraphNodeId(I);
		Site.Node.OwnerGroupId = 1;
		Site.Node.MapPos2D = FVector2f(100 * I, 0);
		Initial.Graph.AddOrUpdateNode(Site.Node);
		auto& City = Initial.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId::FromGraphNodeId(Site.Node.NodeId);
		City.Grid.Initialize(Site.GridSize.X, Site.GridSize.Y);
		if (!FWSFCityBattle::Bind(City, Site, Error)) { AddError(Error); return false; }
	}
	auto Hash = [](const FWSFWaterState& Water)
	{
		FWSFChecksum Sum;
		Water.AppendChecksum(Sum);
		return Sum.Finalize();
	};
	FWSFCampaignSimulation Whole, Split, Restored;
	if (!TestTrue(TEXT("创建两份独立战略会话"), Whole.Initialize(Initial) && Split.Initialize(Initial))) { return false; }
	const auto Home = Initial.Cities[0].Id;
	const auto Away = Initial.Cities[1].Id;
	Split.ObserveCity(Home);
	const auto& Water = Split.FindCity(Away)->Ground.Water;
	if (!TestTrue(TEXT("初始预算包括预设池水和土壤水，河格和硬地无土壤，未满时段不结算"),
		Split.Advance(.75f) == 0 && Water.ThroughPhase == 0 && Water.State.Budget.RainM3 == 0.
		&& Water.State.SoilMm[1] == 0.f && Water.State.SoilMm[2] == 15.f
		&& FMath::IsNearlyEqual(Water.State.Budget.InitialM3, .2 + (32. * 24. - 2.) * .015, 1.e-6))) { return false; }
	if (!TestTrue(TEXT("战略时长不乘战术天气倍率，观察与离城使用同一收支"),
		Split.Advance(.25f) == 1 && Water.ThroughPhase == 1
		&& FMath::IsNearlyEqual(Water.State.Budget.RainM3, 32. * 24. * .012, 1.e-5)
		&& Water.State.SoilMm[1] == 0.f && Water.State.SoilMm[2] > 15.f
		&& Hash(Water.State) == Hash(Split.FindCity(Home)->Ground.Water.State))) { return false; }
	TArray<uint8> Bytes;
	if (!TestTrue(TEXT("四版读档恢复地表及水量余数，准确续算到第三时段"),
		Split.Save(Bytes) && Restored.Load(Bytes) && Restored.Advance(2.f) == 2 && Whole.Advance(3.f) == 3
		&& Hash(Restored.FindCity(Away)->Ground.Water.State) == Hash(Whole.FindCity(Away)->Ground.Water.State))) { return false; }
	// 读取失败不能覆盖活跃状态，时段游标和逐格水量都要核实。
	auto Bad = Split.GetState();
	Bad.Cities[0].Ground.Water.ThroughPhase = 0;
	TestFalse(TEXT("拒绝时段落后的水情"), Restored.Initialize(Bad));
	Bad.Cities[0].Ground.Water.ThroughPhase = 1;
	Bad.Cities[0].Ground.Water.State.DepthCm[0] += 1.f;
	TestFalse(TEXT("拒绝与累计收支不符的水深"), Restored.Initialize(MoveTemp(Bad)));
	TestTrue(TEXT("旧会话未被覆盖"), Restored.GetState().Clock.TotalElapsedPhases == 3
		&& Hash(Restored.FindCity(Away)->Ground.Water.State) == Hash(Whole.FindCity(Away)->Ground.Water.State));
	const uint64 Before = Hash(Water.State);
	if (!TestTrue(TEXT("错误城市、负雨量、非有限蒸散率均不能部分修改天气"),
		!Split.SetCityWaterWeather(FWSFSettlementId(9), 0.f, 0.f, false)
		&& !Split.SetCityWaterWeather(Away, -1.f, 0.f, true)
		&& !Split.SetCityWaterWeather(Away, 3.f, FMath::AsFloat(0x7fc00000u), true)
		&& Hash(Water.State) == Before)) { return false; }
	const double Rain = Water.State.Budget.RainM3;
	const double Evaporation = Water.State.Budget.EvaporationM3;
	if (!TestTrue(TEXT("同一时段最后一次有效设置覆盖先前预报，存档前不扣水，保留资产的战术倍率"),
		Split.SetCityWaterWeather(Away, 5.f, 0.f, true)
		&& Split.SetCityWaterWeather(Away, 0.f, .25f, false) && Water.State.Budget.RainM3 == Rain
		&& Water.State.Budget.EvaporationM3 == Evaporation && Water.State.Config.Weather.TimeScale == 7.f
		&& Split.Save(Bytes) && Restored.Load(Bytes))) { return false; }
	const auto& Dry = Restored.FindCity(Away)->Ground.Water.State;
	TestTrue(TEXT("读档后指定城停雨并蒸散，另一座城继续下雨"),
		Hash(Dry) == Hash(Water.State) && Restored.Advance(1.f) == 1
		&& Dry.Budget.RainM3 == Rain && Dry.Budget.EvaporationM3 > Evaporation
		&& Restored.FindCity(Home)->Ground.Water.State.Budget.RainM3 > Rain);

	// 用相同场地另建带闸坝的城市。原始布局签名不随操作改写，部署和正式装配读到开度与决口快照。
	auto& Gate = Config.Works.Items.AddDefaulted_GetRef();
	Gate.Kind = EWSFWaterWorkKind::Gate;
	auto& Dam = Config.Works.Items.AddDefaulted_GetRef();
	Dam.Id = 2;
	Dam.Kind = EWSFWaterWorkKind::Dam;
	Dam.First = Dam.Last = FIntPoint(0, 1);
	if (!FWSFCityBattle::Bind(Initial.Cities[1], Site, Error)) { AddError(Error); return false; }
	if (!TestTrue(TEXT("战略闸坝变化持久化"), Split.Initialize(Initial) && Split.SetCityGateOpening(Away, 1, .5f)
		&& Split.BreachCityDam(Away, 2) && Split.Save(Bytes) && Restored.Load(Bytes))) { return false; }
	const auto& Current = *Restored.FindCity(Away);
	FWSFScenarioPlan Plan;
	FWSFCityBattle Scene;
	if (!Scene.Prepare(Current, Site, Plan, Error)) { AddError(Error); return false; }
	TestTrue(TEXT("战局副本恢复闸坝状态，资产保持初始状态"), Plan.WaterState && Plan.WaterCycle.Works.Items.Num() == 2
		&& Plan.WaterCycle.Works.Items[0].Opening == .5f && Plan.WaterCycle.Works.Items[1].bBreached
		&& Hash(*Plan.WaterState) == Hash(Current.Ground.Water.State) && Config.Works.Items[0].Opening == 0.f
		&& !Config.Works.Items[1].bBreached);
	auto Tampered = Current;
	Tampered.Ground.Water.State.Config.Works.Items[0].First = FIntPoint(4, 4);
	Tampered.Ground.Water.State.Config.Works.Items[0].Last = FIntPoint(4, 4);
	FWSFScenarioPlan Invalid;
	TestFalse(TEXT("读档不能借闸门开度改变既有设施位置"), Scene.Prepare(Tampered, Site, Invalid, Error));
	return true;
}

#endif

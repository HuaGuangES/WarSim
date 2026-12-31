// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFCityBattle.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/DataTable.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Navigation/WSFTacticalPathfinder25D.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"

/** T11 同城千人逻辑专项。策略装配、跨区寻路、首步和稳定采样分开计时，不混入渲染或编辑器帧。 */
namespace WSFCityScale
{
	constexpr int32 Side = 256;
	constexpr int32 TreeCount = 64;
	constexpr int32 Warm = 12;
	constexpr int32 Steps = 90;
	constexpr float Dt = 1.f / 30.f;

	static double ElapsedMs(double Start)
	{
		return 1000. * (FPlatformTime::Seconds() - Start);
	}

	/** 同一份作者底图绑定出征城和目标城。每个 64 格分块都有连续缓坡，中央建筑横跨四块。 */
	static UWSFBattleScenarioAsset* MakePreset(FWSFScenarioPlan& Plan)
	{
		auto* Preset = NewObject<UWSFBattleScenarioAsset>();
		Plan.Retain(Preset);
		Preset->bAllowFallbackVisuals = true;
		Preset->bDynamicTerrain = true;
		auto* Asset = NewObject<UWSFBattleFieldAsset>(Preset);
		Preset->FieldAsset = Asset;
		auto& Field = Asset->Field;
		Field.Initialize(Side, Side, 100.f, {1300.f, -2100.f});
		Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
		Asset->Layers.bChunked = true;
		Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = Side;
		Asset->Layers.DetailCm.Init(3, Side * Side);
		for (int32 Y = 0; Y < Side; ++Y)
		{
			for (int32 X = 0; X < Side; ++X)
			{
				Field.GetCellMutable(X, Y).BaseHeight = float(2 * FMath::Abs(X % 64 - 32) + FMath::Abs(Y % 64 - 32));
			}
		}

		// 外围 64 株不与初始阵型重叠，另在中央地基预埋一株，开工后只在目标城消失。
		auto& Vegetation = Asset->Vegetation;
		Vegetation.Seed = 6111;
		Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Asset);
		auto* Tree = Vegetation.Library ? Vegetation.Library->Find(TEXT("Tree")) : nullptr;
		if (!Tree || Tree->Kind != EWSFVegetationKind::Solid) { return nullptr; }
		Tree->DensityPerCell = 1.f;
		auto& Layer = Vegetation.Layers.AddDefaulted_GetRef();
		Layer.TypeId = Tree->Id;
		Layer.Density.Init(0, Side * Side);
		for (int32 Y = 16; Y < Side; Y += 32)
		{
			for (int32 X : {16, 32, 48, 64, 192, 208, 224, 240}) { Layer.Density[Field.GetCellIndex(X, Y)] = 255; }
		}
		Layer.Density[Field.GetCellIndex(127, 127)] = 255;

		auto* Troops = NewObject<UDataTable>(Preset);
		Preset->TroopTable = Troops;
		Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
		FWSFTroopTableRow Line;
		Line.FormationSlotSpacing = 110.f;
		Line.MaxHealth = 10000.f;
		Troops->AddRow(TEXT("Line"), Line);
		return Preset;
	}

	static bool BeginEncounter(UWSFBattleScenarioAsset* Preset, FWSFScenarioSettlement& Site,
		FWSFCampaignSimulation& Campaign, FString& Error)
	{
		FWSFCampaignState State;
		State.Clock.SecondsPerPhase = 1.f;
		State.Clock.PhaseOfDay = 1;
		Site.CityPreset = Preset;
		Site.GridSize = FIntPoint(16, 16);
		Site.CellsPerPlot = 4;
		for (int32 I = 0; I < 2; ++I)
		{
			auto& Node = Site.Node;
			Node.NodeId = FWSFGraphNodeId(I + 1);
			Node.OwnerGroupId = I + 1;
			Node.MapPos2D = FVector2f(0.f, I ? 0.f : -100.f);
			State.Graph.AddOrUpdateNode(Node);
			auto& City = State.Cities.AddDefaulted_GetRef();
			City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
			City.Grid.Initialize(16, 16);
			City.Materials = 100;
			if (!FWSFCityBattle::Bind(City, Site, Error)) { return false; }
			auto& Army = State.Armies.AddDefaulted_GetRef();
			Army.Id = FWSFArmyId(I + 1);
			Army.Faction = FWSFFactionId(I + 1);
			Army.Station = City.Id;
			Army.TroopRow = TEXT("Line");
			Army.Soldiers = 500;
			Army.Grain = 100;
			Army.Speed = 150.f;
		}
		FWSFGraphEdge Road;
		Road.EdgeId = 1;
		Road.NodeA = State.Cities[0].Id.ToGraphNodeId();
		Road.NodeB = Site.Node.NodeId;
		State.Graph.AddOrUpdateEdge(Road);
		const auto Target = State.Cities[1].Id;
		State.Armies[0].Destination = Target;
		if (!Campaign.Initialize(State)) { Error = TEXT("战略初始化失败"); return false; }

		// 按真实队列施工。首座在交战前完工，其余三处保留施工状态和占地。
		FWSFConstructionSpec Spec;
		Spec.Type = TEXT("Store");
		Spec.Size = FIntPoint(2, 2);
		Spec.Phases = 1;
		Spec.Cost = 5;
		for (const auto Anchor : {FIntPoint(7, 7), FIntPoint(2, 2), FIntPoint(12, 12), FIntPoint(11, 3)})
		{
			if (Campaign.Build(Target, Spec, Anchor, 0) == INDEX_NONE) { Error = TEXT("城建开工失败"); return false; }
		}
		Campaign.Advance(1.f);
		const auto* City = FWSFCityBattle::Encounter(Campaign);
		if (!City || City->Id != Target || City->Buildings.Num() != 4 || City->Buildings[0].Remaining != 0
			|| City->Buildings[1].Remaining != 1 || Campaign.GetState().Armies[0].ArrivalFrom != State.Cities[0].Id)
		{
			Error = TEXT("施工进度或城内来路遭遇不符合预期");
			return false;
		}
		return true;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityBattleScaleTest, "WarSim.Performance.CityScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityBattleScaleTest::RunTest(const FString&)
{
	using namespace WSFCityScale;
	FString Error;
	FWSFScenarioPlan Plan;
	FWSFScenarioSettlement Site;
	FWSFCampaignSimulation Campaign;
	const double Setup = FPlatformTime::Seconds();
	auto* Source = MakePreset(Plan);
	if (!Source || !BeginEncounter(Source, Site, Campaign, Error))
	{
		AddError(TEXT("同城千人样本准备失败 ") + Error);
		return false;
	}
	FWSFCityBattle Scene;
	auto& Context = Plan.Context;
	FWSFEncounterRoster Roster;
	const auto* City = FWSFCityBattle::Encounter(Campaign);
	if (!City || !Campaign.PrepareBattle(Context) || !Roster.Expand(Context, {}, FWSFFactionId(1))
		|| !Scene.Prepare(*City, Site, Plan, Error))
	{
		AddError(TEXT("同城地表投影失败 ") + Error);
		return false;
	}
	const auto& Asset = *Scene.Preset->FieldAsset;
	const auto& Field = Asset.Field;
	const int32 Foundation = Field.GetCellIndex(127, 127);
	const auto* Tree = Asset.Vegetation.Library ? Asset.Vegetation.Library->Find(TEXT("Tree")) : nullptr;
	TArray<FWSFVegetationInstance> StaticTrees;
	if (!TestTrue(TEXT("静态同城地表已整平清树，底图未写回"), Field.GetNumCells() == Side * Side
		&& Field.Cells[Foundation].BaseHeight == City->Ground.Levels[7 * 16 + 7]
		&& Field.Cells[Foundation].BaseHeight != Source->FieldAsset->Field.Cells[Foundation].BaseHeight
		&& Asset.Layers.DetailCm[Foundation] == 0 && Source->FieldAsset->Layers.DetailCm[Foundation] == 3
		&& Source->FieldAsset->Vegetation.Layers[0].Density[Foundation] == 255
		&& Tree && WSFVegetation::Generate(Asset, *Tree, FIntRect(0, 0, Side, Side), StaticTrees)
		&& StaticTrees.Num() == TreeCount)) { return false; }
	const double SetupMs = ElapsedMs(Setup);

	FWSFBattleSimulation Battle;
	const double Start = FPlatformTime::Seconds();
	if (!Plan.PrepareEncounterField(Scene.Preset, Error)
		|| !Plan.ResolveEncounterTroops(Source->TroopTable, Scene.Preset, Error)
		|| !FWSFCityBattle::DeployFromRoads(Campaign, Plan, Field)
		|| !Battle.InitializeBattle(Context, Field, Plan.Troops, Plan.Heroes, Scene.Preset->ReactionMatrix)
		|| !Plan.Deploy(Battle, Error))
	{
		AddError(TEXT("同城千人部署失败 ") + Error);
		return false;
	}
	const double InitMs = ElapsedMs(Start);
	const auto& Obstacles = Battle.GetObstacleField();
	const auto& Units = Battle.GetUnits();
	if (!TestTrue(TEXT("两支五百人军团由相反来路部署，完整接管建筑与树干"),
		Context.LeftRetreatExit.Edge == EWSFRetreatEdge::NegativeY && Context.RightRetreatExit.Edge == EWSFRetreatEdge::PositiveY
		&& Units.NumUnits == 1000 && Battle.GetSquads().Num() == 2 && Battle.GetSquads()[0].AliveCount == 500
		&& Battle.GetSquads()[1].AliveCount == 500 && Battle.GetInitialOverlapCount() == 0
		&& Plan.CityStructures.Num() == 4 && Plan.VegetationHandles.Num() == TreeCount
		&& Obstacles.GetNumObstacles() == TreeCount + 4)) { return false; }
	for (const auto& Item : StaticTrees)
	{
		const auto* Handle = Plan.VegetationHandles.Find(Item.StableId);
		const auto* Shape = Handle ? Obstacles.FindObstacle(*Handle) : nullptr;
		if (!TestTrue(TEXT("静态树逐株对应战时贴地碰撞"), Shape && Shape->GroundHeightCm > 0.f
			&& Shape->Center2D == FVector2f(float(Item.Location.X), float(Item.Location.Y))
			&& FMath::IsNearlyEqual(Shape->BottomZ, float(Item.Location.Z), .01f))) { return false; }
	}

	// 横穿四个分块，起终点均在建设区外。核实中央建筑挡住直线，真实单位半径仍可走完整条绕行折线。
	FWSFTacticalPathfinder25D Finder;
	FWSFTacticalRoute25D Route;
	FWSFTacticalPathParams Params;
	Params.BodySpec = Battle.GetMovementBody(0, Params.TerrainCosts);
	const auto From = Field.CellToWorldCenter(127, 4);
	const auto To = Field.CellToWorldCenter(127, Side - 5);
	const double Search = FPlatformTime::Seconds();
	if (!TestTrue(TEXT("城建阻挡直行且存在跨区绕路"), !Obstacles.IsCorridorClear(Field, From, To, Params.BodySpec)
		&& Finder.PlanRoute(Field, Obstacles, From, To, Params, Route) && Route.Outcome == EWSFTacticalPathOutcome::PathFound
		&& Route.Waypoints.Num() > 1 && Route.Waypoints.Last() == To)) { return false; }
	const double RouteMs = ElapsedMs(Search);
	auto Previous = From;
	for (const auto& Point : Route.Waypoints)
	{
		if (!TestTrue(TEXT("跨区折线各段均可通行"), Obstacles.IsCorridorClear(Field, Previous, Point, Params.BodySpec))) { return false; }
		Previous = Point;
	}

	Battle.SetOpponentAIDirector(nullptr);
	if (!TestTrue(TEXT("双方下达推进令"), Battle.StartCombat()
		&& Battle.IssueMacroCommand(Context.LeftSideFactionId, EWSFMacroCommandType::AdvanceAndEngage)
		&& Battle.IssueMacroCommand(Context.RightSideFactionId, EWSFMacroCommandType::AdvanceAndEngage))) { return false; }
	const auto LeftStart = Battle.GetSquads()[0].AnchorPos2D;
	const auto RightStart = Battle.GetSquads()[1].AnchorPos2D;
	TArray<double> Samples;
	Samples.Reserve(Steps);
	double FirstMs = 0., FlowStart = 0., DeformMs = 0.;
	int64 FlowBefore = 0;
	int32 Slow = 0;
	const auto& Probe = Battle.TestProbe;
	for (int32 I = 0; I < Warm + Steps; ++I)
	{
		if (I == Warm)
		{
			// 强制一次真实战时形变。单独计时地形输入，之后的流场重建仍完整计入逻辑步。
			FlowStart = Probe.FlowSeconds;
			FlowBefore = Probe.FlowDirections;
			const auto Handle = Plan.VegetationHandles.FindChecked(StaticTrees[0].StableId);
			const auto TreePos = Obstacles.FindObstacle(Handle)->Center2D;
			const float InitialZ = Field.SampleGroundHeight(TreePos);
			const double Deform = FPlatformTime::Seconds();
			Battle.DeformTerrainCircle(TreePos, 250.f, 20.f);
			DeformMs = ElapsedMs(Deform);
			const auto* Updated = Obstacles.FindObstacle(Handle);
			if (!TestTrue(TEXT("战时树干随地形升高且静态城未变化"), Updated && Updated->BottomZ > InitialZ
				&& Updated->BottomZ == Battle.GetBattleField().SampleGroundHeight(TreePos)
				&& Field.SampleGroundHeight(TreePos) == InitialZ)) { return false; }
		}
		const double Begin = FPlatformTime::Seconds();
		Battle.StepFixedTick(Dt);
		const double Ms = ElapsedMs(Begin);
		if (I == 0) { FirstMs = Ms; }
		if (I >= Warm)
		{
			Samples.Add(Ms);
			Slow += int32(Ms > 1000. / 30.);
		}
	}
	Samples.Sort();
	const int64 Updates = Probe.FlowDirections - FlowBefore;
	const bool bComplete = TestTrue(TEXT("千人持续推进并完成采样区间内的流场更新"), Battle.GetPhase() == EWSFBattlePhase::CombatActive
		&& FMath::IsNearlyEqual(Battle.GetElapsedCombatSeconds(), (Warm + Steps) * Dt, .0001f)
		&& Battle.GetSquads()[0].AnchorPos2D.Y > LeftStart.Y && Battle.GetSquads()[1].AnchorPos2D.Y < RightStart.Y
		&& Battle.GetSquads()[0].AliveCount + Battle.GetSquads()[1].AliveCount == 1000 && Updates > 0 && Samples.Num() == Steps);
	// 最近秩分位数。机器速度只作为实测记录，不设毫秒通过线。
	AddInfo(FString::Printf(TEXT("T11|256|CityScale|units=%d buildings=%d trunks=%d waypoints=%d expanded=%d ")
		TEXT("setupMs=%.5f initMs=%.5f routeMs=%.5f deformMs=%.5f firstMs=%.5f warm=%d steps=%d ")
		TEXT("step50=%.5f step95=%.5f stepMax=%.5f slow=%d flowUpdates=%lld flowMs=%.5f rss=%llu"),
		Units.NumUnits, Plan.CityStructures.Num(), Plan.VegetationHandles.Num(), Route.Waypoints.Num(), Route.ExpandedNodes,
		SetupMs, InitMs, RouteMs, DeformMs, FirstMs, Warm, Samples.Num(), Samples[(Steps * 50 - 1) / 100],
		Samples[(Steps * 95 - 1) / 100], Samples.Last(), Slow, Updates, 1000. * (Probe.FlowSeconds - FlowStart),
		uint64(FPlatformMemory::GetStats().UsedPhysical)));
	return bComplete;
}

#endif

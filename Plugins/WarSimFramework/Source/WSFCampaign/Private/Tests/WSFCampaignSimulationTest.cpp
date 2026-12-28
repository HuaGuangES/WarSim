// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFBattleContracts.h"
#include "WSFBattleResult.h"

/**
 * @file WSFCampaignSimulationTest.cpp
 * @brief 用三个据点和两段等长道路覆盖战略跨时段管线、城建与真实入战边界。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaignTests
{
	static FWSFCampaignState MakeState()
	{
		FWSFCampaignState State;
		State.Clock.SecondsPerPhase = 1;
		State.Clock.PhaseOfDay = 0;
		for (int32 Index = 0; Index < 3; ++Index)
		{
			FWSFGraphNode Node;
			Node.NodeId = FWSFGraphNodeId(Index, 2);
			Node.MapPos2D = FVector2f(100.0f * Index, 0);
			Node.OwnerGroupId = Index < 2 ? 1 : 2;
			State.Graph.AddOrUpdateNode(Node);
			auto& City = State.Cities.AddDefaulted_GetRef();
			City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
			City.Grid.Initialize(6, 4);
			City.Materials = 100;
			if (Index > 0)
			{
				FWSFGraphEdge Road;
				Road.EdgeId = Index;
				Road.NodeA = FWSFGraphNodeId(Index - 1, 2);
				Road.NodeB = Node.NodeId;
				State.Graph.AddOrUpdateEdge(Road);
			}
		}
		auto& Army = State.Armies.AddDefaulted_GetRef();
		Army.Id = FWSFArmyId(0, 3);
		Army.Faction = FWSFFactionId(1);
		Army.Station = State.Cities[0].Id;
		Army.TroopRow = TEXT("Line");
		Army.Soldiers = 10;
		Army.Grain = 20;
		return State;
	}

	static FWSFCampaignState MakeEncounter()
	{
		auto State = MakeState();
		auto& Left = State.Armies[0];
		Left.Station = State.Cities[1].Id;
		Left.Destination = State.Cities[2].Id;
		Left.Speed = 80.0f;
		auto Right = Left;
		Right.Id = FWSFArmyId(1, 4);
		Right.Faction = FWSFFactionId(2);
		Right.Station = Left.Destination;
		Right.Destination = Left.Station;
		State.Armies.Add(Right);
		return State;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignConstructionTest, "WarSim.M1.Campaign.Construction",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignConstructionTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeState();
	const auto Id = State.Cities[0].Id;
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("城建初始化"), Sim.Initialize(State)))
	{
		return false;
	}
	FWSFConstructionSpec Spec;
	Spec.Type = TEXT("Farm");
	Spec.Cost = 30;
	Spec.Grain = 5;
	Spec.NeighborBonus = 2;
	Spec.Size = FIntPoint(2, 1);
	const int32 First = Sim.Build(Id, Spec, FIntPoint(0, 0), 1);
	TestEqual(TEXT("旋转后覆盖第二行"), Sim.FindCity(Id)->Grid.GetBuildingAtCell(0, 1), First);
	TestEqual(TEXT("重叠不扣资源"), Sim.Build(Id, Spec, FIntPoint(0, 1), 0), INDEX_NONE);
	TestTrue(TEXT("第二项施工"), Sim.Build(Id, Spec, FIntPoint(1, 0), 1) != INDEX_NONE);
	TestEqual(TEXT("只扣两次"), Sim.FindCity(Id)->Materials, 40);
	Sim.Advance(1);
	TestEqual(TEXT("在建项目不提供邻接收益"), Sim.FindCity(Id)->Grain, 5);
	Sim.Advance(1);
	TestEqual(TEXT("相邻多格只计算一次"), Sim.FindCity(Id)->Grain, 19);
	TestTrue(TEXT("拆除成功"), Sim.Demolish(Id, First));
	Sim.Advance(1);
	TestEqual(TEXT("拆除撤销邻接收益"), Sim.FindCity(Id)->Grain, 24);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityReceiptTest, "WarSim.M1.Campaign.CityReceipt",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityReceiptTest::RunTest(const FString& Parameters)
{
	// 满仓时按实际到账记账，军团取粮只计入来源城。读档及切换观察对象不能沿用旧明细。
	auto State = WSFCampaignTests::MakeState();
	const auto Id = State.Cities[0].Id;
	State.Cities[0].Grain = MAX_int32 - 2;
	State.Cities[0].Materials = MAX_int32 - 1;
	State.Armies[0].Destination = State.Cities[1].Id;
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("初始化库存边界"), Sim.Initialize(State))) { return false; }
	Sim.ObserveCity(Id);
	FWSFConstructionSpec Spec;
	Spec.Type = TEXT("Storage");
	Spec.Grain = 8;
	Spec.Materials = 4;
	Spec.NeighborBonus = 7;
	TestTrue(TEXT("建造与推进"), Sim.Build(Id, Spec, {0, 0}, 0) != INDEX_NONE && Sim.Advance(1) == 1);
	const auto& Bill = Sim.GetCityReceipt();
	TestTrue(TEXT("产出封顶后再调粮"), Bill.BaseGrain == 2 && Bill.Materials == 1 && Bill.Supplied == 80
		&& Sim.FindCity(Id)->Grain == MAX_int32 - 80);
	TArray<uint8> Data;
	if (!TestTrue(TEXT("读档清除回执"), Sim.Save(Data) && Sim.Load(Data) && Bill.Phase == INDEX_NONE)) { return false; }
	Sim.ObserveCity(Id);
	TestTrue(TEXT("未到时段不补发产出"), Sim.Advance(.25f) == 0 && Bill.Phase == INDEX_NONE);
	TestTrue(TEXT("余下时长只结算一次"), Sim.Advance(.75f) == 1 && Bill.Phase == 2 && Bill.BaseGrain == 8 && Bill.Materials == 0);
	Sim.ObserveCity(State.Cities.Last().Id);
	TestEqual(TEXT("换城立即清空"), Bill.Phase, int64(INDEX_NONE));
	return true;
}

/** 三种长宽比与配方铺满规则矩形。用网格边数独立计算邻接总量，避免用被测查询生成期望。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityScaleTest, "WarSim.M1.Campaign.CityScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityScaleTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeState();
	State.Armies.Reset();
	constexpr int32 Columns = 24, Rows = 16;
	constexpr int32 Count = Columns * Rows;
	constexpr int32 DirectedEdges = 2 * ((Columns - 1) * Rows + Columns * (Rows - 1));
	for (int32 I = 0; I < State.Cities.Num(); ++I)
	{
		auto& City = State.Cities[I];
		FWSFConstructionSpec Spec;
		Spec.Type = FName(*FString::Printf(TEXT("Plan%d"), I));
		Spec.Size = FIntPoint(I + 1, 1);
		Spec.Grain = I + 1;
		Spec.NeighborBonus = 3 - I;
		Spec.Materials = I;
		const auto Size = FWSFCityGrid2D::GetRotatedFootprintSize(Spec.Size, I);
		City.Grid.Initialize(Columns * Size.X, Rows * Size.Y);
		for (int32 J = 0; J < Count; ++J)
		{
			auto& Item = City.Buildings.AddDefaulted_GetRef();
			Item.Id = City.NextBuildingId++;
			Item.Spec = Spec;
			Item.Remaining = 0;
			if (!City.Grid.PlaceBuilding(Item.Id, {J % Columns * Size.X, J / Columns * Size.Y}, Spec.Size, I))
			{
				AddError(TEXT("规模样本占地无效"));
				return false;
			}
		}
	}
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("多城满载初始化"), Sim.Initialize(State))) { return false; }
	TArray<uint8> Reference;
	for (int32 Run = 0; Run < 2; ++Run)
	{
		if (!Sim.Initialize(State)) { return false; }
		if (Run) { Sim.ObserveCity(State.Cities[1].Id); }
		TArray<double> Times;
		for (int32 Step = 0; Step < 32; ++Step)
		{
			const double Start = FPlatformTime::Seconds();
			const int32 Advanced = Sim.Advance(1.f);
			Times.Add(1000.0 * (FPlatformTime::Seconds() - Start));
			TestEqual(TEXT("每次只推进一段"), Advanced, 1);
		}
		Times.Sort();
		AddInfo(FString::Printf(TEXT("城建负载 | 3 城 %d 栋 32 段 观察 %d 单段中位 %.3f ms 最大 %.3f ms"),
			Count * State.Cities.Num(), Run, Times[16], Times.Last()));
		for (int32 I = 0; I < State.Cities.Num(); ++I)
		{
			const auto& City = Sim.GetState().Cities[I];
			TestEqual(TEXT("四向邻接去重并排除对角"), City.Grain, 32 * (Count * (I + 1) + DirectedEdges * (3 - I)));
			TestEqual(TEXT("建材逐段到账"), City.Materials, 100 + 32 * Count * I);
		}
		TestEqual(TEXT("只追踪指定城最近一段"), Sim.GetCityReceipt().Bonuses.Num(), Run * DirectedEdges);
		TArray<uint8> Snapshot;
		if (!TestTrue(TEXT("满载存档"), Sim.Save(Snapshot))) { return false; }
		if (!Run) { Reference = MoveTemp(Snapshot); }
		else { TestTrue(TEXT("观察不改变任何存档字节"), Reference == Snapshot); }
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignMarchTest, "WarSim.M1.Campaign.March",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignMarchTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeState();
	const auto Goal = State.Cities.Last().Id;
	const auto Id = State.Armies[0].Id;
	State.Armies[0].Speed = 150;
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("行军初始化"), Sim.Initialize(State)))
	{
		return false;
	}
	TestFalse(TEXT("旧世代无法下令"), Sim.March(FWSFArmyId(0, 2), Goal));
	TestTrue(TEXT("出发"), Sim.March(Id, Goal));
	Sim.SetPaused(true);
	TestEqual(TEXT("暂停不累计时段"), Sim.Advance(6), 0);
	Sim.SetPaused(false);
	Sim.Advance(1);
	TestEqual(TEXT("跨节点余量继续行军"), Sim.GetMapPosition(*Sim.FindArmy(Id)).X, 150.0f);
	const auto Legs = Sim.GetRecentLegs();
	TestTrue(TEXT("跨路段轨迹保留转折点"), Legs.Num() == 2 && Legs[0].EdgeId == 1 && Legs[1].EdgeId == 2
		&& Legs[0].EndTime == Legs[1].BeginTime && Legs[0].EndProgress == 1.0f && Legs[1].EndProgress == 0.5f);
	TestEqual(TEXT("只消耗一期粮食"), Sim.FindArmy(Id)->Grain, 19);
	Sim.Advance(1);
	TestEqual(TEXT("无守军据点改属"), Sim.GetState().Graph.FindNode(Goal.ToGraphNodeId())->OwnerGroupId, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignSupplyTest, "WarSim.M1.Campaign.Supply",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignSupplyTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeState();
	auto& Army = State.Armies[0];
	Army.Station = State.Cities[1].Id;
	Army.Grain = 0;
	Army.GrainCapacity = 4;
	Army.Speed = 40;
	Army.bAutoMarch = true;
	State.Cities[0].Grain = 10;
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("粮道初始化"), Sim.Initialize(State)))
	{
		return false;
	}
	Sim.Advance(1);
	TestEqual(TEXT("从相邻己方仓库领取"), Sim.GetState().Cities[0].Grain, 6);
	TestEqual(TEXT("扣除当期口粮"), Sim.FindArmy(Army.Id)->Grain, 3);
	TestEqual(TEXT("自主选敌并行进"), Sim.GetMapPosition(*Sim.FindArmy(Army.Id)).X, 140.0f);
	auto Road = *State.Graph.FindEdge(1);
	Swap(Road.NodeA, Road.NodeB);
	Road.bBidirectional = false;
	State.Graph.AddOrUpdateEdge(Road);
	if (!TestTrue(TEXT("反向单行粮道"), Sim.Initialize(State)))
	{
		return false;
	}
	Sim.Advance(1);
	TestEqual(TEXT("逆向禁运"), Sim.GetState().Cities[0].Grain, 10);
	TestEqual(TEXT("断粮减速"), Sim.GetMapPosition(*Sim.FindArmy(Army.Id)).X, 120.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignEncounterTest, "WarSim.M1.Campaign.Encounter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignEncounterTest::RunTest(const FString& Parameters)
{
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("遭遇初始化"), Sim.Initialize(WSFCampaignTests::MakeEncounter())))
	{
		return false;
	}
	TestEqual(TEXT("相遇后停止多时段推进"), Sim.Advance(4), 1);
	TestTrue(TEXT("同边对向穿越触发战斗"), Sim.HasEncounter());
	TestEqual(TEXT("停在相遇位置"), Sim.GetMapPosition(Sim.GetState().Armies[0]).X, 150.0f);
	TestEqual(TEXT("遭遇冻结时钟"), Sim.Advance(1), 0);
	const int64 Serial = Sim.GetState().Encounter.Serial;
	FWSFBattleInitContext Context;
	if (!TestTrue(TEXT("准备战斗"), Sim.PrepareBattle(Context)))
	{
		return false;
	}
	TestEqual(TEXT("继承战略时段"), Context.CampaignTick, static_cast<int64>(1));
	TestEqual(TEXT("继承时辰"), Context.Environment.FixedTimeOfDayNormalized, Sim.GetState().Clock.GetNormalizedTimeOfDay());
	FWSFBattleField25D Field;
	Field.Initialize(32, 16, 100, FVector2f(-1600, -800));
	FWSFBattleSimulation Battle;
	if (!TestTrue(TEXT("开局快照可进入正式战斗"), Battle.InitializeBattle(Context, Field, {{FName(TEXT("Line")), FWSFTroopTableRow()}}, {})
		&& Battle.StartCombat()))
	{
		return false;
	}
	FWSFBattleResult Result;
	Result.EndReason = EWSFBattleEndReason::Rout;
	Result.WinnerFactionId = Context.LeftSideFactionId;
	for (const auto& Squad : Context.ParticipatingSquads)
	{
		auto& Outcome = Result.SquadOutcomes.AddDefaulted_GetRef();
		Outcome.SquadId = Squad.SquadId;
		Outcome.SurvivingCount = Squad.InitialSoldierCount;
	}
	++Result.SquadOutcomes[0].CapturedCount;
	TestFalse(TEXT("拒绝超出编制的战报"), Sim.ResolveBattle(Serial, Result));
	--Result.SquadOutcomes[0].CapturedCount;
	TestTrue(TEXT("提交战报"), Sim.ResolveBattle(Serial, Result));
	TestEqual(TEXT("继续消费遭遇前未走完的距离"), Sim.GetMapPosition(Sim.GetState().Armies[0]).X, 180.0f);
	TestEqual(TEXT("续行不重复扣粮"), Sim.GetState().Armies[0].Grain, 19);
	TestFalse(TEXT("重复提交无效"), Sim.ResolveBattle(Serial, Result));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignArchiveTest, "WarSim.M1.Campaign.Archive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignArchiveTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeEncounter();
	FWSFCampaignSimulation Source;
	if (!TestTrue(TEXT("初始状态"), Source.Initialize(State)))
	{
		return false;
	}
	FWSFConstructionSpec Spec;
	Spec.Type = TEXT("Workshop");
	Spec.Phases = 3;
	Source.Build(State.Cities[0].Id, Spec, FIntPoint(1, 1), 0);
	Source.Advance(1);
	TArray<uint8> Bytes;
	FWSFCampaignSimulation Loaded;
	if (!TestTrue(TEXT("战略档写入与恢复"), Source.Save(Bytes) && Loaded.Load(Bytes)))
	{
		return false;
	}
	TestTrue(TEXT("遭遇与剩余时段保留"), Loaded.HasEncounter()
		&& Loaded.GetState().RemainingPhase == Source.GetState().RemainingPhase);
	TestTrue(TEXT("施工进度与占地保持"), Loaded.GetState().Cities[0].Buildings.Num() == 1
		&& Loaded.GetState().Cities[0].Buildings[0].Remaining == 2 && Loaded.GetState().Cities[0].Grid.GetBuildingAtCell(1, 1) == 1);
	TestEqual(TEXT("配置字段也参与快照"), Loaded.GetState().Clock.SecondsPerPhase, 1.0f);
	TestTrue(TEXT("恢复图索引"), Loaded.GetState().Graph.IsAdjacencySynced());
	Bytes.Last() ^= 1;
	TestFalse(TEXT("损坏档拒绝"), Loaded.Load(Bytes));
	Bytes.Pop();
	TestFalse(TEXT("截断档拒绝"), Loaded.Load(Bytes));
	State.Armies[1].Id = State.Armies[0].Id;
	TestFalse(TEXT("重复句柄拒绝"), Loaded.Initialize(State));
	TestTrue(TEXT("失败保持原战局"), Loaded.HasEncounter());
	return true;
}


IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignGrowthTest, "WarSim.M1.Campaign.Growth",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignGrowthTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeEncounter();
	State.BattleExperience = 205;
	State.ExperiencePerLevel = 100;
	auto& Hero = State.Armies[0].Heroes.AddDefaulted_GetRef();
	Hero.HeroId = FWSFHeroId(3, 2);
	Hero.HeroRowName = TEXT("Leader");
	Hero.FactionId = State.Armies[0].Faction;
	Hero.Experience = 10;
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("武将成长初始化"), Sim.Initialize(State)))
	{
		return false;
	}
	Sim.Advance(1);
	FWSFBattleInitContext Context;
	if (!TestTrue(TEXT("武将随军入战"), Sim.PrepareBattle(Context) && Context.ParticipatingHeroes.Num() == 1))
	{
		return false;
	}
	FWSFBattleResult Result;
	Result.EndReason = EWSFBattleEndReason::Timeout;
	for (const auto& Item : Context.ParticipatingSquads)
	{
		auto& Outcome = Result.SquadOutcomes.AddDefaulted_GetRef();
		Outcome.SquadId = Item.SquadId;
		Outcome.SurvivingCount = Item.InitialSoldierCount;
	}
	TestTrue(TEXT("平局双方退回"), Sim.ResolveBattle(Sim.GetState().Encounter.Serial, Result) && !Sim.HasEncounter());
	const auto& Updated = Sim.GetState().Armies[0].Heroes[0];
	TestTrue(TEXT("跨级保留余量"), Updated.Level == 3 && Updated.Experience == 15);
	TestEqual(TEXT("快照不随战后成长变化"), Context.ParticipatingHeroes[0].Level, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignReplayTest, "WarSim.M1.Campaign.Replay",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignReplayTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeState();
	State.Armies[0].Destination = State.Cities[2].Id;
	State.Armies[0].Speed = 30.0f;
	FWSFCampaignSimulation A;
	FWSFCampaignSimulation B;
	if (!TestTrue(TEXT("构造双实例"), A.Initialize(State) && B.Initialize(State)))
	{
		return false;
	}
	A.Advance(3.5f);
	for (int32 Step = 0; Step < 14; ++Step)
	{
		B.Advance(0.25f);
	}
	TArray<uint8> First;
	TArray<uint8> Second;
	TestTrue(TEXT("相同输入分批推进后存档逐字节一致"), A.Save(First) && B.Save(Second) && First == Second);
	FWSFCampaignSimulation Restored;
	if (!TestTrue(TEXT("行军中途读档"), Restored.Load(Second)))
	{
		return false;
	}
	A.Advance(1.5f);
	Restored.Advance(1.5f);
	TestTrue(TEXT("读档续推与连续运行一致"), A.Save(First) && Restored.Save(Second) && First == Second);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignArchiveScaleTest, "WarSim.M1.Campaign.ArchiveScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignArchiveScaleTest::RunTest(const FString& Parameters)
{
	auto State = WSFCampaignTests::MakeState();
	for (int32 Index = 3; Index < 64; ++Index)
	{
		FWSFGraphNode Node;
		Node.NodeId = FWSFGraphNodeId(Index);
		Node.MapPos2D = FVector2f(100.0f * Index, 0);
		State.Graph.AddOrUpdateNode(Node);
		auto& City = State.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId(Index);
		City.Grid.Initialize(16, 16);
	}
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("多城剧本可初始化"), Sim.Initialize(MoveTemp(State))))
	{
		return false;
	}
	// 只记录同机耗时，不把工作站负载或编辑器调度写成通过条件。
	TArray<uint8> Bytes;
	const double Start = FPlatformTime::Seconds();
	const bool bSaved = Sim.Save(Bytes);
	const double Middle = FPlatformTime::Seconds();
	const bool bRead = Sim.Load(Bytes);
	const double End = FPlatformTime::Seconds();
	AddInfo(FString::Printf(TEXT("64 城内存档 %d 字节，写入 %.3f ms，读取 %.3f ms"), Bytes.Num(),
		(Middle - Start) * 1000.0, (End - Middle) * 1000.0));
	TestTrue(TEXT("读取全量据点与占地"), bSaved && bRead && Sim.GetState().Cities.Num() == 64
		&& Sim.GetState().Cities.Last().Grid.Cells.Num() == 256);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignConditionsTest, "WarSim.M1.Campaign.Conditions",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignConditionsTest::RunTest(const FString&)
{
	auto Initial = WSFCampaignTests::MakeState();
	const auto Start = Initial.Cities[0].Id;
	const auto Junction = Initial.Cities[1].Id;
	const auto Goal = Initial.Cities[2].Id;
	auto& A = Initial.Armies[0];
	A.Speed = 20;
	A.Grain = 0;
	A.GrainCapacity = 2;
	Initial.Cities[0].Grain = 30;
	Initial.Clock.SetPaused(true);
	Initial.Clock.PhaseProgressSeconds = .75f;
	Initial.Clock.TimeScale = 3.f;
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("不同代际的图与军团"), Sim.Initialize(Initial))) { return false; }
	TestTrue(TEXT("封路时拒绝改往不可达目标，保留原令"), Sim.March(A.Id, Junction) && Sim.SetRoadCost(2, 0)
		&& !Sim.March(A.Id, Goal) && Sim.FindArmy(A.Id)->Destination == Junction && !Sim.SetControl(Start, 2));
	TestTrue(TEXT("恢复通行，暂停单步只到下一边界"), Sim.SetRoadCost(2, 1) && Sim.March(A.Id, Goal)
		&& Sim.StepPhase() && Sim.GetState().Clock.TotalElapsedPhases == 1 && Sim.GetState().Clock.IsPaused()
		&& Sim.GetState().Clock.TimeScale == 3 && Sim.GetState().Clock.PhaseProgressSeconds == 0);
	const auto* Receipt = Sim.GetSupply(A.Id);
	TestTrue(TEXT("实际粮源与转移量"), Receipt && Receipt->Source == Start && Receipt->Amount == 2);
	TestTrue(TEXT("占用路段拒绝修改，换旗切断补给"), !Sim.SetRoadCost(1, 0) && Sim.SetControl(Start, 2)
		&& Sim.StepPhase() && !Sim.GetSupply(A.Id) && Sim.FindArmy(A.Id)->Grain == 0);
	const float Before = Sim.FindArmy(A.Id)->Progress;
	TestTrue(TEXT("断供降速"), Sim.StepPhase() && !Sim.FindArmy(A.Id)->bSupplied &&
		FMath::IsNearlyEqual(Sim.FindArmy(A.Id)->Progress - Before, .2f * Initial.ForageSpeedScale));
	TestTrue(TEXT("恢复补给，已进入路段继续推进"), Sim.SetControl(Start, 1) && Sim.SetRoadCost(2, 0)
		&& Sim.StepPhase() && Sim.FindArmy(A.Id)->bSupplied && Sim.FindArmy(A.Id)->EdgeId == 1);
	for (int32 I = 0; I < 4 && Sim.FindArmy(A.Id)->Next.IsValid(); ++I) { Sim.StepPhase(); }
	TestTrue(TEXT("到达中转点再规划，不可达时驻扎"), Sim.FindArmy(A.Id)->Station == Junction
		&& !Sim.FindArmy(A.Id)->Destination.IsValid() && Sim.SetRoadCost(1, 0));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignCompetitionTest, "WarSim.M1.Campaign.Competition",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignCompetitionTest::RunTest(const FString&)
{
	// 同时从两侧抵达中间据点。两个同阵营军团与一个敌军竞争，低编号优先且与输入顺序无关。
	auto Initial = WSFCampaignTests::MakeState();
	auto Left = Initial.Armies[0];
	Left.Destination = Initial.Cities[1].Id;
	Left.Speed = 50;
	auto Ally = Left;
	Ally.Id = FWSFArmyId(4, 9);
	Ally.TroopRow = TEXT("Escort");
	auto Right = Left;
	Right.Id = FWSFArmyId(9, 3);
	Right.Faction = FWSFFactionId(7);
	Right.Station = Initial.Cities[2].Id;
	Right.TroopRow = TEXT("Scout");
	Initial.Armies = {Right, Ally, Left};
	FWSFCampaignSimulation Direct, Replay;
	TArray<uint8> Mid, Expected, Actual;
	if (!TestTrue(TEXT("保存同刻抵达前的独立快照"), Direct.Initialize(Initial) && Direct.Advance(1) == 1
		&& !Direct.HasEncounter() && Direct.Save(Mid) && Replay.Load(Mid))) { return false; }
	TestTrue(TEXT("同刻抵达只结算一次，禁止冻结后修改地图"), Direct.Advance(9) == 1 && Direct.HasEncounter()
		&& Direct.GetState().Encounter.Left == Left.Id && Direct.GetState().Encounter.Right == Right.Id
		&& Direct.GetState().Encounter.Serial == 1 && Direct.FindArmy(Left.Id)->Station == Left.Destination
		&& !Direct.SetControl(Right.Station, 3) && !Direct.SetRoadCost(1, 0) && !Direct.StepPhase());
	TestTrue(TEXT("读档后以不同帧长推进，竞争结果与剩余时间一致"), Replay.Advance(.5f) == 0
		&& Replay.Advance(.5f) == 1 && Direct.Save(Expected) && Replay.Save(Actual) && Actual == Expected);
	Mid.Last() ^= 1;
	TestTrue(TEXT("坏档不改变任何战略字段"), !Replay.Load(Mid) && Replay.Save(Actual) && Expected == Actual);
	// 对照：一方先到驻扎，另一方仍在下一段抵达，不能在节点被占领的瞬间提前接敌。
	Initial.Armies = {Left, Right};
	Initial.Armies[0].Speed = 100;
	TestTrue(TEXT("先到者等待，第二时段才接敌"), Replay.Initialize(Initial) && Replay.Advance(1) == 1
		&& !Replay.HasEncounter() && Replay.Advance(1) == 1 && Replay.HasEncounter());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignMarchScaleTest, "WarSim.M1.Campaign.MarchScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignMarchScaleTest::RunTest(const FString&)
{
	// 改用非连续句柄、两种编制和矩形道路网。每组八团共享出发地，验证粮仓耗尽后仍能按序换源。
	FWSFCampaignState State;
	constexpr int32 Width = 16;
	const auto NodeId = [](int32 I) { return FWSFGraphNodeId(3 * I + 11, 5); };
	for (int32 I = 0; I < 128; ++I)
	{
		FWSFGraphNode Node;
		Node.NodeId = NodeId(I);
		Node.OwnerGroupId = 37;
		Node.MapPos2D = FVector2f((I % Width) * 100.f, (I / Width) * 100.f);
		State.Graph.AddOrUpdateNode(Node);
		auto& City = State.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
		City.Grid.Initialize(4, 4);
		City.Grain = I == 0 ? 3 : I % Width == 0 ? 10000 : 0;
		for (const int32 Offset : {1, Width})
		{
			if (I < Offset || (Offset == 1 && I % Width == 0)) { continue; }
			FWSFGraphEdge Edge;
			Edge.EdgeId = I * 2 + (Offset == 1 ? 0 : 1);
			Edge.NodeA = NodeId(I - Offset);
			Edge.NodeB = Node.NodeId;
			State.Graph.AddOrUpdateEdge(Edge);
		}
	}
	for (int32 I = 0; I < 64; ++I)
	{
		auto& Army = State.Armies.AddDefaulted_GetRef();
		Army.Id = FWSFArmyId(I + 20, 3);
		Army.Faction = FWSFFactionId(37, 5);
		Army.TroopRow = I % 2 ? TEXT("Rider") : TEXT("Guard");
		Army.Soldiers = I % 2 ? 200 : 800;
		Army.Speed = I % 2 ? 75 : 50;
		Army.Station = State.Cities[I / 8 * Width].Id;
		Army.Destination = State.Cities[I / 8 * Width + Width - 1].Id;
		Army.GrainCapacity = 1;
		Army.Rations = 1;
	}
	State.Clock.SetPaused(true);
	FWSFCampaignSimulation Sim;
	if (!TestTrue(TEXT("替代图初始化"), Sim.Initialize(State))) { return false; }
	TArray<double> Times;
	for (int32 Step = 0; Step < 16; ++Step)
	{
		const double Start = FPlatformTime::Seconds();
		const bool bAdvanced = Sim.StepPhase();
		Times.Add((FPlatformTime::Seconds() - Start) * 1000);
		if (!TestTrue(TEXT("持续推进"), bAdvanced)) { return false; }
		if (Step == 0)
		{
			const auto* LastLocal = Sim.GetSupply(State.Armies[2].Id);
			const auto* NextSource = Sim.GetSupply(State.Armies[3].Id);
			TestTrue(TEXT("第三团耗尽本地粮后第四团立即换源"), LastLocal && NextSource &&
				LastLocal->Source == State.Cities[0].Id && NextSource->Source == State.Cities[Width].Id);
		}
	}
	int32 Total = 0;
	for (const auto& City : Sim.GetState().Cities) { Total += City.Grain; }
	TestTrue(TEXT("口粮守恒，快慢军团分别前进 12 格和 8 格"), Total == 70003 - 16 * 64
		&& Sim.GetState().Armies[0].Station == State.Cities[8].Id && Sim.GetState().Armies[1].Station == State.Cities[12].Id);
	Times.Sort();
	AddInfo(FString::Printf(TEXT("战略负载 | 128 城 232 路 64 团 32000 人 | 16 时段中位 %.3f ms 最大 %.3f ms"),
		(Times[7] + Times[8]) * .5, Times.Last()));

	// 同一进程内对照不共享粮源的路径。空地形标签仍使用默认倍率，但配置非空，
	// 必须逐团独立计算。移除对照项后比较整个战略快照，防止优化改变粮食流向。
	for (auto& Unit : State.Armies) { Unit.TerrainCosts.AddDefaulted(); }
	FWSFCampaignSimulation Reference;
	if (!TestTrue(TEXT("独立寻源初始化"), Reference.Initialize(State))) { return false; }
	Times.Reset();
	for (int32 Step = 0; Step < 16; ++Step)
	{
		const double Start = FPlatformTime::Seconds();
		const bool bAdvanced = Reference.StepPhase();
		Times.Add((FPlatformTime::Seconds() - Start) * 1000);
		if (!TestTrue(TEXT("独立寻源推进"), bAdvanced)) { return false; }
	}
	Times.Sort();
	AddInfo(FString::Printf(TEXT("战略对照 | 逐团独立寻源 | 16 时段中位 %.3f ms 最大 %.3f ms"),
		(Times[7] + Times[8]) * .5, Times.Last()));
	auto Normalized = Reference.GetState();
	for (auto& Unit : Normalized.Armies) { Unit.TerrainCosts.Reset(); }
	TArray<uint8> SharedBytes, ReferenceBytes;
	TestTrue(TEXT("共享寻源与逐团寻源的归一化快照逐字节一致"), Reference.Initialize(MoveTemp(Normalized))
		&& Sim.Save(SharedBytes) && Reference.Save(ReferenceBytes) && SharedBytes == ReferenceBytes);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Simulation/WSFBattleSimulation.h"

#if WITH_DEV_AUTOMATION_TESTS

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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

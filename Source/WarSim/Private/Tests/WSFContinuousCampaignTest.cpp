// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFCampaignSimulation.h"

namespace WarSimCampaignSlice
{
	/** 三座城依次相连，两支守军分属不同阵营，避免首战败军退到下一城干扰对照。 */
	static FWSFCampaignState CreateState()
	{
		FWSFCampaignState State;
		State.BattleExperience = 20;
		State.ExperiencePerLevel = 100;
		State.Clock.PhaseOfDay = 0;
		for (int32 I = 0; I < 3; ++I)
		{
			FWSFGraphNode Node;
			Node.NodeId = FWSFGraphNodeId(I, 2);
			Node.MapPos2D = FVector2f(I * 100.f, 0.f);
			Node.OwnerGroupId = I + 1;
			State.Graph.AddOrUpdateNode(Node);
			auto& City = State.Cities.AddDefaulted_GetRef();
			City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
			City.Grid.Initialize(4, 4);
			City.Materials = 10;
			if (I > 0)
			{
				FWSFGraphEdge Road;
				Road.EdgeId = I;
				Road.NodeA = FWSFGraphNodeId(I - 1, 2);
				Road.NodeB = Node.NodeId;
				State.Graph.AddOrUpdateEdge(Road);
			}

			auto& Army = State.Armies.AddDefaulted_GetRef();
			Army.Id = FWSFArmyId(I, 3);
			Army.Faction = FWSFFactionId(Node.OwnerGroupId);
			Army.Station = City.Id;
			Army.TroopRow = TEXT("Line");
			Army.Soldiers = I == 0 ? 36 : I == 1 ? 20 : 12;
			// 随军粮只够一个时段。首战后必须通过已占领的据点向后方取粮。
			Army.GrainCapacity = Army.Rations = 1;
			Army.Speed = 100.f;
		}
		auto& Hero = State.Armies[0].Heroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(1, 2);
		Hero.FactionId = State.Armies[0].Faction;
		Hero.HeroRowName = TEXT("Leader");
		Hero.Experience = 80;
		return State;
	}

	/** 以公开交接上下文启动真实战局，不改战损或胜方。将战术层实际读到的值留作跨局对照。 */
	struct FRecord
	{
		int32 Soldiers = 0;
		int32 Level = 0;
		float HeroHealth = 0.f;
		float TimeOfDay = 0.f;
		int64 Phase = 0;
		int64 Serial = 0;
		FWSFBattleResult Result;
	};

	static bool Fight(FWSFCampaignSimulation& Campaign, FRecord& Record)
	{
		FWSFBattleInitContext Context;
		if (!Campaign.PrepareBattle(Context) || Context.ParticipatingHeroes.Num() != 1
			|| Context.ParticipatingSquads.Num() != 2 || Campaign.StepPhase()) { return false; }
		Record.Serial = Campaign.GetState().Encounter.Serial;
		Record.Phase = Context.CampaignTick;
		Record.TimeOfDay = Context.Environment.FixedTimeOfDayNormalized;
		Record.Level = Context.ParticipatingHeroes[0].Level;
		FWSFBattleField25D Field;
		Field.Initialize(48, 32, 100.f, FVector2f(-2400.f, -1600.f));
		FWSFBattleSimulation Battle;
		if (!Battle.InitializeBattle(Context, Field, {{FName(TEXT("Line")), FWSFTroopTableRow()}},
			{{FName(TEXT("Leader")), FWSFHeroTableRow()}}) || Battle.GetHeroes().Num() != 1) { return false; }
		const auto Side = Context.ParticipatingHeroes[0].FactionId;
		for (const auto& Squad : Battle.GetSquads())
		{
			if (Squad.FactionId == Side) { Record.Soldiers += Squad.InitialCount; }
		}
		const int32 HeroIndex = Battle.GetHeroes()[0].UnitSoAIndex;
		if (!Battle.GetUnits().MaxHealth.IsValidIndex(HeroIndex)) { return false; }
		Record.HeroHealth = Battle.GetUnits().MaxHealth[HeroIndex];
		if (!Battle.StartCombat()
			|| !Battle.IssueMacroCommand(Context.LeftSideFactionId, EWSFMacroCommandType::AdvanceAndEngage)
			|| !Battle.IssueMacroCommand(Context.RightSideFactionId, EWSFMacroCommandType::AdvanceAndEngage)) { return false; }
		for (int32 I = 0; I < 3600 && Battle.GetPhase() != EWSFBattlePhase::Settlement; ++I)
		{
			Battle.StepFixedTick(1.f / 30.f);
		}
		if (Battle.GetPhase() != EWSFBattlePhase::Settlement) { return false; }
		Record.Result = Battle.GetSettlementResult();
		return Campaign.ResolveBattle(Record.Serial, Record.Result);
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWarSimContinuousCampaignTest, "WarSim.M2.Campaign.ContinuousCampaign",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWarSimContinuousCampaignTest::RunTest(const FString&)
{
	using namespace WarSimCampaignSlice;
	const auto State = CreateState();
	const auto Home = State.Cities[0].Id;
	const auto Fort = State.Cities[1].Id;
	const auto Goal = State.Cities[2].Id;
	const auto Army = State.Armies[0].Id;
	FWSFConstructionSpec Farm;
	Farm.Type = TEXT("Farm");
	Farm.Cost = 3;
	Farm.Grain = 2;
	FWSFCampaignSimulation Campaign;
	if (!TestTrue(TEXT("连续战役初始化"), Campaign.Initialize(State))) { return false; }
	Campaign.SetPaused(true);
	Campaign.ObserveCity(Home);
	if (!TestTrue(TEXT("首城产粮并出征"), Campaign.Build(Home, Farm, {0, 0}, 0) != INDEX_NONE
		&& Campaign.StepPhase() && Campaign.StepPhase() && Campaign.GetCityReceipt().BaseGrain == Farm.Grain
		&& Campaign.March(Army, Fort) && Campaign.StepPhase() && Campaign.HasEncounter())) { return false; }
	FRecord First;
	if (!TestTrue(TEXT("首战真实结算"), Fight(Campaign, First))) { return false; }
	const auto* Survivor = Campaign.FindArmy(Army);
	if (!TestNotNull(TEXT("首战后仍能定位出征军"), Survivor)) { return false; }
	const int32 Left = Survivor->Soldiers;
	AddInfo(FString::Printf(TEXT("连续战役 | 首战 %lld 时段 %lld 兵力 %d -> %d 武将 %d 生命 %.1f"),
		First.Serial, First.Phase, First.Soldiers, Left, First.Level, First.HeroHealth));
	if (!TestTrue(TEXT("有实际战损并夺取中继城"), First.Result.WinnerFactionId == Survivor->Faction
		&& Left > 0 && Left < First.Soldiers && Survivor->Station == Fort && Survivor->Grain == 0
		&& Campaign.GetState().Graph.FindNode(Fort.ToGraphNodeId())->OwnerGroupId == Survivor->Faction.Value)) { return false; }
	TArray<uint8> Snapshot;
	if (!TestTrue(TEXT("保存首战后的唯一分叉点"), Campaign.Save(Snapshot))) { return false; }

	FRecord Supplied;
	TArray<uint8> Baseline;
	enum class EBranch { Continue, Reload, BlockRoad };
	for (const EBranch Branch : {EBranch::Continue, EBranch::Reload, EBranch::BlockRoad})
	{
		// 对照直接续玩与读档续玩，再单独关闭身后道路。前方路程、守军和出发时刻始终相同。
		const bool bReload = Branch != EBranch::Continue;
		const bool bBlocked = Branch == EBranch::BlockRoad;
		if (bReload && !TestTrue(TEXT("恢复首战后存档"), Campaign.Load(Snapshot))) { return false; }
		if (bBlocked && !TestTrue(TEXT("封锁后方粮道"), Campaign.SetRoadCost(1, 0.f))) { return false; }
		Campaign.ObserveCity(Home);
		if (!TestTrue(TEXT("第二次出征"), Campaign.March(Army, Goal) && Campaign.StepPhase())) { return false; }
		const auto* Receipt = Campaign.GetSupply(Army);
		const auto* Marching = Campaign.FindArmy(Army);
		if (!TestNotNull(TEXT("次战前仍能定位出征军"), Marching)) { return false; }
		if (!TestTrue(TEXT("补给来自后方，断粮只能走半程"), bBlocked
			? !Receipt && !Campaign.HasEncounter() && !Marching->bSupplied
				&& FMath::IsNearlyEqual(Marching->Progress, .5f)
			: Receipt && Receipt->Source == Home && Receipt->Amount == 1 && Campaign.HasEncounter())) { return false; }
		if (bBlocked && !TestTrue(TEXT("断粮延后一时段接敌"), Campaign.StepPhase() && Campaign.HasEncounter())) { return false; }
		if (!TestFalse(TEXT("首战迟到战报不能覆盖第二战"), Campaign.ResolveBattle(First.Serial, First.Result))) { return false; }
		FRecord Second;
		if (!TestTrue(TEXT("第二战真实结算"), Fight(Campaign, Second))) { return false; }
		const auto* Veteran = Campaign.FindArmy(Army);
		if (!TestNotNull(TEXT("次战后仍能定位出征军"), Veteran)) { return false; }
		const int32 Remaining = Veteran->Soldiers;
		TestTrue(TEXT("战损和成长进入第二战的实际单位"), Second.Soldiers == Left && Second.Level == First.Level + 1
			&& Second.HeroHealth > First.HeroHealth && Second.Serial == First.Serial + 1);
		TestTrue(TEXT("两战各回写一次"), Veteran->Heroes.Num() == 1 && Veteran->Heroes[0].Experience == 20
			&& !Campaign.ResolveBattle(Second.Serial, Second.Result));
		if (!bReload) { Supplied = Second; }
		if (bBlocked) { TestTrue(TEXT("断粮推迟接敌，武将成长保持一致"), Second.Phase == Supplied.Phase + 1
			&& Second.TimeOfDay != Supplied.TimeOfDay && Second.HeroHealth == Supplied.HeroHealth); }
		if (!TestTrue(TEXT("战后回到首城扩建并恢复生产"), Campaign.Build(Home, Farm, {1, 0}, 0) != INDEX_NONE
			&& Campaign.StepPhase() && Campaign.StepPhase() && Campaign.FindCity(Home)->Materials == 4
			&& Campaign.FindCity(Home)->Buildings.Num() == 2
			&& Campaign.GetCityReceipt().BaseGrain == 2 * Farm.Grain)) { return false; }
		if (!bBlocked)
		{
			TArray<uint8> After;
			if (!TestTrue(TEXT("保存次战后经营状态"), Campaign.Save(After))) { return false; }
			if (!bReload) { Baseline = MoveTemp(After); }
			else { TestTrue(TEXT("通路读档与直接续玩到扩建后存档逐字节一致"), After == Baseline
				&& Second.Phase == Supplied.Phase && Second.TimeOfDay == Supplied.TimeOfDay); }
		}
		AddInfo(FString::Printf(TEXT("连续战役 | 读档 %d 断路 %d 次战 %lld 时段 %lld 时辰 %.4f 兵力 %d -> %d 武将 %d 生命 %.1f 首城存粮 %d 基础产粮 %d"),
			int32(bReload), int32(bBlocked), Second.Serial, Second.Phase, Second.TimeOfDay, Second.Soldiers, Remaining,
			Second.Level, Second.HeroHealth, Campaign.FindCity(Home)->Grain, Campaign.GetCityReceipt().BaseGrain));
	}
	return true;
}

#endif

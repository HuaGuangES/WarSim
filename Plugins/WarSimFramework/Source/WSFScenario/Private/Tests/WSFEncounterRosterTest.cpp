// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"
#include "Campaign/WSFEncounterRoster.h"
#include "WSFBattleContracts.h"
#include "WSFBattleResult.h"

#if WITH_DEV_AUTOMATION_TESTS

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFEncounterRosterTest, "WarSim.M2.Scenario.EncounterRoster",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFEncounterRosterTest::RunTest(const FString&)
{
	// 不规则余数、低员额、千人编制和世代号同时覆盖。使用反序战报，禁止按数组下标结算。
	for (const int32 Count : {1, 2, 17, 800})
	{
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(9);
		Context.RightSideFactionId = FWSFFactionId(22);
		Context.ParticipatingSquads.Add({FWSFSquadId(3, 4), Context.LeftSideFactionId, TEXT("A"), Count});
		Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("B"), Count});
		TArray<FWSFEncounterDetachment> Layout;
		for (int32 Weight : {4, 2, 1})
		{
			auto& Part = Layout.AddDefaulted_GetRef();
			Part.Source = TEXT("A");
			Part.Troop = TEXT("Other");
			Part.Weight = Weight;
		}
		FWSFEncounterRoster Roster;
		if (!TestTrue(TEXT("展开任意规模"), Roster.Expand(Context, Layout, Context.LeftSideFactionId))) { return false; }
		TestEqual(TEXT("低兵力不产生空军团"), Context.ParticipatingSquads.Num(), FMath::Min(Count, 3) + 1);
		FWSFBattleResult Report, Merged;
		for (const auto& Squad : Context.ParticipatingSquads)
		{
			TestTrue(TEXT("各队保持非空"), Squad.InitialSoldierCount > 0);
			auto& Outcome = Report.SquadOutcomes.AddDefaulted_GetRef();
			Outcome.SquadId = Squad.SquadId;
			Outcome.SurvivingCount = Squad.InitialSoldierCount;
		}
		Report.SquadOutcomes.Swap(0, Report.SquadOutcomes.Num()-1);
		TestTrue(TEXT("反序合并后两侧兵力守恒"), Roster.Merge(Report, Merged) && Merged.SquadOutcomes.Num() == 2 &&
			Merged.SquadOutcomes[0].SquadId == FWSFSquadId(3,4) && Merged.SquadOutcomes[0].SurvivingCount == Count &&
			Merged.SquadOutcomes[1].SurvivingCount == Count);
		++Report.SquadOutcomes[0].KilledCount;
		TestFalse(TEXT("拒绝超额"), Roster.Merge(Report, Merged));
		--Report.SquadOutcomes[0].KilledCount;
		++Report.SquadOutcomes[0].SquadId.Generation;
		TestFalse(TEXT("拒绝过期句柄"), Roster.Merge(Report, Merged));
		Report.SquadOutcomes[0] = Report.SquadOutcomes[1];
		TestFalse(TEXT("重复项不能代替缺失项"), Roster.Merge(Report, Merged));
	}
	return true;
}

#endif

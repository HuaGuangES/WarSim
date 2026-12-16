// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Demo/WSFDemoCampaignGameMode.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFCampaignDemoTest.cpp
 * @brief 用独立游戏世界验证战略遭遇与单局战场的双向交接，避免模拟战报掩盖双方编制口径差异。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignDemoTest, "WarSim.M2.CampaignView.BattleRoundTrip",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignDemoTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	auto* Pawn = World->SpawnActor<AWSFDemoCampaignPawn>();
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestTrue(TEXT("宿主与单局子系统就绪"), Pawn && Battle))
	{
		return false;
	}
	Pawn->DispatchBeginPlay();

	// 保留样例的道路与编制，只缩短接敌时间。双方在同一条道路上迎面相遇。
	auto State = Pawn->MakeScenario();
	State.Armies[0].Station = FWSFSettlementId(3);
	State.Armies[0].Destination = FWSFSettlementId(4);
	State.Armies[1].Destination = FWSFSettlementId(3);
	State.Armies[0].Speed = State.Armies[1].Speed = 500;
	TestTrue(TEXT("战略初始化"), Pawn->InitializeCampaign(MoveTemp(State), FWSFFactionId(1)));
	Pawn->Tick(3);
	if (!TestTrue(TEXT("地图隐藏并交接战场"), Pawn->IsInBattle() && Pawn->IsHidden()))
	{
		return false;
	}
	const auto& Campaign = Pawn->GetSimulation();
	const int32 Phase = Campaign.GetState().Clock.PhaseOfDay;
	const int32 Grain = Campaign.GetState().Armies[0].Grain;
	Pawn->Tick(6);
	Battle->SetBattleTimeScale(4.0f);
	for (int32 Index = 0; Index < 1200 && Pawn->IsInBattle(); ++Index)
	{
		Battle->Tick(1.0f / 30);
	}
	TestTrue(TEXT("战后自动恢复地图"), !Pawn->IsInBattle() && !Pawn->IsHidden() && !Campaign.HasEncounter());
	TestEqual(TEXT("交接期间不推进时辰"), Campaign.GetState().Clock.PhaseOfDay, Phase);
	TestEqual(TEXT("交接期间不重复扣粮"), Campaign.GetState().Armies[0].Grain, Grain);
	const auto& Result = Battle->GetSimulation().GetSettlementResult();
	TestEqual(TEXT("两支编制均有战报"), Result.SquadOutcomes.Num(), 2);
	for (const auto& Outcome : Result.SquadOutcomes)
	{
		const auto* Army = Campaign.FindArmy(FWSFArmyId(Outcome.SquadId.Value, Outcome.SquadId.Generation));
		TestTrue(TEXT("按世代句柄回写存活数"), Army && Army->Soldiers == Outcome.SurvivingCount);
	}
	Pawn->Tick(3);
	TestTrue(TEXT("战略时钟恢复"), Campaign.GetState().Clock.PhaseOfDay != Phase);
	return true;
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignPawn.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Engine/World.h"
#include "Misc/AutomationTest.h"

/**
 * @file WSFCampaignViewTest.cpp
 * @brief 在独立世界验证曲线道路、驻军权限、城市预览与遭遇通知。所有修改经正式战略命令提交。
 */

namespace WSFCampaignViewTests
{
	struct FScene
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AWSFCampaignPawn* Pawn = World->SpawnActor<AWSFCampaignPawn>();
		FWSFCampaignState State;

		FScene()
		{
			State.Clock.SecondsPerPhase = 1.0f;
			for (int32 Index = 0; Index < 2; ++Index)
			{
				FWSFGraphNode Node;
				Node.NodeId = FWSFGraphNodeId(Index);
				Node.MapPos2D = FVector2f(800.0f * Index, 0);
				Node.OwnerGroupId = Index + 1;
				State.Graph.AddOrUpdateNode(Node);
				auto& City = State.Cities.AddDefaulted_GetRef();
				City.Id = FWSFSettlementId(Index);
				City.Grid.Initialize(4, 3);
				City.Materials = 10;
				auto& Army = State.Armies.AddDefaulted_GetRef();
				Army.Id = FWSFArmyId(Index);
				Army.TroopRow = TEXT("Line");
				Army.Station = City.Id;
				Army.Faction = FWSFFactionId(Index + 1);
				Army.Speed = 400;
				Army.Grain = 10;
			}
			FWSFGraphEdge Edge;
			Edge.EdgeId = 1;
			Edge.NodeA = FWSFGraphNodeId(0);
			Edge.NodeB = FWSFGraphNodeId(1);
			State.Graph.AddOrUpdateEdge(Edge);
		}

		~FScene()
		{
			World->DestroyWorld(false);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignViewMapTest, "WarSim.M2.CampaignView.Map",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignViewMapTest::RunTest(const FString& Parameters)
{
	WSFCampaignViewTests::FScene Scene;
	auto* Pawn = Scene.Pawn;
	if (!TestTrue(TEXT("地图初始化"), Pawn && Pawn->InitializeCampaign(Scene.State, FWSFFactionId(1))))
	{
		return false;
	}
	TestFalse(TEXT("不可控制敌军"), Pawn->SelectArmy(FWSFArmyId(1)));
	TestTrue(TEXT("选择并行军"), Pawn->SelectArmy(FWSFArmyId(0)) && Pawn->OrderMarch(FWSFSettlementId(1)));
	Pawn->Tick(1);
	const auto& State = Pawn->GetSimulation().GetState();
	const auto Position = Pawn->GetArmyPosition(State.Armies[0]);
	TestTrue(TEXT("军团沿实际道路曲线插值"), Position.X == 400 && Position.Y != 0
		&& Position == AWSFCampaignPawn::RoadPoint(State.Graph, State.Graph.GetEdges()[0], 0.5f));
	TArray<uint8> Bytes;
	TestTrue(TEXT("快照与选择独立"), Pawn->GetSimulation().Save(Bytes) && Pawn->RestoreCampaign(Bytes)
		&& !Pawn->GetSelectedArmy().IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignViewCityTest, "WarSim.M2.CampaignView.City",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignViewCityTest::RunTest(const FString& Parameters)
{
	WSFCampaignViewTests::FScene Scene;
	auto* Pawn = Scene.Pawn;
	if (!TestTrue(TEXT("城建初始化"), Pawn && Pawn->InitializeCampaign(Scene.State, FWSFFactionId(1))))
	{
		return false;
	}
	auto& Plan = Pawn->Blueprints.AddDefaulted_GetRef();
	Plan.Type = TEXT("Depot");
	Plan.Size = FIntPoint(2, 1);
	Plan.Cost = 5;
	const auto& Grid = Pawn->GetSimulation().GetState().Cities[0].Grid;
	TestTrue(TEXT("左下边缘属于首格"), AWSFCampaignPawn::LocalToCell(FVector2f(-200, -150), Grid) == FIntPoint(0, 0));
	TestTrue(TEXT("负值越界不截断到首格"), AWSFCampaignPawn::LocalToCell(FVector2f(-201, -150), Grid).X == -1);
	TestFalse(TEXT("敌城不可建造"), Pawn->EnterCity(FWSFSettlementId(1)));
	TestTrue(TEXT("进入己城"), Pawn->EnterCity(FWSFSettlementId(0)));
	TestFalse(TEXT("水平超界"), Pawn->PreviewBuilding({3, 0}, 0));
	TestTrue(TEXT("旋转后可放置"), Pawn->PreviewBuilding({3, 0}, 1) && Pawn->PlaceBuilding());
	TestFalse(TEXT("重叠预览不可提交"), Pawn->PreviewBuilding({3, 0}, 1) || Pawn->PlaceBuilding());
	TestTrue(TEXT("通过占地第二格拆除"), Pawn->RemoveBuilding({3, 1}));
	Pawn->LeaveCity();
	TestFalse(TEXT("离开城市清空视图"), Pawn->GetOpenCity().IsValid());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignViewEncounterTest, "WarSim.M2.CampaignView.Encounter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignViewEncounterTest::RunTest(const FString& Parameters)
{
	WSFCampaignViewTests::FScene Scene;
	Scene.State.Armies[0].Destination = FWSFSettlementId(1);
	Scene.State.Armies[1].Destination = FWSFSettlementId(0);
	auto* Pawn = Scene.Pawn;
	if (!TestTrue(TEXT("遭遇场景"), Pawn && Pawn->InitializeCampaign(Scene.State, FWSFFactionId(1))))
	{
		return false;
	}
	int32 Calls = 0;
	Pawn->EnterCity(FWSFSettlementId(0));
	Pawn->Tick(1);
	TestFalse(TEXT("等待宿主时已退出城建"), Pawn->GetOpenCity().IsValid());
	Pawn->OnEncounter.AddLambda([&Calls](int64) { ++Calls; });
	Pawn->Tick(1);
	Pawn->Tick(1);
	TestEqual(TEXT("同一场遭遇只交接一次"), Calls, 1);
	TestFalse(TEXT("遭遇退出城建"), Pawn->GetOpenCity().IsValid());
	TestFalse(TEXT("交接期间禁止选择"), Pawn->SelectArmy(FWSFArmyId(0)));
	const auto& Armies = Pawn->GetSimulation().GetState().Armies;
	TestTrue(TEXT("对向接触在同一曲线位置"), Pawn->GetArmyPosition(Armies[0]) == Pawn->GetArmyPosition(Armies[1]));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignViewPausedEncounterTest, "WarSim.M2.CampaignView.PausedEncounter",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignViewPausedEncounterTest::RunTest(const FString& Parameters)
{
	WSFCampaignViewTests::FScene Scene;
	Scene.State.Clock.SetPaused(true);
	Scene.State.Armies[0].Destination = FWSFSettlementId(1);
	Scene.State.Armies[1].Destination = FWSFSettlementId(0);
	auto* Pawn = Scene.Pawn;
	if (!TestTrue(TEXT("暂停时打开己方据点"), Pawn && Pawn->InitializeCampaign(Scene.State, FWSFFactionId(1))
		&& Pawn->EnterCity(FWSFSettlementId(0))))
	{
		return false;
	}

	int32 Calls = 0;
	int64 ReceivedSerial = 0;
	Pawn->OnEncounter.AddLambda([&Calls, &ReceivedSerial](int64 Serial)
	{
		++Calls;
		ReceivedSerial = Serial;
	});
	if (!TestTrue(TEXT("单步推进到两军接触"), Pawn->StepCampaign() && Pawn->GetSimulation().HasEncounter()))
	{
		return false;
	}
	const auto& State = Pawn->GetSimulation().GetState();
	const int64 PendingSerial = State.Encounter.Serial;
	TestFalse(TEXT("交接前已经收起城建"), Pawn->GetOpenCity().IsValid());
	TestEqual(TEXT("单步提交过程中不重入宿主"), Calls, 0);
	TestFalse(TEXT("遭遇期间拒绝再次单步"), Pawn->StepCampaign());

	Pawn->Tick(1.0f);
	TestEqual(TEXT("下一帧交接当前序列号"), ReceivedSerial, PendingSerial);
	TestFalse(TEXT("空存档无法替换待处理的遭遇"), Pawn->RestoreCampaign({}));
	Pawn->Tick(1.0f);
	TestEqual(TEXT("读档失败后不重复交接"), Calls, 1);
	TestTrue(TEXT("等待战报期间仍然暂停且不多走时段"), State.Clock.IsPaused() && State.Clock.TotalElapsedPhases == 1);
	return true;
}

#endif

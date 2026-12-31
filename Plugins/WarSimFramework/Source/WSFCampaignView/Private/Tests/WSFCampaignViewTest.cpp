// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignPawn.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "WSFCityProjection.h"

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
	auto* Camera = Pawn->FindComponentByClass<UCameraComponent>();
	if (!TestNotNull(TEXT("战略与城建共用相机"), Camera)) { return false; }
	const auto MapCamera = Camera->GetRelativeTransform();
	TestTrue(TEXT("进入己城"), Pawn->EnterCity(FWSFSettlementId(0)));
	const auto CityCamera = Camera->GetRelativeTransform();
	TestTrue(TEXT("未指定地形时沿用居中的百厘米网格"),
		(CityCamera.GetTranslation() + CityCamera.GetRotation().GetForwardVector() * 680.).IsNearlyZero(.001));
	TInlineComponentArray<UInstancedStaticMeshComponent*> Batches(Pawn);
	int32 Tiles = 0;
	for (const auto* Batch : Batches) { Tiles += Batch->GetInstanceCount(); }
	TestEqual(TEXT("默认城市保留一格一块的底板"), Tiles, 12);
	TestFalse(TEXT("水平超界"), Pawn->PreviewBuilding({3, 0}, 0));
	TestTrue(TEXT("旋转后可放置"), Pawn->PreviewBuilding({3, 0}, 1) && Pawn->PlaceBuilding());
	TestFalse(TEXT("重叠预览不可提交"), Pawn->PreviewBuilding({3, 0}, 1) || Pawn->PlaceBuilding());
	TestTrue(TEXT("通过占地第二格拆除"), Pawn->RemoveBuilding({3, 1}));
	Pawn->LeaveCity();
	TestTrue(TEXT("离开城市恢复战略镜头"), !Pawn->GetOpenCity().IsValid() && Camera->GetRelativeTransform().Equals(MapCamera));
	TArray<uint8> Bytes;
	TestTrue(TEXT("在城市中读档回到战略视图"), Pawn->GetSimulation().Save(Bytes)
		&& Pawn->EnterCity(FWSFSettlementId(0)) && Pawn->RestoreCampaign(Bytes)
		&& !Pawn->GetOpenCity().IsValid() && Camera->GetRelativeTransform().Equals(MapCamera));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignCityProjectionTest, "WarSim.M2.CampaignView.CityProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignCityProjectionTest::RunTest(const FString&)
{
	using namespace WSFCityProjection;
	const FVector2f Origin(-250.f, 125.f);
	constexpr float Spacing = 400.f;
	const FIntPoint Size(4, 3);
	const FTransform Pawn(FVector(1300., -700., 230.));
	auto Pick = [&](double X, double Y, double Z)
	{
		return HitCell(Pawn.TransformPosition(FVector(X, Y, Z)), Pawn, Origin, Spacing, Size);
	};
	TestTrue(TEXT("首格边缘按偏移和真实间距取格"), Pick(-250., 125., 8.) == FIntPoint(0, 0)
		&& Pick(-250.25, 125., 8.) == FIntPoint(-1, -1));
	TestTrue(TEXT("相邻建设格左闭右开，末边不属于城市"), Pick(150., 525., 360.) == FIntPoint(1, 1)
		&& Pick(1350., 800., -30.) == FIntPoint(-1, -1));
	TestTrue(TEXT("纵向两格建筑的标注中心使用同一局部坐标"),
		Center(Origin, Spacing, {2, 0}, {1, 2}) == FVector2f(750.f, 525.f));

	// 中点比两端高 50 厘米。两段斜线必须接在同一山脊上，不能用一条水平线穿过山体。
	TArray<FTransform> Lines;
	AddEdge(Lines, {0.f, 0.f}, {400.f, 0.f}, 4.f, 6.f,
		[](FVector2f P) { return 50.f - FMath::Abs(P.X - 200.f) * .25f; });
	TestTrue(TEXT("地形网格与预览框沿坡分段并保留抬升"), Lines.Num() == 2
		&& Lines[0].GetTranslation().Equals(FVector(100., 0., 31.))
		&& Lines[1].GetTranslation().Equals(FVector(300., 0., 31.))
		&& Lines[0].GetRotation().GetForwardVector().Z > 0. && Lines[1].GetRotation().GetForwardVector().Z < 0.);

	const FIntPoint Large(1024, 512);
	const FIntRect Mid = Window(FIntRect(0, 0, 0, 0), Large, {512, 256});
	const FIntRect End = Window(Mid, Large, {1023, 511});
	TestTrue(TEXT("大城按操作区域显示细网格，区内移动保留原批次"), Mid.Area() == 32 * 32
		&& Window(Mid, Large, {520, 250}) == Mid && End.Max == Large && End.Area() == Mid.Area());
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

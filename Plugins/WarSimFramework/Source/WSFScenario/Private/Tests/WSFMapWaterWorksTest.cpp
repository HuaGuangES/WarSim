// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFEnvironmentSimulator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMapWaterWorksTest, "WarSim.M2.Scenario.MapWaterWorks",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFMapWaterWorksTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFTerrainActor>();
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Terrain);
	// 达到分帧门槛，沿地图中线用两段设施分隔上下游。远离接缝采样可排除四邻域绕流。
	Asset->Field.Initialize(256, 256, 200.f);
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	Asset->WaterCycle.bEnabled = true;
	Asset->WaterCycle.RetentionMm = Asset->WaterCycle.SoilCapacityMm = 0.f;
	auto& Region = Asset->WaterRegions.AddDefaulted_GetRef();
	Region.Last = FIntPoint(127, 255);
	Region.Depth = 100.f;
	auto& Works = Asset->WaterCycle.Works.Items;
	Works.SetNum(2);
	Works[0].Kind = EWSFWaterWorkKind::Gate;
	Works[0].First = FIntPoint(127, 0);
	Works[0].Last = FIntPoint(127, 127);
	Works[1].Id = 2;
	Works[1].Kind = EWSFWaterWorkKind::Dam;
	Works[1].First = FIntPoint(127, 128);
	Works[1].Last = FIntPoint(127, 255);
	Terrain->SetFieldAsset(Asset);
	Terrain->DispatchBeginPlay();
	auto* Owner = World->SpawnActor<AActor>();
	if (!TestTrue(TEXT("取得地图水情控制权"), Terrain->BeginWaterControl(Owner))) { return false; }
	const auto* Env = Terrain->ReadMapEnvironment();
	if (!TestNotNull(TEXT("空场景运行地图水文"), Env)) { return false; }
	const int32 BehindGate = Asset->Field.GetCellIndex(128, 64);
	const int32 BehindDam = Asset->Field.GetCellIndex(128, 192);
	Terrain->PrepareControlledWater(Owner, .15, 0.f);
	TestTrue(TEXT("借用中拒绝外部指令、越界开度和设施类型错误"),
		!Terrain->SetMapGateOpening(1, 1.f) && !Terrain->BreachMapDam(2, Terrain)
		&& !Terrain->SetMapGateOpening(1, -1.f, Owner) && !Terrain->BreachMapDam(1, Owner));
	if (!TestTrue(TEXT("开闸丢弃在途关闸结果，按下一刻真实水头释放"),
		Terrain->SetMapGateOpening(1, .5f, Owner) && !Terrain->SetMapGateOpening(1, .5f, Owner)
		&& Terrain->StepControlledWater(Owner, 1, 0.f, true)
		&& Env->GetWaterDepth(BehindGate) > 0.f && Env->GetWaterDepth(BehindDam) == 0.f
		&& Env->GetWaterWorkStats().FacilityBytes > 0)) { return false; }
	Terrain->PrepareControlledWater(Owner, .15, 0.f);
	TestTrue(TEXT("新决口使旧预测失效，无需重新捕获水量"),
		Terrain->BreachMapDam(2, Owner) && !Terrain->BreachMapDam(2, Owner)
		&& Terrain->StepControlledWater(Owner, 1, 0.f, true) && Env->GetWaterDepth(BehindDam) > 0.f);
	FWSFWaterState Taken;
	TestTrue(TEXT("预演不污染开战快照"), Terrain->CaptureMapWater(Taken)
		&& Taken.Config.Works.Items.Num() == 2 && Taken.Config.Works.Items[0].Opening == 0.f
		&& !Taken.Config.Works.Items[1].bBreached && Taken.DepthCm[BehindGate] == 0.f);
	Terrain->EndWaterControl(Owner);
	TestTrue(TEXT("归还后原控制器不再有权限，空场景可直接发令"),
		Env->GetWaterDepth(BehindGate) == 0.f && Env->GetWaterDepth(BehindDam) == 0.f
		&& !Terrain->SetMapGateOpening(1, 1.f, Owner) && Terrain->SetMapGateOpening(1, 1.f)
		&& Terrain->BreachMapDam(2) && Terrain->CaptureMapWater(Taken)
		&& Taken.Config.Works.Items[0].Opening == 1.f && Taken.Config.Works.Items[1].bBreached
		&& Works[0].Opening == 0.f && !Works[1].bBreached);
	Terrain->SetBattleActive(true);
	TestFalse(TEXT("战斗接管后不能通过地形修改原水情"), Terrain->SetMapGateOpening(1, 0.f));
	return true;
}

#endif

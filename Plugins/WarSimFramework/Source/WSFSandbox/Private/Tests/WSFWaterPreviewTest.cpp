// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Water/WSFWaterPreviewActor.h"
#include "WSFEnvironmentSimulator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterPreviewTest, "WarSim.M2.Sandbox.WaterPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterPreviewTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFTerrainActor>();
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Terrain);
	Asset->Field.Initialize(48, 32, 100.f, FVector2f(-2400.f, -1600.f));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	Asset->WaterCycle.bEnabled = true;
	Asset->WaterCycle.InfiltrationMmPerHour = 32.f;
	Asset->WaterCycle.InitialSaturation = .4f;
	auto& Region = Asset->WaterRegions.AddDefaulted_GetRef();
	Region.First = FIntPoint(0, 14);
	Region.Last = FIntPoint(47, 17);
	Region.Depth = 100.f;
	for (int32 I = 0; I < Asset->Field.Cells.Num(); ++I)
	{
		Asset->Field.Cells[I].BaseHeight = I / 48 >= 14 && I / 48 <= 17 ? 0.f : 101.f;
	}
	Terrain->SetFieldAsset(Asset);
	Terrain->DispatchBeginPlay();
	auto* Preview = World->SpawnActor<AWSFWaterPreviewActor>();
	Preview->DispatchBeginPlay();
	using E = EWSFWaterPreviewCommand;
	Preview->WaterCommand(E::Toggle);
	if (!TestTrue(TEXT("使用当前关卡水情"), Terrain->HasWaterControl(Preview))) { return false; }
	Preview->WaterCommand(E::Rain);
	for (int32 I = 0; I < 30; ++I) { Preview->Tick(.2f); }
	TestTrue(TEXT("全图累计降雨30毫米后自动暂停"), Preview->bPaused && FMath::Abs(Preview->Budget.RainM3 - 46.08) < .001);
	TestTrue(TEXT("雨后土壤泥泞"), Preview->MuddyCells > 0);
	FWSFWaterState Original;
	TestTrue(TEXT("开战取原始水情"), Terrain->CaptureMapWater(Original) && Original.Budget.RainM3 == 0.);
	// 按完整水深图独立计算演示读数，覆盖最高点迁移及淹没范围缩小。
	auto CheckStats = [&]()
	{
		const auto Depth = Terrain->ReadMapEnvironment()->GetWaterDepthCells();
		float Peak = 0.f;
		int32 Flooded = 0;
		for (int32 I = 0; I < Depth.Num(); ++I)
		{
			if (Original.DepthCm[I] > 0.f) { Peak = FMath::Max(Peak, Depth[I] - Original.DepthCm[I]); }
			else if (Depth[I] >= 1.f) { ++Flooded; }
		}
		TestEqual(TEXT("分段统计涨幅和全图一致"), Preview->RiseCm, Peak);
		TestEqual(TEXT("分段统计漫滩和全图一致"), Preview->FloodedM2, float(Flooded));
	};
	// 圆心与格心一致，半径恰好一个格距。四个正交相邻水格都在边界内，不能因包围盒裁掉。
	Preview->SetActorLocation(FVector(-50.f, -50.f, 0.f));
	Preview->RadiusCm = 100.f;
	Preview->WaterCommand(E::Inject);
	Preview->Tick(.2f);
	TestTrue(TEXT("试验断面输入计入收支"), Preview->Budget.InflowM3 > 0.);
	TestTrue(TEXT("格心压线的五格保留完整入水量"), FMath::Abs(Preview->Budget.InflowM3 - .8) < .0001);
	CheckStats();
	Preview->WaterCommand(E::Drain);
	Preview->Tick(.2f);
	TestTrue(TEXT("排出量可追踪"), Preview->Budget.OutflowM3 > 0.);
	CheckStats();
	Preview->SetActorLocation(FVector(-2350.f, -50.f, 0.f));
	Preview->WaterCommand(E::Inject);
	for (int32 Step = 0; Step < 10; ++Step)
	{
		Preview->Tick(.2f);
		CheckStats();
	}
	Preview->WaterCommand(E::Dry);
	Preview->Tick(.2f);
	TestTrue(TEXT("放晴启动蒸散"), Preview->Budget.EvaporationM3 > 0.);
	Preview->WaterCommand(E::Reset);
	TestTrue(TEXT("复位回到接管前状态"), Preview->Budget.RainM3 == 0. && Preview->MuddyCells == 0);
	CheckStats();
	Preview->SetActorLocation(FVector(10000.f, 8000.f, 0.f));
	Preview->WaterCommand(E::Inject);
	Preview->Tick(.2f);
	TestEqual(TEXT("地图外端口不会折返写入边缘格"), Preview->Budget.InflowM3, 0.);
	CheckStats();
	Preview->WaterCommand(E::Toggle);
	TestFalse(TEXT("退出后归还控制权"), Terrain->HasWaterControl(Preview));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterTourTest, "WarSim.M2.Sandbox.WaterPreviewTour",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterTourTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFTerrainActor>();
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Terrain);
	Asset->Field.Initialize(32, 24, 100.f, FVector2f(-1600.f, -1200.f));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	auto& C = Asset->WaterCycle;
	C.bEnabled = true;
	auto& Region = Asset->WaterRegions.AddDefaulted_GetRef();
	Region.First = {0, 10};
	Region.Last = {31, 13};
	Region.Depth = 50.f;
	for (int32 I = 0; I < Asset->Field.Cells.Num(); ++I)
	{
		Asset->Field.Cells[I].BaseHeight = I / 32 >= 10 && I / 32 <= 13 ? 0.f : 120.f;
	}
	auto& A = C.Supply.Aquifers.AddDefaulted_GetRef();
	A.Last = {31, 23};
	A.BaseLevelCm = 80.f;
	A.InitialM3 = 20.;
	A.bSpring = true;
	A.SpringCell = {2, 10};
	A.SpringM3PerSecond = .02f;
	for (int32 I = 0; I < 2; ++I)
	{
		auto& U = C.Supply.Uses.AddDefaulted_GetRef();
		U.bIrrigate = true;
		U.First = {I * 6, 1};
		U.Last = {I * 6 + 4, 5};
		U.WellM3PerSecond = I == 0 ? .3f : 0.f;
		U.TranspirationMmPerHour = .8f;
	}
	for (int32 I = 0; I < 2; ++I)
	{
		auto& W = C.Works.Items.AddDefaulted_GetRef();
		W.Kind = I == 0 ? EWSFWaterWorkKind::Gate : EWSFWaterWorkKind::Dam;
		W.Id = I + 1;
		W.First = {15, 10 + I * 2};
		W.Last = {15, 11 + I * 2};
	}
	Terrain->SetFieldAsset(Asset);
	Terrain->DispatchBeginPlay();
	auto* Preview = World->SpawnActor<AWSFWaterPreviewActor>();
	Preview->DispatchBeginPlay();
	using E = EWSFWaterPreviewCommand;
	Preview->WaterCommand(E::Toggle);
	if (!TestTrue(TEXT("接管有限水源地图"), Terrain->HasWaterControl(Preview))) { return false; }
	Preview->WaterCommand(E::Winter);
	const auto* Env = Terrain->ReadMapEnvironment();
	TestTrue(TEXT("旧演示默认不分配冰厚"), Env->GetWaterSeason().IceCm.IsEmpty());
	auto& Tour = Preview->Tour;
	Tour.bEnabled = true;
	Tour.Inlet.First = Tour.Inlet.Last = {14, 11};
	Tour.Inlet.FlowM3PerSecond = 1.f;
	Tour.Outlet.First = Tour.Outlet.Last = {16, 11};
	Tour.Outlet.FlowM3PerSecond = .5f;
	Tour.BreakRadiusCm = 180.f;
	const int32 Center = Asset->Field.GetCellIndex(Asset->Field.WorldToCell(FVector2f::ZeroVector));
	for (E Command : {E::Groundwater, E::Reservoir, E::Winter, E::Farming, E::River})
	{
		Preview->WaterCommand(Command);
		for (int32 Step = 1; Step <= 155 && !Preview->bPaused; ++Step)
		{
			Preview->Tick(.2f);
			if (Command == E::Winter && Step == 40)
			{
				TestTrue(TEXT("静水结冰并积雪"), Env->GetCellElement(Center).bFrozenSurface != 0 && Env->GetWaterSeason().SnowMm > 0.);
			}
			if (Command == E::Winter && Step == 50)
			{
				TestTrue(TEXT("圆内破冰后仍有邻域冰面"), !Env->GetCellElement(Center).bFrozenSurface && Env->GetCellElement(Center - 6).bFrozenSurface);
			}
		}
		TestTrue(TEXT("本段结束自动暂停且水量闭合"), Preview->bPaused && !Preview->Readout.IsEmpty()
			&& FMath::Abs(Preview->Budget.ResidualM3) < .001);
		if (Command == E::Groundwater) { TestTrue(TEXT("泉口实际出水"), Preview->Budget.SpringM3 > 0.); }
		if (Command == E::Reservoir) { TestTrue(TEXT("水坝决口"), Env->GetWaterCycleConfig().Works.Items[1].bBreached); }
		if (Command == E::Winter) { TestTrue(TEXT("雪层退尽"), Env->GetWaterSeason().SnowMm < .00001); }
		if (Command == E::Farming) { TestTrue(TEXT("补灌和根系用水都已记账"), Preview->Budget.IrrigationM3 > 0. && Preview->Budget.TranspirationM3 > 0.); }
		if (Command == E::River) { TestTrue(TEXT("真实出口排水"), Preview->Budget.OutflowM3 > 0.); }
		Preview->WaterCommand(E::Reset);
		TestTrue(TEXT("复位恢复闸坝、含水区和可选存储"), !Env->GetWaterCycleConfig().Works.Items[1].bBreached
			&& Env->GetWaterSeason().IceCm.GetAllocatedSize() == 0 && Env->GetWaterSupply().StorageM3[0] == 20.);
	}
	Preview->WaterCommand(E::Toggle);
	return true;
}

#endif

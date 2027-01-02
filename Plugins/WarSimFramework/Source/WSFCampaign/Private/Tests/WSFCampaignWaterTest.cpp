// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "BattleField/WSFBattleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringProxyArchive.h"
#include "WSFEnvironmentSimulator.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaignWaterTests
{
	/** 上游编号最大，先计算两座下游城，避免用城市遍历顺序替代真实的延迟。 */
	static bool MakeState(FWSFCampaignState& State, FString& Error)
	{
		State.Clock.SecondsPerPhase = 1.f;
		State.Clock.PhasesPerDay = 24;
		FWSFBattleField25D Field;
		Field.Initialize(2, 2, 100.f);
		for (int32 I = 0; I < 3; ++I)
		{
			FWSFGraphNode Node;
			Node.NodeId = FWSFGraphNodeId(I + 1, 2);
			Node.MapPos2D = FVector2f(I * 100.f, 0.f);
			State.Graph.AddOrUpdateNode(Node);
			auto& City = State.Cities.AddDefaulted_GetRef();
			City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
			City.Grid.Initialize(1, 1);
			City.Ground.Layout = TEXT("River");
			City.Ground.Levels.Add(0.f);
			City.Ground.Cleared.Add(0);
			auto& Water = City.Ground.Water;
			Water.CellsPerPlot = 2;
			Water.BedCm.Init(0.f, 4);
			Water.Surface.Init(0, 4);
			FWSFEnvironmentSimulator Solver;
			Solver.ReserveBuffers(4);
			FWSFWaterCycleConfig Config;
			Config.bEnabled = true;
			Config.SoilCapacityMm = 0.f;
			Config.RetentionMm = 0.f;
			if (I == 2)
			{
				// 出口额定能力远大于实际库容。首时段只能排出四立方米，以后不能凭空补水。
				for (int32 Cell = 0; Cell < 4; ++Cell) { Solver.SetWaterDepth(Cell, 100.f); }
				auto& Outlet = Config.Boundaries.AddDefaulted_GetRef();
				Outlet.bOutlet = true;
				Outlet.Last = {1, 1};
				Outlet.FlowM3PerSecond = .5f;
			}
			if (!Solver.ConfigureWaterCycle(Field, Config, Error) || !Solver.CaptureWaterState(Water.State)) { return false; }
		}
		for (int32 I = 0; I < 2; ++I)
		{
			auto& Link = State.WaterRoutes.AddDefaulted_GetRef();
			Link.Upstream = State.Cities[2].Id;
			Link.Downstream = State.Cities[I].Id;
			Link.DelayPhases = I + 1;
			Link.Weight = I ? 3 : 1;
			Link.Inlet.FlowM3PerSecond = I ? 1.f : .0001f;
		}
		return true;
	}

	static bool Conserved(const FWSFCampaignState& State)
	{
		double Stored = 0.;
		for (const auto& City : State.Cities)
		{
			const auto& Budget = City.Ground.Water.State.Budget;
			if (Budget.ExternalM3 != 0. || FMath::Abs(Budget.ResidualM3) > 1.e-5) { return false; }
			Stored += Budget.SurfaceM3 + Budget.SoilM3 + Budget.RetainedM3 + Budget.RemainderM3;
		}
		for (const auto& Route : State.WaterRoutes)
		{
			Stored += Route.WaitingM3;
			for (const auto& Batch : Route.InTransit) { Stored += Batch.VolumeM3; }
		}
		return FMath::IsNearlyEqual(Stored, 4., 1.e-5);
	}

	static uint32 Version(const TArray<uint8>& Bytes)
	{
		uint32 Format = 0;
		if (Bytes.Num() >= 8) { FMemory::Memcpy(&Format, Bytes.GetData() + 4, sizeof(Format)); }
		return Format;
	}

	/** 独立复现四版的字段末端，防止同一套新版读写器同时漏跳新增字段而误报兼容。 */
	static bool HasOriginalPayload(FWSFCampaignState State, const TArray<uint8>& Bytes)
	{
		struct FOriginalArchive final : FNameAsStringProxyArchive
		{
			explicit FOriginalArchive(FArchive& Inner) : FNameAsStringProxyArchive(Inner)
			{
				SetWantBinaryPropertySerialization(true);
			}
			virtual bool ShouldSkipProperty(const FProperty* Property) const override
			{
				if (Property)
				{
					const auto* Owner = Property->GetOwnerStruct();
					const SIZE_T Offset = Property->GetOffset_ForInternal();
					if ((Owner == FWSFCampaignState::StaticStruct() && Offset > STRUCT_OFFSET(FWSFCampaignState, Seed))
						|| (Owner == FWSFWaterWeather::StaticStruct() && Offset > STRUCT_OFFSET(FWSFWaterWeather, bUseBattleWeather))
						|| (Owner == FWSFWaterCycleConfig::StaticStruct() && Offset > STRUCT_OFFSET(FWSFWaterCycleConfig, MudCost))
						|| (Owner == FWSFWaterState::StaticStruct() && Offset > STRUCT_OFFSET(FWSFWaterState, Budget))
						|| (Owner == FWSFWaterBudget::StaticStruct() && Offset > STRUCT_OFFSET(FWSFWaterBudget, ResidualM3))) { return true; }
				}
				return FNameAsStringProxyArchive::ShouldSkipProperty(Property);
			}
		};
		TArray<uint8> Payload;
		FMemoryWriter Writer(Payload, true);
		FOriginalArchive Archive(Writer);
		FWSFCampaignState::StaticStruct()->SerializeItem(Archive, &State, nullptr);
		constexpr int32 Header = 4 * sizeof(uint32);
		return !Archive.IsError() && Bytes.Num() == Payload.Num() + Header
			&& FMemory::Memcmp(Payload.GetData(), Bytes.GetData() + Header, Payload.Num()) == 0;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignWaterRoutesTest, "WarSim.M1.Campaign.WaterRoutes",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignWaterRoutesTest::RunTest(const FString&)
{
	using namespace WSFCampaignWaterTests;
	FWSFCampaignState Initial;
	FString Error;
	if (!MakeState(Initial, Error)) { AddError(Error); return false; }
	FWSFCampaignSimulation Whole, Split, Loaded;
	if (!TestTrue(TEXT("创建有限河系"), Whole.Initialize(Initial))) { return false; }
	Initial.WaterRoutes.Swap(0, 1);
	if (!TestTrue(TEXT("反向配置分支"), Split.Initialize(Initial))) { return false; }
	Split.ObserveCity(Initial.Cities[0].Id);
	const auto& S = Split.GetState();
	TArray<uint8> Bytes, Other;
	if (!TestTrue(TEXT("时段未满时无出流，首时段按一比三分配，尚未流入下游"),
		Split.Advance(.25f) == 0 && S.WaterRoutes[0].ReleasedM3 == 0. && Split.Advance(.75f) == 1
		&& S.WaterRoutes[0].ReleasedM3 == 1. && S.WaterRoutes[1].ReleasedM3 == 3.
		&& S.WaterRoutes[0].DeliveredM3 == 0. && S.WaterRoutes[1].DeliveredM3 == 0.
		&& S.WaterRoutes[0].InTransit.Num() == 1 && S.WaterRoutes[1].InTransit.Num() == 1
		&& Conserved(S) && Split.Save(Bytes) && Version(Bytes) == 5 && Loaded.Load(Bytes))) { return false; }
	Loaded.SetPaused(true);
	TestTrue(TEXT("暂停不让洪峰提前到达"), Loaded.Advance(30.f) == 0 && Loaded.GetState().Clock.TotalElapsedPhases == 1);
	Loaded.SetPaused(false);
	Loaded.ObserveCity(Initial.Cities[2].Id);
	const auto& L = Loaded.GetState();
	if (!TestTrue(TEXT("离城后第一支到达，按一小时流量限速，第二支仍在途"),
		Loaded.Advance(1.f) == 1 && FMath::IsNearlyEqual(L.WaterRoutes[0].DeliveredM3, .36, 1.e-6)
		&& FMath::IsNearlyEqual(L.WaterRoutes[0].WaitingM3, .64, 1.e-6)
		&& L.WaterRoutes[1].DeliveredM3 == 0. && Conserved(L) && Loaded.Save(Other))) { return false; }
	if (!TestTrue(TEXT("携带待排和在途水读档，到达后只交付一次"),
		Loaded.Load(Other) && Loaded.Advance(1.f) == 1 && L.WaterRoutes[1].DeliveredM3 == 3.
		&& L.Cities[1].Ground.Water.State.Budget.InflowM3 == 3. && Conserved(L))) { return false; }
	TestTrue(TEXT("不同观察、配置顺序、拆帧、反复读档均与完整推进逐字节一致"),
		Loaded.Advance(3.f) == 3 && Whole.Advance(6.f) == 6 && Loaded.Save(Bytes) && Whole.Save(Other)
		&& Bytes == Other && Conserved(L) && L.WaterRoutes[0].DeliveredM3 <= 1.
		&& L.WaterRoutes[1].DeliveredM3 == 3. && L.Cities[2].Ground.Water.State.Budget.OutflowM3 == 4.);

	auto Bad = S;
	Bad.WaterRoutes[0].ThroughPhase = 0;
	TestFalse(TEXT("拒绝旧河段搭配新城市"), Loaded.Initialize(Bad));
	Bad = S;
	Bad.WaterRoutes[0].InTransit[0].ArrivalPhase = S.Clock.TotalElapsedPhases;
	TestFalse(TEXT("拒绝重复交付的旧批次"), Loaded.Initialize(Bad));
	Bad = S;
	Bad.WaterRoutes[0].WaitingM3 = Bad.WaterRoutes[0].InTransit[0].VolumeM3;
	Bad.WaterRoutes[0].InTransit.Reset();
	TestFalse(TEXT("水程尚差一刻，不能将全部在途水挪为待排水"), Loaded.Initialize(Bad));
	Bad = S;
	Bad.WaterRoutes[1].DeliveredM3 = Bad.WaterRoutes[1].InTransit[0].VolumeM3;
	Bad.WaterRoutes[1].InTransit.Reset();
	// 连同下游已到账的水柱一起构造，排除仅因城市入流不足或库存不匹配而误通过测试。
	auto& Early = Bad.Cities[1].Ground.Water.State;
	Early.DepthCm[0] = 300.f;
	Early.Budget.InflowM3 = Early.Budget.SurfaceM3 = 3.;
	Early.Budget.UpdateResidual();
	TestTrue(TEXT("提前入城的快照自身闭合"), Early.Validate(Error) && Conserved(Bad));
	TestFalse(TEXT("第一时段不能交付两时段水程的洪峰"), Loaded.Initialize(Bad));
	Bad = S;
	Bad.WaterRoutes[0].ReleasedM3 += 1.;
	Bad.WaterRoutes[0].InTransit[0].VolumeM3 += 1.;
	TestFalse(TEXT("拒绝单支自洽但分支总量超过真实出流的存档"), Loaded.Initialize(Bad));
	Bad = S;
	Bad.WaterRoutes[1].ReleasedM3 -= 1.;
	Bad.WaterRoutes[1].InTransit[0].VolumeM3 -= 1.;
	TestFalse(TEXT("拒绝单支自洽但上游四立方米出流只分配三立方米的存档"), Loaded.Initialize(Bad));
	Bad = S;
	Bad.Cities[2].Ground.Water.State = Initial.Cities[2].Ground.Water.State;
	for (auto& Route : Bad.WaterRoutes) { Route.InTransit[0].VolumeM3 = Route.ReleasedM3 = 1.e-8; }
	TestFalse(TEXT("未放水时不能凭空生成微量在途水"), Loaded.Initialize(Bad));
	Bad = Initial;
	Bad.WaterRoutes[0].Downstream = Bad.WaterRoutes[1].Downstream;
	TestFalse(TEXT("拒绝重复河段"), Loaded.Initialize(Bad));
	Bad = Initial;
	Bad.WaterRoutes[0].DelayPhases = 0;
	TestFalse(TEXT("拒绝零时段环路"), Loaded.Initialize(Bad));
	Bad = Initial;
	Bad.Cities[0].Ground.Water.State.Config.Boundaries.Add(Bad.WaterRoutes[1].Inlet);
	TestFalse(TEXT("拒绝同一个河口同时无限补水"), Loaded.Initialize(Bad));
	TestTrue(TEXT("失败不覆盖活跃会话"), Loaded.Save(Other) && Other == Bytes);

	Initial.Cities[0].Ground.Water.Dams.Add(0);
	Initial.WaterRoutes[0].Inlet.bLimitLevel = true;
	Initial.WaterRoutes[0].Inlet.WaterLevelCm = 25.f;
	TestTrue(TEXT("堵塞河口不吞水，限水位进口保留超额洪量"),
		Loaded.Initialize(Initial) && Loaded.Advance(3.f) == 3 && L.WaterRoutes[0].WaitingM3 == 1.
		&& L.WaterRoutes[1].WaitingM3 == 2.75 && L.WaterRoutes[1].DeliveredM3 == .25 && Conserved(L));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignWaterArchiveTest, "WarSim.M1.Campaign.WaterArchive",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignWaterArchiveTest::RunTest(const FString&)
{
	using namespace WSFCampaignWaterTests;
	FWSFCampaignState Initial;
	FString Error;
	if (!MakeState(Initial, Error)) { AddError(Error); return false; }
	Initial.WaterRoutes.Reset();
	FWSFCampaignSimulation A, B;
	TArray<uint8> Bytes, Other;
	if (!TestTrue(TEXT("未扩展的水文仍用四版，读写不改变字节和校验值"), A.Initialize(Initial) && A.Save(Bytes)
		&& Version(Bytes) == 4 && HasOriginalPayload(A.GetState(), Bytes) && B.Load(Bytes)
		&& B.Save(Other) && Bytes == Other)) { return false; }
	const auto Id = Initial.Cities[1].Id;
	auto& Water = Initial.Cities[1].Ground.Water;
	auto Config = Water.State.Config;
	Config.Season.bEnabled = true;
	Config.Season.SeasonHours = 2160.f;
	Config.Weather.TemperatureC = -4.f;
	Config.Weather.SnowMmPerHour = 2.f;
	auto& Aquifer = Config.Supply.Aquifers.AddDefaulted_GetRef();
	Aquifer.Last = FIntPoint(1, 1);
	Aquifer.InitialM3 = 2.;
	auto& Well = Config.Supply.Uses.AddDefaulted_GetRef();
	Well.DemandM3PerHour = .25f;
	Well.WellM3PerSecond = 1.f;
	auto& Gate = Config.Works.Items.AddDefaulted_GetRef();
	Gate.Kind = EWSFWaterWorkKind::Gate;
	auto& Dam = Config.Works.Items.AddDefaulted_GetRef();
	Dam.Id = 2;
	Dam.Kind = EWSFWaterWorkKind::Dam;
	Dam.First = Dam.Last = FIntPoint(0, 1);
	FWSFBattleField25D Field;
	Field.Initialize(2, 2, 100.f);
	FWSFEnvironmentSimulator Solver;
	Solver.ReserveBuffers(4);
	if (!Solver.ConfigureWaterCycle(Field, Config, Error) || !Solver.CaptureWaterState(Water.State))
	{
		AddError(Error);
		return false;
	}
	if (!TestTrue(TEXT("闸门和溃坝只修改选中设施，不允许越界开度、类型错配和重复决口"),
		A.Initialize(Initial) && !A.SetCityGateOpening(Id, 1, 1.5f) && !A.SetCityGateOpening(Id, 2, .5f)
		&& A.SetCityGateOpening(Id, 1, .5f) && !A.BreachCityDam(Id, 1) && A.BreachCityDam(Id, 2)
		&& !A.BreachCityDam(Id, 2))) { return false; }
	if (!TestTrue(TEXT("离城积雪和开度、破损状态以五版持久化"), A.Advance(1.f) == 1 && A.Save(Bytes)
		&& Version(Bytes) == 5 && B.Load(Bytes))) { return false; }
	const auto& Restored = B.FindCity(Id)->Ground.Water.State;
	TestTrue(TEXT("天气、雪储量与水利状态完整恢复"), Restored.Config.Works.Items.Num() == 2
		&& Restored.Config.Works.Items[0].Opening == .5f && Restored.Config.Works.Items[1].bBreached
		&& Restored.Season.SnowMm == 2. && Restored.Season.YearHour == 1. && Restored.Budget.SnowM3 > 0.);
	TestTrue(TEXT("离城抽水仅消费一时段需求，余量和用水记录随档保留"), Restored.Supply.StorageM3.Num() == 1
		&& Restored.Supply.Uses.Num() == 1 && Restored.Supply.StorageM3[0] == 1.75
		&& Restored.Budget.GroundwaterM3 == 1.75 && Restored.Budget.ConsumptionM3 == .25
		&& Restored.Supply.Uses[0].ConsumptionM3 == .25);
	TestTrue(TEXT("持续演进与恢复后演进完全一致"), A.Advance(2.f) == 2 && B.Advance(2.f) == 2
		&& A.Save(Bytes) && B.Save(Other) && Bytes == Other);
	FWSFWaterWeather Thaw;
	Thaw.TimeScale = 40.f;
	TestTrue(TEXT("战略升温只影响将来，保留战术倍率并按实际积雪融水"), B.SetCityWaterWeather(Id, Thaw)
		&& Restored.Config.Weather.TimeScale == 1.f && Restored.Season.SnowMm == 6.
		&& B.Advance(1.f) == 1 && Restored.Season.SnowMm < 6. && Restored.Budget.SnowmeltM3 > 0.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignRiverPreviewTest, "WarSim.M1.Campaign.RiverPreview",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignRiverPreviewTest::RunTest(const FString&)
{
	using namespace WSFCampaignWater;
	FWSFCampaignState Initial;
	FString Error;
	if (!WSFCampaignWaterTests::MakeState(Initial, Error)) { AddError(Error); return false; }
	FWSFCampaignSimulation Actual;
	if (!TestTrue(TEXT("创建实际战略河网"), Actual.Initialize(Initial))) { return false; }
	const auto Upstream = Initial.Cities[2].Id;
	auto Routes = Initial.WaterRoutes;
	Routes.Swap(0, 1);
	TArray<FWSFRiverReceipt> Reports;
	for (int32 Phase = 1; Phase <= 6; ++Phase)
	{
		if (!TestTrue(TEXT("统一时段和日历秒，每段均产生同序回执"),
			AdvanceRiver(Routes, Upstream, Phase == 1 ? 4. : 0., 3600., Reports) && Actual.Advance(1.f) == 1
			&& Reports.Num() == 2 && Actual.GetRiverReceipts().Num() == 2)) { return false; }
		double Sum = 0.;
		for (int32 I = 0; I < Reports.Num(); ++I)
		{
			const auto& A = Actual.GetRiverReceipts()[I];
			const auto& B = Reports[I];
			// 预演不写下游单精度格深，实际分配可能将不到一个格深刻度的尾差留在待排池。
			TestTrue(TEXT("离城回执与预演的分流、洪峰、排队时间和可接纳量一致"),
				A.Upstream == Upstream && B.Upstream == Upstream && A.Downstream == Initial.Cities[I].Id
				&& B.Downstream == A.Downstream && A.Phase == Phase && B.Phase == Phase
				&& A.NextArrivalPhase == B.NextArrivalPhase && B.NextArrivalPhase == (Phase < I + 2 ? I + 2 : INDEX_NONE)
				&& A.ReleasedM3 == B.ReleasedM3 && A.ArrivedM3 == B.ArrivedM3 && A.InTransitM3 == B.InTransitM3
				&& B.ArrivedM3 == (Phase == I + 2 ? (I == 0 ? 1. : 3.) : 0.)
				&& FMath::IsNearlyEqual(A.DeliveredM3, B.DeliveredM3, 1.e-5)
				&& FMath::IsNearlyEqual(A.WaitingM3, B.WaitingM3, 1.e-5));
			Sum += B.InTransitM3 + B.WaitingM3 + Routes[I].DeliveredM3;
		}
		TestTrue(TEXT("每时段交付加在途、待排恰等于唯一一笔上游出流"), FMath::IsNearlyEqual(Sum, 4., 1.e-12));
	}

	auto Bad = Routes;
	Bad[1].Downstream = Bad[0].Downstream;
	TestFalse(TEXT("拒绝重复分支"), AdvanceRiver(Bad, Upstream, 1., 3600., Reports));
	Bad = Routes;
	Bad[0].Inlet.bLimitLevel = true;
	TestFalse(TEXT("无目标地形时不猜测水位余量"), AdvanceRiver(Bad, Upstream, 1., 3600., Reports));
	TestTrue(TEXT("拒绝负放水和零时长，输入和上一段回执不变"), !AdvanceRiver(Routes, Upstream, -1., 3600., Reports)
		&& !AdvanceRiver(Routes, Upstream, 1., 0., Reports) && Routes[0].ThroughPhase == 6
		&& Reports.Num() == 2 && Reports[0].Phase == 6);
	TArray<uint8> Bytes;
	TestTrue(TEXT("河段存量进入存档，回执不冒充新时段"), Actual.Save(Bytes) && Actual.Load(Bytes)
		&& Actual.GetRiverReceipts().IsEmpty() && Actual.GetState().WaterRoutes[1].DeliveredM3 == 3.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignCropWaterTest, "WarSim.M1.Campaign.CropWater",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignCropWaterTest::RunTest(const FString&)
{
	using namespace WSFCampaignWater;
	TestTrue(TEXT("预演按供需比取整，无需求或超额均不超过满产"),
		Harvest(5, 1., 2.) == 3 && Harvest(5, 0., 2.) == 0 && Harvest(5, 0., 0.) == 5
		&& Harvest(5, 3., 2.) == 5 && Harvest(5, -1., 2.) == 0);

	// 一平方米农田，一次性井水三升，每小时需两升。三期依次满产、半产、绝收。
	FWSFCampaignState Initial;
	FString Error;
	if (!WSFCampaignWaterTests::MakeState(Initial, Error)) { AddError(Error); return false; }
	Initial.WaterRoutes.Reset();
	auto& City = Initial.Cities[0];
	const auto Id = City.Id;
	City.Grid.Initialize(2, 1);
	City.Ground.Levels.Init(0.f, 2);
	City.Ground.Cleared.Init(0, 2);
	auto& Water = City.Ground.Water;
	Water.CellsPerPlot = 1;
	auto Config = Water.State.Config;
	Config.SoilCapacityMm = 10.f;
	Config.InitialSaturation = 0.f;
	Config.DrainageMmPerHour = 0.f;
	Config.Weather.EvaporationMmPerHour = 2.f;
	Config.Supply.Aquifers.AddDefaulted_GetRef().InitialM3 = .003;
	auto& Use = Config.Supply.Uses.AddDefaulted_GetRef();
	Use.bIrrigate = true;
	Use.WellM3PerSecond = 1.f;
	Use.TargetSaturation = 1.f;
	Use.TranspirationMmPerHour = 2.f;
	FWSFBattleField25D Field;
	Field.Initialize(2, 2, 100.f);
	FWSFEnvironmentSimulator Solver;
	Solver.ReserveBuffers(4);
	if (!Solver.ConfigureWaterCycle(Field, Config, Error) || !Solver.CaptureWaterState(Water.State))
	{
		AddError(Error);
		return false;
	}
	FWSFConstructionSpec Farm;
	Farm.Type = TEXT("Farm");
	Farm.Grain = 5;
	Farm.Materials = 2;
	Farm.NeighborBonus = 1;
	FWSFConstructionSpec Other;
	Other.Type = TEXT("Outside");
	Other.Grain = 3;
	FWSFCampaignSimulation Sim, Loaded;
	if (!TestTrue(TEXT("新建灌区和未覆盖的邻居"), Sim.Initialize(Initial)
		&& Sim.Build(Id, Farm, {0, 0}, 0) != INDEX_NONE && Sim.Build(Id, Other, {1, 0}, 0) != INDEX_NONE
		&& Sim.Advance(1.f) == 1)) { return false; }
	const auto* First = Sim.GetCityWaterReceipt(Id);
	TArray<uint8> Bytes, After;
	if (!TestTrue(TEXT("未观察也满产，实际灌溉三升、根系消耗两升，五版存档不依赖观察对象"),
		First && First->Phase == 1 && First->PotentialGrain == 5 && First->HarvestedGrain == 5
		&& FMath::IsNearlyEqual(First->IrrigationM3, .003, 1.e-9) && FMath::IsNearlyEqual(First->TranspirationM3, .002, 1.e-9)
		&& Sim.FindCity(Id)->Grain == 5 && Sim.Save(Bytes) && WSFCampaignWaterTests::Version(Bytes) == 5
		&& Loaded.Load(Bytes) && !Loaded.GetCityWaterReceipt(Id))) { return false; }
	Sim.ObserveCity(Id);
	if (!TestTrue(TEXT("拆帧和读档不会重新浇灌"),
		Sim.Advance(.25f) == 0 && Sim.Advance(.75f) == 1 && Loaded.Advance(1.f) == 1)) { return false; }
	const auto* Second = Sim.GetCityWaterReceipt(Id);
	TestTrue(TEXT("仅按本段的一半根系供水计产，五粮加一邻接共三粮，未覆盖地块和材料不受影响"),
		Second && Second->Phase == 2 && Second->Growth.Num() == 1 && FMath::IsNearlyEqual(Second->Growth[0], .5, 1.e-9)
		&& Second->IrrigationM3 == 0. && Second->PotentialGrain == 6 && Second->HarvestedGrain == 3
		&& Second->HarvestedGrain == Harvest(6, Second->TranspirationM3, Second->PotentialTranspirationM3)
		&& Sim.GetCityReceipt().BaseGrain == 6 && Sim.GetCityReceipt().BonusGrain == 0
		&& Sim.FindCity(Id)->Grain == 11 && Sim.FindCity(Id)->Materials == 4);
	Sim.ObserveCity(Initial.Cities[1].Id);
	TestTrue(TEXT("离城绝收只增加邻居三粮；再进城前后与读档的战略状态逐字节一致"),
		Sim.Advance(1.f) == 1 && Loaded.Advance(1.f) == 1 && Sim.GetCityWaterReceipt(Id)
		&& Sim.GetCityWaterReceipt(Id)->HarvestedGrain == 0 && Sim.FindCity(Id)->Grain == 14
		&& Sim.Save(Bytes) && Loaded.Save(After) && Bytes == After);

	Farm.Size = {1, 2};
	Farm.Grain = 8;
	TestTrue(TEXT("旋转后只覆盖半座建筑，另一半持续满产"),
		Sim.Initialize(Initial) && Sim.Build(Id, Farm, {0, 0}, 1) != INDEX_NONE && Sim.Advance(3.f) == 3
		&& Sim.FindCity(Id)->Grain == 8 + 6 + 4 && Sim.GetCityWaterReceipt(Id)
		&& Sim.GetCityWaterReceipt(Id)->HarvestedGrain == 4);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

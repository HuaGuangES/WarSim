// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignWater.h"

#include "BattleField/WSFBattleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFCampaignModule.h"
#include "WSFCampaignSimulation.h"
#include "WSFEnvironmentSimulator.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFCityWater::IsValid(const FWSFCityGrid2D& Grid, int64 Phase) const
{
	if (!IsEnabled())
	{
		return BedCm.IsEmpty() && Surface.IsEmpty() && Dams.IsEmpty() && CellsPerPlot == 0 && ThroughPhase == 0;
	}
	FString Error;
	if (ThroughPhase != Phase || !State.Validate(Error) || CellsPerPlot <= 0
		|| Grid.GridWidth > State.GridWidth / CellsPerPlot || Grid.GridHeight > State.GridHeight / CellsPerPlot
		|| BedCm.Num() != State.DepthCm.Num() || Surface.Num() != BedCm.Num()
		|| !FMath::IsWithinInclusive(Climate.AmbientColdness, 0.f, 1.f)
		|| !FMath::IsWithinInclusive(Climate.AmbientWetness, 0.f, 1.f)
		|| !FMath::IsWithinInclusive(Climate.WindStrength, 0.f, 1.f))
	{
		return false;
	}
	for (float Height : BedCm)
	{
		if (!FMath::IsFinite(Height)) { return false; }
	}
	int32 Previous = INDEX_NONE;
	for (int32 Index : Dams)
	{
		if (Index <= Previous || !BedCm.IsValidIndex(Index)) { return false; }
		Previous = Index;
	}
	return true;
}

namespace WSFCampaignWater
{
	/** 双精度分账只允许相对舍入误差。源头从未放水时，任何正数库存都必须拒绝。 */
	static bool Within(double Amount, double Limit)
	{
		return FMath::IsFinite(Amount) && FMath::IsFinite(Limit) && Amount >= 0. && Limit >= 0.
			&& Amount - Limit <= 1.e-9 * Limit;
	}

	static bool ValidRoute(const FWSFCampaignWaterRoute& Route, const FWSFWaterState* Destination, int64 Phase)
	{
		const auto& Port = Route.Inlet;
		if (Route.Upstream == Route.Downstream || Route.DelayPhases < 1 || Route.Weight < 1
			|| Port.bOutlet || Port.First.X < 0 || Port.First.Y < 0 || Port.Last.X < Port.First.X || Port.Last.Y < Port.First.Y
			|| (Destination && (Port.Last.X >= Destination->GridWidth || Port.Last.Y >= Destination->GridHeight))
			|| !FMath::IsFinite(Port.WaterLevelCm) || !FMath::IsFinite(Port.FlowM3PerSecond) || Port.FlowM3PerSecond <= 0.f
			|| Route.ThroughPhase != Phase || !FMath::IsFinite(Route.WaitingM3) || Route.WaitingM3 < 0.
			|| !FMath::IsFinite(Route.DeliveredM3) || Route.DeliveredM3 < 0.) { return false; }
		// 首笔出流最早在第一时段结束时产生。在 1 + 水程之前只能在途，不能通过改写库存分类提前到岸。
		if (Phase <= Route.DelayPhases && (Route.WaitingM3 > 0. || Route.DeliveredM3 > 0.)) { return false; }
		if (Destination)
		{
			for (const auto& Other : Destination->Config.Boundaries)
			{
				// 进口不能既从本条河收水，又作为城市的独立常流源无条件供水。
				if (!Other.bOutlet && Other.FlowM3PerSecond > 0.f && Port.First.X <= Other.Last.X && Other.First.X <= Port.Last.X
					&& Port.First.Y <= Other.Last.Y && Other.First.Y <= Port.Last.Y) { return false; }
			}
		}
		int64 Previous = Phase;
		double Accounted = Route.WaitingM3 + Route.DeliveredM3;
		for (const auto& Batch : Route.InTransit)
		{
			if (Batch.ArrivalPhase <= Previous || Batch.ArrivalPhase <= Route.DelayPhases
				|| Batch.ArrivalPhase - Phase > Route.DelayPhases || !FMath::IsFinite(Batch.VolumeM3)
				|| Batch.VolumeM3 <= 0.) { return false; }
			Previous = Batch.ArrivalPhase;
			Accounted += Batch.VolumeM3;
		}
		return Within(Accounted, Route.ReleasedM3) && Within(Route.ReleasedM3, Accounted);
	}

	/** 先把本时段到岸的批次并入留存水，再按进口限速给出交付上限。只有实际接纳的水才能注销。 */
	static double Arrive(FWSFCampaignWaterRoute& Route, int64 Phase, double Seconds, FWSFRiverReceipt& Receipt)
	{
		if (!Route.InTransit.IsEmpty() && Route.InTransit[0].ArrivalPhase == Phase)
		{
			Receipt.ArrivedM3 = Route.InTransit[0].VolumeM3;
			Route.WaitingM3 += Receipt.ArrivedM3;
			Route.InTransit.RemoveAt(0, 1, EAllowShrinking::No);
		}
		return FMath::Min(Route.WaitingM3, Seconds * Route.Inlet.FlowM3PerSecond);
	}

	static void Accept(FWSFCampaignWaterRoute& Route, double Delivered, FWSFRiverReceipt& Receipt)
	{
		Route.WaitingM3 -= Delivered;
		Route.DeliveredM3 += Delivered;
		Receipt.DeliveredM3 = Delivered;
	}

	/** 按进口格心剩余容量分配本期可交付的有限水量。冰面、固定坝格和已满的格子不接收。 */
	static double Deliver(FWSFCampaignWaterRoute& Route, int64 Phase, double Seconds,
		const FWSFBattleField25D& Field, FWSFEnvironmentSimulator& Solver, FWSFRiverReceipt& Receipt)
	{
		const auto& Port = Route.Inlet;
		const double Allowance = Arrive(Route, Phase, Seconds, Receipt);
		if (Allowance <= 0.) { return 0.; }
		const double M3PerCm = double(Field.CellSize) * Field.CellSize / 1.e6;
		auto Capacity = [&](int32 I)
		{
			if (Solver.GetCellElement(I).BlocksLiquidFlow()) { return 0.; }
			if (!Port.bLimitLevel) { return Allowance; }
			const double Head = double(Port.WaterLevelCm) - Field.Cells[I].BaseHeight - Solver.GetWaterDepth(I);
			return FMath::Max(0., Head * M3PerCm);
		};
		auto Visit = [&](auto&& Function)
		{
			for (int32 Y = Port.First.Y; Y <= Port.Last.Y; ++Y)
			{
				for (int32 X = Port.First.X; X <= Port.Last.X; ++X) { Function(Field.GetCellIndex(X, Y)); }
			}
		};
		double Room = 0.;
		Visit([&](int32 I) { Room += Capacity(I); });
		if (Room <= 0.) { return 0.; }
		double Delivered = 0.;
		Visit([&](int32 I)
		{
			const double Space = Capacity(I);
			if (Space <= 0. || Room <= 0. || Delivered >= Allowance) { return; }
			const double Left = Allowance - Delivered;
			const double Volume = FMath::Min(Space, Left * FMath::Min(1., Space / Room));
			Room -= Space;
			const double Before = Solver.GetWaterDepth(I);
			const double Target = Before + Volume / M3PerCm;
			float After = float(FMath::Min(Target, double(MAX_flt)));
			// 水深只有单精度。若最近的可表示值超支，向下退一格浮点刻度，尾数留到后续时段。
			if (After <= Before) { return; }
			if ((double(After) - Before) * M3PerCm > Volume) { After = FMath::AsFloat(FMath::AsUInt(After) - 1u); }
			const double Actual = (double(After) - Before) * M3PerCm;
			if (Actual <= 0. || Actual > Space || Actual > Left || Delivered + Actual > Allowance) { return; }
			Solver.SetWaterDepth(I, After);
			Delivered += Actual;
		});
		Accept(Route, Delivered, Receipt);
		return Delivered;
	}

	/** 每城只拆分本期真实出流一次。按剩余权重拆分，最后一支承接尾差，不在每条河上复制整笔出流。 */
	static bool Release(TArray<FWSFCampaignWaterRoute>& Routes, FWSFSettlementId City, int64 Phase, double Volume,
		TArray<FWSFRiverReceipt>& Receipts)
	{
		if (!FMath::IsFinite(Volume) || Volume < 0.) { return false; }
		if (Volume == 0.) { return true; }
		int64 Weight = 0;
		for (const auto& Route : Routes) { if (Route.Upstream == City) { Weight += Route.Weight; } }
		for (int32 I = 0; I < Routes.Num(); ++I)
		{
			auto& Route = Routes[I];
			if (Route.Upstream != City) { continue; }
			if (Phase > MAX_int64 - Route.DelayPhases) { return false; }
			const double Share = Weight == Route.Weight ? Volume : Volume * (double(Route.Weight) / double(Weight));
			Weight -= Route.Weight;
			Volume -= Share;
			if (Share <= 0.) { continue; }
			auto& Batch = Route.InTransit.AddDefaulted_GetRef();
			Batch.ArrivalPhase = Phase + Route.DelayPhases;
			Batch.VolumeM3 = Share;
			Receipts[I].ReleasedM3 = Share;
			Route.ReleasedM3 += Share;
			if (!FMath::IsFinite(Route.ReleasedM3)) { return false; }
		}
		return true;
	}

	/** 同一河段可能先迎来下游收水，也可能先处理上游放水。全部完成后再取期末快照。 */
	static void Summarize(TArray<FWSFCampaignWaterRoute>& Routes, int64 Phase, TArray<FWSFRiverReceipt>& Receipts)
	{
		for (int32 I = 0; I < Routes.Num(); ++I)
		{
			auto& Route = Routes[I];
			auto& Receipt = Receipts[I];
			Route.ThroughPhase = Receipt.Phase = Phase;
			Receipt.Upstream = Route.Upstream;
			Receipt.Downstream = Route.Downstream;
			Receipt.WaitingM3 = Route.WaitingM3;
			if (!Route.InTransit.IsEmpty()) { Receipt.NextArrivalPhase = Route.InTransit[0].ArrivalPhase; }
			for (const auto& Batch : Route.InTransit) { Receipt.InTransitM3 += Batch.VolumeM3; }
		}
	}

	bool AdvanceRiver(TArray<FWSFCampaignWaterRoute>& Routes, FWSFSettlementId Upstream,
		double OutflowM3, double Seconds, TArray<FWSFRiverReceipt>& Out)
	{
		if (Routes.IsEmpty() || !Upstream.IsValid() || !FMath::IsFinite(Seconds) || Seconds <= 0.) { return false; }
		const int64 Previous = Routes[0].ThroughPhase;
		if (Previous < 0 || Previous == MAX_int64) { return false; }
		const int64 Phase = Previous + 1;
		auto Next = Routes;
		Next.Sort([](const auto& A, const auto& B) { return A.Downstream < B.Downstream; });
		TArray<FWSFRiverReceipt> Receipts;
		Receipts.SetNum(Next.Num());
		for (int32 I = 0; I < Next.Num(); ++I)
		{
			auto& Route = Next[I];
			if (Route.Upstream != Upstream || !Route.Downstream.IsValid() || Route.Inlet.bLimitLevel
				|| (I && Route.Downstream == Next[I - 1].Downstream) || !ValidRoute(Route, nullptr, Previous)) { return false; }
			const double Accepted = Arrive(Route, Phase, Seconds, Receipts[I]);
			Accept(Route, Accepted, Receipts[I]);
		}
		if (!Release(Next, Upstream, Phase, OutflowM3, Receipts)) { return false; }
		Summarize(Next, Phase, Receipts);
		for (const auto& Route : Next) { if (!ValidRoute(Route, nullptr, Phase)) { return false; } }
		Routes = MoveTemp(Next);
		Out = MoveTemp(Receipts);
		return true;
	}

	/** 取水点的存档是累计表。只用当前日历段的两个端点做差，避免丰水季掩盖当前旱情。 */
	static FWSFCityWaterReceipt ReadPeriod(int64 Phase, const FWSFWaterState& Before, const FWSFWaterState& After)
	{
		FWSFCityWaterReceipt Receipt;
		Receipt.Phase = Phase;
		const auto& Uses = After.Config.Supply.Uses;
		for (int32 I = 0; I < Uses.Num(); ++I)
		{
			if (!Uses[I].bIrrigate) { continue; }
			if (Receipt.Growth.IsEmpty()) { Receipt.Growth.Init(1., Uses.Num()); }
			const auto& A = Before.Supply.Uses[I];
			const auto& B = After.Supply.Uses[I];
			FWSFWaterUseState Period;
			Period.TranspirationM3 = B.TranspirationM3 - A.TranspirationM3;
			Period.PotentialTranspirationM3 = B.PotentialTranspirationM3 - A.PotentialTranspirationM3;
			Receipt.Growth[I] = Period.GetGrowthRatio();
			Receipt.TranspirationM3 += Period.TranspirationM3;
			Receipt.PotentialTranspirationM3 += Period.PotentialTranspirationM3;
			Receipt.IrrigationM3 += B.IrrigationM3 - A.IrrigationM3;
		}
		return Receipt;
	}

	/** 与城建、战斗共用居中建设区和永久地基。整平只改变底床，原有水量由后续扩散重新分配。 */
	static void RestoreBed(const FWSFCampaignCity& City, FWSFBattleField25D& Field)
	{
		const auto& Water = City.Ground.Water;
		const auto& State = Water.State;
		Field.Initialize(State.GridWidth, State.GridHeight, State.CellSize, State.Origin2D);
		for (int32 I = 0; I < Field.Cells.Num(); ++I)
		{
			Field.Cells[I].BaseHeight = Water.BedCm[I];
			Field.Cells[I].TerrainPaletteIndex = Water.Surface[I];
		}
		const int32 Edge = Water.CellsPerPlot;
		const int32 Width = City.Grid.GridWidth;
		const int32 StartX = (State.GridWidth - Width * Edge) / 2;
		const int32 StartY = (State.GridHeight - City.Grid.GridHeight * Edge) / 2;
		for (int32 I = 0; I < City.Ground.Cleared.Num(); ++I)
		{
			if (!City.Ground.Cleared[I]) { continue; }
			const int32 FirstX = StartX + (I % Width) * Edge;
			const int32 FirstY = StartY + (I / Width) * Edge;
			for (int32 Y = FirstY; Y < FirstY + Edge; ++Y)
			{
				for (int32 X = FirstX; X < FirstX + Edge; ++X)
				{
					Field.GetCellMutable(X, Y).BaseHeight = City.Ground.Levels[I];
				}
			}
		}
	}
}

bool FWSFCampaignSimulation::ValidateWaterRoutes(FWSFCampaignState& Initial)
{
	if (Initial.WaterRoutes.IsEmpty()) { return true; }
	Initial.WaterRoutes.Sort([](const auto& A, const auto& B)
	{
		return A.Upstream == B.Upstream ? A.Downstream < B.Downstream : A.Upstream < B.Upstream;
	});
	auto CityIndex = [&](FWSFSettlementId Id)
	{
		return Initial.Cities.IndexOfByPredicate([&](const auto& City) { return City.Id == Id && City.Ground.Water.IsEnabled(); });
	};
	double Released = 0.;
	TArray<double> Received;
	Received.SetNumZeroed(Initial.Cities.Num());
	for (int32 I = 0; I < Initial.WaterRoutes.Num(); ++I)
	{
		const auto& Route = Initial.WaterRoutes[I];
		const auto* Previous = I > 0 ? &Initial.WaterRoutes[I - 1] : nullptr;
		const int32 From = CityIndex(Route.Upstream), To = CityIndex(Route.Downstream);
		if (From == INDEX_NONE || To == INDEX_NONE
			|| (Previous && Previous->Upstream == Route.Upstream && Previous->Downstream == Route.Downstream)
			|| !WSFCampaignWater::ValidRoute(Route, &Initial.Cities[To].Ground.Water.State, Initial.Clock.TotalElapsedPhases))
		{
			return false;
		}
		// 固定河网按权重分完上游全部出流。在同城最后一支核对总量，既不能重复领水也不能漏记在途水。
		// 下游可另有常流进口，河段累计交付只需不超过城市的累计入流。
		Released += Route.ReleasedM3;
		Received[To] += Route.DeliveredM3;
		const double Outflow = Initial.Cities[From].Ground.Water.State.Budget.OutflowM3;
		const bool bLast = I + 1 == Initial.WaterRoutes.Num() || Initial.WaterRoutes[I + 1].Upstream != Route.Upstream;
		if (!WSFCampaignWater::Within(Released, Outflow)
			|| (bLast && !WSFCampaignWater::Within(Outflow, Released))
			|| !WSFCampaignWater::Within(Received[To], Initial.Cities[To].Ground.Water.State.Budget.InflowM3)) { return false; }
		if (bLast) { Released = 0.; }
	}
	return true;
}

FWSFCityWater* FWSFCampaignSimulation::FindEditableWater(FWSFSettlementId Id)
{
	if (!bInitialized || !Id.IsValid() || HasEncounter()) { return nullptr; }
	auto* City = State.Cities.FindByPredicate([Id](const auto& Item) { return Item.Id == Id; });
	return City && City->Ground.Water.IsEnabled() ? &City->Ground.Water : nullptr;
}

bool FWSFCampaignSimulation::SetCityGateOpening(FWSFSettlementId City, int32 Id, float Opening)
{
	auto* Water = FindEditableWater(City);
	return Water && Water->State.Config.Works.SetGateOpening(Id, Opening);
}

bool FWSFCampaignSimulation::BreachCityDam(FWSFSettlementId City, int32 Id)
{
	auto* Water = FindEditableWater(City);
	return Water && Water->State.Config.Works.BreachDam(Id);
}

bool FWSFCampaignSimulation::SetCityWaterWeather(FWSFSettlementId Id, const FWSFWaterWeather& Weather)
{
	auto* Water = FindEditableWater(Id);
	if (!Water || !Weather.IsValid()) { return false; }
	auto& Current = Water->State.Config.Weather;
	const float Scale = Current.TimeScale;
	Current = Weather;
	Current.TimeScale = Scale;
	return true;
}

bool FWSFCampaignSimulation::SetCityWaterWeather(FWSFSettlementId Id, float RainMmPerHour, float EvaporationMmPerHour,
	bool bUseBattleWeather)
{
	auto* Water = FindEditableWater(Id);
	if (!Water) { return false; }

	// 只替换快照中的未来输入。历史收支、土壤余量和场地资产保持不变，存档和开战均读取这一份配置。
	auto& Current = Water->State.Config.Weather;
	auto Next = Current;
	Next.RainMmPerHour = RainMmPerHour;
	Next.EvaporationMmPerHour = EvaporationMmPerHour;
	Next.bUseBattleWeather = bUseBattleWeather;
	if (!Next.IsValid()) { return false; }
	Current = Next;
	return true;
}

bool FWSFCampaignSimulation::AdvanceCityWater()
{
	if (!State.Cities.ContainsByPredicate([](const auto& City) { return City.Ground.Water.IsEnabled(); }))
	{
		return true;
	}

	// 使用日历秒，不受每时段的播放秒数、倍速或战斗时长影响。一次时段只做一次宏观收支和固定次数扩散。
	const float Seconds = 86400.f / State.Clock.PhasesPerDay;
	FWSFBattleField25D Field;
	FWSFEnvironmentSimulator Solver;
	struct FPending
	{
		FWSFSettlementId Id;
		FWSFCityWater* Target;
		FWSFWaterState Next;
	};
	TArray<FPending> Pending;
	// 河段也在临时副本上收发。最短水程为一时段，城市遍历顺序不会影响本期可接收的水量。
	const int64 NextPhase = State.Clock.TotalElapsedPhases + 1;
	auto Routes = State.WaterRoutes;
	TArray<FWSFRiverReceipt> Reports;
	Reports.SetNum(Routes.Num());
	for (auto& City : State.Cities)
	{
		auto& Water = City.Ground.Water;
		if (!Water.IsEnabled()) { continue; }
		WSFCampaignWater::RestoreBed(City, Field);
		Solver.ReserveBuffers(Field.GetNumCells());
		for (int32 Index : Water.Dams) { Solver.GetCellElementMutable(Index).bWaterDamBarrier = true; }
		// 按本段中点取样，不受调用 Advance 时正好积累了多少渲染帧余量影响。
		auto Environment = Water.Climate;
		Environment.FixedTimeOfDayNormalized = (State.Clock.PhaseOfDay + .5f) / State.Clock.PhasesPerDay;
		auto& Entry = Pending.AddDefaulted_GetRef();
		Entry.Id = City.Id;
		Entry.Target = &Water;
		FString Error;
		if (Water.ThroughPhase != State.Clock.TotalElapsedPhases || !Solver.RestoreWaterState(Field, Water.State, Error))
		{
			UE_LOG(LogWSFCampaign, Error, TEXT("城市 %d 的水情无法恢复，保留上一个时段 %s"), City.Id.Value, *Error);
			return false;
		}
		double Delivered = 0.;
		for (int32 I = 0; I < Routes.Num(); ++I)
		{
			auto& Route = Routes[I];
			if (Route.Downstream == City.Id)
			{
				Delivered += WSFCampaignWater::Deliver(Route, NextPhase, Seconds, Field, Solver, Reports[I]);
			}
		}
		const double AfterDelivery = Solver.GetWaterBudget().ExternalM3;
		if (!Solver.AdvanceWaterPeriod(Field, Environment, Seconds, Error) || !Solver.CaptureWaterState(Entry.Next))
		{
			UE_LOG(LogWSFCampaign, Error, TEXT("城市 %d 的水情无法推进，保留上一个时段 %s"), City.Id.Value, *Error);
			return false;
		}
		auto& Budget = Entry.Next.Budget;
		if (Delivered > 0.)
		{
			// SetWaterDepth 已更新真实储水量，并暂记为外部修改。只调整分类，不再向河床补第二遍水。
			Budget.ExternalM3 = Water.State.Budget.ExternalM3 + (Budget.ExternalM3 - AfterDelivery);
			Budget.InflowM3 += Delivered;
			Budget.UpdateResidual();
		}
		if (!Routes.IsEmpty() && !WSFCampaignWater::Release(Routes, City.Id, NextPhase,
			Budget.OutflowM3 - Water.State.Budget.OutflowM3, Reports)) { return false; }
	}
	// 同一时段所有城市一起提交，避免某城失败时前面的城市在下一次推进重复领雨。
	WaterReceipts.Reset();
	for (auto& Entry : Pending)
	{
		WaterReceipts.Add(Entry.Id, WSFCampaignWater::ReadPeriod(NextPhase, Entry.Target->State, Entry.Next));
		Entry.Target->State = MoveTemp(Entry.Next);
		Entry.Target->ThroughPhase = NextPhase;
	}
	WSFCampaignWater::Summarize(Routes, NextPhase, Reports);
	RiverReceipts = MoveTemp(Reports);
	State.WaterRoutes = MoveTemp(Routes);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Water/WSFWaterPreviewActor.h"

#include "Battle/WSFScenarioAssets.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Terrain/WSFTerrainActor.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFSandboxModule.h"
#include "Water/SWSFWaterPreview.h"

const FWSFWaterObservation* AWSFWaterPreviewActor::Observation() const
{
	using E = EWSFWaterPreviewCommand;
	switch (Mode)
	{
	case E::Groundwater: return &Tour.Groundwater;
	case E::Reservoir: return &Tour.Reservoir;
	case E::Winter: return &Tour.Winter;
	case E::Farming: return &Tour.Farming;
	case E::River: return &Tour.River;
	default: return nullptr;
	}
}

void AWSFWaterPreviewActor::Observe()
{
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
	{
		if (PC->GetViewTarget() && PC->GetViewTarget() != this)
		{
			PreviousView = PC->GetViewTarget();
			PC->SetViewTarget(this);
		}
	}
}

void AWSFWaterPreviewActor::ClearTour()
{
	if (Panel) { Panel->HidePlot(); }
	Stage.Reset();
	Readout.Reset();
	BrokenCells = 0;
	bTourComplete = false;
	AppliedStage = INDEX_NONE;
	Routes.Reset();
	RiverReports.Reset();
	LastOutflow = Received = 0.;
}

// 所有分段只看已完成的 5 Hz 水文步，不按渲染帧累加流量。气象加速不改变明水扩散、井流量或河程。
bool AWSFWaterPreviewActor::PrepareTourStep()
{
	using E = EWSFWaterPreviewCommand;
	const int32 Step = StepInCycle;
	int32 Section = 0;
	switch (Mode)
	{
	case E::Groundwater: Section = Step < 30 ? 0 : Step < 70 ? 1 : 2; break;
	case E::Reservoir: Section = Step < 30 ? 0 : Step < 50 ? 1 : Step < 70 ? 2 : 3; break;
	case E::Winter: Section = Step < 32 ? 0 : Step < 45 ? 1 : Step < 62 ? 2 : 3; break;
	case E::Farming: Section = Step < 55 ? 0 : 1; break;
	case E::River: Section = Step < 20 ? 0 : Step < 40 ? 1 : 2; break;
	default: return false;
	}
	if (AppliedStage == Section) { return true; }
	const auto* Before = Terrain->GetWaterBaseline(this);
	if (!Before) { return false; }
	auto Ports = Before->Config.Boundaries;
	FWSFWaterWeather W;
	const auto& C = Before->Config;
	if (Mode == E::Groundwater)
	{
		if (!C.Supply.Aquifers.IsValidIndex(Tour.Aquifer)) { return false; }
		Stage = Section == 0 ? TEXT("泉井 · 取水降深") : Section == 1 ? TEXT("泉井 · 雨水下渗") : TEXT("泉井 · 雨后回补");
		W.TimeScale = Section == 0 ? 18000.f : 9000.f;
		W.RainMmPerHour = Section == 1 ? 2.1f : 0.f;
	}
	else if (Mode == E::Farming)
	{
		if (!C.Supply.Uses.IsValidIndex(Tour.IrrigatedPlot) || !C.Supply.Uses.IsValidIndex(Tour.RainfedPlot)) { return false; }
		const auto& Wet = C.Supply.Uses[Tour.IrrigatedPlot];
		const auto& Dry = C.Supply.Uses[Tour.RainfedPlot];
		if (!Wet.bIrrigate || !Dry.bIrrigate || Wet.TranspirationMmPerHour <= 0.f || Dry.TranspirationMmPerHour <= 0.f
			|| Wet.WellM3PerSecond <= 0.f || Dry.WellM3PerSecond != 0.f) { return false; }
		Stage = Section == 0 ? TEXT("农田 · 持续干旱") : TEXT("农田 · 雨后复绿");
		W.EvaporationMmPerHour = Section == 0 ? .8f : .15f;
		W.RainMmPerHour = Section == 0 ? 0.f : 3.f;
		W.TimeScale = Section == 0 ? 25200.f : 7200.f;
	}
	else if (Mode == E::Winter)
	{
		const FVector Focus = Tour.Winter.Focus;
		const auto& Grid = Terrain->FieldAsset->Field;
		const FVector2f Point(float(Focus.X), float(Focus.Y));
		if (!Grid.IsValidCell(Grid.WorldToCell(Point))) { return false; }
		if (Section == 0 && !Terrain->EnableControlledSeason(this)) { return false; }
		Stage = Section == 0 ? TEXT("寒潮 · 积雪凝冰") : Section == 1 ? TEXT("寒潮 · 浅滩封冻")
			: Section == 2 ? TEXT("寒潮 · 局部破冰") : TEXT("回暖 · 融雪补水");
		W.TemperatureC = Section == 0 ? -12.f : Section == 3 ? 12.f : 0.f;
		W.SnowMmPerHour = Section == 0 ? 2.5f : 0.f;
		W.TimeScale = 2700.f;
		if (Section == 2) { BrokenCells = Terrain->ShatterControlledIce(this, Point, Tour.BreakRadiusCm); }
	}
	else
	{
		const bool bRiver = Mode == E::River;
		// 隔离原河口的常规吞吐，否则长期开启的出水口会被重复计作本轮泄洪。
		Ports.Reset();
		if (bRiver && Section == 0)
		{
			if (Tour.DelaySteps < 1 || Tour.DelaySteps > 40 || Tour.DeliveryRate <= 0.f) { return false; }
			// 单支流的上下游为临时节点。只有地图实际排出的明水可进入河网，土体深排不作为河水。
			auto& Link = Routes.AddDefaulted_GetRef();
			Link.Upstream = FWSFSettlementId(1);
			Link.Downstream = FWSFSettlementId(2);
			Link.DelayPhases = Tour.DelaySteps;
			Link.Weight = 1;
			Link.Inlet.FlowM3PerSecond = Tour.DeliveryRate;
		}
		const auto& Works = Terrain->ReadMapEnvironment()->GetWaterCycleConfig().Works.Items;
		const auto* Gate = Works.FindByPredicate([this](const auto& Item) { return Item.Id == Tour.GateId; });
		if (!Gate || Gate->Kind != EWSFWaterWorkKind::Gate) { return false; }
		const float Opening = Section == 1 || (bRiver && Section == 2) ? 1.f : 0.f;
		if (Opening != Gate->Opening && !Terrain->SetMapGateOpening(Tour.GateId, Opening, this)) { return false; }
		if (Section == 0 || (!bRiver && Section == 2))
		{
			Ports.Add(Tour.Inlet);
			Ports.Last().bOutlet = false;
		}
		if (Section == 1 || (!bRiver && Section == 3))
		{
			Ports.Add(Tour.Outlet);
			Ports.Last().bOutlet = true;
		}
		if (!bRiver && Section == 3 && !Terrain->BreachMapDam(Tour.DamId, this)) { return false; }
		if (bRiver)
		{
			Stage = Section == 0 ? TEXT("河网 · 上游蓄水") : Section == 1 ? TEXT("河网 · 洪峰出城") : TEXT("河网 · 下游接收");
		}
		else
		{
			Stage = Section == 0 ? TEXT("闭闸 · 库区蓄水") : Section == 1 ? TEXT("开闸 · 泄洪")
				: Section == 2 ? TEXT("闭闸 · 二次蓄水") : TEXT("决口 · 坝段冲毁");
		}
	}
	AppliedStage = Section;
	return Terrain->SetControlledWaterForcing(this, W, Ports);
}

bool AWSFWaterPreviewActor::FinishTourStep()
{
	using E = EWSFWaterPreviewCommand;
	switch (Mode)
	{
	case E::Groundwater: bPaused = StepInCycle >= 90; break;
	case E::Reservoir: bPaused = StepInCycle >= 100; break;
	case E::Winter: bPaused = StepInCycle >= 95; break;
	case E::Farming: bPaused = StepInCycle >= 85; break;
	case E::River:
	{
		const double Total = Terrain->ReadMapEnvironment()->GetWaterBudget().OutflowM3;
		const auto Source = Routes[0].Upstream;
		if (!WSFCampaignWater::AdvanceRiver(Routes, Source, Total - LastOutflow, .2, RiverReports)) { return false; }
		LastOutflow = Total;
		Received += RiverReports[0].DeliveredM3;
		// 出口关闭后继续推进到最后一批来水真正入城。过低的接收能力允许留有可观察的滞留水量。
		bPaused = (StepInCycle >= 60 + Tour.DelaySteps && RiverReports[0].WaitingM3 < .000001)
			|| StepInCycle >= 120 + Tour.DelaySteps;
		break;
	}
	default: return false;
	}
	bTourComplete = bPaused;
	return true;
}

void AWSFWaterPreviewActor::RefreshTour()
{
	using E = EWSFWaterPreviewCommand;
	const auto& Env = *Terrain->ReadMapEnvironment();
	const auto& Field = Terrain->FieldAsset->Field;
	const auto& C = Env.GetWaterCycleConfig();
	const auto& Supply = Env.GetWaterSupply();
	const auto& Start = *Terrain->GetWaterBaseline(this);
	if (Mode == E::Groundwater)
	{
		if (Panel) { Panel->Plot(StepInCycle, TEXT("含水层蓄量 m³"), TEXT("累计回补 m³"),
			Supply.StorageM3[Tour.Aquifer], Budget.RechargeM3 - Start.Budget.RechargeM3); }
		Readout = FString::Printf(TEXT("地下水位 %.2f m    蓄量 %.2f m³    深排回补 %.2f    涌泉 %.2f    井用 %.2f m³"),
			Env.GetGroundwaterLevelCm(Tour.Aquifer) * .01, Supply.StorageM3[Tour.Aquifer],
			Budget.RechargeM3 - Start.Budget.RechargeM3, Budget.SpringM3 - Start.Budget.SpringM3,
			Budget.ConsumptionM3 - Start.Budget.ConsumptionM3);
	}
	else if (Mode == E::Reservoir)
	{
		const auto* Gate = C.Works.Items.FindByPredicate([this](const auto& Item) { return Item.Id == Tour.GateId; });
		if (!Gate) { return; }
		auto Level = [&](FIntPoint Cell)
		{
			const int32 I = Field.GetCellIndex(Cell);
			return .01 * (Field.Cells[I].BaseHeight + Env.GetWaterDepth(I));
		};
		if (Panel) { Panel->Plot(StepInCycle, TEXT("闸前水位 m"), TEXT("闸后水位 m"),
			Level(Gate->First), Level(Gate->First + Gate->Direction)); }
		Readout = FString::Printf(TEXT("闸前 %.2f m    闸后 %.2f m    开度 %.0f%%    来水 %.1f    泄放 %.1f m³"),
			Level(Gate->First), Level(Gate->First + Gate->Direction), Gate->Opening * 100.,
			Budget.InflowM3 - Start.Budget.InflowM3, Budget.OutflowM3 - Start.Budget.OutflowM3);
	}
	else if (Mode == E::Winter)
	{
		const auto& Season = Env.GetWaterSeason();
		const FVector Focus = Tour.Winter.Focus;
		const int32 I = Field.GetCellIndex(Field.WorldToCell(FVector2f(float(Focus.X), float(Focus.Y))));
		if (Panel) { Panel->Plot(StepInCycle, TEXT("雪水当量 mm"), TEXT("冰厚 mm"), Season.SnowMm, Season.IceCm[I] * 10.); }
		Readout = FString::Printf(TEXT("气温 %.0f ℃    雪水当量 %.1f mm    中心冰厚 %.2f cm    破冰 %d 格    融雪 %.0f m³"),
			C.Weather.TemperatureC, Season.SnowMm, Season.IceCm[I], BrokenCells, Budget.SnowmeltM3 - Start.Budget.SnowmeltM3);
	}
	else if (Mode == E::Farming)
	{
		// 同面积地块按百份潜在粮食折算，只取本轮根系用水增量，避免旧档的历史产出影响试验。
		auto Grain = [&](int32 Plot)
		{
			const auto& A = Start.Supply.Uses[Plot];
			const auto& B = Supply.Uses[Plot];
			return WSFCampaignWater::Harvest(100, B.TranspirationM3 - A.TranspirationM3,
				B.PotentialTranspirationM3 - A.PotentialTranspirationM3);
		};
		if (Panel) { Panel->Plot(StepInCycle, TEXT("灌溉田产量"), TEXT("雨养田产量"),
			Grain(Tour.IrrigatedPlot), Grain(Tour.RainfedPlot)); }
		Readout = FString::Printf(TEXT("灌溉田 %d / 100    雨养田 %d / 100    补灌 %.2f m³    根系耗水 %.2f m³"),
			Grain(Tour.IrrigatedPlot), Grain(Tour.RainfedPlot), Budget.IrrigationM3 - Start.Budget.IrrigationM3,
			Budget.TranspirationM3 - Start.Budget.TranspirationM3);
	}
	else if (Mode == E::River)
	{
		const auto R = RiverReports.IsEmpty() ? FWSFRiverReceipt{} : RiverReports[0];
		if (Panel) { Panel->Plot(StepInCycle, TEXT("出城流量 m³/s"), TEXT("到岸流量 m³/s"),
			R.ReleasedM3 * 5., R.ArrivedM3 * 5.); }
		Readout = FString::Printf(TEXT("河程 %.1f s    本步出城 %.1f    在途 %.1f    待排 %.1f    本步到岸 %.1f    已入城 %.1f m³"),
			Tour.DelaySteps * .2, R.ReleasedM3, R.InTransitM3, R.WaitingM3, R.ArrivedM3, Received);
	}
	UE_LOG(LogWSFSandbox, Verbose, TEXT("WaterTour step=%d %s %s residual=%.9f"), StepInCycle, *Stage, *Readout, Budget.ResidualM3);
}

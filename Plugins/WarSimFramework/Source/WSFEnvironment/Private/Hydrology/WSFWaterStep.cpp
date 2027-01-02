// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "WSFEnvironmentRows.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFEnvironmentSimulator::CheckWaterRest(const FWSFBattleField25D& Field, const FWSFEnvironmentRows& Rows, bool bSave)
{
	if (bSave && (!Resting || !Resting.IsUnique()))
	{
		// 暂存环境可能唤醒后在同一步重新静止，不能覆盖仍由旧发布态或其副本持有的校验数据。
		Resting = MakeShared<FRestingWater, ESPMode::ThreadSafe>();
	}
	if (!Resting) { return false; }
	auto& RestingGround = Resting->Ground;
	auto& RestingElements = Resting->Elements;
	if (bSave)
	{
		RestingGround.Reset();
		RestingElements.Reset();
	}
	int32 Offset = 0;
	for (int32 Y = Rows.First; Y < Rows.End; ++Y)
	{
		const FIntPoint Range = Rows.Range(Y);
		const int32 Count = Range.Y - Range.X;
		if (Count == 0) { continue; }
		const int32 Start = Y * Field.GridWidth + Range.X;
		const auto* Ground = Field.Cells.GetData() + Start;
		const auto* Elements = ElementCells.GetData() + Start;
		if (bSave)
		{
			RestingGround.Append(Ground, Count);
			RestingElements.Append(Elements, Count);
		}
		else if (Offset + Count > RestingGround.Num()
			|| FMemory::Memcmp(RestingGround.GetData() + Offset, Ground, SIZE_T(Count) * sizeof(*Ground)) != 0
			|| FMemory::Memcmp(RestingElements.GetData() + Offset, Elements, SIZE_T(Count) * sizeof(*Elements)) != 0)
		{
			return false;
		}
		Offset += Count;
	}
	return Offset == RestingGround.Num();
}

void FWSFEnvironmentSimulator::RunWaterStep(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
	double Seconds, bool bStrategic, FWSFEnvironmentStepResult& Result)
{
	BeginWaterStep(Field, EnvState, Seconds, bStrategic, Result);
	ResolveWaterSurface(Field, EnvState, Seconds, Result);
}

void FWSFEnvironmentSimulator::BeginWaterStep(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
	double Seconds, bool bStrategic, FWSFEnvironmentStepResult& Result)
{
	WaterWorkStats = {};
	auto& Budget = WaterCycle.Budget;
	const double CmToM3 = double(Field.CellSize) * Field.CellSize / 1.e6;
	if (bWaterViewExposed)
	{
		// 可写视图可能一直由外部持有，既要承认直接写入的净水量，也不能漏掉等量搬移。
		double Total = 0.0;
		for (float Depth : WaterDepthCells) { Total += Depth; }
		Budget.ExternalM3 += Total * CmToM3 - Budget.SurfaceM3;
		Budget.SurfaceM3 = Total * CmToM3;
		WakeWaterCycle();
	}

	ApplyWaterWeather(Field, EnvState, Seconds, bStrategic, Result);
}

void FWSFEnvironmentSimulator::ResolveWaterSurface(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& EnvState,
	double Seconds, FWSFEnvironmentStepResult& Result)
{
	auto& Budget = WaterCycle.Budget;
	const double CmToM3 = double(Field.CellSize) * Field.CellSize / 1.e6;
	// 明水阶段单独计时，包含入流、活动行、休眠校验、漫灌、冰封和出流。
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterSurface);
	ApplyBoundaries(Field, Seconds, false, Result);

	const int32 Margin = FMath::Clamp(HydrologyConfig.FloodSubSteps, 0, 16);
	FWSFEnvironmentRows Rows(Field, &ActiveSpans);
	GatherActiveRows(Rows, WaterOrIce, Margin);
	// 休眠只跳过没有任何净水量变化的下一次扩散。气象和端口始终先执行。
	// 土体变形、堤坝、热源与冰格由行快照兜底，水深显式写入由入口立即唤醒。
	// 额定流量按秒计。短步不足一个可写水深刻度时，不能把休眠结果复用到较长的战略时段。
	const bool bVariableLimit = Seconds != 0.2 && WaterCycle.Config.Works.Items.ContainsByPredicate(
		[](const FWSFWaterWork& Item) { return Item.CapacityM3PerSecond > 0.f; });
	if (bWaterSleeping && (bVariableLimit || RestingColdness != EnvState.AmbientColdness
		|| RestingHydrology.FloodSubSteps != HydrologyConfig.FloodSubSteps
		|| RestingHydrology.JacobiFlowRate != HydrologyConfig.JacobiFlowRate
		|| RestingHydrology.FreezingColdThreshold != HydrologyConfig.FreezingColdThreshold
		|| RestingHydrology.MaxFreezableDepth != HydrologyConfig.MaxFreezableDepth
		|| !CheckWaterRest(Field, Rows, false)))
	{
		WakeWaterCycle();
	}
	if (!bWaterSleeping)
	{
		WaterWorkStats.bSurfaceResolved = true;
		bool bVisual = false, bTopology = false;
		HydrologySolver.StepActiveRows(Rows, Field, WaterDepthCells, ElementCells, EnvState,
			HydrologyConfig, bVisual, bTopology, DefaultDeepWaterThreshold, IsWaterParallelEnabled(), &WaterWorkStats,
			&WaterCycle.Config.Works, Seconds, WaterCycle.Config.Season.IsEnabled());
		Result.bVisualChanged |= bVisual;
		Result.bTopologyChanged |= bTopology;

		// 仅累加本刻水文候选行。小于表现阈值的流动仍是流动，不能依赖 bVisual 休眠。
		double Surface = 0.0;
		bool bStable = !bWaterViewExposed && !bVisual;
		const TArray<float>& Delta = HydrologySolver.GetScratchWaterDeltaBuffer();
		for (int32 Y = Rows.First; Y < Rows.End; ++Y)
		{
			const FIntPoint Range = Rows.Range(Y);
			const int32 Row = Y * Field.GridWidth;
			for (int32 I = Row + Range.X; I < Row + Range.Y; ++I)
			{
				const float Depth = WaterDepthCells[I];
				Surface += Depth;
				if (Margin && Delta[I] != 0.f) { bStable = false; }
				if (Depth > 0.f && !WaterCycle.Riverbed[I]
					&& (WaterCycle.SoilMm[I] < WaterCycle.Config.SoilCapacityMm || WaterCycle.RetainedMm[I] < WaterCycle.Config.RetentionMm))
				{
					Activity[I / ActivityBlockSize] |= LandTransfer;
				}
			}
		}
		Budget.SurfaceM3 = Surface * CmToM3;
		if (bStable && !bVariableLimit)
		{
			RestingColdness = EnvState.AmbientColdness;
			RestingHydrology = HydrologyConfig;
			bWaterSleeping = CheckWaterRest(Field, Rows, true);
		}
	}
	// 静止水面也会继续结冰或融化，真正跨过封冻阈值后再唤醒下一次漫灌。
	bool bIceThicknessChanged = false;
	if (WaterCycle.Season.StepIce(WaterCycle.Config.Season, Field, Rows, WaterDepthCells, ElementCells,
		HydrologyConfig.MaxFreezableDepth, &bIceThicknessChanged))
	{
		WaterWorkStats.bIceChanged = true;
		Result.bTopologyChanged = Result.bVisualChanged = true;
		WakeWaterCycle();
	}
	Result.bVisualChanged |= bIceThicknessChanged;
	ApplyBoundaries(Field, Seconds, true, Result);
	Budget.UpdateResidual();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

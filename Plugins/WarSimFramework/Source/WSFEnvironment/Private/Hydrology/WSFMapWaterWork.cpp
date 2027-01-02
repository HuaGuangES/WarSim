// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFMapWaterWork.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFMapWaterWork::Supports(const FWSFEnvironmentSimulator& E)
{
	// 存在火、烟或元素计时器时必须由完整环境步访问调色板并按顺序消费随机流。
	// 单纯的结冰和解冻只改变冻结位，不会生成新元素。历史可写视图可能绕过版本号，保守同步。
	if (!E.WaterCycle.Config.bEnabled || !E.Toggles.bEnableHydrology || E.bWaterViewExposed ||
		E.bElementViewExposed || E.bElementRefExposed || E.bReviewLight || E.bHasSmoke || E.bHazardCostsDirty)
	{
		return false;
	}
	for (uint8 Flags : E.Activity)
	{
		if (Flags & (FWSFEnvironmentSimulator::ElementOrTimer | FWSFEnvironmentSimulator::WritableElement)) { return false; }
	}
	return true;
}

void FWSFMapWaterWork::AcquireScratch(FWSFEnvironmentSimulator& Published)
{
	check(Stage == EStage::Mirror);
	// 仅迁移结算后不再含有效记录的私有容量。上次取消时账本可能还在工作区。
	// 同步回退已经建立新账本的场合，直接复用发布侧的一份，不让两份随交换长驻。
	if (!Published.WeatherLedgers.IsEmpty())
	{
		Pending.WeatherLedgers = MoveTemp(Published.WeatherLedgers);
	}
}

void FWSFMapWaterWork::Mirror(const FWSFEnvironmentSimulator& Source)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterMirror);
	using FEnv = FWSFEnvironmentSimulator;
	const int32 N = Source.WaterDepthCells.Num();
	MirroredBytes = 0;
	if (!bAdjacent || Pending.WaterDepthCells.Num() != N)
	{
		// 不复用被取消步骤的半成品。仅保留已移交的临时账本，再以完整发布态覆盖工作区。
		auto Ledgers = MoveTemp(Pending.WeatherLedgers);
		Pending = Source;
		Pending.WeatherLedgers = MoveTemp(Ledgers);
		MirroredBytes = MeasureArrays(false);
		return;
	}

	const auto& From = Source.WaterCycle;
	auto& To = Pending.WaterCycle;
	To.Budget = From.Budget;
	To.Config = From.Config;
	To.Supply = From.Supply;
	// 只有在两份相邻发布态之间才走此处。冻融增量在下一次气象阶段重算。
	To.Season.YearHour = From.Season.YearHour;
	To.Season.SnowMm = From.Season.SnowMm;
	MirroredBytes += SIZE_T(From.Config.Works.Items.Num()) * sizeof(FWSFWaterWork)
		+ SIZE_T(From.Config.Supply.Aquifers.Num()) * sizeof(FWSFAquifer)
		+ SIZE_T(From.Config.Supply.Uses.Num()) * sizeof(FWSFWaterUse)
		+ SIZE_T(From.Supply.StorageM3.Num()) * sizeof(double)
		+ SIZE_T(From.Supply.Uses.Num()) * sizeof(FWSFWaterUseState);
	MirroredBytes += SIZE_T(From.Config.Boundaries.Num()) * sizeof(FWSFWaterBoundary)
		+ SIZE_T(From.Config.InfiltrationScales.Num()) * sizeof(float);
	Pending.Toggles = Source.Toggles;
	Pending.HydrologyConfig = Source.HydrologyConfig;
	Pending.DefaultDeepWaterThreshold = Source.DefaultDeepWaterThreshold;
	Pending.DefaultLiquidWadingCostScale = Source.DefaultLiquidWadingCostScale;
	Pending.ActiveElementPathHazardPenalty = Source.ActiveElementPathHazardPenalty;
	Pending.WaterParallelOverride = Source.WaterParallelOverride;
	if (Pending.LandRevision != Source.LandRevision)
	{
		Pending.LastTintChanges = Source.LastTintChanges;
		Pending.LandRevision = Source.LandRevision;
		MirroredBytes += Source.LastTintChanges.Num();
	}
	Pending.bWaterSleeping = Source.bWaterSleeping;
	Pending.Resting = Source.Resting;
	if (Source.bWaterSleeping)
	{
		Pending.RestingColdness = Source.RestingColdness;
		Pending.RestingHydrology = Source.RestingHydrology;
	}
	Pending.ExposedMud = Source.ExposedMud;
	MirroredBytes += SIZE_T(FMath::DivideAndRoundUp(Source.ExposedMud.Num(), 32)) * sizeof(uint32);
	Pending.MuddyCells = Source.MuddyCells;

	// 两份缓冲依次存放 n 和 n-1。按连续区间合并，整层改变时退化为一次连续拷贝。
	auto CopySpans = [&](auto&& Changed, auto&& Copy)
	{
		int32 Start = INDEX_NONE;
		for (int32 Block = 0; Block < Source.Activity.Num(); ++Block)
		{
			if (Changed(Block))
			{
				if (Start == INDEX_NONE) { Start = Block * FEnv::ActivityBlockSize; }
			}
			else if (Start != INDEX_NONE)
			{
				Copy(Start, Block * FEnv::ActivityBlockSize - Start);
				Start = INDEX_NONE;
			}
		}
		if (Start != INDEX_NONE) { Copy(Start, N - Start); }
	};
	auto Transfer = [&](auto& Dest, const auto& Src, int32 Begin, int32 Count)
	{
		const SIZE_T Bytes = SIZE_T(Count) * sizeof(*Dest.GetData());
		FMemory::Memcpy(Dest.GetData() + Begin, Src.GetData() + Begin, Bytes);
		MirroredBytes += Bytes;
	};
	// 上一步的气象可能覆盖全图，但截留、余量、泥泞与土壤水并不总是一起变化。
	// 任一层缺少可信的增量记录时完整同步，绝不以主地表、湿区或总水量猜测。
	auto Land = [&](auto& Dest, const auto& Src, uint8 Mask)
	{
		if (Source.LandChanges.Num() != Source.Activity.Num()) { Transfer(Dest, Src, 0, N); return; }
		CopySpans([&](int32 I) { return Source.LandChanges[I] & Mask; },
			[&](int32 Begin, int32 Count) { Transfer(Dest, Src, Begin, Count); });
	};
	Land(To.SoilMm, From.SoilMm, FEnv::SoilChanged);
	Land(To.RetainedMm, From.RetainedMm, FEnv::RetentionChanged);
	Land(To.RemainderMm, From.RemainderMm, FEnv::RemainderChanged);
	Land(To.Muddy, From.Muddy, FEnv::MudChanged);
	if (To.Season.IceCm.Num() != From.Season.IceCm.Num())
	{
		To.Season.IceCm = From.Season.IceCm;
		MirroredBytes += SIZE_T(From.Season.IceCm.Num()) * sizeof(double);
	}
	else if (!From.Season.IceCm.IsEmpty())
	{
		// 静水也会结冰。退干格靠上一份活动位补齐，不能只在封冻阈值发生变化时复制。
		CopySpans([&](int32 I) { return (Source.Activity[I] | Pending.Activity[I]) & FEnv::WaterOrIce; },
			[&](int32 Begin, int32 Count) { Transfer(To.Season.IceCm, From.Season.IceCm, Begin, Count); });
	}
	if (!Source.bWaterSleeping || Source.WaterWorkStats.bSurfaceResolved || Source.WaterWorkStats.bIceChanged)
	{
		// 退干、融冰同时查看前后两份活动标记。无元素反应和外部写入时只有冻融会改元素数据。
		CopySpans([&](int32 I) { return (Source.Activity[I] | Pending.Activity[I]) & FEnv::WaterOrIce; },
			[&](int32 Begin, int32 Count)
			{
				Transfer(Pending.WaterDepthCells, Source.WaterDepthCells, Begin, Count);
				if (Source.WaterWorkStats.bIceChanged)
				{
					Transfer(Pending.ElementCells, Source.ElementCells, Begin, Count);
				}
			});
	}
	if (Pending.HazardCostRevision != Source.HazardCostRevision)
	{
		// 与 UpdateHazardCosts 访问范围一致，覆盖雨后远离河道的泥泞块。
		check(PreviousCostBlocks.Num() == Source.Activity.Num());
		CopySpans([&](int32 I) { return PreviousCostBlocks[I] & (FEnv::WaterOrIce | FEnv::ElementOrTimer | FEnv::CheckHazard); },
			[&](int32 Begin, int32 Count) { Transfer(Pending.CellHazardCosts, Source.CellHazardCosts, Begin, Count); });
		Pending.HazardCostRevision = Source.HazardCostRevision;
	}
	Pending.Activity = Source.Activity;
	MirroredBytes += Source.Activity.Num();
}

void FWSFMapWaterWork::Advance(const FWSFEnvironmentSimulator& Published, const FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& Climate)
{
	switch (Stage)
	{
	case EStage::Mirror:
		Mirror(Published);
		Changes = {};
		Stage = EStage::Weather;
		break;
	case EStage::Weather:
		Pending.BeginWaterStep(Field, Climate, .2, false, Changes);
		LedgerBytes = Pending.WeatherLedgers.GetAllocatedSize();
		for (const auto& Ledger : Pending.WeatherLedgers) { LedgerBytes += Ledger.Runs.GetAllocatedSize(); }
		Stage = EStage::Surface;
		break;
	case EStage::Surface:
		Pending.ResolveWaterSurface(Field, Climate, .2, Changes);
		Stage = EStage::Costs;
		break;
	case EStage::Costs:
		PreviousCostBlocks = Pending.Activity;
		Pending.UpdateHazardCosts(-1.f, -1.f, false);
		Stage = EStage::Ready;
		break;
	case EStage::Ready:
		break;
	}
}

FWSFEnvironmentStepResult FWSFMapWaterWork::Publish(FWSFEnvironmentSimulator& Published)
{
	check(Stage == EStage::Ready);
	// 上次实际扩散的差分对只读查询可见。休眠、零子步没有重算时让原对象留在发布侧，
	// 连同上次清零区间一并保留。非零子步已经在工作区独立生成全部差分。
	// 全场刚退干时行表为空，但非零子步已经清掉旧差分，不能以实际任务数为零当作休眠。
	if (!Pending.WaterWorkStats.bSurfaceResolved || Pending.HydrologyConfig.FloodSubSteps <= 0)
	{
		Swap(Published.HydrologySolver, Pending.HydrologySolver);
	}
	Swap(Published, Pending);
	Stage = EStage::Mirror;
	bAdjacent = true;
	return Changes;
}

uint64 FWSFMapWaterWork::GetBufferBytes() const
{
	return MeasureArrays(true);
}

uint64 FWSFMapWaterWork::GetSolverBytes() const
{
	return Pending.HydrologySolver.ScratchWaterDeltaBuffer.GetAllocatedSize()
		+ Pending.HydrologySolver.LastDeltaRanges.GetAllocatedSize();
}

uint64 FWSFMapWaterWork::MeasureArrays(bool bCapacity) const
{
	// 容量用于常驻统计，逻辑长度用于首次全量复制的流量统计。忽略对象头及定长标量。
	auto BytesFor = [bCapacity](const auto& Values) -> uint64
	{
		return bCapacity ? Values.GetAllocatedSize() : SIZE_T(Values.Num()) * sizeof(*Values.GetData());
	};
	const auto& E = Pending;
	const auto& C = E.WaterCycle;
	uint64 Bytes = BytesFor(E.Activity) + BytesFor(E.ActiveSpans) + BytesFor(E.PreviousEmitters)
		+ BytesFor(E.LandChanges) + BytesFor(E.LastTintChanges) + BytesFor(E.WaterDepthCells)
		+ BytesFor(E.ElementCells) + BytesFor(E.CellHazardCosts) + BytesFor(E.GroundCover)
		+ BytesFor(E.ElementalSolver.ScratchNextElementBuffer) + BytesFor(E.WeatherSystem.StaticLight)
		+ BytesFor(E.WeatherSystem.LastTorchBounds) + BytesFor(E.HydrologySolver.ScratchWaterDeltaBuffer)
		+ BytesFor(E.HydrologySolver.LastDeltaRanges) + BytesFor(C.Config.Boundaries) + BytesFor(C.Config.InfiltrationScales)
		+ BytesFor(C.Config.Works.Items) + BytesFor(C.Config.Supply.Aquifers) + BytesFor(C.Config.Supply.Uses)
		+ BytesFor(C.Supply.StorageM3) + BytesFor(C.Supply.Uses) + BytesFor(C.Season.IceCm)
		+ BytesFor(C.SoilMm) + BytesFor(C.RetainedMm) + BytesFor(C.RemainderMm)
		+ BytesFor(C.Muddy) + BytesFor(C.Riverbed) + BytesFor(C.DepthCm) + BytesFor(C.Frozen);
	Bytes += bCapacity ? E.ExposedMud.GetAllocatedSize() : SIZE_T(FMath::DivideAndRoundUp(E.ExposedMud.Num(), 32)) * sizeof(uint32);
	if (bCapacity)
	{
		Bytes += PreviousCostBlocks.GetAllocatedSize() + E.WeatherLedgers.GetAllocatedSize();
		for (const auto& Ledger : E.WeatherLedgers) { Bytes += Ledger.Runs.GetAllocatedSize(); }
		if (E.Resting && E.Resting.IsUnique()) { Bytes += BytesFor(E.Resting->Ground) + BytesFor(E.Resting->Elements); }
	}
	return Bytes;
}

void FWSFMapWaterWork::Invalidate()
{
	Stage = EStage::Mirror;
	bAdjacent = false;
	// 作废后下次必定重新镜像。临时季节过程可随时结束，不能让一整张废弃的冰厚层常驻。
	Pending.WaterCycle.Season.IceCm.Empty();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

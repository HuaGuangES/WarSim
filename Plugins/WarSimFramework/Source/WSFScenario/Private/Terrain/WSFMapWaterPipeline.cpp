// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFMapWaterPipeline.h"
#include "Async/ParallelFor.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "WSFScenarioModule.h"

namespace
{
	TAutoConsoleVariable<int32> CVarMapWaterPipeline(TEXT("wsf.Water.Pipeline"), 1,
		TEXT("大图水文分阶段预计算。0 同步执行，1 空场景后台提前准备，到期统一发布。"));
}

FWSFMapWaterPipeline::~FWSFMapWaterPipeline()
{
	Task.Wait();
}

void FWSFMapWaterPipeline::Cancel(bool bMutableEscape)
{
	bEscaped |= bMutableEscape;
	if (bStarted) { Task.Wait(); }
	bStarted = false;
	SoilWork.Reset();
	if (Work) { Work->Invalidate(); }
	if (bEscaped || !CVarMapWaterPipeline.GetValueOnGameThread())
	{
		Work.Reset();
		Ground.Reset();
		bSharedGround = false;
	}
}

void FWSFMapWaterPipeline::Release()
{
	if (!Work) { return; }
	Cancel();
	Work.Reset();
	Ground.Reset();
	bSharedGround = false;
	UE_LOG(LogWSFScenario, Verbose, TEXT("WaterPipelineRelease buffer_bytes=0"));
}

void FWSFMapWaterPipeline::ChangeForcing()
{
	// 边界和气象只改配置与唤醒标记。相邻的两份格数组仍可增量同步。
	if (bStarted) { Cancel(); }
}

bool FWSFMapWaterPipeline::Matches(const FWSFBattleField25D& Grid) const
{
	// 已编译的地床没有外部可写引用。任务持有强引用，因此旧版本存活期间不会重用它的地址。
	if (bSharedGround) { return Ground.Get() == &Grid; }
	if (!Ground || Grid.GridWidth != Ground->GridWidth || Grid.GridHeight != Ground->GridHeight ||
		Grid.CellSize != Ground->CellSize || Grid.Origin2D != Ground->Origin2D || Grid.Cells.Num() != Ground->Cells.Num()) { return false; }
	// 对外可写的场地仍要精确核对。调用方在游戏线程独占改写权限，所有只读比较在本函数内汇合。
	constexpr int32 MaxSlices = 8;
	const int32 Count = Grid.Cells.Num();
	const int32 Slices = FMath::Clamp(Count / 131072, 1, MaxSlices);
	bool Same[MaxSlices];
	ParallelFor(TEXT("WSF.CheckGround"), Slices, 1, [&](int32 Part)
	{
		const int32 Begin = int32(int64(Part) * Count / Slices);
		const int32 End = int32(int64(Part + 1) * Count / Slices);
		Same[Part] = FMemory::Memcmp(Grid.Cells.GetData() + Begin, Ground->Cells.GetData() + Begin,
			SIZE_T(End - Begin) * sizeof(FWSFBattleCell)) == 0;
	});
	for (int32 I = 0; I < Slices; ++I) { if (!Same[I]) { return false; } }
	return true;
}

void FWSFMapWaterPipeline::AdvanceTo(const FWSFEnvironmentSimulator& Source, EStage End)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_MapWaterBatch);
	while (Work->GetStage() < End)
	{
		const int32 Phase = int32(Work->GetStage());
		const double Start = FPlatformTime::Seconds();
		Work->Advance(Source, *Ground, Climate);
		Milliseconds[Phase] = (FPlatformTime::Seconds() - Start) * 1000.;
		if (SoilWork && Work->GetStage() == EStage::Ready)
		{
			const double Begin = FPlatformTime::Seconds();
			SoilWork->Prepare(Work->GetPendingEnvironment());
			SoilMs = (FPlatformTime::Seconds() - Begin) * 1000.;
		}
	}
}

void FWSFMapWaterPipeline::Prime(FWSFEnvironmentSimulator& Source, const FWSFBattleField25D& Grid,
	const FWSFBattleEnvironmentState& InClimate, double Elapsed, const FGroundVersion& Version,
	UWSFTerrainSurfaceComponent* Surface)
{
	if (bEscaped || !CVarMapWaterPipeline.GetValueOnGameThread() || Grid.GetNumCells() < 65536)
	{
		Release();
		return;
	}
	const double Start = FPlatformTime::Seconds();
	if (!bStarted)
	{
		if (!FWSFMapWaterWork::Supports(Source)) { return; }
		if (!Work) { Work = MakeUnique<FWSFMapWaterWork>(); }
		const bool bFrozen = Version.Get() == &Grid;
		if (bFrozen) { Ground = Version; }
		else if (!Ground || bSharedGround || Ground->GridWidth != Grid.GridWidth || Ground->GridHeight != Grid.GridHeight)
		{
			// 裸场地的水文仅读主地表编号和地高，不重复持有战局专用的配方索引与混合表。
			auto Copy = MakeShared<FWSFBattleField25D, ESPMode::ThreadSafe>();
			Copy->GridWidth = Grid.GridWidth;
			Copy->GridHeight = Grid.GridHeight;
			Copy->Origin2D = Grid.Origin2D;
			Copy->CellSize = Grid.CellSize;
			Copy->Cells = Grid.Cells;
			Ground = MoveTemp(Copy);
		}
		bSharedGround = bFrozen;
		Work->AcquireScratch(Source);
		SoilMs = 0.;
		Climate = InClimate;
		bStarted = true;
		Batches = 0;
		ScheduleMs = 0.;
	}
	if (!Task.IsCompleted()) { return; }
	// 按已经流逝的游戏秒调度。低帧率时同一批追上缺少的阶段；高帧率不为每个渲染帧创建任务。
	// 最后一批在 0.12 秒左右开始，留出 80 毫秒吸收长帧、系统负载和任务调度抖动。
	const EStage End = Elapsed >= .12 ? EStage::Ready : Elapsed >= .08 ? EStage::Costs
		: Elapsed >= .04 ? EStage::Surface : EStage::Weather;
	if (Work->GetStage() >= End) { return; }
	// 控制器可能先于地形呈现上一帧。从下次已完成批次的边界补入湿色快照，避免借用旧端点或与后台读写交叠。
	if (!SoilWork && Surface) { SoilWork = Surface->BeginSoilPreparation(); }
	++Batches;
	Task = UE::Tasks::Launch(UE_SOURCE_LOCATION, [this, &Source, End]() { AdvanceTo(Source, End); });
	ScheduleMs += (FPlatformTime::Seconds() - Start) * 1000.;
}

bool FWSFMapWaterPipeline::Commit(FWSFEnvironmentSimulator& Published, const FWSFBattleField25D& Grid,
	float Wetness, FWSFEnvironmentStepResult& Changes)
{
	if (!bStarted) { return false; }
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_MapWaterCommit);
	const double Start = FPlatformTime::Seconds();
	if (!Matches(Grid))
	{
		Cancel();
		Ground.Reset();
		return false;
	}
	const double Checked = FPlatformTime::Seconds();
	if (Wetness != Climate.AmbientWetness || !CVarMapWaterPipeline.GetValueOnGameThread())
	{
		Cancel();
		return false;
	}
	const bool bLate = !Task.IsCompleted() || Work->GetStage() != EStage::Ready;
	Task.Wait();
	if (bLate) { AdvanceTo(Published, EStage::Ready); }
	Changes = Work->Publish(Published);
	bStarted = false;
	const uint64 SoilBytes = SoilWork ? SoilWork->GetBufferBytes() : 0;
	if (SoilWork)
	{
		SoilWork->Accept();
		SoilWork.Reset();
	}
	const uint64 PrivateBed = bSharedGround ? 0 : Ground->Cells.GetAllocatedSize();
	UE_LOG(LogWSFScenario, Verbose,
		TEXT("WaterPipeline mirror_ms=%.4f weather_ms=%.4f surface_ms=%.4f costs_ms=%.4f schedule_ms=%.4f commit_ms=%.4f batches=%d late=%d copy_bytes=%llu buffer_bytes=%llu ground_bytes=%llu shared_ground=%d ledger_bytes=%llu solver_bytes=%llu check_ms=%.4f soil_prepare_ms=%.4f soil_prepare_bytes=%llu"),
		Milliseconds[0], Milliseconds[1], Milliseconds[2], Milliseconds[3], ScheduleMs,
		(FPlatformTime::Seconds() - Start) * 1000., Batches, bLate, Work->GetMirroredBytes(),
		Work->GetBufferBytes() + PrivateBed, PrivateBed, bSharedGround, Work->GetLedgerBytes(), Work->GetSolverBytes(),
		(Checked - Start) * 1000., SoilMs, SoilBytes);
	return true;
}

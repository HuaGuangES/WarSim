// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFHydrologySolver.h"

#include "Algo/BinarySearch.h"
#include "Async/ParallelFor.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"
#include "Hydrology/WSFWaterWorks.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "WSFEnvironmentRows.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFHydrologySolver)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFHydrologyInternal
{
	/** 每带独占半开行区间，子步之间只累计变化标记。 */
	struct FFloodBand
	{
		int32 First, End;
		bool bVisual = false;
		bool bTopology = false;
	};
	constexpr int32 MaxBands = 32;

	/** 一个已校验的设施格边展开为两个方向。活动行、跨带重复读取和四邻域的原始累加顺序均保持不变。 */
	struct FEdge
	{
		int32 Source, Target;
		const FWSFWaterWork* Work;
		float CapacityCm;
	};

	static void BuildEdges(const FWSFWaterWorks& Works, const FWSFBattleField25D& Field,
		double Seconds, int32 SubSteps, TArray<FEdge>& Out)
	{
		int32 Count = 0;
		for (const auto& Work : Works.Items)
		{
			if (!Work.bBreached) { Count += (Work.Last.X - Work.First.X) + (Work.Last.Y - Work.First.Y) + 1; }
		}
		Out.Reserve(2 * Count);
		// 先把本步立方米换算成每个子步可转移的水深。闸门并联均分总流量，沟渠串联各截面共用额定值。
		const double DepthFactor = 1.e6 * Seconds / (double(Field.CellSize) * Field.CellSize * SubSteps);
		for (const auto& Work : Works.Items)
		{
			if (Work.bBreached) { continue; }
			const int32 Width = (Work.Last.X - Work.First.X) + (Work.Last.Y - Work.First.Y) + 1;
			const int32 Sections = Work.Kind == EWSFWaterWorkKind::Gate ? Width : 1;
			const double MaxDepth = Work.CapacityM3PerSecond > 0.f
				? FMath::Min(double(MAX_flt), Work.CapacityM3PerSecond * DepthFactor / Sections) : double(MAX_flt);
			float Capacity = float(MaxDepth);
			if (Capacity > MaxDepth) { Capacity = FMath::AsFloat(FMath::AsUInt(Capacity) - 1u); }
			for (int32 Y = Work.First.Y; Y <= Work.Last.Y; ++Y)
			{
				for (int32 X = Work.First.X; X <= Work.Last.X; ++X)
				{
					const int32 A = Field.GetCellIndex(X, Y);
					const int32 B = Field.GetCellIndex(X + Work.Direction.X, Y + Work.Direction.Y);
					Out.Add(FEdge{ A, B, &Work, Capacity });
					Out.Add(FEdge{ B, A, &Work, Capacity });
				}
			}
		}
		Out.Sort([](const FEdge& A, const FEdge& B) { return A.Source < B.Source; });
	}

	struct FFlowLimit
	{
		float MaxDepth;
		float OverflowHead;
		float RatedDepth;
	};

	static float Pressure(const FEdge& Edge, const FWSFBattleCell* Cells, float SourceDepth,
		float SurfaceDiff, float Rate, FFlowLimit& Limit)
	{
		const auto& Work = *Edge.Work;
		if (Work.Kind == EWSFWaterWorkKind::Drain)
		{
			// 同一水位差下，沟内沿程导水权重为裸地的两倍。单出口的最大系数仍小于均衡所需的一半水头。
			// 下游水位反超时也允许倒灌，不能无压抬水或凭空排出系统。
			Limit.MaxDepth = Limit.RatedDepth = Edge.CapacityCm;
			return 2.f * SurfaceDiff;
		}
		// 先扣掉两侧地床的高差，避免高程原点影响漫顶计算。下游已淹过堰顶时只看实际水位差。
		const float Rise = FMath::Max(0.f, Cells[Edge.Target].BaseHeight - Cells[Edge.Source].BaseHeight);
		const float Over = FMath::Clamp(SourceDepth - Rise - Work.CrestHeightCm, 0.f, SurfaceDiff);
		if (Work.Kind != EWSFWaterWorkKind::Gate || Work.Opening == 0.f) { return Over; }
		// 堰顶以上自然漫溢，剩余水头走闸门。陡降地形可能先触及源格库存上限，故出流上限也必须按开度缩放。
		Limit.MaxDepth = Rate * Over + Work.Opening * FMath::Min(Rate * (SourceDepth - Over), Edge.CapacityCm);
		if (Work.CapacityM3PerSecond > 0.f)
		{
			// 额定能力只限制闸口新增流量。漫顶水头不能直接乘系数当作自然溢流量，还需考虑四邻域分流。
			Limit.RatedDepth = Work.Opening * Edge.CapacityCm;
			if (Over > KINDA_SMALL_NUMBER) { Limit.OverflowHead = Over; }
			else { Limit.MaxDepth = FMath::Min(Limit.MaxDepth, Limit.RatedDepth); }
		}
		return Work.Opening == 1.f ? SurfaceDiff : Over + Work.Opening * (SurfaceDiff - Over);
	}

	/** 保留其他出口的水头，按本子步的同一累加顺序求此闸关闭时的实际漫顶量。 */
	static float ClosedGateFlow(const float* Heads, int32 Count, int32 Slot, float Over, float SourceDepth, float Rate)
	{
		float Total = 0.f;
		for (int32 I = 0; I < Count; ++I) { Total += I == Slot ? Over : Heads[I]; }
		const float Outflow = FMath::Min(SourceDepth, Total / float(Count + 1)) * Rate;
		return Outflow * (Over * (1.f / Total));
	}

	/** 限流量可能小于深水格的单精度刻度。只能交付源格实际可扣的量，不能让浅水格逐步凭空涨水。 */
	static float MeteredFlow(float Source, float Target, float Request)
	{
		// 以水深差而非预期流量记账。若就近取整会多扣，保留更高的水位，转移量向下取整。
		auto Debit = [Source](float Amount)
		{
			float Remaining = Source - Amount;
			if (Source - Remaining > Amount) { Remaining = FMath::AsFloat(FMath::AsUInt(Remaining) + 1u); }
			return Source - Remaining;
		};
		const float Actual = Debit(Request);
		if (Actual <= 0.f || Target == 0.f) { return Actual; }
		// 反坡深水接收格也可能无法表达微小增量。先取可接收的下界，再核实源格的扣量。
		float NewDepth = Target + Actual;
		if (NewDepth - Target > Actual) { NewDepth = FMath::AsFloat(FMath::AsUInt(NewDepth) - 1u); }
		return Debit(FMath::Min(Actual, NewDepth - Target));
	}

	FORCEINLINE bool IsCellLiquidFlowPassable(
		int32 CellIndex,
		TConstArrayView<FWSFCellElementState> ElementCells)
	{
		if (CellIndex >= 0 && CellIndex < ElementCells.Num() && ElementCells[CellIndex].BlocksLiquidFlow())
		{
			return false;
		}
		return true;
	}
}

void FWSFHydrologySolver::ReserveBuffers(int32 NumCells)
{
	if (NumCells > 0)
	{
		ScratchWaterDeltaBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
}

template<bool bHasWorks = false>
static void StepWaterFloodInternal(
	const FWSFEnvironmentRows& Rows,
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TConstArrayView<FWSFCellElementState> ElementCells,
	TArray<float>& ScratchWaterDeltaBuffer,
	float FlowRate, float DeepWaterThreshold, bool& bVisualChanged, bool& bTopologyChanged, bool bDeltaCleared = false,
	TArrayView<WSFHydrologyInternal::FFloodBand> Bands = {},
	TConstArrayView<WSFHydrologyInternal::FEdge> Edges = {})
{
	if (!Field.IsValidGrid() || WaterDepthCells.Num() < Field.GetNumCells())
	{
		return;
	}

	// 传播一次只能跨一个正交格，协调器已按子步上限扩边，所有流入和流出都落在同一范围内。
	ScratchWaterDeltaBuffer.SetNumUninitialized(Field.GetNumCells(), EAllowShrinking::No);
	if (!bDeltaCleared) { Rows.Clear(ScratchWaterDeltaBuffer); }

	const float ClampedFlowRate = FMath::Clamp(FlowRate, 0.0f, 0.4f);
	if (ClampedFlowRate <= KINDA_SMALL_NUMBER)
	{
		return;
	}

	static constexpr int32 OffsetX[4] = { 1, -1, 0, 0 };
	static constexpr int32 OffsetY[4] = { 0, 0, 1, -1 };

	float* RESTRICT DeltaData = ScratchWaterDeltaBuffer.GetData();
	const FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();
	float* RESTRICT WaterData = WaterDepthCells.GetData();

	// 以目标行为所有权边界，源格仍严格先 Y 再 X。相邻带各自读取接缝外的一行源格，
	// 先算足四方向分流比例，再保留落入本带的项。这样本格扣水仍位于原来的两组流入之间，
	// 不需要原子浮点加法或每格四份通量。所有任务读同一子步的水深，完成后才允许提交。
	auto Accumulate = [&](const WSFHydrologyInternal::FFloodBand& Band)
	{
		const int32 ReadFirst = FMath::Max(Rows.First, Band.First - 1);
		const int32 ReadEnd = Band.End + int32(Band.End < Rows.End);
		const int32 WriteFirst = Band.First * Field.GridWidth;
		const int32 WriteEnd = Band.End * Field.GridWidth;
		// 普通连续区间走原有四邻域循环。只有直接接触设施的一格才需要查边、限流和累计实扣量。
		// 不能把设施格另排一轮处理，否则同一目标格上的浮点加减会改变顺序。
		auto AccumulateRange = [&]<bool bAtWork = false>(int32 Y, int32 RowOffset, int32 Begin, int32 End,
			TConstArrayView<WSFHydrologyInternal::FEdge> LocalEdges = {})
		{
			for (int32 X = Begin; X < End; ++X)
			{
				const int32 SourceIndex = RowOffset + X;
				const float SourceDepth = WaterData[SourceIndex];
				if (SourceDepth <= KINDA_SMALL_NUMBER
					|| !WSFHydrologyInternal::IsCellLiquidFlowPassable(SourceIndex, ElementCells))
				{
					continue;
				}

				const float SourceSurface = CellData[SourceIndex].BaseHeight + SourceDepth;
				int32 LowerNeighborIndices[4];
				float LowerSurfaceDiffs[4];
				[[maybe_unused]] WSFHydrologyInternal::FFlowLimit Limits[4];
				int32 LowerCount = 0;
				float TotalSurfaceDiff = 0.0f;

				for (int32 Dir = 0; Dir < 4; ++Dir)
				{
					const int32 NX = X + OffsetX[Dir];
					const int32 NY = Y + OffsetY[Dir];
					if (NX < 0 || NX >= Field.GridWidth || NY < 0 || NY >= Field.GridHeight)
					{
						continue;
					}

					const int32 NeighborIndex = NY * Field.GridWidth + NX;
					if (!WSFHydrologyInternal::IsCellLiquidFlowPassable(NeighborIndex, ElementCells))
					{
						continue;
					}

					const float NeighborSurface = CellData[NeighborIndex].BaseHeight + WaterData[NeighborIndex];
					float SurfaceDiff = SourceSurface - NeighborSurface;
					if constexpr (bAtWork)
					{
						if (SurfaceDiff <= KINDA_SMALL_NUMBER) { continue; }
						Limits[LowerCount] = { MAX_flt, 0.f, MAX_flt };
						for (const auto& Edge : LocalEdges)
						{
							if (Edge.Target != NeighborIndex) { continue; }
							SurfaceDiff = WSFHydrologyInternal::Pressure(Edge, CellData, SourceDepth,
								SurfaceDiff, ClampedFlowRate, Limits[LowerCount]);
							break;
						}
					}
					if (SurfaceDiff > KINDA_SMALL_NUMBER)
					{
						LowerNeighborIndices[LowerCount] = NeighborIndex;
						LowerSurfaceDiffs[LowerCount] = SurfaceDiff;
						TotalSurfaceDiff += SurfaceDiff;
						++LowerCount;
					}
				}

				if (LowerCount == 0 || TotalSurfaceDiff <= KINDA_SMALL_NUMBER)
				{
					continue;
				}

				const float EquilibriumCap = TotalSurfaceDiff / static_cast<float>(LowerCount + 1);
				const float TotalOutflow = FMath::Min(SourceDepth, EquilibriumCap) * ClampedFlowRate;
				const float InvTotalDiff = 1.0f / TotalSurfaceDiff;

				const bool bWriteSource = SourceIndex >= WriteFirst && SourceIndex < WriteEnd;
				if constexpr (!bAtWork)
				{
					if (bWriteSource) { DeltaData[SourceIndex] -= TotalOutflow; }
				}
				[[maybe_unused]] float ActualOutflow = 0.f;
				[[maybe_unused]] bool bLimited = false;
				for (int32 NeighborSlot = 0; NeighborSlot < LowerCount; ++NeighborSlot)
				{
					const int32 Target = LowerNeighborIndices[NeighborSlot];
					float NeighborShare = TotalOutflow * (LowerSurfaceDiffs[NeighborSlot] * InvTotalDiff);
					if constexpr (bAtWork)
					{
						const auto& Limit = Limits[NeighborSlot];
						float MaxDepth = Limit.MaxDepth;
						if (Limit.OverflowHead > 0.f)
						{
							const float Natural = WSFHydrologyInternal::ClosedGateFlow(LowerSurfaceDiffs, LowerCount,
								NeighborSlot, Limit.OverflowHead, SourceDepth, ClampedFlowRate);
							MaxDepth = FMath::Min(MaxDepth, Natural + Limit.RatedDepth);
						}
						const float Request = FMath::Min(NeighborShare, MaxDepth);
						const float Actual = Limit.RatedDepth < MAX_flt
							? WSFHydrologyInternal::MeteredFlow(SourceDepth, WaterData[Target], Request) : Request;
						bLimited |= Actual < NeighborShare;
						NeighborShare = Actual;
						ActualOutflow += NeighborShare;
					}
					if (Target >= WriteFirst && Target < WriteEnd) { DeltaData[Target] += NeighborShare; }
				}
				// 所有目标都与源格不同，扣水相对其他源格的次序不变。限流余量留在源格，下个子步再参与均衡。
				if constexpr (bAtWork)
				{
					if (bWriteSource) { DeltaData[SourceIndex] -= bLimited ? ActualOutflow : TotalOutflow; }
				}
			}
		};

		// 每带含接缝外的一行，只定位一次有序边表。活动范围可能只覆盖行中间一段，
		// 所以要跳过上一行的右端和本行的左端；同一源格的多条边始终一起传入。
		[[maybe_unused]] int32 Cursor = 0;
		if constexpr (bHasWorks)
		{
			Cursor = Algo::LowerBoundBy(Edges, ReadFirst * Field.GridWidth, &WSFHydrologyInternal::FEdge::Source);
		}
		for (int32 Y = ReadFirst; Y < ReadEnd; ++Y)
		{
			const int32 RowOffset = Y * Field.GridWidth;
			const FIntPoint Span = Rows.Range(Y);
			int32 Begin = Span.X;
			if constexpr (bHasWorks)
			{
				while (Cursor < Edges.Num() && Edges[Cursor].Source < RowOffset + Begin) { ++Cursor; }
				while (Cursor < Edges.Num() && Edges[Cursor].Source < RowOffset + Span.Y)
				{
					const int32 First = Cursor;
					const int32 Source = Edges[Cursor++].Source;
					while (Cursor < Edges.Num() && Edges[Cursor].Source == Source) { ++Cursor; }
					const int32 X = Source - RowOffset;
					if (Begin < X) { AccumulateRange(Y, RowOffset, Begin, X); }
					AccumulateRange.template operator()<true>(Y, RowOffset, X, X + 1, Edges.Slice(First, Cursor - First));
					Begin = X + 1;
				}
			}
			if (Begin < Span.Y) { AccumulateRange(Y, RowOffset, Begin, Span.Y); }
		}
	};

	auto Commit = [&](WSFHydrologyInternal::FFloodBand& Band)
	{
		bool bVisual = false, bTopology = false;
		for (int32 Y = Band.First; Y < Band.End; ++Y)
		{
			const FIntPoint Span = Rows.Range(Y);
			const int32 RowOffset = Y * Field.GridWidth;
			for (int32 Index = RowOffset + Span.X; Index < RowOffset + Span.Y; ++Index)
			{
				const float Delta = DeltaData[Index];
				if (Delta == 0.0f) { continue; }
				const float Before = WaterData[Index];
				const float After = FMath::Max(0.0f, Before + Delta);
				WaterData[Index] = After;

				// 只有可流动的格子会产生差分。提交时直接比较禁行状态，避免由差值反推旧水深的舍入误差。
				const bool bWasDeep = Before > KINDA_SMALL_NUMBER && Before >= DeepWaterThreshold;
				const bool bIsDeep = After > KINDA_SMALL_NUMBER && After >= DeepWaterThreshold;
				const float AbsDelta = FMath::Abs(Delta);
				bVisual |= AbsDelta > 0.02f;
				bTopology |= bWasDeep != bIsDeep || AbsDelta > 1.0f;
			}
		}
		Band.bVisual |= bVisual;
		Band.bTopology |= bTopology;
	};

	if (Bands.IsEmpty())
	{
		WSFHydrologyInternal::FFloodBand Whole{ Rows.First, Rows.End };
		Accumulate(Whole);
		Commit(Whole);
		bVisualChanged |= Whole.bVisual;
		bTopologyChanged |= Whole.bTopology;
		return;
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_FloodFlux);
		ParallelFor(TEXT("WSF.FloodFlux"), Bands.Num(), 1, [&](int32 I) { Accumulate(Bands[I]); });
	}
	{
		TRACE_CPUPROFILER_EVENT_SCOPE(WSF_FloodCommit);
		ParallelFor(TEXT("WSF.FloodCommit"), Bands.Num(), 1, [&](int32 I) { Commit(Bands[I]); });
	}
}

void FWSFHydrologySolver::StepWaterFloodAutomata(
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TConstArrayView<FWSFCellElementState> ElementCells,
	TArray<float>& ScratchWaterDeltaBuffer,
	float FlowRate)
{
	bool bVisualChanged = false;
	bool bTopologyChanged = false;
	StepWaterFloodInternal(FWSFEnvironmentRows(Field), Field, WaterDepthCells, ElementCells, ScratchWaterDeltaBuffer,
		FlowRate, 120.0f, bVisualChanged, bTopologyChanged);
}

void FWSFHydrologySolver::StepHydrology(
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	const FWSFHydrologyStepConfig& Config,
	bool& bOutVisualChanged,
	bool& bOutTopologyChanged,
	float DeepWaterThreshold)
{
	StepActiveRows(FWSFEnvironmentRows(Field), Field, WaterDepthCells, ElementCells, EnvState, Config,
		bOutVisualChanged, bOutTopologyChanged, DeepWaterThreshold);
}

void FWSFHydrologySolver::StepActiveRows(
	const FWSFEnvironmentRows& Rows,
	const FWSFBattleField25D& Field,
	TArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	const FWSFHydrologyStepConfig& Config,
	bool& bOutVisualChanged,
	bool& bOutTopologyChanged,
	float DeepWaterThreshold, bool bAllowParallel, FWSFWaterWorkStats* Stats,
	const FWSFWaterWorks* Works, double Seconds, bool bSkipIce)
{
	bOutVisualChanged = false;
	bOutTopologyChanged = false;

	if (!Field.IsValidGrid() || WaterDepthCells.Num() < Field.GetNumCells())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	// 编辑器的 ClampMax 不约束运行时赋值。异常配置也不能在一刻内无限重复全图扩散。
	const int32 SubSteps = FMath::Clamp(Config.FloodSubSteps, 0, 16);
	const TConstArrayView<FWSFCellElementState> ConstElemView(ElementCells.GetData(), ElementCells.Num());

	// 公开差分只保留最后一次子步。首次局部更新先擦掉上次的写入区，湿区移动或干涸时也不留旧值。
	// 零子步按原约定保留旧差分。独立调用全图入口已在每个子步清缓冲，不重复清理。
	if (SubSteps > 0)
	{
		if (!Rows.IsFull())
		{
			ScratchWaterDeltaBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
			for (const FIntPoint& Previous : LastDeltaRanges)
			{
				const int32 End = FMath::Min(Previous.Y, NumCells);
				if (Previous.X < End)
				{
					FMemory::Memzero(ScratchWaterDeltaBuffer.GetData() + Previous.X, SIZE_T(End - Previous.X) * sizeof(float));
				}
			}
		}
		LastDeltaRanges.Reset();
		if (Rows.IsFull())
		{
			LastDeltaRanges.Emplace(0, NumCells);
		}
		else
		{
			for (int32 Y = Rows.First; Y < Rows.End; ++Y)
			{
				const FIntPoint Span = Rows.Range(Y);
				if (Span.X < Span.Y) { LastDeltaRanges.Emplace(Y * Rows.Width + Span.X, Y * Rows.Width + Span.Y); }
			}
		}
	}
	if (Rows.IsEmpty()) { return; }

	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterFlood);
	// 活动行可能只含一条细河。按实际覆盖格数限制任务数量，避免按整幅地图规模调度。
	TArray<WSFHydrologyInternal::FFloodBand, TInlineAllocator<WSFHydrologyInternal::MaxBands>> Bands;
	if (SubSteps > 0 && (bAllowParallel || Stats))
	{
		int32 Cells = 0;
		for (const FIntPoint& Range : LastDeltaRanges) { Cells += Range.Y - Range.X; }
		const int32 RowCount = Rows.End - Rows.First;
		const int32 BandCount = bAllowParallel
			? FMath::Min3(WSFHydrologyInternal::MaxBands, RowCount / 6, Cells / 4096) : 0;
		if (BandCount > 1)
		{
			int32 Begin = Rows.First;
			for (int32 I = 1; I <= BandCount; ++I)
			{
				const int32 End = Rows.First + int32(int64(I) * RowCount / BandCount);
				Bands.Add(WSFHydrologyInternal::FFloodBand{ Begin, End });
				Begin = End;
			}
		}
		if (Stats)
		{
			Stats->FloodCells = Cells;
			Stats->FloodBands = FMath::Max(1, Bands.Num());
			Stats->FloodSubSteps = SubSteps;
		}
	}
	TArray<WSFHydrologyInternal::FEdge> Edges;
	if (Works && !Works->IsEmpty() && SubSteps > 0)
	{
		WSFHydrologyInternal::BuildEdges(*Works, Field, Seconds, SubSteps, Edges);
		if (Stats) { Stats->FacilityBytes = Edges.GetAllocatedSize(); }
	}
	for (int32 SubStep = 0; SubStep < SubSteps; ++SubStep)
	{
		// 局部解的首个子步已擦净旧写区，新增长度也已补零，无需再清一次本次范围。
		const bool bCleared = SubStep == 0 && !Rows.IsFull();
		if (Edges.IsEmpty())
		{
			StepWaterFloodInternal(Rows, Field, WaterDepthCells, ConstElemView, ScratchWaterDeltaBuffer,
				Config.JacobiFlowRate, DeepWaterThreshold, bOutVisualChanged, bOutTopologyChanged, bCleared, Bands);
		}
		else
		{
			StepWaterFloodInternal<true>(Rows, Field, WaterDepthCells, ConstElemView, ScratchWaterDeltaBuffer,
				Config.JacobiFlowRate, DeepWaterThreshold, bOutVisualChanged, bOutTopologyChanged, bCleared, Bands, Edges);
		}
	}
	for (const auto& Band : Bands)
	{
		bOutVisualChanged |= Band.bVisual;
		bOutTopologyChanged |= Band.bTopology;
	}

	if (bSkipIce || ElementCells.Num() < NumCells)
	{
		return;
	}

	const bool bFreezingCold = (EnvState.AmbientColdness >= Config.FreezingColdThreshold);
	// 回暖时无火源的水库也必须解冻，否则决堤只能拆掉坝体，冰封水体依然无法外流。
	// 保留冻结与解冻之间的温差，避免临界温度附近反复切换通行状态。
	const bool bWarmAmbient = !bFreezingCold && EnvState.AmbientColdness < 0.15f;

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	for (int32 CellY = Rows.First; CellY < Rows.End; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		const FIntPoint Span = Rows.Range(CellY);
		for (int32 CellX = Span.X; CellX < Span.Y; ++CellX)
		{
			const int32 CellIdx = RowOffset + CellX;
			const float Depth = WaterDepthCells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];

			const bool bCellHasActiveHeat = Elem.HasActiveElement() && (Elem.bEmitsLight != 0);

			if (bFreezingCold
				&& !Elem.bFrozenSurface
				&& FWSFHydrologyStepConfig::CanFreezeDepth(Depth, Config.MaxFreezableDepth)
				&& !bCellHasActiveHeat)
			{
				Elem.bFrozenSurface = 1;
				if (Stats) { Stats->bIceChanged = true; }
				bOutVisualChanged = true;
				bOutTopologyChanged = true;
			}
			else if (Elem.bFrozenSurface)
			{
				bool bShouldMelt = bWarmAmbient || bCellHasActiveHeat || Depth <= KINDA_SMALL_NUMBER;

				// 温度介于两个阈值之间时，仍可借邻格火光局部化冰。
				if (!bShouldMelt && !bFreezingCold)
				{
					for (int32 DirIdx = 0; DirIdx < 8; ++DirIdx)
					{
						const int32 NX = CellX + NeighborDX[DirIdx];
						const int32 NY = CellY + NeighborDY[DirIdx];
						if (!Field.IsValidCell(NX, NY))
						{
							continue;
						}

						const int32 NeighborIdx = NY * Field.GridWidth + NX;
						if (ElementCells[NeighborIdx].IsLuminous())
						{
							bShouldMelt = true;
							break;
						}
					}
				}

				if (bShouldMelt)
				{
					Elem.bFrozenSurface = 0;
					if (Stats) { Stats->bIceChanged = true; }
					bOutVisualChanged = true;
					bOutTopologyChanged = true;
				}
			}
		}
	}
}

bool FWSFHydrologySolver::ShatterFrozenIceCircle(
	const FWSFBattleField25D& Field,
	TConstArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	FVector2f Center2D,
	float Radius,
	float MinWaterDepth,
	TArray<FIntPoint>& OutShatteredCells)
{
	OutShatteredCells.Reset();

	if (!Field.IsValidGrid() || WaterDepthCells.Num() < Field.GetNumCells() || ElementCells.Num() < Field.GetNumCells() || Radius <= 0.0f)
	{
		return false;
	}

	const FIntPoint MinCell = Field.WorldToCell(Center2D - FVector2f(Radius, Radius));
	const FIntPoint MaxCell = Field.WorldToCell(Center2D + FVector2f(Radius, Radius));

	if (MaxCell.X < 0 || MaxCell.Y < 0 || MinCell.X >= Field.GridWidth || MinCell.Y >= Field.GridHeight)
	{
		return false;
	}

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const float RadiusSq = Radius * Radius;
	bool bShattered = false;
	const float EffectiveMinDepth = FMath::Max(KINDA_SMALL_NUMBER, MinWaterDepth);

	for (int32 CellY = ClampedMinY; CellY <= ClampedMaxY; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		for (int32 CellX = ClampedMinX; CellX <= ClampedMaxX; ++CellX)
		{
			if (FVector2f::DistSquared(Field.CellToWorldCenter(CellX, CellY), Center2D) > RadiusSq)
			{
				continue;
			}

			const int32 CellIdx = RowOffset + CellX;
			FWSFCellElementState& Elem = ElementCells[CellIdx];
			if (Elem.bFrozenSurface)
			{
				Elem.bFrozenSurface = 0;
				bShattered = true;
				if (WaterDepthCells[CellIdx] >= EffectiveMinDepth)
				{
					OutShatteredCells.Emplace(CellX, CellY);
				}
			}
		}
	}

	return bShattered;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include "Async/ParallelFor.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFEnvironmentSimulator::WriteCycleDepth(int32 Index, float Value, FWSFEnvironmentStepResult& Result)
{
	const float Old = WaterDepthCells[Index];
	if (Old == Value) { return false; }
	const float Difference = FMath::Abs(Value - Old);
	Result.bVisualChanged = true;
	Result.bTopologyChanged |= Difference > 1.f || (Old >= DefaultDeepWaterThreshold) != (Value >= DefaultDeepWaterThreshold);
	WaterDepthCells[Index] = Value;
	if (WaterCycle.Config.Season.IsEnabled())
	{
		WaterCycle.Season.SyncIceCell(WaterCycle.Config.Season, Index, Value, ElementCells[Index].bFrozenSurface);
	}
	Activity[Index / ActivityBlockSize] |= WaterOrIce;
	return true;
}

void FWSFEnvironmentSimulator::ApplyBoundaries(const FWSFBattleField25D& Field, double Seconds,
	bool bOutlets, FWSFEnvironmentStepResult& Result)
{
	const double M3PerCm = double(Field.CellSize) * Field.CellSize / 1.e6;
	for (const FWSFWaterBoundary& Port : WaterCycle.Config.Boundaries)
	{
		if (Port.bOutlet != bOutlets || Port.FlowM3PerSecond <= 0.f) { continue; }
		const double Request = double(Port.FlowM3PerSecond) * Seconds / M3PerCm;
		// 无水位限制的进口等分。其余按各格尚可补入或排出的水深分摊，不在坝墙和冰面重复补偿。
		auto Capacity = [&](int32 I) -> double
		{
			if (ElementCells[I].BlocksLiquidFlow()) { return 0.0; }
			const double Limit = Port.bLimitLevel
				? FMath::Max(0.0, double(Port.WaterLevelCm) - Field.Cells[I].BaseHeight) : 0.0;
			if (bOutlets) { return FMath::Max(0.0, double(WaterDepthCells[I]) - Limit); }
			return Port.bLimitLevel ? FMath::Max(0.0, Limit - WaterDepthCells[I]) : Request;
		};
		double Room = 0.0;
		for (int32 Y = Port.First.Y; Y <= Port.Last.Y; ++Y)
		{
			for (int32 X = Port.First.X; X <= Port.Last.X; ++X) { Room += Capacity(Field.GetCellIndex(X, Y)); }
		}
		if (Room <= 0.0) { continue; }
		const double Fraction = FMath::Min(1.0, Request / Room);
		double Actual = 0.0;
		for (int32 Y = Port.First.Y; Y <= Port.Last.Y; ++Y)
		{
			for (int32 X = Port.First.X; X <= Port.Last.X; ++X)
			{
				const int32 I = Field.GetCellIndex(X, Y);
				const double Before = WaterDepthCells[I];
				const double Quantity = Fraction * Capacity(I);
				if (Quantity == 0.0) { continue; }
				const float After = float(bOutlets ? Before - Quantity : Before + Quantity);
				if (WriteCycleDepth(I, After, Result)) { WakeWaterCycle(); }
				Actual += double(After) - Before;
				if (!WaterCycle.Riverbed[I] && After > 0.f) { Activity[I / ActivityBlockSize] |= LandTransfer; }
			}
		}
		if (bOutlets) { WaterCycle.Budget.OutflowM3 -= Actual * M3PerCm; }
		else { WaterCycle.Budget.InflowM3 += Actual * M3PerCm; }
		WaterCycle.Budget.SurfaceM3 += Actual * M3PerCm;
	}
}

void FWSFEnvironmentSimulator::ApplyWaterWeather(const FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& EnvState, double Seconds, bool bStrategic, FWSFEnvironmentStepResult& Result)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterWeather);
	// 零时长也会发布一个完整步骤，不得沿用上一刻的副本同步范围。
	LandChanges.Init(0, Activity.Num());
	const auto& C = WaterCycle.Config;
	const auto& W = C.Weather;
	const double Hours = Seconds * (bStrategic ? 1.0 : W.TimeScale) / 3600.0;
	const double SnowRate = W.SnowMmPerHour * (W.bUseBattleWeather ? FMath::Clamp(EnvState.AmbientWetness, 0.f, 1.f) : 1.f);
	const double PreviousSnow = WaterCycle.Season.SnowMm;
	const double Melt = WaterCycle.Season.Advance(C.Season, Hours, W.TemperatureC, SnowRate);
	Result.bVisualChanged |= WaterCycle.Season.SnowMm != PreviousSnow;
	TArray<double, TInlineAllocator<8>> DrainByZone;
	DrainByZone.SetNumZeroed(C.Supply.Aquifers.Num());
	if (Hours <= 0.0)
	{
		if (!C.Supply.IsEmpty()) { ApplyWaterSupply(Field, Seconds, 0.0, DrainByZone, Result, 0.0); }
		return;
	}
	double Rain = Hours * W.RainMmPerHour;
	double Demand = Hours * W.EvaporationMmPerHour;
	if (W.bUseBattleWeather)
	{
		// 环境湿润度表示当前雨势，不能直接当成空气相对湿度。夜间保留少量蒸散需求。
		const double Wet = FMath::Clamp(EnvState.AmbientWetness, 0.f, 1.f);
		const double Cold = FMath::Clamp(EnvState.AmbientColdness, 0.f, 1.f);
		const double Wind = FMath::Clamp(EnvState.WindStrength, 0.f, 1.f);
		Rain *= Wet;
		Demand *= (EnvState.IsNightBattle() ? 0.2 : 1.0) * (1.0 + 0.5 * Wind) * (1.0 - 0.8 * Wet) * (1.0 - 0.9 * Cold);
	}
	// 融雪和降雨共用入渗、截留与产流通道。只把外部降雨列为新来水。
	const double LiquidRain = Rain;
	Rain += Melt;
	const bool bGlobal = Rain > 0.0 || Demand > 0.0;
	WaterWorkStats.bGlobalExchange = bGlobal;

	const double Infiltration = Hours * C.InfiltrationMmPerHour;
	const double DrainLimit = Hours * C.DrainageMmPerHour;
	const double SoilLimit = C.SoilCapacityMm;
	const double Holding = SoilLimit * C.FieldCapacity;
	const double M3PerMm = double(Field.CellSize) * Field.CellSize / 1.e7;
	double Evap = 0.0, Drain = 0.0, SoilChange = 0.0, RetainedChange = 0.0, RemainderChange = 0.0;
	const FWSFBattleCell* Ground = Field.Cells.GetData();
	float* SoilData = WaterCycle.SoilMm.GetData();
	float* RetainedData = WaterCycle.RetainedMm.GetData();
	float* RemainderData = WaterCycle.RemainderMm.GetData();
	uint8* MudData = WaterCycle.Muddy.GetData();
	const bool bUniformRate = C.InfiltrationScales.IsEmpty();
	static constexpr uint8 EmptyElements[ActivityBlockSize * sizeof(FWSFCellElementState)] = {};
	static constexpr uint8 EmptyWater[ActivityBlockSize * sizeof(float)] = {};
	static constexpr uint8 EmptyBed[ActivityBlockSize] = {};
	// 双精度收支参与指纹。即使连续段每一格的交换量都一样，也不允许乘以长度或先求局部和。
	auto Accumulate = [&](const FWeatherFlux& Flux)
	{
		// 各分区互不重叠。按天气账本的顺序合并深排，不引入整图分区索引或并发浮点归约。
		if (Flux.Loss > 0.0 && !DrainByZone.IsEmpty())
		{
			const int32 End = Flux.FirstCell + Flux.Count;
			for (int32 I = Flux.FirstCell; I < End;)
			{
				const int32 Y = I / Field.GridWidth;
				const int32 X = I - Y * Field.GridWidth;
				const int32 Next = X + FMath::Min(End - I, Field.GridWidth - X);
				for (int32 Z = 0; Z < DrainByZone.Num(); ++Z)
				{
					const auto& Zone = C.Supply.Aquifers[Z];
					if (Y < Zone.First.Y || Y > Zone.Last.Y) { continue; }
					const int32 Count = FMath::Min(Next, Zone.Last.X + 1) - FMath::Max(X, Zone.First.X);
					if (Count > 0) { DrainByZone[Z] += Flux.Loss * Count * M3PerMm; }
				}
				I += Next - X;
			}
		}
		for (int32 J = 0; J < Flux.Count; ++J)
		{
			Evap += Flux.Removed;
			Drain += Flux.Loss;
			SoilChange += Flux.Soil;
			RetainedChange += Flux.Retained;
			RemainderChange += Flux.Remainder;
		}
	};

	// 仅有根系需水的块需要从逐格蒸散中预留蒸腾量。按行列包围盒保守判交，
	// 跨行块允许多查，不能漏掉末行左侧。其余块沿用相邻同值段的原始运算顺序。
	auto HasRoots = [&](int32 Begin, int32 End)
	{
		if (Demand <= 0.0 || C.Supply.Uses.IsEmpty()) { return false; }
		const int32 Y0 = Begin / Field.GridWidth;
		const int32 Y1 = (End - 1) / Field.GridWidth;
		for (const auto& Use : C.Supply.Uses)
		{
			if (!Use.bIrrigate || Use.TranspirationMmPerHour <= 0.f || Y1 < Use.First.Y || Y0 > Use.Last.Y) { continue; }
			if (Y0 != Y1 || (Begin % Field.GridWidth <= Use.Last.X && (End - 1) % Field.GridWidth >= Use.First.X)) { return true; }
		}
		return false;
	};

	// 任务独占连续活动块，气象阶段不读取其他块。工作线程仅修改自己负责的格和活动位，
	// 休眠、导航、表现与收支在汇合后统一提交。小范围或串行对照直接按原顺序记账。
	auto Integrate = [&](int32 First, int32 Last, FWeatherLedger& Local, bool bDefer)
	{
		Local.Runs.Reset();
		Local.Changes = {};
		Local.bWake = false;
		Local.Cells = 0;
		// 降雨或蒸散作用于全图。雨停后只检查仍有水分转移的块，土壤深排可在大范围同时持续。
		for (int32 Block = First; Block < Last; ++Block)
		{
			const int32 Begin = Block * ActivityBlockSize;
			const int32 End = Begin + FMath::Min(WaterDepthCells.Num() - Begin, ActivityBlockSize);
			if (!bGlobal && !(Activity[Block] & LandTransfer) && !(bWaterViewExposed && (Activity[Block] & WaterOrIce))) { continue; }
			Activity[Block] &= ~LandTransfer;
			// 只在没有明水、河床和地表元素的普通陆地尝试复用。显式核实原始数据，
			// 冰面、干坝、岸壁、外部可写视图和任意复杂地块继续逐格计算。
			const int32 Count = End - Begin;
			const bool bRoots = HasRoots(Begin, End);
			const bool bDryLand = Count > 1 && !bRoots && !bElementViewExposed && !bWaterViewExposed
				&& !(Activity[Block] & (WaterOrIce | CheckHazard | WritableElement | ElementOrTimer))
				&& FMemory::Memcmp(ElementCells.GetData() + Begin, EmptyElements, SIZE_T(Count) * sizeof(FWSFCellElementState)) == 0
				&& FMemory::Memcmp(WaterDepthCells.GetData() + Begin, EmptyWater, SIZE_T(Count) * sizeof(float)) == 0
				&& FMemory::Memcmp(WaterCycle.Riverbed.GetData() + Begin, EmptyBed, Count) == 0;
			int32 SegmentEnd = Begin;
			int32 Span = 1;
			uint8 Changed = 0;
			for (int32 I = Begin; I < End; I += Span)
			{
				const auto& Element = ElementCells[I];
				const int32 Slot = Ground[I].TerrainPaletteIndex;
				// 用本刻实际地表划分连续段，避免一条小路使整个 64 格块退化成逐格积分。
				// 历史漫滩会在同一地表留下不同存量。逐字节比较包含舍入余量和泥泞滞回位，
				// 失败时只在本段逐格求解，不能从各格重新检索段尾导致平方开销。
				if (bDryLand && I == SegmentEnd)
				{
					SegmentEnd = bUniformRate ? End : I + 1;
					while (SegmentEnd < End && Ground[SegmentEnd].TerrainPaletteIndex == Slot) { ++SegmentEnd; }
					const int32 Adjacent = SegmentEnd - I - 1;
					const SIZE_T Bytes = SIZE_T(Adjacent) * sizeof(float);
					const bool bSame = Adjacent > 0
						&& FMemory::Memcmp(SoilData + I, SoilData + I + 1, Bytes) == 0
						&& FMemory::Memcmp(RetainedData + I, RetainedData + I + 1, Bytes) == 0
						&& FMemory::Memcmp(RemainderData + I, RemainderData + I + 1, Bytes) == 0
						&& FMemory::Memcmp(MudData + I, MudData + I + 1, Adjacent) == 0;
					Span = bSame ? SegmentEnd - I : 1;
				}
				const double Rate = C.InfiltrationScales.IsValidIndex(Slot) ? C.InfiltrationScales[Slot] : 1.0;
				const bool bBed = WaterCycle.Riverbed[I] != 0;
				const bool bBlocked = Element.BlocksLiquidFlow();
				const double OldSoil = SoilData[I];
				const double OldDepth = double(WaterDepthCells[I]) * 10.0;
				const double OldRetained = RetainedData[I];
				// 还原快照时活动块允许保守放宽。没有实际转移的格不重算，避免舍入余量在读档后被提前结算。
				if (!bGlobal && !(OldSoil > Holding && DrainLimit > 0.0))
				{
					const bool bCanSoak = (OldDepth > 0.0 || OldRetained > 0.0) && OldSoil < SoilLimit && Infiltration * Rate > 0.0;
					const bool bCanHold = OldDepth > 0.0 && OldRetained < C.RetentionMm;
					if (bBed || (!bCanSoak && !bCanHold)) { continue; }
					if (bBlocked) { Activity[Block] |= LandTransfer; continue; }
				}
				const double OldRemainder = RemainderData[I];
				const double Original = OldSoil + OldRetained + OldDepth + OldRemainder;
				// 舍入余量回到原有水层，不能把深水蒸发折成负的土壤水，也不能凭空制造一层明水。
				double Soil = OldSoil;
				if (OldDepth == 0.0 && OldRetained == 0.0) { Soil = FMath::Clamp(Original, 0.0, SoilLimit); }
				double Pool = FMath::Max(0.0, Original - Soil + Rain);
				if (!bBed && !bBlocked && Rate > 0.0)
				{
					const double Transfer = FMath::Min(Pool, FMath::Min(SoilLimit - Soil, Infiltration * Rate));
					Soil += Transfer;
					Pool -= Transfer;
				}
				// 每格只结算一次潜在需求，先消耗露出的明水及截留，再消耗可供蒸散的土壤水。
				double Need = Element.bFrozenSurface ? 0.0 : Demand;
				if (Need > 0.0 && bRoots && !bBed && !bBlocked && Rate > 0.0 && SoilLimit > 0.0)
				{
					Need -= C.Supply.RootDemandMm(I % Field.GridWidth, I / Field.GridWidth, Hours, Demand);
				}
				const double FromSurface = FMath::Min(Pool, Need);
				Pool -= FromSurface;
				const double FromSoil = FMath::Min(Soil, Need - FromSurface);
				Soil -= FromSoil;
				const double Loss = FMath::Min(DrainLimit, FMath::Max(0.0, Soil - Holding));
				Soil -= Loss;
				const double Retain = bBed || Element.bFrozenSurface ? 0.0 : FMath::Min(Pool, double(C.RetentionMm));
				const float Depth = float((Pool - Retain) * 0.1);
				const double Removed = FromSurface + FromSoil;
				const float NewSoil = float(Soil);
				const float NewRetained = float(Retain);
				const float NewRemainder = float((Original + Rain - Removed - Loss)
					- (double(Depth) * 10.0 + double(NewSoil) + NewRetained));

				// 表面尚未产流时也要刷新湿土着色，泥泞档位独立于燃烧和烟幕，滞回避免反复使路线失效。
				Local.Changes.bVisualChanged |= OldSoil != NewSoil || OldRetained != NewRetained;
				// 该段内原存量逐位相同，只比首格。镜像要求连浮点正负零都与整层复制相同。
				Changed |= FMath::AsUInt(NewSoil) != FMath::AsUInt(SoilData[I]) ? SoilChanged : 0;
				Changed |= FMath::AsUInt(NewRetained) != FMath::AsUInt(RetainedData[I]) ? RetentionChanged : 0;
				Changed |= FMath::AsUInt(NewRemainder) != FMath::AsUInt(RemainderData[I]) ? RemainderChanged : 0;
				const bool bWasMud = MudData[I] != 0;
				const double Threshold = bWasMud ? FMath::Max(0.0, double(C.MudThreshold) - 0.05) : C.MudThreshold;
				const bool bMud = !bBed && Rate > 0.0 && Soil > 0.0 && Soil >= Threshold * SoilLimit;
				if (bMud != bWasMud)
				{
					Changed |= MudChanged;
					FMemory::Memset(MudData + I, bMud ? 1 : 0, Span);
					Activity[Block] |= CheckHazard;
					Local.Changes.bVisualChanged = true;
					Local.Changes.bTopologyChanged = true;
				}
				if ((DrainLimit > 0.0 && NewSoil > Holding) || (NewRetained > 0.f && NewSoil < SoilLimit && Infiltration * Rate > 0.0))
				{
					Activity[Block] |= LandTransfer;
				}
				if (OldDepth != double(Depth) * 10.0)
				{
					for (int32 J = I; J < I + Span; ++J) { Local.bWake |= WriteCycleDepth(J, Depth, Local.Changes); }
				}
				// 同一段共享通量计算，五笔双精度收支仍逐格保序相加。乘以段长会改变读档指纹。
				const double SoilDelta = double(NewSoil) - OldSoil;
				const double RetainedDelta = double(NewRetained) - OldRetained;
				const double RemainderDelta = double(NewRemainder) - OldRemainder;
				for (int32 J = I; J < I + Span; ++J)
				{
					SoilData[J] = NewSoil;
					RetainedData[J] = NewRetained;
					RemainderData[J] = NewRemainder;
				}
				Local.Cells += Span;
				const FWeatherFlux Flux{ Removed, Loss, SoilDelta, RetainedDelta, RemainderDelta, Span, I };
				if (bDefer) { Local.Runs.Add(Flux); }
				else
				{
					Accumulate(Flux);
					++WaterWorkStats.WeatherRuns;
				}
			}
			LandChanges[Block] = Changed;
		}
	};

	auto Publish = [&](FWeatherLedger& Local)
	{
		if (Local.bWake) { WakeWaterCycle(); }
		Result.bVisualChanged |= Local.Changes.bVisualChanged;
		Result.bTopologyChanged |= Local.Changes.bTopologyChanged;
		WaterWorkStats.WeatherCells += Local.Cells;
		WaterWorkStats.WeatherRuns += Local.Runs.Num();
		++WaterWorkStats.WeatherJobs;
		for (const FWeatherFlux& Flux : Local.Runs) { Accumulate(Flux); }
		// 保留容量供后续窗口周转。环境复制时不再携带已结算的逐段通量。
		Local.Runs.Reset();
	};

	// 每批最多 128 × 4096 格交换记录，常规同质地面只需每段一条。
	// 极端异质地表也按窗口回用临时空间，不随整幅地图面积保留逐格双精度副本。
	constexpr int32 BlocksPerJob = 64;
	constexpr int32 MaxJobs = 128;
	constexpr int32 MinParallelBlocks = 256;
	bool bParallel = Activity.Num() >= MinParallelBlocks && IsWaterParallelEnabled();
	if (bParallel && !bGlobal)
	{
		int32 Candidates = 0;
		const uint8 Mask = LandTransfer | (bWaterViewExposed ? WaterOrIce : 0);
		for (uint8 Flags : Activity)
		{
			if ((Flags & Mask) && ++Candidates >= MinParallelBlocks) { break; }
		}
		bParallel = Candidates >= MinParallelBlocks;
	}
	if (bParallel)
	{
		WeatherLedgers.SetNum(FMath::Min(MaxJobs, FMath::DivideAndRoundUp(Activity.Num(), BlocksPerJob)));
		for (int32 Base = 0; Base < Activity.Num(); Base += BlocksPerJob * MaxJobs)
		{
			const int32 Jobs = FMath::Min(MaxJobs, FMath::DivideAndRoundUp(Activity.Num() - Base, BlocksPerJob));
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WeatherExchange);
				// 同样面积的河岸逐格积分与旱地整段复用耗时相差悬殊，允许任务自行领取下一段。
				ParallelFor(TEXT("WSF.WeatherExchange"), Jobs, 1, [&](int32 Job)
				{
					const int32 First = Base + Job * BlocksPerJob;
					// 将高频写入的数组计数留在各自栈内，避免相邻任务互相争用缓存行。
					FWeatherLedger Local = MoveTemp(WeatherLedgers[Job]);
					Integrate(First, FMath::Min(First + BlocksPerJob, Activity.Num()), Local, true);
					WeatherLedgers[Job] = MoveTemp(Local);
				}, EParallelForFlags::Unbalanced);
			}
			{
				TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WeatherLedger);
				for (int32 Job = 0; Job < Jobs; ++Job) { Publish(WeatherLedgers[Job]); }
			}
		}
	}
	else
	{
		FWeatherLedger Local;
		Integrate(0, Activity.Num(), Local, false);
		Publish(Local);
	}
	auto& Budget = WaterCycle.Budget;
	Budget.RainM3 += LiquidRain * WaterDepthCells.Num() * M3PerMm;
	if (C.Season.IsEnabled())
	{
		const double VolumePerMm = WaterDepthCells.Num() * M3PerMm;
		Budget.SnowfallM3 += SnowRate * Hours * VolumePerMm;
		Budget.SnowmeltM3 += Melt * VolumePerMm;
		Budget.SnowM3 = WaterCycle.Season.SnowMm * VolumePerMm;
	}
	Budget.EvaporationM3 += Evap * M3PerMm;
	Budget.DrainageM3 += Drain * M3PerMm;
	Budget.SoilM3 += SoilChange * M3PerMm;
	Budget.RetainedM3 += RetainedChange * M3PerMm;
	Budget.RemainderM3 += RemainderChange * M3PerMm;
	if (!C.Supply.IsEmpty()) { ApplyWaterSupply(Field, Seconds, Hours, DrainByZone, Result, Demand); }
	if (LandChanges.ContainsByPredicate([](uint8 Bits) { return (Bits & WaterTintMask) != 0; }))
	{
		++LandRevision;
		LastTintChanges = LandChanges;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

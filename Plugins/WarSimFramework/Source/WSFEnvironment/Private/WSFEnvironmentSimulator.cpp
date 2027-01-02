// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include "Async/ParallelFor.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/IConsoleManager.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Weather/WSFSmokeVisibility.h"
#include "WSFEnvironmentRows.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFEnvironmentSimulator)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

static TAutoConsoleVariable<int32> CVarWSFWaterParallel(
	TEXT("wsf.Water.Parallel"), 1,
	TEXT("水循环求解调度。0 串行，1 在大范围更新中并行计算并按格序提交。"));

bool FWSFEnvironmentSimulator::IsWaterParallelEnabled() const
{
	return WaterParallelOverride.IsSet() ? WaterParallelOverride.GetValue() : CVarWSFWaterParallel.GetValueOnAnyThread() != 0;
}

void FWSFEnvironmentSimulator::ReserveBuffers(int32 NumCells)
{
	ClearWaterCycle();
	WaterWorkStats = {};
	WeatherLedgers.Empty();
	const int32 SafeCells = FMath::Max(0, NumCells);
	WaterDepthCells.Reset();
	WaterDepthCells.SetNumZeroed(SafeCells);
	++LightSourceRevision;
	ElementCells.Reset();
	ElementCells.SetNum(SafeCells);
	GroundCover.Empty();
	++GroundCoverRevision;
	bHasSmoke = false;
	++HazardCostRevision;
	RecordHazardSettings();
	CellHazardCosts.Reset();
	CellHazardCosts.SetNumZeroed(SafeCells);
	Activity.Reset();
	Activity.AddZeroed(SafeCells / ActivityBlockSize + int32(SafeCells % ActivityBlockSize != 0));
	bWaterViewExposed = false;
	bElementViewExposed = false;
	bElementRefExposed = false;
	bReviewLight = false;
	PreviousEmitters.Empty();
	WeatherSystem.ResetIllumination();

	HydrologySolver.ReserveBuffers(SafeCells);
	ElementalSolver.ReserveBuffers(SafeCells);
}

void FWSFEnvironmentSimulator::EnsureSized(int32 NumCells)
{
	const int32 SafeCells = FMath::Max(0, NumCells);
	if (WaterDepthCells.Num() != SafeCells)
	{
		ClearWaterCycle();
		WaterDepthCells.SetNumZeroed(SafeCells);
	}
	if (ElementCells.Num() != SafeCells)
	{
		ElementCells.SetNum(SafeCells);
		++LightSourceRevision;
		GroundCover.Empty();
		++GroundCoverRevision;
	}
	if (CellHazardCosts.Num() != SafeCells)
	{
		++HazardCostRevision;
		bHazardCostsDirty = true;
		CellHazardCosts.SetNumZeroed(SafeCells);
		// 数组已有前缀与其访问记录一起保留。缩小后的末块可能多算一次，刷新时自行收紧。
		Activity.SetNumZeroed(SafeCells / ActivityBlockSize + int32(SafeCells % ActivityBlockSize != 0));
		if (!PreviousEmitters.IsEmpty()) { PreviousEmitters.SetNumZeroed(SafeCells); }
	}
}

bool FWSFEnvironmentSimulator::SetGroundCover(TConstArrayView<FWSFCellGroundCover> InCover)
{
	if (!InCover.IsEmpty() && InCover.Num() != ElementCells.Num()) { return false; }
	if (InCover.IsEmpty() && GroundCover.IsEmpty()) { return true; }
	if (InCover.GetData() == GroundCover.GetData() && InCover.Num() == GroundCover.Num()) { return true; }
	GroundCover.Empty(InCover.Num());
	if (!InCover.IsEmpty()) { GroundCover.Append(InCover.GetData(), InCover.Num()); }
	++GroundCoverRevision;
	return true;
}

void FWSFEnvironmentSimulator::AppendGroundCoverChecksum(FWSFChecksum& Sum) const
{
	if (GroundCover.IsEmpty()) { return; }
	Sum.AddInt32(GroundCover.Num());
	for (const auto& Cell : GroundCover)
	{
		Sum.AddUInt8(Cell.Coverage);
		Sum.AddUInt8(Cell.Evasion);
		Sum.AddUInt16(Cell.FuelTicks);
	}
}

void FWSFEnvironmentSimulator::RefreshHazardCosts(
	const FWSFBattleField25D& Field,
	float DeepWaterThreshold,
	float LiquidWadingCostScale,
	bool bAllowDeepWater)
{
	if (!Field.IsValidGrid())
	{
		return;
	}

	EnsureSized(Field.GetNumCells());
	InspectWritableCells();
	UpdateHazardCosts(DeepWaterThreshold, LiquidWadingCostScale, bAllowDeepWater);
}

uint8 FWSFEnvironmentSimulator::ClassifyElement(const FWSFCellElementState& Cell)
{
	// 历史数据可带零寿命的非空元素。本刻仍要执行清除，不能只看 HasActiveElement()。
	uint8 Flags = 0;
	if (Cell.bFrozenSurface) { Flags |= WaterOrIce; }
	if (Cell.ElementIndex || Cell.ReactionCooldownTicks || Cell.SmokeOverlayTicks) { Flags |= ElementOrTimer; }
	if (Cell.HasHydraulicStructure() || Cell.bObscuredBySmoke) { Flags |= CheckHazard; }
	return Flags;
}

void FWSFEnvironmentSimulator::SetCellElement(int32 CellIndex, const FWSFCellElementState& Value)
{
	if (!ElementCells.IsValidIndex(CellIndex)) { return; }
	const auto& Old = ElementCells[CellIndex];
	if (WaterCycle.Config.Season.IsEnabled() && Old.bFrozenSurface != Value.bFrozenSurface)
	{
		WaterCycle.Season.SyncIceCell(WaterCycle.Config.Season, CellIndex, WaterDepthCells[CellIndex], Value.bFrozenSurface != 0);
	}
	if (Old.BlocksLiquidFlow() != Value.BlocksLiquidFlow() || Old.bFrozenSurface != Value.bFrozenSurface)
	{
		WakeWaterCycle();
	}
	if (Old.IsLuminous() != Value.IsLuminous() || (Old.IsLuminous() && Old.Intensity != Value.Intensity)
		|| Old.bStaticLightSource != Value.bStaticLightSource)
	{
		Activity[CellIndex / ActivityBlockSize] |= CheckLight;
		bReviewLight = true;
	}
	ElementCells[CellIndex] = Value;
	Activity[CellIndex / ActivityBlockSize] |= CheckHazard | ClassifyElement(Value);
	bHazardCostsDirty = true;
}

void FWSFEnvironmentSimulator::MarkElementDisc(const FWSFBattleField25D& Field, FVector2f Center, float Radius, bool bIceOnly)
{
	// 与两个圆形求解器使用同一包围盒，既含被清空的旧状态，也含反应矩阵可能新增的冰面。
	// 不暴露可写指针，正常批量结算后由 UpdateHazardCosts 收紧范围，无需以后每刻复核整张图。
	const FVector2f Extent(Radius, Radius);
	const FIntPoint Min = Field.WorldToCell(Center - Extent);
	const FIntPoint Max = Field.WorldToCell(Center + Extent);
	const int32 Left = FMath::Max(0, Min.X);
	const int32 Right = FMath::Min(Field.GridWidth - 1, Max.X);
	const int32 Bottom = FMath::Min(Field.GridHeight - 1, Max.Y);
	const bool bSeason = WaterCycle.Config.Season.IsEnabled();
	if (bSeason) { WakeWaterCycle(); }
	for (int32 Y = FMath::Max(0, Min.Y); Y <= Bottom; ++Y)
	{
		// 技能造冰、火焰消融与物理破冰共用圆形写入范围。风险格只列深水，不能据此漏掉浅水破冰。
		if (bSeason)
		{
			for (int32 X = Left; X <= Right; ++X)
			{
				const int32 I = Field.GetCellIndex(X, Y);
				WaterCycle.Season.SyncIceCell(WaterCycle.Config.Season, I, WaterDepthCells[I], ElementCells[I].bFrozenSurface != 0);
			}
		}
		const int32 First = Field.GetCellIndex(Left, Y) / ActivityBlockSize;
		const int32 Last = Field.GetCellIndex(Right, Y) / ActivityBlockSize;
		// 物理破冰只清除冻结位，不改变发光源或燃烧计时器。保留原有脏位，避免唤醒光源整图缓存。
		const uint8 Mask = bIceOnly ? WaterOrIce : WaterOrIce | ElementOrTimer | CheckLight;
		for (int32 Block = First; Block <= Last; ++Block) { Activity[Block] |= Mask; }
	}
	bReviewLight |= !bIceOnly;
	bHazardCostsDirty = true;
}

bool FWSFEnvironmentSimulator::ApplySurfaceElementCircle(
	const FWSFBattleField25D& Field, FVector2f Center, float Radius, EWSFBuiltinElementType Element,
	int32 DurationTicks, const UWSFElementReactionMatrix* Matrix,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette, const FWSFElementalStepParams& Params,
	TArray<FWSFElementReactionEvent>* OutEvents, FGameplayTag SourceTag)
{
	if (!Field.IsValidGrid()) { return false; }
	EnsureSized(Field.GetNumCells());
	const bool bModified = ElementalSolver.ApplySurfaceElementCircle(Field, WaterDepthCells, ElementCells, Center,
		Radius, Element, DurationTicks, Matrix, TerrainPalette, Params, OutEvents, SourceTag, GroundCover);
	if (bModified) { MarkElementDisc(Field, Center, Radius); }
	return bModified;
}

bool FWSFEnvironmentSimulator::ShatterFrozenIceCircle(const FWSFBattleField25D& Field, FVector2f Center,
	float Radius, float MinDepth, TArray<FIntPoint>& OutShatteredCells)
{
	if (Field.IsValidGrid()) { EnsureSized(Field.GetNumCells()); }
	const bool bModified = HydrologySolver.ShatterFrozenIceCircle(Field, WaterDepthCells, ElementCells,
		Center, Radius, MinDepth, OutShatteredCells);
	if (bModified) { MarkElementDisc(Field, Center, Radius, true); }
	return bModified;
}

void FWSFEnvironmentSimulator::InspectWritableCells()
{
	if (!bWaterViewExposed && !bElementViewExposed && !bElementRefExposed) { return; }
	// 外部可以长期持有旧引用，甚至先刷新代价再直接写入。每次求解和显式刷新都核对可写范围。
	// 上一轮的活动位留到代价写回才清除，保证改回全零的区块也能擦掉原来的代价和烟幕。
	// 整块全零才跳过。负零、填充位等非零字节最多引起额外检查，不参与数值计算。
	static constexpr uint8 ZeroWater[ActivityBlockSize * sizeof(float)] = {};
	static constexpr uint8 ZeroElements[ActivityBlockSize * sizeof(FWSFCellElementState)] = {};
	const int32 NumCells = WaterDepthCells.Num();
	for (int32 Block = 0; Block < Activity.Num(); ++Block)
	{
		uint8& Flags = Activity[Block];
		if (!bWaterViewExposed && !bElementViewExposed && !(Flags & WritableElement)) { continue; }
		const int32 Begin = Block * ActivityBlockSize;
		const int32 Count = FMath::Min(NumCells - Begin, ActivityBlockSize);
		if (WaterCycle.Config.Season.IsEnabled())
		{
			// 可写引用可能已清除一个旧冰位，整块全零也必须消除先前的厚度。
			for (int32 I = Begin; I < Begin + Count; ++I)
			{
				WaterCycle.Season.SyncIceCell(WaterCycle.Config.Season, I, WaterDepthCells[I], ElementCells[I].bFrozenSurface != 0);
			}
		}
		if (bWaterViewExposed && !(Flags & WaterOrIce)
			&& FMemory::Memcmp(WaterDepthCells.GetData() + Begin, ZeroWater, SIZE_T(Count) * sizeof(float)) != 0)
		{
			Flags |= WaterOrIce;
		}
		if ((bElementViewExposed || (Flags & WritableElement))
			&& FMemory::Memcmp(ElementCells.GetData() + Begin, ZeroElements, SIZE_T(Count) * sizeof(FWSFCellElementState)) != 0)
		{
			for (int32 I = Begin; I < Begin + Count; ++I)
			{
				Flags |= ClassifyElement(ElementCells[I]);
			}
		}
	}
}

void FWSFEnvironmentSimulator::GatherActiveRows(FWSFEnvironmentRows& Rows, EActivity Domain, int32 Margin)
{
	// 连续候选块先合并，水库或暴雨留下的大面积泥地只需计算一段行区间。
	for (int32 Block = 0; Block < Activity.Num() && !Rows.IsFull(); )
	{
		if (!(Activity[Block] & Domain)) { ++Block; continue; }
		const int32 Begin = Block * ActivityBlockSize;
		do { ++Block; } while (Block < Activity.Num() && (Activity[Block] & Domain));
		const int32 End = Block == Activity.Num() ? WaterDepthCells.Num() : Block * ActivityBlockSize;
		Rows.Include(Begin, End - 1, Margin);
	}

	// 传播可能写到相邻块。本次代价更新必须连同扩边一起检查，下一刻只保留实际有状态的块。
	const uint8 Checks = uint8(Domain == ElementOrTimer ? (CheckHazard | CheckLight) : CheckHazard);
	bReviewLight |= Domain == ElementOrTimer && !Rows.IsEmpty();
	if (Rows.IsFull())
	{
		for (uint8& Flags : Activity) { Flags |= Checks; }
		return;
	}
	for (int32 Y = Rows.First; Y < Rows.End; ++Y)
	{
		const FIntPoint Span = Rows.Range(Y);
		if (Span.X == Span.Y) { continue; }
		const int32 First = (Y * Rows.Width + Span.X) / ActivityBlockSize;
		const int32 Last = (Y * Rows.Width + Span.Y - 1) / ActivityBlockSize;
		for (int32 Block = First; Block <= Last; ++Block) { Activity[Block] |= Checks; }
	}
}

void FWSFEnvironmentSimulator::UpdateHazardCosts(
	float DeepWaterThreshold, float LiquidWadingCostScale, bool bAllowDeepWater)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_HazardCosts);
	const int32 NumCells = WaterDepthCells.Num();

	const float EffDeepThreshold = (DeepWaterThreshold >= 0.0f) ? DeepWaterThreshold : DefaultDeepWaterThreshold;
	const float EffWadingScale = (LiquidWadingCostScale >= 0.0f) ? LiquidWadingCostScale : DefaultLiquidWadingCostScale;
	const float HazardPenalty = FMath::Max(0.0f, ActiveElementPathHazardPenalty);

	const float* RESTRICT WaterData = WaterDepthCells.GetData();
	const FWSFCellElementState* RESTRICT ElemData = ElementCells.GetData();
	float* RESTRICT HazardData = CellHazardCosts.GetData();
	bool bChanged = false;
	bool bSmoke = false;
	const bool bCheckDryMud = WaterCycle.Config.bEnabled && !bWaterViewExposed && !bElementViewExposed;
	static constexpr uint8 EmptyElements[ActivityBlockSize * sizeof(FWSFCellElementState)] = {};
	static constexpr uint8 EmptyWater[ActivityBlockSize * sizeof(float)] = {};

	// 64 格的边界同时按泥泞位图的字对齐。各任务只写所在块，计数、烟幕和修订号统一合并。
	static_assert(ActivityBlockSize % 32 == 0);
	struct FHazardResult
	{
		int32 Blocks = 0;
		int32 MudChange = 0;
		bool bSmoke = false;
		bool bChanged = false;
	};
	auto Refresh = [&](int32 First, int32 Last)
	{
		FHazardResult Local;
		for (int32 Block = First; Block < Last; ++Block)
		{
			uint8 Flags = Activity[Block];
			if (!(Flags & (WaterOrIce | ElementOrTimer | CheckHazard))) { continue; }
			++Local.Blocks;
			const bool bDryCandidate = bCheckDryMud && !(Flags & (WaterOrIce | ElementOrTimer | WritableElement));
			Flags &= WritableElement | CheckLight | LandTransfer;
			const int32 Begin = Block * ActivityBlockSize;
			const int32 End = Begin + FMath::Min(NumCells - Begin, ActivityBlockSize);
			const int32 Count = End - Begin;
			// 同场降雨可能让大片陆地同时进入或退出泥泞。只有确认没有水、冰和元素时，
			// 才能省略烟幕和障碍判定。扩边区刚收到的水、刚拆掉的坝及旧代价仍须正确覆盖。
			if (bDryCandidate
				&& FMemory::Memcmp(ElemData + Begin, EmptyElements, SIZE_T(Count) * sizeof(*ElemData)) == 0
				&& FMemory::Memcmp(WaterData + Begin, EmptyWater, SIZE_T(Count) * sizeof(float)) == 0)
			{
				const uint8* Mud = WaterCycle.Muddy.GetData() + Begin;
				const float MudPenalty = 0.f + WaterCycle.Config.MudCost;
				const int32 Previous = ExposedMud.CountSetBits(Begin, End);
				if (Count == 1 || FMemory::Memcmp(Mud, Mud + 1, Count - 1) == 0)
				{
					const bool bAllMud = Mud[0] != 0;
					const int32 Current = bAllMud ? Count : 0;
					if (Current != Previous) { ExposedMud.SetRange(Begin, Count, bAllMud); }
					Local.MudChange += Current - Previous;
					const float Penalty = bAllMud ? MudPenalty : 0.f;
					for (int32 I = Begin; I < End; ++I)
					{
						Local.bChanged |= HazardData[I] != Penalty;
						HazardData[I] = Penalty;
					}
				}
				else
				{
					int32 Current = 0;
					for (int32 I = Begin; I < End; ++I)
					{
						const bool bMud = Mud[I - Begin] != 0;
						ExposedMud[I] = bMud;
						Current += int32(bMud);
						const float Penalty = bMud ? MudPenalty : 0.f;
						Local.bChanged |= HazardData[I] != Penalty;
						HazardData[I] = Penalty;
					}
					Local.MudChange += Current - Previous;
				}
				Activity[Block] = Flags;
				continue;
			}
			for (int32 CellIdx = Begin; CellIdx < End; ++CellIdx)
			{
				const FWSFCellElementState& Elem = ElemData[CellIdx];
				const float Depth = WaterData[CellIdx];
				// 即使代价参数为零，也要保留全部输入。下一步配置、气候和水文开关均可改变。
				if (Depth != 0.0f) { Flags |= WaterOrIce; }
				Flags |= ClassifyElement(Elem);

				// 水工障碍和深水也能积烟。先计入保守标志，再处理通行代价的提前跳过。
				Local.bSmoke |= WSFSmokeVisibility::BlocksSight(Elem);
				const bool bLiquidWater = (Depth > KINDA_SMALL_NUMBER) && (Elem.bFrozenSurface == 0);
				const bool bMud = WaterCycle.Config.bEnabled && WaterCycle.Muddy[CellIdx]
					&& Depth <= KINDA_SMALL_NUMBER && !Elem.BlocksLiquidFlow();
				if (WaterCycle.Config.bEnabled && bool(ExposedMud[CellIdx]) != bMud)
				{
					ExposedMud[CellIdx] = bMud;
					Local.MudChange += bMud ? 1 : -1;
				}
				if (Elem.HasHydraulicStructure() || (!bAllowDeepWater && bLiquidWater && Depth >= EffDeepThreshold))
				{
					Local.bChanged |= HazardData[CellIdx] != -1.0f;
					HazardData[CellIdx] = -1.0f;
					continue;
				}

				float Penalty = 0.0f;
				if (bLiquidWater && EffDeepThreshold > KINDA_SMALL_NUMBER && EffWadingScale > 0.0f)
				{
					const float WadingRatio = FMath::Clamp(Depth / EffDeepThreshold, 0.0f, 2.0f);
					Penalty += WadingRatio * EffWadingScale;
				}
				// 水循环的土壤泥泞不生成新元素，避免与明水、主动泥沼效果重复计费。
				if (Elem.HasActiveElement()) { Penalty += HazardPenalty; }
				else if (bMud) { Penalty += WaterCycle.Config.MudCost; }
				Local.bChanged |= HazardData[CellIdx] != Penalty;
				HazardData[CellIdx] = Penalty;
			}
			Activity[Block] = Flags;
		}
		return Local;
	};

	WaterWorkStats.HazardBlocks = 0;
	WaterWorkStats.HazardJobs = 0;
	auto Publish = [&](const FHazardResult& Local)
	{
		WaterWorkStats.HazardBlocks += Local.Blocks;
		++WaterWorkStats.HazardJobs;
		MuddyCells += Local.MudChange;
		bSmoke |= Local.bSmoke;
		bChanged |= Local.bChanged;
	};

	// 大图也可能只有几格在动，按真实候选数量决定是否分派。旧水文与小场地保持串行。
	constexpr int32 MinParallelBlocks = 512;
	bool bParallel = false;
	if (WaterCycle.Config.bEnabled && Activity.Num() >= MinParallelBlocks && IsWaterParallelEnabled())
	{
		int32 Candidates = 0;
		for (uint8 Flags : Activity)
		{
			if ((Flags & (WaterOrIce | ElementOrTimer | CheckHazard)) && ++Candidates >= MinParallelBlocks)
			{
				bParallel = true;
				break;
			}
		}
	}
	if (bParallel)
	{
		constexpr int32 MaxJobs = 256;
		const int32 BlocksPerJob = FMath::Max(64, FMath::DivideAndRoundUp(Activity.Num(), MaxJobs));
		const int32 Jobs = FMath::DivideAndRoundUp(Activity.Num(), BlocksPerJob);
		TArray<FHazardResult, TInlineAllocator<MaxJobs>> Results;
		Results.SetNumUninitialized(Jobs);
		ParallelFor(TEXT("WSF.HazardBlocks"), Jobs, 1, [&](int32 Job)
		{
			const int32 First = Job * BlocksPerJob;
			Results[Job] = Refresh(First, FMath::Min(First + BlocksPerJob, Activity.Num()));
		});
		for (const auto& Item : Results) { Publish(Item); }
	}
	else { Publish(Refresh(0, Activity.Num())); }

	// 相同代价的深水、冰面或元素无需重新铺设集结点流场。
	bHasSmoke = bSmoke;
	RecordHazardSettings();
	if (bChanged)
	{
		++HazardCostRevision;
	}
}

float FWSFEnvironmentSimulator::SampleSurfaceHeight(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const
{
	if (!Field.IsValidGrid())
	{
		return 0.0f;
	}

	const int32 NumCells = Field.GetNumCells();
	if (WaterDepthCells.Num() < NumCells)
	{
		return Field.SampleGroundHeight(WorldPos2D);
	}

	const float InvCellSize = 1.0f / Field.CellSize;
	const float ContinuousX = ((WorldPos2D.X - Field.Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Field.Origin2D.Y) * InvCellSize) - 0.5f;

	const int32 RawX0 = FMath::FloorToInt(ContinuousX);
	const int32 RawY0 = FMath::FloorToInt(ContinuousY);

	const float FracX = FMath::Clamp(ContinuousX - static_cast<float>(RawX0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ContinuousY - static_cast<float>(RawY0), 0.0f, 1.0f);

	const int32 X0 = FMath::Clamp(RawX0, 0, Field.GridWidth - 1);
	const int32 X1 = FMath::Clamp(RawX0 + 1, 0, Field.GridWidth - 1);
	const int32 Y0 = FMath::Clamp(RawY0, 0, Field.GridHeight - 1);
	const int32 Y1 = FMath::Clamp(RawY0 + 1, 0, Field.GridHeight - 1);

	const int32 I00 = Y0 * Field.GridWidth + X0;
	const int32 I10 = Y0 * Field.GridWidth + X1;
	const int32 I01 = Y1 * Field.GridWidth + X0;
	const int32 I11 = Y1 * Field.GridWidth + X1;

	const float H00 = Field.Cells[I00].BaseHeight + WaterDepthCells[I00];
	const float H10 = Field.Cells[I10].BaseHeight + WaterDepthCells[I10];
	const float H01 = Field.Cells[I01].BaseHeight + WaterDepthCells[I01];
	const float H11 = Field.Cells[I11].BaseHeight + WaterDepthCells[I11];

	const float H0 = FMath::Lerp(H00, H10, FracX);
	const float H1 = FMath::Lerp(H01, H11, FracX);
	return FMath::Lerp(H0, H1, FracY);
}

bool FWSFEnvironmentSimulator::SetWaterDamRect(
	const FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	bool bIntact)
{
	return SetHydraulicRect(Field, WorldMin, WorldMax, bIntact, true);
}

bool FWSFEnvironmentSimulator::SetHydraulicWallRect(
	const FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	bool bWall)
{
	return SetHydraulicRect(Field, WorldMin, WorldMax, bWall, false);
}

bool FWSFEnvironmentSimulator::SetHydraulicRect(
	const FWSFBattleField25D& Field,
	FVector2f A,
	FVector2f B,
	bool bEnabled,
	bool bDam)
{
	if (!Field.IsValidGrid())
	{
		return false;
	}

	// 先求世界坐标交集，再换算格号。直接夹紧两端会把场外相切的矩形压成边缘一格。
	auto ClipAxis = [&Field](float Start, float End, float Origin, int32 Count, int32& First, int32& Last)
	{
		const float Limit = Origin + Count * Field.CellSize;
		const float Lower = FMath::Max(Origin, FMath::Min(Start, End));
		const float Upper = FMath::Min(Limit, FMath::Max(Start, End));
		if (Start == End ? (Start < Origin || Start >= Limit) : (Lower >= Upper))
		{
			return false;
		}

		First = FMath::Clamp(FMath::FloorToInt((Lower - Origin) / Field.CellSize), 0, Count - 1);
		Last = FMath::Clamp(FMath::CeilToInt((Upper - Origin) / Field.CellSize) - 1, First, Count - 1);
		return true;
	};

	FIntPoint First;
	FIntPoint Last;
	if (!ClipAxis(A.X, B.X, Field.Origin2D.X, Field.GridWidth, First.X, Last.X)
		|| !ClipAxis(A.Y, B.Y, Field.Origin2D.Y, Field.GridHeight, First.Y, Last.Y))
	{
		return false;
	}

	EnsureSized(Field.GetNumCells());
	bool bChanged = false;
	for (int32 Y = First.Y; Y <= Last.Y; ++Y)
	{
		for (int32 X = First.X; X <= Last.X; ++X)
		{
			const int32 Index = Field.GetCellIndex(X, Y);
			FWSFCellElementState& Elem = ElementCells[Index];
			Activity[Index / ActivityBlockSize] |= CheckHazard;
			if (bDam)
			{
				bChanged |= Elem.bWaterDamBarrier != bEnabled;
				Elem.bWaterDamBarrier = bEnabled;
			}
			else
			{
				bChanged |= Elem.bHydraulicWall != bEnabled;
				Elem.bHydraulicWall = bEnabled;
			}
		}
	}

	if (bChanged)
	{
		WakeWaterCycle();
		RefreshHazardCosts(Field);
	}
	return bChanged;
}

bool FWSFEnvironmentSimulator::ReviewLightSources()
{
	if (!bReviewLight && !bElementViewExposed && !bElementRefExposed) { return false; }
	bReviewLight = false;
	const int32 NumCells = ElementCells.Num();
	PreviousEmitters.SetNumZeroed(NumCells);
	// 整层视图可能在任意时刻再次写入。新旧均空的块按字节略过；上次仍有光的块不能跳过灭灯。
	static constexpr uint8 EmptyCells[ActivityBlockSize * sizeof(FWSFCellElementState)] = {};
	static constexpr uint16 NoEmitters[ActivityBlockSize] = {};
	bool bChanged = false;
	for (int32 Block = 0; Block < Activity.Num(); ++Block)
	{
		uint8& Flags = Activity[Block];
		if (!bElementViewExposed && !(Flags & (CheckLight | WritableElement))) { continue; }
		Flags &= ~CheckLight;
		const int32 First = Block * ActivityBlockSize;
		const int32 End = First + FMath::Min(NumCells - First, ActivityBlockSize);
		if (bElementViewExposed && FMemory::Memcmp(ElementCells.GetData() + First, EmptyCells,
			SIZE_T(End - First) * sizeof(FWSFCellElementState)) == 0
			&& FMemory::Memcmp(PreviousEmitters.GetData() + First, NoEmitters, SIZE_T(End - First) * sizeof(uint16)) == 0)
		{
			continue;
		}
		for (int32 I = First; I < End; ++I)
		{
			// 与天气求解器保持相同的优先级。固定光源覆盖地表元素，非发光格的强度变化不影响照明。
			const auto& Cell = ElementCells[I];
			const uint16 Source = uint16(Cell.bStaticLightSource ? 257 : Cell.IsLuminous() ? Cell.Intensity + 1 : 0);
			bChanged |= Source != PreviousEmitters[I];
			PreviousEmitters[I] = Source;
		}
	}
	return bChanged;
}

void FWSFEnvironmentSimulator::SetStaticLightSource(
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY,
	bool bEnabled)
{
	if (!Field.IsValidCell(CellX, CellY))
	{
		return;
	}
	EnsureSized(Field.GetNumCells());
	FWSFCellElementState& Elem = ElementCells[Field.GetCellIndex(CellX, CellY)];
	if (Elem.bStaticLightSource != bEnabled)
	{
		Elem.bStaticLightSource = bEnabled;
		Activity[Field.GetCellIndex(CellX, CellY) / ActivityBlockSize] |= CheckLight;
		bReviewLight = true;
		++LightSourceRevision;
	}
}

FWSFEnvironmentStepResult FWSFEnvironmentSimulator::Step5Hz(
	const FWSFBattleField25D& Field,
	const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
	FWSFDeterministicRng& RandomStream,
	float DownwindFireSpreadBoost)
{
	FWSFEnvironmentStepResult Result;

	if (!Field.IsValidGrid())
	{
		return Result;
	}

	const int32 NumCells = Field.GetNumCells();
	EnsureSized(NumCells);
	if (WaterCycle.Config.bEnabled && (WaterCycle.GridWidth != Field.GridWidth || WaterCycle.GridHeight != Field.GridHeight
		|| WaterCycle.CellSize != Field.CellSize || WaterCycle.Origin2D != Field.Origin2D))
	{
		ClearWaterCycle();
	}
	InspectWritableCells();

	if (Toggles.bEnableHydrology && WaterCycle.Config.bEnabled)
	{
		RunWaterStep(Field, EnvState, 0.2, false, Result);
	}
	else if (Toggles.bEnableHydrology)
	{
		FWSFEnvironmentRows Rows(Field, &ActiveSpans);
		GatherActiveRows(Rows, WaterOrIce, FMath::Clamp(HydrologyConfig.FloodSubSteps, 0, 16));
		bool bHydroVisualChanged = false;
		bool bHydroTopologyChanged = false;
		HydrologySolver.StepActiveRows(
			Rows,
			Field,
			WaterDepthCells,
			ElementCells,
			EnvState,
			HydrologyConfig,
			bHydroVisualChanged,
			bHydroTopologyChanged,
			DefaultDeepWaterThreshold);

		Result.bVisualChanged |= bHydroVisualChanged;
		Result.bTopologyChanged |= bHydroTopologyChanged;
	}

	if (Toggles.bEnableElements)
	{
		FWSFEnvironmentRows Rows(Field, &ActiveSpans);
		// 暴雨能在任何低地凭空生泥，地形高度还可能在两刻之间改变，不能沿用上次的范围。
		if (!WaterCycle.Config.bEnabled && EnvState.AmbientWetness >= 0.5f) { Rows.UseFullGrid(); }
		GatherActiveRows(Rows, ElementOrTimer, 1);
		FWSFElementalStepParams StepParams = GetElementalStepParams();
		StepParams.DownwindFireSpreadBoost = DownwindFireSpreadBoost;

		bool bElemVisualChanged = false;
		bool bElemTopologyChanged = false;
		ElementalSolver.StepActiveRows(
			Rows,
			Field,
			WaterDepthCells,
			ElementCells,
			EnvState,
			TerrainPalette,
			RandomStream,
			StepParams,
			bElemVisualChanged,
			bElemTopologyChanged,
			GroundCover, WaterCycle.SoilMm, WaterCycle.RetainedMm, WaterCycle.Config.SoilCapacityMm);

		// 元素反应在水文之后执行。冰上油料起火会清掉冰位，本步的快照必须已同步冰厚。
		if (bElemTopologyChanged && WaterCycle.Config.Season.IsEnabled())
		{
			for (int32 Y = Rows.First; Y < Rows.End; ++Y)
			{
				const FIntPoint Range = Rows.Range(Y);
				for (int32 X = Range.X; X < Range.Y; ++X)
				{
					const int32 I = Field.GetCellIndex(X, Y);
					WaterCycle.Season.SyncIceCell(WaterCycle.Config.Season, I, WaterDepthCells[I], ElementCells[I].bFrozenSurface != 0);
				}
			}
		}
		Result.bVisualChanged |= bElemVisualChanged;
		Result.bTopologyChanged |= bElemTopologyChanged;
	}

	UpdateHazardCosts(-1.0f, -1.0f, false);
	return Result;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

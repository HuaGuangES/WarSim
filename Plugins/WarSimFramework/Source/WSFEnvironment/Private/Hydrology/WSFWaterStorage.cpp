// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentSimulator.h"

#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterStorage
{
	static bool Matches(const FWSFWaterState& State, const FWSFBattleField25D& Field)
	{
		return State.Config.bEnabled && Field.IsValidGrid() && Field.GridWidth == State.GridWidth
			&& Field.GridHeight == State.GridHeight && Field.CellSize == State.CellSize && Field.Origin2D == State.Origin2D;
	}
}

void FWSFEnvironmentSimulator::InvalidateLandChanges()
{
	// 复位或换配置时，即使下一次显示前又走了一个环境步，也不能把新图的增量套到旧图上。
	LandRevision += 2;
	LandChanges.Reset();
	LastTintChanges.Reset();
}

void FWSFEnvironmentSimulator::ClearWaterCycle()
{
	InvalidateLandChanges();
	if (!WaterCycle.Config.bEnabled) { return; }
	for (auto& Flags : Activity) { Flags &= ~LandTransfer; }
	if (MuddyCells > 0)
	{
		for (auto& Flags : Activity) { Flags |= CheckHazard; }
		bHazardCostsDirty = true;
	}
	MuddyCells = 0;
	ExposedMud.Empty();
	WeatherLedgers.Empty();
	WaterWorkStats = {};
	WaterCycle = FWSFWaterState();
	Resting.Reset();
	WakeWaterCycle();
}

bool FWSFEnvironmentSimulator::ConfigureWaterCycle(const FWSFBattleField25D& Field, const FWSFWaterCycleConfig& Config, FString& Error)
{
	if (!Config.Validate(Field, Error)) { return false; }
	if (!Config.bEnabled)
	{
		ClearWaterCycle();
		RefreshHazardCosts(Field);
		return true;
	}
	const int32 N = Field.GetNumCells();
	for (int32 I = 0; I < N; ++I)
	{
		const float Depth = GetWaterDepth(I);
		if (Depth < 0.f || !FMath::IsFinite(Depth + Field.Cells[I].BaseHeight))
		{
			Error = FString::Printf(TEXT("第 %d 格缺少有效的高程或水深"), I);
			return false;
		}
	}
	// 配置允许直接取自本实例。先复制再清理旧状态，避免重新配置时使输入引用失效。
	FWSFWaterCycleConfig Settings = Config;
	EnsureSized(N);
	ClearWaterCycle();
	WaterCycle.Config = MoveTemp(Settings);
	const auto& C = WaterCycle.Config;
	WaterCycle.GridWidth = Field.GridWidth;
	WaterCycle.GridHeight = Field.GridHeight;
	WaterCycle.Origin2D = Field.Origin2D;
	WaterCycle.CellSize = Field.CellSize;
	WaterCycle.SoilMm.SetNumUninitialized(N);
	WaterCycle.Riverbed.SetNumUninitialized(N);
	WaterCycle.RetainedMm.SetNumZeroed(N);
	WaterCycle.RemainderMm.SetNumZeroed(N);
	WaterCycle.Muddy.SetNumZeroed(N);
	ExposedMud.Init(false, N);
	double Surface = 0.0, Soil = 0.0;
	for (int32 I = 0; I < N; ++I)
	{
		const int32 Slot = Field.Cells[I].TerrainPaletteIndex;
		const bool bRiver = WaterDepthCells[I] > 0.f;
		const bool bSoil = !bRiver && (!C.InfiltrationScales.IsValidIndex(Slot) || C.InfiltrationScales[Slot] > 0.f);
		WaterCycle.Riverbed[I] = uint8(bRiver);
		WaterCycle.SoilMm[I] = bSoil ? C.SoilCapacityMm * C.InitialSaturation : 0.0f;
		if (bRiver) { Activity[I / ActivityBlockSize] |= WaterOrIce; }
		if (bSoil && C.SoilCapacityMm > 0.f && C.InitialSaturation >= C.MudThreshold)
		{
			WaterCycle.Muddy[I] = 1;
			Activity[I / ActivityBlockSize] |= CheckHazard;
		}
		Surface += WaterDepthCells[I];
		Soil += WaterCycle.SoilMm[I];
	}
	const double Area = double(Field.CellSize) * Field.CellSize / 10000.0;
	auto& Budget = WaterCycle.Budget;
	Budget.SurfaceM3 = Surface * Area * 0.01;
	Budget.SoilM3 = Soil * Area * 0.001;
	WaterCycle.Supply.Initialize(C.Supply);
	WaterCycle.Season.Initialize(C.Season, WaterDepthCells, ElementCells);
	Budget.GroundwaterM3 = WaterCycle.Supply.TotalM3();
	Budget.InitialM3 = Budget.SurfaceM3 + Budget.SoilM3 + Budget.GroundwaterM3;
	Budget.UpdateResidual();
	if (C.InitialSaturation >= C.FieldCapacity && C.DrainageMmPerHour > 0.f)
	{
		for (auto& Flags : Activity) { Flags |= LandTransfer; }
	}
	RefreshHazardCosts(Field);
	return true;
}

bool FWSFEnvironmentSimulator::SetGateOpening(int32 Id, float Opening)
{
	if (!WaterCycle.Config.bEnabled || !WaterCycle.Config.Works.SetGateOpening(Id, Opening)) { return false; }
	WakeWaterCycle();
	return true;
}

bool FWSFEnvironmentSimulator::BreachDam(int32 Id)
{
	if (!WaterCycle.Config.bEnabled || !WaterCycle.Config.Works.BreachDam(Id)) { return false; }
	WakeWaterCycle();
	return true;
}

bool FWSFEnvironmentSimulator::BreachDams(const FWSFBattleField25D& Field, FVector2f WorldMin, FVector2f WorldMax)
{
	if (!WSFWaterStorage::Matches(WaterCycle, Field)
		|| !WaterCycle.Config.Works.BreachDams(Field, WorldMin, WorldMax)) { return false; }
	WakeWaterCycle();
	return true;
}

bool FWSFEnvironmentSimulator::SetWaterWeather(const FWSFWaterWeather& Weather)
{
	if (!WaterCycle.Config.bEnabled || !Weather.IsValid()) { return false; }
	WaterCycle.Config.Weather = Weather;
	WakeWaterCycle();
	return true;
}

bool FWSFEnvironmentSimulator::SetWaterBoundaries(const FWSFBattleField25D& Field, const TArray<FWSFWaterBoundary>& Boundaries)
{
	if (!WSFWaterStorage::Matches(WaterCycle, Field)) { return false; }
	FWSFWaterCycleConfig Updated = WaterCycle.Config;
	Updated.Boundaries = Boundaries;
	FString Error;
	if (!Updated.Validate(Field, Error)) { return false; }
	WaterCycle.Config.Boundaries = MoveTemp(Updated.Boundaries);
	WakeWaterCycle();
	return true;
}

bool FWSFEnvironmentSimulator::CaptureWaterState(FWSFWaterState& Out) const
{
	if (!WaterCycle.Config.bEnabled) { return false; }
	Out = WaterCycle;
	Out.DepthCm = WaterDepthCells;
	Out.Season.SyncIce(Out.Config.Season, WaterDepthCells, ElementCells);
	Out.Frozen.SetNumUninitialized(ElementCells.Num());
	for (int32 I = 0; I < ElementCells.Num(); ++I)
	{
		Out.Frozen[I] = uint8(ElementCells[I].bFrozenSurface);
	}
	// 旧版调用方可能在两次环境步之间直接改写可写水深视图。
	if (bWaterViewExposed)
	{
		double Total = 0.0;
		for (float Depth : WaterDepthCells) { Total += Depth; }
		// 与 RunWaterStep 的换算次序一致。非整数米格长不能因导出时二次舍入而产生虚假的外部来水。
		const double Actual = Total * (double(Out.CellSize) * Out.CellSize / 1.e6);
		Out.Budget.ExternalM3 += Actual - Out.Budget.SurfaceM3;
		Out.Budget.SurfaceM3 = Actual;
		Out.Budget.UpdateResidual();
	}
	return true;
}

bool FWSFEnvironmentSimulator::RestoreWaterState(const FWSFBattleField25D& Field, const FWSFWaterState& State, FString& Error)
{
	if (!State.Validate(Field, Error)) { return false; }
	TArray<uint8> Blocks;
	BuildWaterRestoreBlocks(State, Blocks);
	ApplyWaterRestore(Field, State, Blocks);
	return true;
}

bool FWSFEnvironmentSimulator::EnableWaterSeason(const FWSFBattleField25D& Field, FString& Error)
{
	if (!WSFWaterStorage::Matches(WaterCycle, Field) || Field.GetNumCells() != WaterDepthCells.Num())
	{
		Error = TEXT("季节过程需要匹配当前地形的水循环。");
		return false;
	}
	auto& Season = WaterCycle.Config.Season;
	if (Season.IsEnabled()) { return true; }
	auto Enabled = Season;
	Enabled.bEnabled = true;
	if (!Enabled.Validate(Field, Error)) { return false; }
	Season = Enabled;
	WaterCycle.Season.Initialize(Season, WaterDepthCells, ElementCells);
	WakeWaterCycle();
	return true;
}

bool FWSFEnvironmentSimulator::CaptureWaterCheckpoint(const FWSFBattleField25D& Field,
	FWSFWaterCheckpoint& Out, FString& Error) const
{
	FWSFWaterCheckpoint New;
	if (!CaptureWaterState(New.State))
	{
		Error = TEXT("未启用水循环，无法建立水情回退点");
		return false;
	}
	if (!New.State.Validate(Field, Error)) { return false; }
	BuildWaterRestoreBlocks(New.State, New.Blocks);
	Out = MoveTemp(New);
	return true;
}

bool FWSFEnvironmentSimulator::RestoreWaterCheckpoint(const FWSFBattleField25D& Field,
	const FWSFWaterCheckpoint& Checkpoint, FString& Error)
{
	Error.Reset();
	// 回退点不接受外部数组。仍要拒绝空对象、已移动对象及换图后尺寸或原点不同的场地。
	if (!WSFWaterStorage::Matches(Checkpoint.State, Field) || Checkpoint.State.DepthCm.Num() != Field.GetNumCells()
		|| Checkpoint.Blocks.Num() != FMath::DivideAndRoundUp(Field.GetNumCells(), ActivityBlockSize))
	{
		Error = TEXT("水情回退点与当前地形不匹配");
		return false;
	}
	ApplyWaterRestore(Field, Checkpoint.State, Checkpoint.Blocks);
	return true;
}

void FWSFEnvironmentSimulator::BuildWaterRestoreBlocks(const FWSFWaterState& State, TArray<uint8>& Out)
{
	Out.Init(0, FMath::DivideAndRoundUp(State.DepthCm.Num(), ActivityBlockSize));
	const double Holding = double(State.Config.SoilCapacityMm) * State.Config.FieldCapacity;
	for (int32 I = 0; I < State.DepthCm.Num(); ++I)
	{
		auto& Flags = Out[I / ActivityBlockSize];
		if (State.DepthCm[I] > 0.f || State.Frozen[I]) { Flags |= WaterOrIce; }
		if (State.Muddy[I]) { Flags |= CheckHazard; }
		if (State.SoilMm[I] > Holding || State.RetainedMm[I] > 0.f || (!State.Riverbed[I] && State.DepthCm[I] > 0.f))
		{
			Flags |= LandTransfer;
		}
	}
}

void FWSFEnvironmentSimulator::ApplyWaterRestore(const FWSFBattleField25D& Field,
	const FWSFWaterState& State, TConstArrayView<uint8> Blocks)
{
	EnsureSized(Field.GetNumCells());
	InvalidateLandChanges();
	// 保留旧活动标志直到危险代价刷新，退干的河床、解除的冰层和消失的泥地都要被覆盖。
	// 裸可写视图可绕开活动位。对这类格还原冰位时不能假设它们仍为干地。
	static constexpr uint8 Dry[ActivityBlockSize] = {};
	for (int32 Block = 0; Block < Activity.Num(); ++Block)
	{
		const int32 Begin = Block * ActivityBlockSize;
		const int32 Count = FMath::Min(ActivityBlockSize, Field.GetNumCells() - Begin);
		auto& Flags = Activity[Block];
		Flags = (Flags & ~LandTransfer) | Blocks[Block];
		if (MuddyCells > 0 && FMemory::Memcmp(WaterCycle.Muddy.GetData() + Begin, Dry, Count))
		{
			Flags |= CheckHazard;
		}
		if (bElementViewExposed || (Flags & (WaterOrIce | WritableElement)))
		{
			for (int32 I = Begin; I < Begin + Count; ++I) { ElementCells[I].bFrozenSurface = State.Frozen[I]; }
		}
	}
	MuddyCells = 0;
	ExposedMud.Init(false, Field.GetNumCells());
	Resting.Reset();
	WakeWaterCycle();
	// 复用求解器各图层已分配的容量。深度直接写权威数组，不再构造第二份水深和冰面数组。
	WaterDepthCells = State.DepthCm;
	WaterCycle.GridWidth = State.GridWidth;
	WaterCycle.GridHeight = State.GridHeight;
	WaterCycle.CellSize = State.CellSize;
	WaterCycle.Origin2D = State.Origin2D;
	WaterCycle.Budget = State.Budget;
	WaterCycle.Config = State.Config;
	WaterCycle.Supply = State.Supply;
	// 空数组赋值可能沿用原容量。回到未启用季节的快照时，同时归还整张冰厚层。
	if (!State.Config.Season.IsEnabled()) { WaterCycle.Season.IceCm.Empty(); }
	WaterCycle.Season = State.Season;
	WaterCycle.SoilMm = State.SoilMm;
	WaterCycle.RetainedMm = State.RetainedMm;
	WaterCycle.RemainderMm = State.RemainderMm;
	WaterCycle.Muddy = State.Muddy;
	WaterCycle.Riverbed = State.Riverbed;
	RefreshHazardCosts(Field);
}

void FWSFEnvironmentSimulator::VisitWaterCellRanges(TFunctionRef<void(int32, int32)> Visit) const
{
	if (WaterDepthCells.IsEmpty()) { return; }
	if (bWaterViewExposed || bElementViewExposed)
	{
		Visit(0, WaterDepthCells.Num());
		return;
	}
	for (int32 Block = 0; Block < Activity.Num(); )
	{
		constexpr uint8 Candidate = WaterOrIce | WritableElement;
		if (!(Activity[Block] & Candidate)) { ++Block; continue; }
		const int32 Begin = Block * ActivityBlockSize;
		do { ++Block; } while (Block < Activity.Num() && (Activity[Block] & Candidate));
		Visit(Begin, Block == Activity.Num() ? WaterDepthCells.Num() : Block * ActivityBlockSize);
	}
}

bool FWSFEnvironmentSimulator::AdvanceWaterPeriod(const FWSFBattleField25D& Field, const FWSFBattleEnvironmentState& Environment,
	float Seconds, FString& Error)
{
	Error.Reset();
	if (!WSFWaterStorage::Matches(WaterCycle, Field) || !FMath::IsFinite(Seconds) || Seconds <= 0.f || !Toggles.bEnableHydrology)
	{
		Error = TEXT("推进水情需要已启用的水循环、相符的场地和有限正时长");
		return false;
	}
	InspectWritableCells();
	FWSFEnvironmentStepResult Result;
	RunWaterStep(Field, Environment, Seconds, true, Result);
	UpdateHazardCosts(-1.f, -1.f, false);
	return true;
}

float FWSFEnvironmentSimulator::GetSoilSaturation(int32 CellIndex) const
{
	const float Capacity = WaterCycle.Config.SoilCapacityMm;
	return Capacity > 0.f && WaterCycle.SoilMm.IsValidIndex(CellIndex) ? WaterCycle.SoilMm[CellIndex] / Capacity : 0.f;
}

bool FWSFEnvironmentSimulator::IsMuddy(int32 CellIndex) const
{
	return WaterCycle.Muddy.IsValidIndex(CellIndex) && WaterCycle.Muddy[CellIndex] != 0
		&& !HasWater(CellIndex) && !GetCellElement(CellIndex).BlocksLiquidFlow();
}

void FWSFEnvironmentSimulator::TrackExternalWater(int32 Index, float NewValue)
{
	auto& Budget = WaterCycle.Budget;
	const double Change = (double(NewValue) - WaterDepthCells[Index]) * WaterCycle.CellSize * WaterCycle.CellSize / 1.e6;
	WaterCycle.Season.SyncIceCell(WaterCycle.Config.Season, Index, NewValue, ElementCells[Index].bFrozenSurface);
	Budget.ExternalM3 += Change;
	Budget.SurfaceM3 += Change;
	Budget.UpdateResidual();
	if (NewValue > 0.f && !WaterCycle.Riverbed[Index]) { Activity[Index / ActivityBlockSize] |= LandTransfer; }
	WakeWaterCycle();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

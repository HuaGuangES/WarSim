// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFWaterCycle.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "WSFEnvironmentSimulator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterCycle)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterData
{
	static bool Nonnegative(double Value) { return FMath::IsFinite(Value) && Value >= 0.0; }
	static bool Ratio(float Value) { return Nonnegative(Value) && Value <= 1.0f; }

	static bool Validate(const FWSFWaterCycleConfig& Config, int32 Width, int32 Height, FString& Error)
	{
		if (!Config.Weather.IsValid() || !Nonnegative(Config.SoilCapacityMm) || !Ratio(Config.InitialSaturation)
			|| !Nonnegative(Config.InfiltrationMmPerHour) || !Ratio(Config.FieldCapacity)
			|| !Nonnegative(Config.DrainageMmPerHour) || !Nonnegative(Config.RetentionMm)
			|| !Ratio(Config.MudThreshold) || Config.MudThreshold <= 0.f || !Nonnegative(Config.MudCost))
		{
			Error = TEXT("水循环参数无效，请检查降雨、蒸散、土壤容量、饱和度和泥泞阈值");
			return false;
		}
		if (Config.InfiltrationScales.Num() > 256 || Config.InfiltrationScales.ContainsByPredicate(
			[](float Scale) { return !Nonnegative(Scale); }))
		{
			Error = TEXT("地表入渗倍率必须为有限非负数，最多支持 256 种主地表");
			return false;
		}
		for (int32 I = 0; I < Config.Boundaries.Num(); ++I)
		{
			const auto& B = Config.Boundaries[I];
			if (B.First.X < 0 || B.First.Y < 0 || B.First.X > B.Last.X || B.First.Y > B.Last.Y
				|| B.Last.X >= Width || B.Last.Y >= Height || !Nonnegative(B.FlowM3PerSecond)
				|| !FMath::IsFinite(B.WaterLevelCm))
			{
				Error = FString::Printf(TEXT("第 %d 个水文边界的格号、流量或水位无效"), I + 1);
				return false;
			}
		}
		return Config.Works.Validate(Width, Height, Error) && Config.Season.Validate(Width, Height, Error)
			&& Config.Supply.Validate(Width, Height, Error);
	}

	// 收支使用双精度。先规范化零值，再按校验器约定的小端字节序写入。
	static void AddVolume(FWSFChecksum& Sum, double Value)
	{
		uint64 Bits = 0;
		if (Value != 0.0) { FMemory::Memcpy(&Bits, &Value, sizeof(Bits)); }
		Sum.AddUInt64(Bits);
	}

	template<typename ReadIce>
	static void Append(const FWSFWaterState& State, TConstArrayView<float> Depth, ReadIce Frozen, FWSFChecksum& Sum)
	{
		if (!State.Config.bEnabled) { return; }
		State.Config.AppendChecksum(Sum);
		Sum.AddInt32(State.GridWidth);
		Sum.AddInt32(State.GridHeight);
		Sum.AddFloat(State.CellSize);
		Sum.AddVector2f(State.Origin2D);
		for (int32 I = 0; I < Depth.Num(); ++I)
		{
			Sum.AddFloat(Depth[I]);
			Sum.AddFloat(State.SoilMm[I]);
			Sum.AddFloat(State.RetainedMm[I]);
			Sum.AddFloat(State.RemainderMm[I]);
			Sum.AddUInt8(Frozen(I));
			Sum.AddUInt8(State.Muddy[I]);
			Sum.AddUInt8(State.Riverbed[I]);
		}
		State.Budget.AppendChecksum(Sum);
		State.Supply.AppendChecksum(Sum);
		State.Season.AppendChecksum(Sum);
	}
}

bool FWSFWaterWeather::IsValid() const
{
	return WSFWaterData::Nonnegative(RainMmPerHour) && WSFWaterData::Nonnegative(EvaporationMmPerHour)
		&& WSFWaterData::Nonnegative(TimeScale) && WSFWaterData::Nonnegative(SnowMmPerHour)
		&& FMath::IsFinite(TemperatureC);
}

bool FWSFWaterCycleConfig::Validate(const FWSFBattleField25D& Field, FString& Error) const
{
	Error.Reset();
	if (!Field.IsValidGrid() || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN())
	{
		Error = TEXT("水循环需要有效的场地尺寸、格长与原点");
		return false;
	}
	return !bEnabled || WSFWaterData::Validate(*this, Field.GridWidth, Field.GridHeight, Error);
}

void FWSFWaterCycleConfig::AppendChecksum(FWSFChecksum& Sum) const
{
	Sum.AddBool(bEnabled);
	if (!bEnabled) { return; }
	Sum.AddFloat(Weather.RainMmPerHour);
	Sum.AddFloat(Weather.EvaporationMmPerHour);
	Sum.AddFloat(Weather.TimeScale);
	Sum.AddBool(Weather.bUseBattleWeather);
	Sum.AddFloat(SoilCapacityMm);
	Sum.AddFloat(InitialSaturation);
	Sum.AddFloat(InfiltrationMmPerHour);
	Sum.AddInt32(InfiltrationScales.Num());
	for (float Scale : InfiltrationScales) { Sum.AddFloat(Scale); }
	Sum.AddFloat(FieldCapacity);
	Sum.AddFloat(DrainageMmPerHour);
	Sum.AddFloat(RetentionMm);
	Sum.AddFloat(MudThreshold);
	Sum.AddFloat(MudCost);
	Sum.AddInt32(Boundaries.Num());
	for (const auto& B : Boundaries)
	{
		Sum.AddInt32(B.First.X);
		Sum.AddInt32(B.First.Y);
		Sum.AddInt32(B.Last.X);
		Sum.AddInt32(B.Last.Y);
		Sum.AddBool(B.bOutlet);
		Sum.AddFloat(B.FlowM3PerSecond);
		Sum.AddBool(B.bLimitLevel);
		Sum.AddFloat(B.WaterLevelCm);
	}
	// 没有启用扩展的旧地图保持原来的指纹序列。
	if (Weather.SnowMmPerHour != 0.f || Weather.TemperatureC != 10.f)
	{
		Sum.AddFloat(Weather.SnowMmPerHour);
		Sum.AddFloat(Weather.TemperatureC);
	}
	Supply.AppendChecksum(Sum);
	Works.AppendChecksum(Sum);
	Season.AppendChecksum(Sum);
}

void FWSFWaterBudget::UpdateResidual()
{
	ResidualM3 = InitialM3 + RainM3 + InflowM3 + ExternalM3 - EvaporationM3 - DrainageM3 - OutflowM3
		- SurfaceM3 - SoilM3 - RetainedM3 - RemainderM3
		+ SnowfallM3 - SnowM3 - GroundwaterM3 - TranspirationM3 - ConsumptionM3;
}

bool FWSFWaterBudget::HasExtendedVolumes() const
{
	return SnowfallM3 != 0.0 || SnowM3 != 0.0 || SnowmeltM3 != 0.0 || GroundwaterM3 != 0.0
		|| RechargeM3 != 0.0 || SpringM3 != 0.0 || IrrigationM3 != 0.0 || TranspirationM3 != 0.0 || ConsumptionM3 != 0.0;
}

void FWSFWaterBudget::AppendChecksum(FWSFChecksum& Sum) const
{
	for (const double Volume : { InitialM3, RainM3, InflowM3, ExternalM3, EvaporationM3, DrainageM3, OutflowM3,
		SurfaceM3, SoilM3, RetainedM3, RemainderM3, ResidualM3 })
	{
		WSFWaterData::AddVolume(Sum, Volume);
	}
	if (HasExtendedVolumes())
	{
		for (double Value : { SnowfallM3, SnowM3, SnowmeltM3, GroundwaterM3, RechargeM3, SpringM3,
			IrrigationM3, TranspirationM3, ConsumptionM3 })
		{
			WSFWaterData::AddVolume(Sum, Value);
		}
	}
}

bool FWSFWaterState::HasExtendedState() const
{
	const FWSFWaterSeasonConfig Defaults;
	return !Config.Supply.IsEmpty() || !Config.Works.IsEmpty() || Config.Weather.SnowMmPerHour != 0.f
		|| Config.Weather.TemperatureC != 10.f || Budget.HasExtendedVolumes() || !Season.IceCm.IsEmpty()
		|| !FWSFWaterSeasonConfig::StaticStruct()->CompareScriptStruct(&Config.Season, &Defaults, 0);
}

bool FWSFWaterState::Validate(FString& Error) const
{
	Error.Reset();
	const int32 N = WSFGridDimensions::CheckedBattleCellCount(GridWidth, GridHeight);
	if (!Config.bEnabled || !N || !FMath::IsFinite(CellSize) || CellSize <= KINDA_SMALL_NUMBER || Origin2D.ContainsNaN()
		|| DepthCm.Num() != N || SoilMm.Num() != N || RetainedMm.Num() != N || RemainderMm.Num() != N
		|| Muddy.Num() != N || Frozen.Num() != N || Riverbed.Num() != N)
	{
		Error = TEXT("水情快照未启用或网格与水层尺寸不一致");
		return false;
	}
	if (!WSFWaterData::Validate(Config, GridWidth, GridHeight, Error)
		|| !Season.Validate(Config.Season, N, Error) || !Supply.Validate(Config.Supply, Error)) { return false; }
	for (double Value : { Budget.SnowfallM3, Budget.SnowM3, Budget.SnowmeltM3, Budget.GroundwaterM3,
		Budget.RechargeM3, Budget.SpringM3, Budget.IrrigationM3, Budget.TranspirationM3, Budget.ConsumptionM3 })
	{
		if (!WSFWaterData::Nonnegative(Value)) { Error = TEXT("扩展水量收支无效"); return false; }
	}
	double Depth = 0.0, Soil = 0.0, Retained = 0.0, Remainder = 0.0;
	for (int32 I = 0; I < N; ++I)
	{
		if (!WSFWaterData::Nonnegative(DepthCm[I]) || !WSFWaterData::Nonnegative(SoilMm[I]) || SoilMm[I] > Config.SoilCapacityMm
			|| !WSFWaterData::Nonnegative(RetainedMm[I]) || RetainedMm[I] > Config.RetentionMm
			|| !FMath::IsFinite(RemainderMm[I]) || Muddy[I] > 1 || Frozen[I] > 1 || Riverbed[I] > 1
			|| (Config.Season.IsEnabled() && !Season.IsIceValid(Config.Season, I, DepthCm[I], Frozen[I] != 0)))
		{
			Error = FString::Printf(TEXT("水情快照第 %d 格的水量或标志无效"), I);
			return false;
		}
		Depth += DepthCm[I];
		Soil += SoilMm[I];
		Retained += RetainedMm[I];
		Remainder += RemainderMm[I];
	}
	const double Area = double(CellSize) * CellSize / 10000.0;
	auto Close = [](double A, double B)
	{
		return FMath::IsFinite(A) && FMath::IsFinite(B)
			&& FMath::Abs(A - B) <= 1.e-6 + 1.e-9 * FMath::Max(FMath::Abs(A), FMath::Abs(B));
	};
	// 地下水和积雪各自闭合，避免用一笔被篡改的内部转移抵消另一笔。
	double InitialGround = 0.0, Consumed = 0.0, Irrigated = 0.0, Transpired = 0.0;
	for (const auto& A : Config.Supply.Aquifers) { InitialGround += A.InitialM3; }
	for (const auto& Use : Supply.Uses)
	{
		Consumed += Use.ConsumptionM3;
		Irrigated += Use.IrrigationM3;
		Transpired += Use.TranspirationM3;
	}
	FWSFWaterBudget Check = Budget;
	Check.UpdateResidual();
	if (!WSFWaterData::Nonnegative(Budget.InitialM3) || !WSFWaterData::Nonnegative(Budget.RainM3)
		|| !WSFWaterData::Nonnegative(Budget.InflowM3) || !WSFWaterData::Nonnegative(Budget.OutflowM3)
		|| !WSFWaterData::Nonnegative(Budget.DrainageM3) || !WSFWaterData::Nonnegative(Budget.EvaporationM3)
		|| !Close(Depth * Area * 0.01, Budget.SurfaceM3) || !Close(Soil * Area * 0.001, Budget.SoilM3)
		|| !Close(Retained * Area * 0.001, Budget.RetainedM3) || !Close(Remainder * Area * 0.001, Budget.RemainderM3)
		|| !Close(Season.SnowMm * N * Area * 0.001, Budget.SnowM3) || !Close(Supply.TotalM3(), Budget.GroundwaterM3)
		|| !Close(Budget.SnowfallM3, Budget.SnowM3 + Budget.SnowmeltM3)
		|| !Close(InitialGround + Budget.RechargeM3, Budget.GroundwaterM3 + Budget.SpringM3 + Irrigated + Consumed)
		|| !Close(Irrigated, Budget.IrrigationM3) || !Close(Consumed, Budget.ConsumptionM3)
		|| !Close(Transpired, Budget.TranspirationM3) || !Close(Check.ResidualM3, Budget.ResidualM3))
	{
		Error = TEXT("水情快照的实际储水量与累计收支不匹配");
		return false;
	}
	return true;
}

bool FWSFWaterState::Validate(const FWSFBattleField25D& Field, FString& Error) const
{
	if (!Field.IsValidGrid() || GridWidth != Field.GridWidth || GridHeight != Field.GridHeight
		|| CellSize != Field.CellSize || Origin2D != Field.Origin2D)
	{
		Error = TEXT("水情快照与当前地形的尺寸、格长或原点不符");
		return false;
	}
	return Validate(Error);
}

void FWSFWaterState::AppendChecksum(FWSFChecksum& Sum) const
{
	WSFWaterData::Append(*this, DepthCm, [this](int32 I) { return Frozen[I]; }, Sum);
}

void FWSFEnvironmentSimulator::AppendWaterCycleChecksum(FWSFChecksum& Sum) const
{
	WSFWaterData::Append(WaterCycle, WaterDepthCells,
		[this](int32 I) { return uint8(ElementCells[I].bFrozenSurface); }, Sum);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFWaterSeason.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "WSFEnvironmentRows.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterSeason)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFWaterSeasonConfig::Validate(const FWSFBattleField25D& Field, FString& Error) const
{
	if (!Field.IsValidGrid())
	{
		Error = TEXT("季节水文需要有效的地形网格");
		return false;
	}
	return Validate(Field.GridWidth, Field.GridHeight, Error);
}

bool FWSFWaterSeasonConfig::Validate(int32 Width, int32 Height, FString& Error) const
{
	if (!IsEnabled()) { return true; }
	auto ValidRate = [](float Value) { return FMath::IsFinite(Value) && Value >= 0.f; };
	if (!WSFGridDimensions::CheckedBattleCellCount(Width, Height) || !ValidRate(SeasonHours)
		|| !FMath::IsFinite(SpringOffsetC) || !FMath::IsFinite(SummerOffsetC)
		|| !FMath::IsFinite(AutumnOffsetC) || !FMath::IsFinite(WinterOffsetC)
		|| !ValidRate(SnowMeltMmPerDegreeHour) || !ValidRate(IceGrowthCmPerDegreeHour) || !ValidRate(IceMeltCmPerDegreeHour)
		|| !FMath::IsFinite(FreezeThicknessCm) || FreezeThicknessCm < 0.001f)
	{
		Error = TEXT("季节水文需要有效格数、有限温度、非负季长和冻融速率，冰封厚度应至少为 0.001 厘米");
		return false;
	}
	return true;
}

void FWSFWaterSeasonConfig::AppendChecksum(FWSFChecksum& Sum) const
{
	// 季节关闭时不追加字段，既有快照和战斗回放沿用原指纹。
	if (!IsEnabled()) { return; }
	Sum.AddBool(bEnabled);
	Sum.AddFloat(SeasonHours);
	Sum.AddFloat(SpringOffsetC);
	Sum.AddFloat(SummerOffsetC);
	Sum.AddFloat(AutumnOffsetC);
	Sum.AddFloat(WinterOffsetC);
	Sum.AddFloat(SnowMeltMmPerDegreeHour);
	Sum.AddFloat(IceGrowthCmPerDegreeHour);
	Sum.AddFloat(IceMeltCmPerDegreeHour);
	Sum.AddFloat(FreezeThicknessCm);
}

void FWSFWaterSeasonState::Initialize(const FWSFWaterSeasonConfig& Config, TConstArrayView<float> DepthCm,
	TConstArrayView<FWSFCellElementState> Elements)
{
	*this = FWSFWaterSeasonState();
	if (!Config.IsEnabled()) { return; }
	IceCm.Init(0.f, DepthCm.Num());
	SyncIce(Config, DepthCm, Elements);
}

bool FWSFWaterSeasonState::Validate(const FWSFWaterSeasonConfig& Config, int32 NumCells, FString& Error) const
{
	const double Year = double(Config.SeasonHours) * 4.0;
	if (!Config.IsEnabled())
	{
		if (IceCm.IsEmpty() && YearHour == 0.0 && SnowMm == 0.0) { return true; }
		Error = TEXT("已关闭季节水文的快照含积雪、冰厚或季节进度");
		return false;
	}
	if (NumCells <= 0 || IceCm.Num() != NumCells || !FMath::IsFinite(SnowMm) || SnowMm < 0.0
		|| !FMath::IsFinite(YearHour) || YearHour < 0.0 || (Year > 0.0 ? YearHour >= Year : YearHour != 0.0)
		|| IceCm.ContainsByPredicate([](double Cm) { return !FMath::IsFinite(Cm) || Cm < 0.f; }))
	{
		Error = TEXT("快照中的积雪、季节进度或逐格冰层无效");
		return false;
	}
	return true;
}

bool FWSFWaterSeasonState::IsIceValid(const FWSFWaterSeasonConfig& Config, int32 Index, float DepthCm, bool bFrozen) const
{
	if (!Config.IsEnabled()) { return true; }
	if (!IceCm.IsValidIndex(Index)) { return false; }
	const double Thickness = IceCm[Index];
	// 显式冰位可由技能写入。当水被直接抽浅时，厚度削减到实际水深，下一次水面阶段清理干格。
	return Thickness >= 0.f && Thickness <= DepthCm && (bFrozen
		? Thickness >= FMath::Min(DepthCm, Config.FreezeThicknessCm)
		: Thickness < Config.FreezeThicknessCm);
}

void FWSFWaterSeasonState::AppendChecksum(FWSFChecksum& Sum) const
{
	if (IceCm.IsEmpty()) { return; }
	for (double Value : { SnowMm, YearHour })
	{
		uint64 Bits = 0;
		if (Value != 0.0) { FMemory::Memcpy(&Bits, &Value, sizeof(Bits)); }
		Sum.AddUInt64(Bits);
	}
	Sum.AddInt32(IceCm.Num());
	for (double Thickness : IceCm)
	{
		uint64 Bits = 0;
		if (Thickness != 0.0) { FMemory::Memcpy(&Bits, &Thickness, sizeof(Bits)); }
		Sum.AddUInt64(Bits);
	}
}

double FWSFWaterSeasonChanges::Apply(double Initial, double Upper) const
{
	// 任意一串带上下限的增减都等价于先平移再裁剪。用两个端点求整年的裁剪范围，
	// 第一年后再次输入只能沿净变化方向移动，因而能一次结算其余整年，耗时与跳过的年数无关。
	double Value = Initial;
	if (YearEnd > 0)
	{
		double Low = 0.0, High = Upper, Net = 0.0;
		for (int32 I = 0; I < YearEnd; ++I)
		{
			Net += Deltas[I];
			Low = FMath::Clamp(Low + Deltas[I], 0.0, Upper);
			High = FMath::Clamp(High + Deltas[I], 0.0, Upper);
		}
		Value = FMath::Clamp(Value + Net, Low, High);
		if (WholeYears > 1.0) { Value = FMath::Clamp(Value + (WholeYears - 1.0) * Net, Low, High); }
	}
	for (int32 I = YearEnd; I < Count; ++I)
	{
		Value = FMath::Clamp(Value + Deltas[I], 0.0, Upper);
	}
	return Value;
}

double FWSFWaterSeasonState::Advance(const FWSFWaterSeasonConfig& Config, double Hours, double TemperatureC, double SnowMmPerHour)
{
	IceChanges = {};
	bAllowNeighborHeat = false;
	if (!Config.IsEnabled() || Hours <= 0.0) { return 0.0; }

	FWSFWaterSeasonChanges SnowChanges;
	bool bCanMelt = false;
	auto Append = [&](double Duration, double Celsius)
	{
		const double MeltRate = FMath::Max(0.0, Celsius) * Config.SnowMeltMmPerDegreeHour;
		bCanMelt |= MeltRate > 0.0;
		bAllowNeighborHeat |= Celsius >= 0.0;
		SnowChanges.Deltas[SnowChanges.Count++] = (SnowMmPerHour - MeltRate) * Duration;
		IceChanges.Deltas[IceChanges.Count++] = -Celsius * Duration *
			(Celsius < 0.0 ? Config.IceGrowthCmPerDegreeHour : Config.IceMeltCmPerDegreeHour);
	};

	const double Season = Config.SeasonHours;
	if (Season > 0.0)
	{
		const double Offsets[] = { Config.SpringOffsetC, Config.SummerOffsetC, Config.AutumnOffsetC, Config.WinterOffsetC };
		const double Year = 4.0 * Season;
		// 先按当前相位处理完整年，再处理不足一年的部分。季末恰好落在边界上时不向下季借时间。
		auto AppendInterval = [&](double Duration)
		{
			double Cursor = YearHour;
			for (int32 I = 0; I < 8 && Duration > 0.0; ++I)
			{
				const double End = (I + 1) * Season;
				if (End <= Cursor) { continue; }
				const double Segment = FMath::Min(End - Cursor, Duration);
				Append(Segment, TemperatureC + Offsets[I % 4]);
				Cursor = End;
				Duration -= Segment;
			}
		};
		const double WholeYears = FMath::FloorToDouble(Hours / Year);
		if (WholeYears >= 1.0)
		{
			AppendInterval(Year);
			IceChanges.WholeYears = SnowChanges.WholeYears = WholeYears;
			IceChanges.YearEnd = SnowChanges.YearEnd = IceChanges.Count;
		}
		const double Remaining = FMath::Clamp(Hours - WholeYears * Year, 0.0, Year);
		AppendInterval(Remaining);
		YearHour += Remaining;
		if (YearHour >= Year) { YearHour -= Year; }
	}
	else
	{
		Append(Hours, TemperatureC);
	}

	// 降雪与融化在各个季段内同时发生。先暖后冷时，春夏未用完的融雪能力不能带到冬季。
	const double Available = SnowMm + SnowMmPerHour * Hours;
	SnowMm = bCanMelt ? FMath::Min(Available, SnowChanges.Apply(SnowMm, TNumericLimits<double>::Max())) : Available;
	return Available - SnowMm;
}

void FWSFWaterSeasonState::ResetIce(int32 Index)
{
	if (IceCm.IsValidIndex(Index)) { IceCm[Index] = 0.f; }
}

void FWSFWaterSeasonState::SyncIceCell(const FWSFWaterSeasonConfig& Config, int32 Index, float DepthCm, bool bFrozen)
{
	if (!IceCm.IsValidIndex(Index)) { return; }
	double& Thickness = IceCm[Index];
	if (bFrozen) { Thickness = FMath::Max(double(Config.FreezeThicknessCm), Thickness); }
	else if (Thickness >= Config.FreezeThicknessCm) { ResetIce(Index); }
	Thickness = FMath::Min(Thickness, double(FMath::Max(0.f, DepthCm)));
}

void FWSFWaterSeasonState::SyncIce(const FWSFWaterSeasonConfig& Config, TConstArrayView<float> DepthCm,
	TConstArrayView<FWSFCellElementState> Elements)
{
	if (!Config.IsEnabled()) { return; }
	check(DepthCm.Num() == IceCm.Num() && Elements.Num() == IceCm.Num());
	for (int32 I = 0; I < IceCm.Num(); ++I)
	{
		SyncIceCell(Config, I, DepthCm[I], Elements[I].bFrozenSurface != 0);
	}
}

bool FWSFWaterSeasonState::StepIce(const FWSFWaterSeasonConfig& Config, const FWSFBattleField25D& Field,
	const FWSFEnvironmentRows& Rows, TConstArrayView<float> DepthCm, TArrayView<FWSFCellElementState> Elements,
	float MaxFreezableDepth, bool* bOutThicknessChanged)
{
	if (bOutThicknessChanged) { *bOutThicknessChanged = false; }
	if (!Config.IsEnabled()) { return false; }
	check(DepthCm.Num() == IceCm.Num() && Elements.Num() == IceCm.Num());
	// 邻火只在回暖期间化冰。跨季结算若最后又进入严寒，恢复最后一次化冰后重新长出的冰层。
	double GrowthAfterHeat = 0.0;
	if (bAllowNeighborHeat)
	{
		for (int32 I = IceChanges.Count - 1; I >= 0 && IceChanges.Deltas[I] > 0.0; --I)
		{
			GrowthAfterHeat += IceChanges.Deltas[I];
		}
	}
	// 水位超出可结冰范围后，跨季只累计融化，不能在一次大步末尾把已融化的冰重新补回。
	double MeltOnly = 0.0;
	for (int32 I = 0; I < IceChanges.Count; ++I)
	{
		const double Cycles = I < IceChanges.YearEnd ? IceChanges.WholeYears : 1.0;
		MeltOnly += FMath::Min(0.0, IceChanges.Deltas[I]) * Cycles;
	}
	bool bChanged = false;
	for (int32 Y = Rows.First; Y < Rows.End; ++Y)
	{
		const FIntPoint Range = Rows.Range(Y);
		for (int32 X = Range.X; X < Range.Y; ++X)
		{
			const int32 Index = Field.GetCellIndex(X, Y);
			auto& Element = Elements[Index];
			const bool bFrozen = Element.bFrozenSurface != 0;
			const float Depth = DepthCm[Index];
			if (Depth == 0.f && !bFrozen && IceCm[Index] == 0.f) { continue; }
			const double Before = IceCm[Index];
			const bool bCanGrow = FWSFHydrologyStepConfig::CanFreezeDepth(Depth, MaxFreezableDepth);
			SyncIceCell(Config, Index, Depth, bFrozen);
			const bool bHeat = Element.HasActiveElement() && Element.bEmitsLight;
			if (Depth <= KINDA_SMALL_NUMBER || bHeat || (!bFrozen && !bCanGrow))
			{
				IceCm[Index] = 0.f;
			}
			else
			{
				// 已封冻处可随热量消融。水位越出结冰范围后仍不能据此制造新的厚冰。
				IceCm[Index] = bCanGrow ? IceChanges.Apply(IceCm[Index], Depth) : FMath::Max(0.0, IceCm[Index] + MeltOnly);
				const double AfterHeat = bCanGrow ? FMath::Min(GrowthAfterHeat, double(Depth)) : 0.0;
				if (bAllowNeighborHeat && IceCm[Index] > AfterHeat)
				{
					for (int32 DY = -1; DY <= 1 && IceCm[Index] > AfterHeat; ++DY)
					{
						for (int32 DX = -1; DX <= 1; ++DX)
						{
							if ((DX || DY) && Field.IsValidCell(X + DX, Y + DY)
								&& Elements[Field.GetCellIndex(X + DX, Y + DY)].IsLuminous())
							{
								IceCm[Index] = AfterHeat;
								break;
							}
						}
					}
				}
			}
			// 视觉冰层连续增厚，只有跨阈值才重算通行性。精确比较还覆盖退干和最后一层薄冰消融。
			if (bOutThicknessChanged && Before != IceCm[Index]) { *bOutThicknessChanged = true; }
			const bool bNowFrozen = IceCm[Index] >= Config.FreezeThicknessCm;
			if (bNowFrozen != bFrozen)
			{
				Element.bFrozenSurface = bNowFrozen;
				bChanged = true;
			}
		}
	}
	IceChanges = {};
	bAllowNeighborHeat = false;
	return bChanged;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Hydrology/WSFWaterSupply.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "WSFEnvironmentSimulator.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterSupply)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWaterSupply
{
	static bool ValidAmount(double Value) { return FMath::IsFinite(Value) && Value >= 0.0; }

	static bool Contains(FIntPoint First, FIntPoint Last, int32 X, int32 Y)
	{
		return X >= First.X && X <= Last.X && Y >= First.Y && Y <= Last.Y;
	}

	static bool Overlap(FIntPoint A, FIntPoint B, FIntPoint C, FIntPoint D)
	{
		return A.X <= D.X && C.X <= B.X && A.Y <= D.Y && C.Y <= B.Y;
	}

	static double VolumePerCm(const FWSFAquifer& Zone, float CellSize)
	{
		const int32 Width = Zone.Last.X - Zone.First.X + 1;
		const int32 Height = Zone.Last.Y - Zone.First.Y + 1;
		return double(CellSize) * CellSize / 1.e6 * Width * Height * Zone.SpecificYield;
	}

	static void AddVolume(FWSFChecksum& Sum, double Volume)
	{
		Sum.AddUInt64(Volume != 0.0 ? FMath::AsUInt(Volume) : 0);
	}
}

bool FWSFWaterSupplyConfig::Validate(int32 Width, int32 Height, FString& Error) const
{
	using namespace WSFWaterSupply;
	if (IsEmpty()) { return true; }
	auto InGrid = [=](FIntPoint A, FIntPoint B)
	{
		return A.X >= 0 && A.Y >= 0 && A.X <= B.X && A.Y <= B.Y && B.X < Width && B.Y < Height;
	};
	for (int32 I = 0; I < Aquifers.Num(); ++I)
	{
		const auto& A = Aquifers[I];
		if (!InGrid(A.First, A.Last) || !ValidAmount(A.CapacityM3) || A.CapacityM3 <= 0.0
			|| !ValidAmount(A.InitialM3) || A.InitialM3 > A.CapacityM3 || !FMath::IsFinite(A.BaseLevelCm)
			|| !FMath::IsFinite(A.SpecificYield) || A.SpecificYield < 0.001f || A.SpecificYield > 1.f
			|| !ValidAmount(A.SpringM3PerSecond) || (A.bSpring && !Contains(A.First, A.Last, A.SpringCell.X, A.SpringCell.Y)))
		{
			Error = FString::Printf(TEXT("含水区 %d 的范围、容量、初始库存、给水度、水位或泉口无效"), I);
			return false;
		}
		for (int32 J = 0; J < I; ++J)
		{
			if (Overlap(A.First, A.Last, Aquifers[J].First, Aquifers[J].Last))
			{
				Error = FString::Printf(TEXT("含水区 %d 与 %d 重叠，不能重复回补同一格深排"), I, J);
				return false;
			}
		}
	}
	for (int32 I = 0; I < Uses.Num(); ++I)
	{
		const auto& U = Uses[I];
		if (!Aquifers.IsValidIndex(U.Zone) || !FMath::IsFinite(U.WellMinLevelCm) || !ValidAmount(U.WellM3PerSecond)
			|| !ValidAmount(U.DemandM3PerHour) || !ValidAmount(U.TargetSaturation) || U.TargetSaturation > 1.f
			|| !ValidAmount(U.TranspirationMmPerHour) || (U.bIrrigate && !InGrid(U.First, U.Last)))
		{
			Error = FString::Printf(TEXT("取水点 %d 的含水区、最低井位、流量、用水需求或地块设置无效"), I);
			return false;
		}
		if (!U.bIrrigate) { continue; }
		for (int32 J = 0; J < I; ++J)
		{
			if (Uses[J].bIrrigate && Overlap(U.First, U.Last, Uses[J].First, Uses[J].Last))
			{
				Error = FString::Printf(TEXT("地块 %d 与 %d 重叠，同一格不能重复分配根系蒸散"), I, J);
				return false;
			}
		}
	}
	return true;
}

double FWSFWaterSupplyConfig::RootDemandMm(int32 X, int32 Y, double Hours, double DemandMm) const
{
	if (DemandMm <= 0.0) { return 0.0; }
	for (const auto& Use : Uses)
	{
		if (Use.bIrrigate && WSFWaterSupply::Contains(Use.First, Use.Last, X, Y))
		{
			return FMath::Min(DemandMm, Hours * Use.TranspirationMmPerHour);
		}
	}
	return 0.0;
}

void FWSFWaterSupplyConfig::AppendChecksum(FWSFChecksum& Sum) const
{
	if (IsEmpty()) { return; }
	auto AddCell = [&](FIntPoint Cell) { Sum.AddInt32(Cell.X); Sum.AddInt32(Cell.Y); };
	Sum.AddInt32(Aquifers.Num());
	for (const auto& A : Aquifers)
	{
		AddCell(A.First);
		AddCell(A.Last);
		WSFWaterSupply::AddVolume(Sum, A.CapacityM3);
		WSFWaterSupply::AddVolume(Sum, A.InitialM3);
		Sum.AddFloat(A.BaseLevelCm);
		Sum.AddFloat(A.SpecificYield);
		Sum.AddBool(A.bSpring);
		AddCell(A.SpringCell);
		Sum.AddFloat(A.SpringM3PerSecond);
	}
	Sum.AddInt32(Uses.Num());
	for (const auto& U : Uses)
	{
		Sum.AddInt32(U.Zone);
		Sum.AddFloat(U.WellMinLevelCm);
		Sum.AddFloat(U.WellM3PerSecond);
		Sum.AddFloat(U.DemandM3PerHour);
		Sum.AddBool(U.bIrrigate);
		AddCell(U.First);
		AddCell(U.Last);
		Sum.AddFloat(U.TargetSaturation);
		Sum.AddFloat(U.TranspirationMmPerHour);
	}
}

double FWSFWaterUseState::GetSupplyRatio() const
{
	return DemandM3 > 0.0 ? FMath::Min(1.0, ConsumptionM3 / DemandM3) : 1.0;
}

double FWSFWaterUseState::GetGrowthRatio() const
{
	return PotentialTranspirationM3 > 0.0 ? FMath::Min(1.0, TranspirationM3 / PotentialTranspirationM3) : 1.0;
}

void FWSFWaterSupplyState::Initialize(const FWSFWaterSupplyConfig& Config)
{
	StorageM3.Empty(Config.Aquifers.Num());
	for (const auto& Zone : Config.Aquifers) { StorageM3.Add(Zone.InitialM3); }
	Uses.Empty(Config.Uses.Num());
	Uses.SetNum(Config.Uses.Num());
}

bool FWSFWaterSupplyState::Validate(const FWSFWaterSupplyConfig& Config, FString& Error) const
{
	using namespace WSFWaterSupply;
	if (StorageM3.Num() != Config.Aquifers.Num() || Uses.Num() != Config.Uses.Num())
	{
		Error = TEXT("含水区或取水点的配置数量与快照不符");
		return false;
	}
	for (int32 I = 0; I < StorageM3.Num(); ++I)
	{
		if (!ValidAmount(StorageM3[I]) || StorageM3[I] > Config.Aquifers[I].CapacityM3)
		{
			Error = FString::Printf(TEXT("含水区 %d 的地下水量无效或已超过容量"), I);
			return false;
		}
	}
	for (int32 I = 0; I < Uses.Num(); ++I)
	{
		const auto& Record = Uses[I];
		if (!ValidAmount(Record.DemandM3) || !ValidAmount(Record.ConsumptionM3) || Record.ConsumptionM3 > Record.DemandM3
			|| !ValidAmount(Record.IrrigationM3) || !ValidAmount(Record.TranspirationM3)
			|| !ValidAmount(Record.PotentialTranspirationM3) || Record.TranspirationM3 > Record.PotentialTranspirationM3
			|| (!Config.Uses[I].bIrrigate && (Record.IrrigationM3 > 0.0 || Record.PotentialTranspirationM3 > 0.0)))
		{
			Error = FString::Printf(TEXT("取水点 %d 的累计用量、需求或作物耗水记录无效"), I);
			return false;
		}
	}
	return true;
}

double FWSFWaterSupplyState::TotalM3() const
{
	double Total = 0.0;
	for (const double Volume : StorageM3) { Total += Volume; }
	return Total;
}

void FWSFWaterSupplyState::AppendChecksum(FWSFChecksum& Sum) const
{
	if (StorageM3.IsEmpty() && Uses.IsEmpty()) { return; }
	Sum.AddInt32(StorageM3.Num());
	for (const double Volume : StorageM3) { WSFWaterSupply::AddVolume(Sum, Volume); }
	Sum.AddInt32(Uses.Num());
	for (const auto& U : Uses)
	{
		WSFWaterSupply::AddVolume(Sum, U.DemandM3);
		WSFWaterSupply::AddVolume(Sum, U.ConsumptionM3);
		WSFWaterSupply::AddVolume(Sum, U.IrrigationM3);
		WSFWaterSupply::AddVolume(Sum, U.TranspirationM3);
		WSFWaterSupply::AddVolume(Sum, U.PotentialTranspirationM3);
	}
}

double FWSFEnvironmentSimulator::GetGroundwaterLevelCm(int32 Zone) const
{
	if (!WaterCycle.Supply.StorageM3.IsValidIndex(Zone)) { return 0.0; }
	const auto& A = WaterCycle.Config.Supply.Aquifers[Zone];
	return double(A.BaseLevelCm) + WaterCycle.Supply.StorageM3[Zone] / WSFWaterSupply::VolumePerCm(A, WaterCycle.CellSize);
}

void FWSFEnvironmentSimulator::ApplyWaterSupply(const FWSFBattleField25D& Field, double Seconds, double Hours,
	TConstArrayView<double> DrainByZoneM3, FWSFEnvironmentStepResult& Result, double DemandMm)
{
	const auto& C = WaterCycle.Config;
	const auto& Supply = C.Supply;
	if (Supply.IsEmpty()) { return; }
	auto& State = WaterCycle.Supply;
	auto& Budget = WaterCycle.Budget;
	const double M3PerCm = double(Field.CellSize) * Field.CellSize / 1.e6;
	const double M3PerMm = double(Field.CellSize) * Field.CellSize / 1.e7;
	check(DrainByZoneM3.Num() == Supply.Aquifers.Num());

	// 深排已全额记作外流。仅将实际入库部分改记内部转移，满库溢出和分区外的水继续外排。
	for (int32 Zone = 0; Zone < Supply.Aquifers.Num(); ++Zone)
	{
		const auto& A = Supply.Aquifers[Zone];
		double& Stored = State.StorageM3[Zone];
		const double Before = Stored;
		Stored = FMath::Min(A.CapacityM3, Before + DrainByZoneM3[Zone]);
		const double Recharge = Stored - Before;
		Budget.RechargeM3 += Recharge;
		Budget.DrainageM3 = FMath::Max(0.0, Budget.DrainageM3 - Recharge);

		if (!A.bSpring || A.SpringM3PerSecond <= 0.f || Stored <= 0.0) { continue; }
		const int32 I = Field.GetCellIndex(A.SpringCell);
		if (ElementCells[I].BlocksLiquidFlow()) { continue; }
		const double OldDepth = WaterDepthCells[I];
		const double Head = GetGroundwaterLevelCm(Zone) - (double(Field.Cells[I].BaseHeight) + OldDepth);
		if (Head <= 0.0) { continue; }

		// 泉口向一格明水放水时，地下水位同步降低、地表水位同步抬高，两者相等即停止。
		const double Equalize = Head / (1.0 / WSFWaterSupply::VolumePerCm(A, Field.CellSize) + 1.0 / M3PerCm);
		const double Limit = FMath::Min(Stored, FMath::Min(Equalize, Seconds * A.SpringM3PerSecond));
		float NewDepth = float(OldDepth + Limit / M3PerCm);
		// 水深仍使用权威单精度层。若就近舍入越过可用库存，向下退一个可表示值，余额留在含水层。
		if ((double(NewDepth) - OldDepth) * M3PerCm > Limit)
		{
			NewDepth = FMath::AsFloat(FMath::AsUInt(NewDepth) - 1u);
		}
		if (NewDepth <= OldDepth || !WriteCycleDepth(I, NewDepth, Result)) { continue; }
		const double Actual = (double(NewDepth) - OldDepth) * M3PerCm;
		Stored -= Actual;
		Budget.SpringM3 += Actual;
		Budget.SurfaceM3 += Actual;
		if (!WaterCycle.Riverbed[I]) { Activity[I / ActivityBlockSize] |= LandTransfer; }
		WakeWaterCycle();
	}

	// 各井共享有限库存。先满足本井的生活需求，农业只能使用本刻剩余的流量及最低水位以上的库存。
	for (int32 Index = 0; Index < Supply.Uses.Num() && Hours > 0.0; ++Index)
	{
		const auto& U = Supply.Uses[Index];
		const auto& A = Supply.Aquifers[U.Zone];
		auto& Record = State.Uses[Index];
		double& Stored = State.StorageM3[U.Zone];
		const double Floor = FMath::Max(0.0, double(U.WellMinLevelCm) - A.BaseLevelCm)
			* WSFWaterSupply::VolumePerCm(A, Field.CellSize);
		const double Pump = FMath::Min(Seconds * U.WellM3PerSecond, FMath::Max(0.0, Stored - Floor));
		const double Demand = Hours * U.DemandM3PerHour;
		const double Consumed = FMath::Min(Demand, Pump);
		Record.DemandM3 += Demand;
		Record.ConsumptionM3 += Consumed;
		Budget.ConsumptionM3 += Consumed;
		Stored -= Consumed;
		if (!U.bIrrigate || C.SoilCapacityMm <= 0.f) { continue; }
		const double Available = FMath::Min(Stored, Pump - Consumed);
		const double Target = double(C.SoilCapacityMm) * U.TargetSaturation;
		const double Potential = FMath::Min(DemandMm, Hours * U.TranspirationMmPerHour);
		if (Potential <= 0.0 && (Available <= 0.0 || Target <= 0.0)) { continue; }

		// 两次按行访问指定地块，先求总缺水量，再按照各格缺口比例配水。没有逐格的额外常驻数组。
		auto VisitRoots = [&](auto&& Visit)
		{
			for (int32 Y = U.First.Y; Y <= U.Last.Y; ++Y)
			{
				for (int32 X = U.First.X; X <= U.Last.X; ++X)
				{
					const int32 I = Field.GetCellIndex(X, Y);
					const int32 Slot = Field.Cells[I].TerrainPaletteIndex;
					if (WaterCycle.Riverbed[I] || ElementCells[I].BlocksLiquidFlow()
						|| (C.InfiltrationScales.IsValidIndex(Slot) && C.InfiltrationScales[Slot] <= 0.f)) { continue; }
					const double Soil = WaterCycle.SoilMm[I];
					const double Rest = WaterCycle.RemainderMm[I];
					const bool bOnlySoil = WaterDepthCells[I] == 0.f && WaterCycle.RetainedMm[I] == 0.f;
					const double Root = bOnlySoil ? FMath::Clamp(Soil + Rest, 0.0, double(C.SoilCapacityMm)) : Soil;
					const double Deficit = WaterDepthCells[I] > 0.f ? 0.0 : FMath::Max(0.0, Target - Root) * M3PerMm;
					Visit(I, Root, Deficit);
				}
			}
		};
		double Required = 0.0;
		if (Available > 0.0 && Target > 0.0)
		{
			VisitRoots([&](int32, double, double Deficit) { Required += Deficit; });
		}
		const double Fraction = Required > 0.0 ? FMath::Min(1.0, Available / Required) : 0.0;
		double Irrigated = 0.0;
		VisitRoots([&](int32 I, double Root, double Deficit)
		{
			const double Added = FMath::Min(Deficit * Fraction, FMath::Max(0.0, Available - Irrigated));
			Irrigated += Added;
			const double Water = Root + Added / M3PerMm;
			const double Used = FMath::Min(Water, Potential);
			Record.PotentialTranspirationM3 += Potential * M3PerMm;
			Record.TranspirationM3 += Used * M3PerMm;
			Budget.TranspirationM3 += Used * M3PerMm;
			if (Added == 0.0 && Used == 0.0) { return; }

			// 补灌和根系耗水复用土壤的舍入余量。深水及截留仍保留原有余量，避免重复归给根区。
			const double OldSoil = WaterCycle.SoilMm[I];
			const double OldRest = WaterCycle.RemainderMm[I];
			const double NewSoil = FMath::Clamp(Water - Used, 0.0, double(C.SoilCapacityMm));
			const float Soil = float(NewSoil);
			const float Rest = float(OldRest + (OldSoil - Soil) + (Added / M3PerMm - Used));
			const int32 Block = I / ActivityBlockSize;
			if (OldSoil != Soil)
			{
				WaterCycle.SoilMm[I] = Soil;
				Budget.SoilM3 += (double(Soil) - OldSoil) * M3PerMm;
				LandChanges[Block] |= SoilChanged;
				Result.bVisualChanged = true;
			}
			if (FMath::AsUInt(Rest) != FMath::AsUInt(WaterCycle.RemainderMm[I]))
			{
				WaterCycle.RemainderMm[I] = Rest;
				Budget.RemainderM3 += (double(Rest) - OldRest) * M3PerMm;
				LandChanges[Block] |= RemainderChanged;
			}
			const bool bWasMud = WaterCycle.Muddy[I] != 0;
			const double Threshold = bWasMud ? FMath::Max(0.0, double(C.MudThreshold) - 0.05) : C.MudThreshold;
			const bool bMud = NewSoil > 0.0 && NewSoil >= Threshold * C.SoilCapacityMm;
			if (bWasMud != bMud)
			{
				WaterCycle.Muddy[I] = uint8(bMud);
				LandChanges[Block] |= MudChanged;
				Activity[Block] |= CheckHazard;
				Result.bVisualChanged = true;
				Result.bTopologyChanged = true;
			}
			if (Soil > double(C.SoilCapacityMm) * C.FieldCapacity || WaterCycle.RetainedMm[I] > 0.f || WaterDepthCells[I] > 0.f)
			{
				Activity[Block] |= LandTransfer;
			}
		});
		Stored -= Irrigated;
		Record.IrrigationM3 += Irrigated;
		Budget.IrrigationM3 += Irrigated;
	}
	Budget.GroundwaterM3 = State.TotalM3();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

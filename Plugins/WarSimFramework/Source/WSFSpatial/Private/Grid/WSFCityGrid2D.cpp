// Copyright WarSim Team. All Rights Reserved.

#include "Grid/WSFCityGrid2D.h"

#include "Algo/BinarySearch.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFCityGrid2D)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFCityGrid2D::Initialize(int32 InWidth, int32 InHeight, uint8 DefaultTerrainMask)
{
	GridWidth = FMath::Max(0, InWidth);
	GridHeight = FMath::Max(0, InHeight);

	FWSFCityGridCell DefaultCell;
	DefaultCell.TerrainMask = DefaultTerrainMask;
	DefaultCell.TerrainPaletteIndex = 0;
	DefaultCell.BuildingInstanceId = INDEX_NONE;

	Cells.Init(DefaultCell, GridWidth * GridHeight);
	PlacedBuildings.Reset();
}

void FWSFCityGrid2D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	Cells.Reset();
	PlacedBuildings.Reset();
}

void FWSFCityGrid2D::SetCellTerrainMask(int32 CellX, int32 CellY, uint8 NewTerrainMask)
{
	if (IsValidGrid() && IsValidCell(CellX, CellY))
	{
		Cells[GetCellIndex(CellX, CellY)].TerrainMask = NewTerrainMask;
	}
}

int32 FWSFCityGrid2D::GetBuildingAtCell(int32 CellX, int32 CellY) const
{
	if (!IsValidGrid() || !IsValidCell(CellX, CellY))
	{
		return INDEX_NONE;
	}
	return Cells[GetCellIndex(CellX, CellY)].BuildingInstanceId;
}

const FWSFCityPlacedFootprint* FWSFCityGrid2D::FindPlacedBuilding(int32 BuildingInstanceId) const
{
	if (BuildingInstanceId == INDEX_NONE)
	{
		return nullptr;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(PlacedBuildings, BuildingInstanceId, &FWSFCityPlacedFootprint::BuildingInstanceId);
	if (PlacedBuildings.IsValidIndex(FoundIdx) && PlacedBuildings[FoundIdx].BuildingInstanceId == BuildingInstanceId)
	{
		return &PlacedBuildings[FoundIdx];
	}
	return nullptr;
}

bool FWSFCityGrid2D::CanPlaceBuilding(
	FIntPoint AnchorCell,
	FIntPoint BaseFootprintSize,
	int32 RotationQuarterTurns,
	uint8 RequiredTerrainMask,
	uint8 ForbiddenTerrainMask,
	int32 IgnoreBuildingInstanceId) const
{
	if (!IsValidGrid() || BaseFootprintSize.X <= 0 || BaseFootprintSize.Y <= 0)
	{
		return false;
	}

	const FIntPoint RotSize = GetRotatedFootprintSize(BaseFootprintSize, RotationQuarterTurns);
	const int32 EndX = AnchorCell.X + RotSize.X;
	const int32 EndY = AnchorCell.Y + RotSize.Y;

	if (AnchorCell.X < 0 || AnchorCell.Y < 0 || EndX > GridWidth || EndY > GridHeight)
	{
		return false;
	}

	for (int32 Y = AnchorCell.Y; Y < EndY; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = AnchorCell.X; X < EndX; ++X)
		{
			const FWSFCityGridCell& Cell = Cells[RowOffset + X];

			if (Cell.BuildingInstanceId != INDEX_NONE && Cell.BuildingInstanceId != IgnoreBuildingInstanceId)
			{
				return false;
			}

			if ((Cell.TerrainMask & RequiredTerrainMask) != RequiredTerrainMask)
			{
				return false;
			}

			if ((Cell.TerrainMask & ForbiddenTerrainMask) != 0)
			{
				return false;
			}
		}
	}

	return true;
}

bool FWSFCityGrid2D::PlaceBuilding(
	int32 BuildingInstanceId,
	FIntPoint AnchorCell,
	FIntPoint BaseFootprintSize,
	int32 RotationQuarterTurns,
	uint8 RequiredTerrainMask,
	uint8 ForbiddenTerrainMask)
{
	if (BuildingInstanceId == INDEX_NONE)
	{
		return false;
	}

	const int32 InsertIdx = Algo::LowerBoundBy(PlacedBuildings, BuildingInstanceId, &FWSFCityPlacedFootprint::BuildingInstanceId);
	if (PlacedBuildings.IsValidIndex(InsertIdx) && PlacedBuildings[InsertIdx].BuildingInstanceId == BuildingInstanceId)
	{
		return false;
	}

	if (!CanPlaceBuilding(AnchorCell, BaseFootprintSize, RotationQuarterTurns, RequiredTerrainMask, ForbiddenTerrainMask))
	{
		return false;
	}

	const uint8 NormalizedRot = NormalizeQuarterTurns(RotationQuarterTurns);
	const FIntPoint RotSize = GetRotatedFootprintSize(BaseFootprintSize, NormalizedRot);
	const int32 EndX = AnchorCell.X + RotSize.X;
	const int32 EndY = AnchorCell.Y + RotSize.Y;

	for (int32 Y = AnchorCell.Y; Y < EndY; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = AnchorCell.X; X < EndX; ++X)
		{
			Cells[RowOffset + X].BuildingInstanceId = BuildingInstanceId;
		}
	}

	FWSFCityPlacedFootprint Record;
	Record.BuildingInstanceId = BuildingInstanceId;
	Record.AnchorCell = AnchorCell;
	Record.BaseSize = BaseFootprintSize;
	Record.RotationQuarterTurns = NormalizedRot;
	PlacedBuildings.Insert(Record, InsertIdx);

	return true;
}

bool FWSFCityGrid2D::RemoveBuilding(int32 BuildingInstanceId)
{
	if (!IsValidGrid() || BuildingInstanceId == INDEX_NONE)
	{
		return false;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(PlacedBuildings, BuildingInstanceId, &FWSFCityPlacedFootprint::BuildingInstanceId);
	if (PlacedBuildings.IsValidIndex(FoundIdx) && PlacedBuildings[FoundIdx].BuildingInstanceId == BuildingInstanceId)
	{
		const FWSFCityPlacedFootprint RemovedRecord = PlacedBuildings[FoundIdx];
		PlacedBuildings.RemoveAt(FoundIdx, EAllowShrinking::No);

		const FIntPoint RotSize = RemovedRecord.GetRotatedSize();
		const int32 StartX = FMath::Clamp(RemovedRecord.AnchorCell.X, 0, GridWidth);
		const int32 StartY = FMath::Clamp(RemovedRecord.AnchorCell.Y, 0, GridHeight);
		const int32 EndX = FMath::Clamp(RemovedRecord.AnchorCell.X + RotSize.X, 0, GridWidth);
		const int32 EndY = FMath::Clamp(RemovedRecord.AnchorCell.Y + RotSize.Y, 0, GridHeight);

		for (int32 Y = StartY; Y < EndY; ++Y)
		{
			const int32 RowOffset = Y * GridWidth;
			for (int32 X = StartX; X < EndX; ++X)
			{
				if (Cells[RowOffset + X].BuildingInstanceId == BuildingInstanceId)
				{
					Cells[RowOffset + X].BuildingInstanceId = INDEX_NONE;
				}
			}
		}
		return true;
	}

	// 兜底全表扫描（兼容外部直接反序列化或手工编辑 Cells 而未同步 PlacedBuildings 的情况）
	bool bRemovedAny = false;
	for (FWSFCityGridCell& Cell : Cells)
	{
		if (Cell.BuildingInstanceId == BuildingInstanceId)
		{
			Cell.BuildingInstanceId = INDEX_NONE;
			bRemovedAny = true;
		}
	}
	return bRemovedAny;
}

void FWSFCityGrid2D::QueryAdjacentBuildings4Way(int32 BuildingInstanceId, TArray<int32>& OutUniqueBuildingIds) const
{
	OutUniqueBuildingIds.Reset();

	const FWSFCityPlacedFootprint* Record = FindPlacedBuilding(BuildingInstanceId);
	if (!Record)
	{
		return;
	}

	QueryUniqueBuildingsAroundFootprint(
		Record->AnchorCell,
		Record->BaseSize,
		Record->RotationQuarterTurns,
		1,
		false,
		OutUniqueBuildingIds,
		BuildingInstanceId);
}

void FWSFCityGrid2D::QueryAdjacentBuildings8Way(int32 BuildingInstanceId, TArray<int32>& OutUniqueBuildingIds) const
{
	QueryAdjacentBuildingsChebyshev(BuildingInstanceId, 1, OutUniqueBuildingIds);
}

void FWSFCityGrid2D::QueryAdjacentBuildingsChebyshev(
	int32 BuildingInstanceId,
	int32 ChebyshevRadius,
	TArray<int32>& OutUniqueBuildingIds) const
{
	OutUniqueBuildingIds.Reset();

	const FWSFCityPlacedFootprint* Record = FindPlacedBuilding(BuildingInstanceId);
	if (!Record || ChebyshevRadius <= 0)
	{
		return;
	}

	QueryUniqueBuildingsAroundFootprint(
		Record->AnchorCell,
		Record->BaseSize,
		Record->RotationQuarterTurns,
		ChebyshevRadius,
		true,
		OutUniqueBuildingIds,
		BuildingInstanceId);
}

void FWSFCityGrid2D::QueryUniqueBuildingsAroundFootprint(
	FIntPoint AnchorCell,
	FIntPoint BaseFootprintSize,
	int32 RotationQuarterTurns,
	int32 ChebyshevRadius,
	bool bIncludeCorners,
	TArray<int32>& OutUniqueBuildingIds,
	int32 IgnoreBuildingInstanceId) const
{
	OutUniqueBuildingIds.Reset();

	if (!IsValidGrid() || BaseFootprintSize.X <= 0 || BaseFootprintSize.Y <= 0 || ChebyshevRadius <= 0)
	{
		return;
	}

	const FIntPoint RotSize = GetRotatedFootprintSize(BaseFootprintSize, RotationQuarterTurns);
	const int32 FootMinX = AnchorCell.X;
	const int32 FootMinY = AnchorCell.Y;
	const int32 FootMaxX = AnchorCell.X + RotSize.X - 1;
	const int32 FootMaxY = AnchorCell.Y + RotSize.Y - 1;

	const int32 SearchMinX = FMath::Clamp(FootMinX - ChebyshevRadius, 0, GridWidth - 1);
	const int32 SearchMaxX = FMath::Clamp(FootMaxX + ChebyshevRadius, 0, GridWidth - 1);
	const int32 SearchMinY = FMath::Clamp(FootMinY - ChebyshevRadius, 0, GridHeight - 1);
	const int32 SearchMaxY = FMath::Clamp(FootMaxY + ChebyshevRadius, 0, GridHeight - 1);

	for (int32 Y = SearchMinY; Y <= SearchMaxY; ++Y)
	{
		const bool bInsideFootY = (Y >= FootMinY && Y <= FootMaxY);
		const int32 RowOffset = Y * GridWidth;

		for (int32 X = SearchMinX; X <= SearchMaxX; ++X)
		{
			const bool bInsideFootX = (X >= FootMinX && X <= FootMaxX);
			if (bInsideFootX && bInsideFootY)
			{
				continue;
			}

			if (!bIncludeCorners && !bInsideFootX && !bInsideFootY)
			{
				continue;
			}

			const int32 OccupantId = Cells[RowOffset + X].BuildingInstanceId;
			if (OccupantId != INDEX_NONE && OccupantId != IgnoreBuildingInstanceId)
			{
				OutUniqueBuildingIds.AddUnique(OccupantId);
			}
		}
	}
}

void FWSFCityGrid2D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(GridWidth);
	Checksum.AddInt32(GridHeight);
	Checksum.AddInt32(Cells.Num());
	for (const FWSFCityGridCell& Cell : Cells)
	{
		Checksum.AddUInt8(Cell.TerrainMask);
		Checksum.AddUInt8(Cell.TerrainPaletteIndex);
		Checksum.AddInt32(Cell.BuildingInstanceId);
	}
	Checksum.AddInt32(PlacedBuildings.Num());
	for (const FWSFCityPlacedFootprint& Foot : PlacedBuildings)
	{
		Checksum.AddInt32(Foot.BuildingInstanceId);
		Checksum.AddInt32(Foot.AnchorCell.X);
		Checksum.AddInt32(Foot.AnchorCell.Y);
		Checksum.AddInt32(Foot.BaseSize.X);
		Checksum.AddInt32(Foot.BaseSize.Y);
		Checksum.AddUInt8(Foot.RotationQuarterTurns);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

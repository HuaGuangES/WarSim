// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFCityGrid2D.generated.h"

/**
 * Genre-agnostic buildable surface bitflags for discrete 2D city grid cells.
 * Building DataAssets specify RequiredTerrainMask / ForbiddenTerrainMask against these bits.
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFCityTerrainFlags : uint8
{
	None            = 0 UMETA(Hidden),
	LandBuildable   = 1 << 0,
	WaterBuildable  = 1 << 1,
	FertileSoil     = 1 << 2,
	ResourceDeposit = 1 << 3,
	PerimeterSlot   = 1 << 4,
	RoadReserved    = 1 << 5,
	Unbuildable     = 1 << 7
};
ENUM_CLASS_FLAGS(EWSFCityTerrainFlags);

/**
 * Per-cell state on a discrete 2D single-layer city construction board.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCityGridCell
{
	GENERATED_BODY()

	/** Bitmask of EWSFCityTerrainFlags describing what structures may occupy this tile. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CityGrid", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFCityTerrainFlags"))
	uint8 TerrainMask = static_cast<uint8>(EWSFCityTerrainFlags::LandBuildable);

	/** Optional visual/palette index for tile rendering. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CityGrid")
	uint8 TerrainPaletteIndex = 0;

	/** Occupying building instance ID, or INDEX_NONE (-1) if empty. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CityGrid")
	int32 BuildingInstanceId = INDEX_NONE;

	FORCEINLINE bool IsOccupied() const
	{
		return BuildingInstanceId != INDEX_NONE;
	}
};

/**
 * Metadata record for a placed rectangular building on FWSFCityGrid2D.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCityPlacedFootprint
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	int32 BuildingInstanceId = INDEX_NONE;

	/** Minimum (X, Y) grid cell occupied by the rotated footprint. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	FIntPoint AnchorCell = FIntPoint::ZeroValue;

	/** Unrotated (Width, Height) footprint dimensions in cells. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	FIntPoint BaseSize = FIntPoint(1, 1);

	/** Discrete 90-degree rotation in {0, 1, 2, 3}. Odd values transpose BaseSize (Width <-> Height). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	uint8 RotationQuarterTurns = 0;

	/** Effective (Width, Height) after applying RotationQuarterTurns. */
	FORCEINLINE FIntPoint GetRotatedSize() const
	{
		return ((RotationQuarterTurns & 1u) != 0u) ? FIntPoint(BaseSize.Y, BaseSize.X) : BaseSize;
	}
};

/**
 * Clean 2D single-layer discrete city building board.
 * Supports terrain bitmask validation, O(1) cell occupancy lookup, rectangular footprint
 * placement with 90-degree rotation (0/1/2/3), O(footprint) removal, and zero-allocation
 * 4-neighbor / 8-neighbor / Chebyshev-radius unique adjacent building queries for synergy bonuses.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCityGrid2D
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	int32 GridWidth = 0;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	int32 GridHeight = 0;

	/** Row-major flat cell array (Index = Y * GridWidth + X). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CityGrid")
	TArray<FWSFCityGridCell> Cells;

	/** Active placed building footprints keyed by BuildingInstanceId. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|CityGrid")
	TMap<int32, FWSFCityPlacedFootprint> PlacedBuildings;

public:
	/** Normalizes any integer quarter-turn count into {0, 1, 2, 3}. */
	static FORCEINLINE uint8 NormalizeQuarterTurns(int32 RotationQuarterTurns)
	{
		return static_cast<uint8>(((RotationQuarterTurns % 4) + 4) % 4);
	}

	/** Computes rotated rectangular footprint dimensions (Width, Height) for 90-degree rotation (0/1/2/3). */
	static FORCEINLINE FIntPoint GetRotatedFootprintSize(FIntPoint BaseFootprintSize, int32 RotationQuarterTurns)
	{
		const uint8 NormalizedRot = NormalizeQuarterTurns(RotationQuarterTurns);
		return ((NormalizedRot & 1u) != 0u)
			? FIntPoint(BaseFootprintSize.Y, BaseFootprintSize.X)
			: BaseFootprintSize;
	}

	/** Initializes an empty city construction board of InWidth x InHeight cells. */
	void Initialize(
		int32 InWidth,
		int32 InHeight,
		uint8 DefaultTerrainMask = static_cast<uint8>(EWSFCityTerrainFlags::LandBuildable));

	/** Clears all cells and placed building records. */
	void Reset();

	FORCEINLINE bool IsValidGrid() const
	{
		return GridWidth > 0 && GridHeight > 0 && Cells.Num() == (GridWidth * GridHeight);
	}

	FORCEINLINE bool IsValidCell(int32 CellX, int32 CellY) const
	{
		return CellX >= 0 && CellX < GridWidth && CellY >= 0 && CellY < GridHeight;
	}

	FORCEINLINE bool IsValidCell(FIntPoint CellCoord) const
	{
		return IsValidCell(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE int32 GetCellIndex(int32 CellX, int32 CellY) const
	{
		return CellY * GridWidth + CellX;
	}

	FORCEINLINE const FWSFCityGridCell& GetCell(int32 CellX, int32 CellY) const
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	FORCEINLINE FWSFCityGridCell& GetCellMutable(int32 CellX, int32 CellY)
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	void SetCellTerrainMask(int32 CellX, int32 CellY, uint8 NewTerrainMask);
	int32 GetBuildingAtCell(int32 CellX, int32 CellY) const;
	const FWSFCityPlacedFootprint* FindPlacedBuilding(int32 BuildingInstanceId) const;

	/**
	 * Validates whether a rectangular footprint rotated by RotationQuarterTurns (0/1/2/3) fits inside
	 * the board at AnchorCell without overlapping occupied cells and satisfying Required/Forbidden terrain masks.
	 */
	bool CanPlaceBuilding(
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns = 0,
		uint8 RequiredTerrainMask = static_cast<uint8>(EWSFCityTerrainFlags::LandBuildable),
		uint8 ForbiddenTerrainMask = static_cast<uint8>(EWSFCityTerrainFlags::Unbuildable),
		int32 IgnoreBuildingInstanceId = INDEX_NONE) const;

	/**
	 * Validates and commits a building instance onto the board.
	 * Returns false without modifying grid state if placement is invalid or BuildingInstanceId already exists.
	 */
	bool PlaceBuilding(
		int32 BuildingInstanceId,
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns = 0,
		uint8 RequiredTerrainMask = static_cast<uint8>(EWSFCityTerrainFlags::LandBuildable),
		uint8 ForbiddenTerrainMask = static_cast<uint8>(EWSFCityTerrainFlags::Unbuildable));

	/** Clears cell occupancy for BuildingInstanceId and removes its footprint record. */
	bool RemoveBuilding(int32 BuildingInstanceId);

	/** Outputs unique adjacent building IDs orthogonally touching (4-neighbor) BuildingInstanceId's footprint. */
	void QueryAdjacentBuildings4Way(int32 BuildingInstanceId, TArray<int32>& OutUniqueBuildingIds) const;

	/** Outputs unique adjacent building IDs touching BuildingInstanceId's footprint in 8 directions (Chebyshev radius 1). */
	void QueryAdjacentBuildings8Way(int32 BuildingInstanceId, TArray<int32>& OutUniqueBuildingIds) const;

	/**
	 * Outputs unique building IDs within ChebyshevRadius (L-infinity distance >= 1) of BuildingInstanceId's footprint.
	 */
	void QueryAdjacentBuildingsChebyshev(
		int32 BuildingInstanceId,
		int32 ChebyshevRadius,
		TArray<int32>& OutUniqueBuildingIds) const;

	/**
	 * Preview-friendly adjacency query for a candidate rectangular footprint before or after placement.
	 * If bIncludeCorners is false and ChebyshevRadius == 1, performs strict 4-neighbor perimeter query.
	 */
	void QueryUniqueBuildingsAroundFootprint(
		FIntPoint AnchorCell,
		FIntPoint BaseFootprintSize,
		int32 RotationQuarterTurns,
		int32 ChebyshevRadius,
		bool bIncludeCorners,
		TArray<int32>& OutUniqueBuildingIds,
		int32 IgnoreBuildingInstanceId = INDEX_NONE) const;
};

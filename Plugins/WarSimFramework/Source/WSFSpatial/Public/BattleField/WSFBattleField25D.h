// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Environment/WSFEnvironmentTypes.h"
#include "WSFBattleField25D.generated.h"

/**
 * Per-cell tactical obstacle & environmental structure bitflags on the 2.5D battlefield grid.
 */
UENUM(BlueprintType, Meta = (Bitflags, UseEnumValuesAsMaskValuesInEditor = "true"))
enum class EWSFCellObstacleFlags : uint8
{
	None         = 0 UMETA(Hidden),
	StaticBlock  = 1 << 0,
	DynamicBlock = 1 << 1,
	PartialCover = 1 << 2,
	LightSource  = 1 << 3,
	WaterDam     = 1 << 4
};
ENUM_CLASS_FLAGS(EWSFCellObstacleFlags);

/**
 * Compact, cache-friendly cell record for the 2.5D tactical battlefield grid.
 * Combines continuous ground/water height, discrete StarCraft II style cliff tiers & ramps,
 * DataAsset terrain palette index, obstacle bitflags, and 5Hz elemental surface state.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFBattleCell
{
	GENERATED_BODY()

	/** Ground elevation in UE world units (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	float BaseHeight = 0.0f;

	/** Standing or flowing water column depth above BaseHeight in UE world units (cm). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	float WaterDepth = 0.0f;

	/** StarCraft II style discrete cliff tier index. Traversable across tiers only via ramp cells. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	uint8 CliffLevel = 0;

	/** Compact O(1) index into the active battle's Terrain Palette DataAsset. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	uint8 TerrainPaletteIndex = 0;

	/** Bitmask of EWSFCellObstacleFlags. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField", Meta = (Bitmask, BitmaskEnum = "/Script/WSFSpatial.EWSFCellObstacleFlags"))
	uint8 ObstacleFlags = 0;

	/** True if this cell acts as a ramp allowing unit traversal between adjacent CliffLevels. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	uint8 bIsRamp : 1;

	/** Physical/elemental surface state (fire, oil, ice, smoke, scorched inertness). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	FWSFCellElementState ElementState;

	FWSFBattleCell()
		: bIsRamp(0)
	{
	}

	/** Total top surface elevation including water depth. */
	FORCEINLINE float GetSurfaceHeight() const
	{
		return BaseHeight + WaterDepth;
	}

	/** True when static walls, dynamic barricades/gates, or intact water dams block unit occupancy. */
	FORCEINLINE bool IsBlocked() const
	{
		constexpr uint8 BlockingMask = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock)
			| static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock)
			| static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
		return (ObstacleFlags & BlockingMask) != 0;
	}

	/** True when liquid floodwater can enter or exit this cell (not walled, dammed, or frozen solid). */
	FORCEINLINE bool IsWaterFlowPassable() const
	{
		constexpr uint8 WaterBlockingMask = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock)
			| static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
		return (ObstacleFlags & WaterBlockingMask) == 0 && !ElementState.bFrozenSurface;
	}

	/** True when standing/flowing water is present on this cell. */
	FORCEINLINE bool HasWater() const
	{
		return WaterDepth > KINDA_SMALL_NUMBER;
	}

	/** Convenience check for a specific obstacle flag. */
	FORCEINLINE bool HasObstacleFlag(EWSFCellObstacleFlags Flag) const
	{
		return (ObstacleFlags & static_cast<uint8>(Flag)) != 0;
	}
};

/**
 * Contiguous 2.5D tactical battlefield spatial representation.
 * Provides O(1) cell access, smooth bilinear height/slope sampling, StarCraft II cliff/ramp
 * adjacency rules, runtime crater/mound deformation, dynamic obstacle toggling, zero-allocation
 * floodwater cellular automata, and night-battle illumination queries.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFBattleField25D
{
	GENERATED_BODY()

public:
	/** Row-major contiguous grid cells (Index = Y * GridWidth + X). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|BattleField")
	TArray<FWSFBattleCell> Cells;

	/** Number of columns along the X axis. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|BattleField")
	int32 GridWidth = 0;

	/** Number of rows along the Y axis. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|BattleField")
	int32 GridHeight = 0;

	/** Edge length of each square cell in UE units (default 100.0f = 1m). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|BattleField")
	float CellSize = 100.0f;

	/** Minimum XY world-space corner corresponding to cell (0, 0)'s min corner. */
	UPROPERTY(EditAnywhere, Category = "WSF|BattleField")
	FVector2f Origin2D = FVector2f::ZeroVector;

public:
	/** Allocates and initializes the 2.5D grid with uniform default cells. */
	void Initialize(
		int32 InGridWidth,
		int32 InGridHeight,
		float InCellSize = 100.0f,
		FVector2f InOrigin2D = FVector2f::ZeroVector,
		const FWSFBattleCell& DefaultCell = FWSFBattleCell());

	/** Clears grid dimensions and cell storage. */
	void Reset();

	FORCEINLINE bool IsValidGrid() const
	{
		return GridWidth > 0 && GridHeight > 0 && CellSize > KINDA_SMALL_NUMBER && Cells.Num() == (GridWidth * GridHeight);
	}

	FORCEINLINE int32 GetNumCells() const
	{
		return Cells.Num();
	}

	/** Converts a 2D world position to integer grid coordinates (unclamped). */
	FORCEINLINE FIntPoint WorldToCell(FVector2f WorldPos2D) const
	{
		const float InvCellSize = (CellSize > KINDA_SMALL_NUMBER) ? (1.0f / CellSize) : 0.0f;
		const int32 CellX = FMath::FloorToInt((WorldPos2D.X - Origin2D.X) * InvCellSize);
		const int32 CellY = FMath::FloorToInt((WorldPos2D.Y - Origin2D.Y) * InvCellSize);
		return FIntPoint(CellX, CellY);
	}

	/** Returns the 2D world-space center of cell (CellX, CellY). */
	FORCEINLINE FVector2f CellToWorldCenter(int32 CellX, int32 CellY) const
	{
		return FVector2f(
			Origin2D.X + (static_cast<float>(CellX) + 0.5f) * CellSize,
			Origin2D.Y + (static_cast<float>(CellY) + 0.5f) * CellSize);
	}

	FORCEINLINE FVector2f CellToWorldCenter(FIntPoint CellCoord) const
	{
		return CellToWorldCenter(CellCoord.X, CellCoord.Y);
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

	FORCEINLINE int32 GetCellIndex(FIntPoint CellCoord) const
	{
		return GetCellIndex(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE const FWSFBattleCell& GetCell(int32 CellX, int32 CellY) const
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	FORCEINLINE const FWSFBattleCell& GetCell(FIntPoint CellCoord) const
	{
		return GetCell(CellCoord.X, CellCoord.Y);
	}

	FORCEINLINE FWSFBattleCell& GetCellMutable(int32 CellX, int32 CellY)
	{
		checkSlow(IsValidCell(CellX, CellY));
		return Cells[GetCellIndex(CellX, CellY)];
	}

	FORCEINLINE FWSFBattleCell& GetCellMutable(FIntPoint CellCoord)
	{
		return GetCellMutable(CellCoord.X, CellCoord.Y);
	}

	/** Bilinearly samples BaseHeight across surrounding cell centers. */
	float SampleGroundHeight(FVector2f WorldPos2D) const;

	/** Bilinearly samples BaseHeight + WaterDepth across surrounding cell centers. */
	float SampleSurfaceHeight(FVector2f WorldPos2D) const;

	/** Samples the 2D ground slope gradient (dh/dx, dh/dy) at WorldPos2D. */
	FVector2f SampleSlopeGradient(FVector2f WorldPos2D) const;

	/**
	 * StarCraft II style cliff/ramp neighbor traversal check.
	 * Blocked if target IsBlocked(), if CliffLevel differs and neither cell has bIsRamp,
	 * or if |To.BaseHeight - From.BaseHeight| exceeds MaxClimbHeightDelta.
	 */
	bool CanTraverseBetweenAdjacentCells(
		int32 FromX,
		int32 FromY,
		int32 ToX,
		int32 ToY,
		float MaxClimbHeightDelta) const;

	/**
	 * Smoothly deforms ground BaseHeight within a circular disc (e.g. boulder crater, earth wall collapse),
	 * updating discrete CliffLevel on non-ramp cells when CliffStepHeight > 0.
	 */
	void DeformHeightCircle(
		FVector2f WorldCenter,
		float WorldRadius,
		float HeightDelta,
		float CliffStepHeight = 200.0f);

	/** Sets and clears obstacle bitflags across all cells overlapping the world-space AABB [WorldMin, WorldMax]. */
	void SetDynamicObstacleRect(
		FVector2f WorldMin,
		FVector2f WorldMax,
		uint8 FlagsToSet,
		uint8 FlagsToClear);

	FORCEINLINE void SetDynamicObstacleRect(
		FVector2f WorldMin,
		FVector2f WorldMax,
		EWSFCellObstacleFlags FlagsToSet,
		EWSFCellObstacleFlags FlagsToClear = EWSFCellObstacleFlags::None)
	{
		SetDynamicObstacleRect(WorldMin, WorldMax, static_cast<uint8>(FlagsToSet), static_cast<uint8>(FlagsToClear));
	}

	/**
	 * Executes one mass-conserving cellular automata flood step, redistributing WaterDepth from higher
	 * total water surface (BaseHeight + WaterDepth) to lower water-passable 4-neighbors.
	 * Performs zero heap allocations when ScratchWaterDeltaBuffer is pre-sized to Cells.Num().
	 */
	void StepWaterFloodAutomata(TArray<float>& ScratchWaterDeltaBuffer, float FlowRate = 0.25f);

	/**
	 * Returns true immediately during daytime/non-night battles; in night battles checks cells within
	 * LightSourceRadiusCells for EWSFCellObstacleFlags::LightSource or an active glowing/burning element.
	 */
	bool IsWorldPosIlluminated(
		FVector2f WorldPos2D,
		bool bIsNightBattle,
		float LightSourceRadiusCells = 6.0f) const;

	/**
	 * Casts a 3D line segment [Start3D -> End3D] across the 2.5D heightfield and obstacle flags.
	 * Returns true if blocked by an intervening terrain ridge (RayZ < GroundZ + RidgeClearanceCm)
	 * or any cell matching BlockingObstacleMask, outputting OutHitFraction in [0..1] and OutBlockedCell.
	 */
	bool RaycastHeightField25D(
		const FVector3f& Start3D,
		const FVector3f& End3D,
		float RidgeClearanceCm,
		uint8 BlockingObstacleMask,
		float& OutHitFraction,
		FIntPoint& OutBlockedCell) const;
};

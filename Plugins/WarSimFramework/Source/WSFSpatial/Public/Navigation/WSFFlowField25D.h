// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "BattleField/WSFBattleField25D.h"

/**
 * Cost & passability parameters for 2.5D flow-field generation.
 * Allows cavalry, infantry, and naval/amphibious squads to generate tailored steering fields
 * over the same FWSFBattleField25D without duplicating terrain storage.
 */
struct WSFSPATIAL_API FWSFFlowFieldCostParams
{
	/**
	 * Optional traversal cost multiplier indexed by FWSFBattleCell::TerrainPaletteIndex.
	 * Values <= 0.0f mark that terrain palette entry as impassable.
	 * If empty or out-of-range for a cell's index, defaults to 1.0f.
	 */
	TConstArrayView<float> PaletteTraversalCosts;

	/** Extra traversal cost added per unit rise-over-run uphill slope. */
	float UphillSlopePenaltyScale = 2.0f;

	/**
	 * Optional external per-cell extra traversal cost penalties (length == Field.GetNumCells()),
	 * allowing upper layers (e.g. WSFEnvironment fire/mud/hazard overlays) to feed dynamic pathing
	 * avoidance costs without coupling WSFSpatial to any environmental element definitions.
	 */
	TConstArrayView<float> ExternalCellCostPenalties;

	/** Water depth threshold (in UE cm) above which liquid water is treated as deep water. */
	float DeepWaterThreshold = 120.0f;

	/** If false, liquid water with WaterDepth >= DeepWaterThreshold is impassable. */
	bool bAllowDeepWater = false;

	/** Maximum allowed BaseHeight delta between adjacent cells during step traversal. */
	float MaxClimbHeightDelta = 150.0f;
};

/**
 * Zero-hot-path-allocation 2.5D Dijkstra Integration & Steering Flow Field.
 * Pre-allocates integration, vector, and indexed min-heap buffers so repeated pathing updates
 * across 256x256+ grids perform zero heap allocations once sized.
 */
class WSFSPATIAL_API FWSFFlowField25D
{
public:
	static constexpr float UnreachableCost = 1.0e30f;

	/** Integrated path cost to the nearest seeded goal cell (UnreachableCost if unreachable). */
	TArray<float> IntegrationCost;

	/** Normalized 2D world-space steering vectors pointing down the integration gradient. */
	TArray<FVector2f> FlowVectors;

public:
	FWSFFlowField25D() = default;

	/** Pre-sizes all internal buffers for a given grid resolution without shrinking existing capacity. */
	void ReserveForGrid(int32 InGridWidth, int32 InGridHeight);

	/** Clears dimensions and resets active buffers while retaining allocated memory capacity. */
	void Reset();

	FORCEINLINE int32 GetGridWidth() const { return GridWidth; }
	FORCEINLINE int32 GetGridHeight() const { return GridHeight; }
	FORCEINLINE bool IsValidForField(const FWSFBattleField25D& Field) const
	{
		return Field.IsValidGrid()
			&& GridWidth == Field.GridWidth
			&& GridHeight == Field.GridHeight
			&& FlowVectors.Num() == Field.GetNumCells()
			&& IntegrationCost.Num() == Field.GetNumCells();
	}

	FORCEINLINE bool IsCellReachable(int32 CellX, int32 CellY) const
	{
		if (CellX < 0 || CellX >= GridWidth || CellY < 0 || CellY >= GridHeight)
		{
			return false;
		}
		return IntegrationCost[CellY * GridWidth + CellX] < (UnreachableCost * 0.5f);
	}

	FORCEINLINE float GetCellIntegrationCost(int32 CellX, int32 CellY) const
	{
		if (CellX < 0 || CellX >= GridWidth || CellY < 0 || CellY >= GridHeight)
		{
			return UnreachableCost;
		}
		return IntegrationCost[CellY * GridWidth + CellX];
	}

	FORCEINLINE FVector2f GetCellFlowVector(int32 CellX, int32 CellY) const
	{
		if (CellX < 0 || CellX >= GridWidth || CellY < 0 || CellY >= GridHeight)
		{
			return FVector2f::ZeroVector;
		}
		return FlowVectors[CellY * GridWidth + CellX];
	}

	/**
	 * Runs 8-neighbor Dijkstra wave propagation from GoalCells across Field, then computes
	 * wall-safe normalized 2D steering FlowVectors. Performs zero heap allocations once buffers are sized.
	 */
	void GenerateFlowField(
		const FWSFBattleField25D& Field,
		TConstArrayView<FIntPoint> GoalCells,
		const FWSFFlowFieldCostParams& CostParams);

	/** Bilinearly samples the normalized 2D steering vector at WorldPos2D across reachable cells. */
	FVector2f SampleFlowVector(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const;

private:
	static constexpr int32 HeapPosNotVisited = INDEX_NONE;
	static constexpr int32 HeapPosClosed = -2;

	int32 GridWidth = 0;
	int32 GridHeight = 0;

	/** Indexed binary min-heap storing flat cell indices ordered by IntegrationCost. */
	TArray<int32> OpenHeapCellIndices;

	/** Maps flat cell index -> current slot in OpenHeapCellIndices (or HeapPosNotVisited / HeapPosClosed). */
	TArray<int32> CellHeapPositions;

private:
	void HeapPushOrDecreaseKey(int32 CellIndex);
	int32 HeapPopMin();
	void HeapSiftUp(int32 HeapSlot);
	void HeapSiftDown(int32 HeapSlot);

	static float EvaluateCellBaseCostMultiplier(
		const FWSFBattleCell& Cell,
		int32 CellIndex,
		const FWSFFlowFieldCostParams& CostParams,
		bool& bOutPassable);
};

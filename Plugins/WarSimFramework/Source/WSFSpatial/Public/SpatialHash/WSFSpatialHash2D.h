// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"

/**
 * High-performance flat-array uniform 2D spatial hash for 1,000 ~ 5,000+ tactical agents.
 * Uses intrusive index-linked lists (CellHeads + NextAgentInCell) so per-tick 30Hz Rebuild()
 * and local crowd separation / combat target QueryRadius() perform zero heap allocations.
 */
class WSFSPATIAL_API FWSFSpatialHash2D
{
public:
	FWSFSpatialHash2D() = default;

	/** Configures grid origin, cell size, and dimensions, allocating CellHeads initialized to INDEX_NONE. */
	void Initialize(FVector2f InOrigin2D, float InCellSize, int32 InGridWidth, int32 InGridHeight);

	/** Pre-allocates NextAgentInCell capacity so subsequent Rebuild calls up to MaxAgents do zero allocations. */
	void ReserveAgents(int32 MaxAgents);

	/** Resets dimensions and internal arrays. */
	void Reset();

	/**
	 * Rebuilds the intrusive cell linked lists for all AgentPositions in O(NumCells + NumAgents).
	 * Zero heap allocations when AgentPositions.Num() <= NextAgentInCell.Max().
	 */
	void Rebuild(TConstArrayView<FVector2f> AgentPositions);

	/**
	 * Appends indices of all agents within exact Euclidean Radius of Center into OutNeighbors.
	 * Does NOT clear OutNeighbors prior to appending.
	 */
	void QueryRadius(
		FVector2f Center,
		float Radius,
		TConstArrayView<FVector2f> AgentPositions,
		TArray<int32>& OutNeighbors,
		int32 IgnoreAgentIndex = INDEX_NONE) const;

	FORCEINLINE bool IsInitialized() const
	{
		return GridWidth > 0 && GridHeight > 0 && CellHeads.Num() == (GridWidth * GridHeight);
	}

	FORCEINLINE FVector2f GetOrigin2D() const { return Origin2D; }
	FORCEINLINE float GetCellSize() const { return CellSize; }
	FORCEINLINE int32 GetGridWidth() const { return GridWidth; }
	FORCEINLINE int32 GetGridHeight() const { return GridHeight; }
	FORCEINLINE int32 GetIndexedAgentCount() const { return NextAgentInCell.Num(); }

	FORCEINLINE const TArray<int32>& GetCellHeads() const { return CellHeads; }
	FORCEINLINE const TArray<int32>& GetNextAgentInCell() const { return NextAgentInCell; }

private:
	FORCEINLINE int32 WorldToClampedCellX(float WorldX) const
	{
		const int32 RawX = FMath::FloorToInt((WorldX - Origin2D.X) * InvCellSize);
		return FMath::Clamp(RawX, 0, GridWidth - 1);
	}

	FORCEINLINE int32 WorldToClampedCellY(float WorldY) const
	{
		const int32 RawY = FMath::FloorToInt((WorldY - Origin2D.Y) * InvCellSize);
		return FMath::Clamp(RawY, 0, GridHeight - 1);
	}

private:
	FVector2f Origin2D = FVector2f::ZeroVector;
	float CellSize = 100.0f;
	float InvCellSize = 0.01f;
	int32 GridWidth = 0;
	int32 GridHeight = 0;

	/** Head agent index per flat grid cell (INDEX_NONE when empty). */
	TArray<int32> CellHeads;

	/** Singly-linked next agent index within the same spatial cell (INDEX_NONE at tail). */
	TArray<int32> NextAgentInCell;
};

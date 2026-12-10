// Copyright WarSim Team. All Rights Reserved.

#include "SpatialHash/WSFSpatialHash2D.h"
#include "HAL/UnrealMemory.h"

void FWSFSpatialHash2D::Initialize(
	FVector2f InOrigin2D,
	float InCellSize,
	int32 InGridWidth,
	int32 InGridHeight)
{
	Origin2D = InOrigin2D;
	CellSize = FMath::Max(1.0f, InCellSize);
	InvCellSize = 1.0f / CellSize;
	GridWidth = FMath::Max(0, InGridWidth);
	GridHeight = FMath::Max(0, InGridHeight);

	const int32 TotalCells = GridWidth * GridHeight;
	CellHeads.SetNumUninitialized(TotalCells, EAllowShrinking::No);
	if (TotalCells > 0)
	{
		static_assert(INDEX_NONE == -1, "Memset 0xFF assumes INDEX_NONE == -1");
		FMemory::Memset(CellHeads.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(TotalCells));
	}

	NextAgentInCell.Reset();
}

void FWSFSpatialHash2D::ReserveAgents(int32 MaxAgents)
{
	if (MaxAgents > 0)
	{
		NextAgentInCell.Reserve(MaxAgents);
	}
}

void FWSFSpatialHash2D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	CellHeads.Reset();
	NextAgentInCell.Reset();
}

void FWSFSpatialHash2D::Rebuild(TConstArrayView<FVector2f> AgentPositions)
{
	if (!IsInitialized())
	{
		return;
	}

	const int32 TotalCells = CellHeads.Num();
	static_assert(INDEX_NONE == -1, "Memset 0xFF assumes INDEX_NONE == -1");
	FMemory::Memset(CellHeads.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(TotalCells));

	const int32 NumAgents = AgentPositions.Num();
	NextAgentInCell.SetNumUninitialized(NumAgents, EAllowShrinking::No);
	if (NumAgents == 0)
	{
		return;
	}

	int32* RESTRICT HeadsData = CellHeads.GetData();
	int32* RESTRICT NextData = NextAgentInCell.GetData();
	const FVector2f* RESTRICT PosData = AgentPositions.GetData();

	for (int32 AgentIdx = 0; AgentIdx < NumAgents; ++AgentIdx)
	{
		const FVector2f Pos = PosData[AgentIdx];
		const int32 CellX = WorldToClampedCellX(Pos.X);
		const int32 CellY = WorldToClampedCellY(Pos.Y);
		const int32 CellIdx = CellY * GridWidth + CellX;

		NextData[AgentIdx] = HeadsData[CellIdx];
		HeadsData[CellIdx] = AgentIdx;
	}
}

void FWSFSpatialHash2D::QueryRadius(
	FVector2f Center,
	float Radius,
	TConstArrayView<FVector2f> AgentPositions,
	TArray<int32>& OutNeighbors,
	int32 IgnoreAgentIndex) const
{
	if (!IsInitialized() || Radius < 0.0f || NextAgentInCell.IsEmpty() || AgentPositions.IsEmpty())
	{
		return;
	}

	const int32 MinCellX = WorldToClampedCellX(Center.X - Radius);
	const int32 MaxCellX = WorldToClampedCellX(Center.X + Radius);
	const int32 MinCellY = WorldToClampedCellY(Center.Y - Radius);
	const int32 MaxCellY = WorldToClampedCellY(Center.Y + Radius);

	const float RadiusSq = Radius * Radius;
	const int32 MaxSafeAgentCount = FMath::Min(AgentPositions.Num(), NextAgentInCell.Num());

	const int32* RESTRICT HeadsData = CellHeads.GetData();
	const int32* RESTRICT NextData = NextAgentInCell.GetData();
	const FVector2f* RESTRICT PosData = AgentPositions.GetData();

	for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
	{
		const int32 RowOffset = CellY * GridWidth;
		for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
		{
			int32 AgentIdx = HeadsData[RowOffset + CellX];
			while (AgentIdx != INDEX_NONE)
			{
				const int32 NextIdx = NextData[AgentIdx];
				if (AgentIdx != IgnoreAgentIndex && AgentIdx < MaxSafeAgentCount)
				{
					const float DistSq = FVector2f::DistSquared(PosData[AgentIdx], Center);
					if (DistSq <= RadiusSq)
					{
						OutNeighbors.Add(AgentIdx);
					}
				}
				AgentIdx = NextIdx;
			}
		}
	}
}

// Copyright WarSim Team. All Rights Reserved.

#include "SpatialHash/WSFSpatialHash2D.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"
#include "WSFGridDimensions.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFSpatialHash2D::Initialize(
	FVector2f InOrigin2D,
	float InCellSize,
	int32 InGridWidth,
	int32 InGridHeight)
{
	const int32 TotalCells = WSFGridDimensions::CheckedCellCount(InGridWidth, InGridHeight);
	if (TotalCells == 0)
	{
		// 重用索引时即使新尺寸非法，也不能让后续查询看到上一次重建的常规桶或巨型层。
		Reset();
		return;
	}
	Origin2D = InOrigin2D;
	CellSize = FMath::Max(1.0f, InCellSize);
	InvCellSize = 1.0f / CellSize;
	GridWidth = InGridWidth;
	GridHeight = InGridHeight;
	IndexedAgentCount = 0;
	MaxSmallTierRadius = 0.0f;

	CellHeads.SetNumUninitialized(TotalCells, EAllowShrinking::No);
	static_assert(INDEX_NONE == -1, "Memset 0xFF assumes INDEX_NONE == -1");
	FMemory::Memset(CellHeads.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(TotalCells));

	NextAgentInCell.Reset();
	LargeAgentIndices.Reset();
}

void FWSFSpatialHash2D::ReserveAgents(int32 MaxAgents, int32 ExpectedLargeAgents)
{
	if (MaxAgents > 0)
	{
		NextAgentInCell.Reserve(MaxAgents);
	}
	if (ExpectedLargeAgents > 0)
	{
		LargeAgentIndices.Reserve(ExpectedLargeAgents);
	}
}

void FWSFSpatialHash2D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	IndexedAgentCount = 0;
	MaxSmallTierRadius = 0.0f;
	CellHeads.Reset();
	NextAgentInCell.Reset();
	LargeAgentIndices.Reset();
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
	IndexedAgentCount = NumAgents;
	MaxSmallTierRadius = 0.0f;
	LargeAgentIndices.Reset();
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

void FWSFSpatialHash2D::RebuildWithRadii(
	TConstArrayView<FVector2f> AgentPositions,
	TConstArrayView<float> AgentRadii,
	float LargeRadiusThreshold)
{
	if (AgentRadii.IsEmpty())
	{
		Rebuild(AgentPositions);
		return;
	}
	RebuildDiscIndex(AgentPositions, AgentRadii, nullptr,
		FMath::Min(AgentPositions.Num(), AgentRadii.Num()), LargeRadiusThreshold);
}

void FWSFSpatialHash2D::RebuildWithActiveRadii(
	TConstArrayView<FVector2f> AgentPositions,
	TConstArrayView<float> AgentRadii,
	TConstArrayView<uint8> Active,
	float LargeRadiusThreshold)
{
	RebuildDiscIndex(AgentPositions, AgentRadii, Active.GetData(),
		FMath::Min3(AgentPositions.Num(), AgentRadii.Num(), Active.Num()), LargeRadiusThreshold);
}

void FWSFSpatialHash2D::RebuildDiscIndex(
	TConstArrayView<FVector2f> AgentPositions,
	TConstArrayView<float> AgentRadii,
	const uint8* Active,
	int32 NumAgents,
	float LargeRadiusThreshold)
{
	if (!IsInitialized())
	{
		return;
	}

	const int32 TotalCells = CellHeads.Num();
	static_assert(INDEX_NONE == -1, "批量清空要求无效下标为全一位模式");
	FMemory::Memset(CellHeads.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(TotalCells));

	IndexedAgentCount = NumAgents;
	MaxSmallTierRadius = 0.0f;
	LargeAgentIndices.Reset();
	NextAgentInCell.SetNumUninitialized(NumAgents, EAllowShrinking::No);
	if (NumAgents == 0)
	{
		return;
	}

	const float EffectiveThreshold = (LargeRadiusThreshold > KINDA_SMALL_NUMBER)
		? LargeRadiusThreshold
		: (CellSize * 0.65f);

	int32* RESTRICT HeadsData = CellHeads.GetData();
	int32* RESTRICT NextData = NextAgentInCell.GetData();
	const FVector2f* RESTRICT PosData = AgentPositions.GetData();
	const float* RESTRICT RadiiData = AgentRadii.GetData();

	float ObservedMaxSmallR = 0.0f;

	for (int32 AgentIdx = 0; AgentIdx < NumAgents; ++AgentIdx)
	{
		// 保留原始链表槽位供外部追溯，但不读取离场位置和半径，避免扩大搜索范围或挤入巨型层。
		if (Active && !Active[AgentIdx])
		{
			NextData[AgentIdx] = INDEX_NONE;
			--IndexedAgentCount;
			continue;
		}
		const float AgentR = FMath::Max(0.0f, RadiiData[AgentIdx]);
		if (AgentR > EffectiveThreshold)
		{
			NextData[AgentIdx] = INDEX_NONE;
			LargeAgentIndices.Add(AgentIdx);
		}
		else
		{
			ObservedMaxSmallR = FMath::Max(ObservedMaxSmallR, AgentR);
			const FVector2f Pos = PosData[AgentIdx];
			const int32 CellX = WorldToClampedCellX(Pos.X);
			const int32 CellY = WorldToClampedCellY(Pos.Y);
			const int32 CellIdx = CellY * GridWidth + CellX;

			NextData[AgentIdx] = HeadsData[CellIdx];
			HeadsData[CellIdx] = AgentIdx;
		}
	}

	MaxSmallTierRadius = ObservedMaxSmallR;
}

void FWSFSpatialHash2D::QueryRadius(
	FVector2f Center,
	float Radius,
	TConstArrayView<FVector2f> AgentPositions,
	TArray<int32>& OutNeighbors,
	int32 IgnoreAgentIndex) const
{
	if (!IsInitialized() || Radius < 0.0f || IndexedAgentCount <= 0 || AgentPositions.IsEmpty())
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

	// 若通过 RebuildWithRadii 启用了巨型层分桶，同步检查巨型层圆心距离以保持点查询语义 100% 完备无重无漏
	const int32 NumLarge = LargeAgentIndices.Num();
	if (NumLarge > 0)
	{
		const int32* RESTRICT LargeData = LargeAgentIndices.GetData();
		for (int32 LargeSlot = 0; LargeSlot < NumLarge; ++LargeSlot)
		{
			const int32 AgentIdx = LargeData[LargeSlot];
			if (AgentIdx != IgnoreAgentIndex && AgentIdx >= 0 && AgentIdx < MaxSafeAgentCount)
			{
				if (FVector2f::DistSquared(PosData[AgentIdx], Center) <= RadiusSq)
				{
					OutNeighbors.Add(AgentIdx);
				}
			}
		}
	}
}

void FWSFSpatialHash2D::QueryOverlappingDiscs(
	FVector2f QueryCenter,
	float QueryRadius,
	TConstArrayView<FVector2f> AgentPositions,
	TConstArrayView<float> AgentRadii,
	TArray<int32>& OutOverlappingAgents,
	int32 IgnoreAgentIndex) const
{
	ForEachOverlappingDisc(
		QueryCenter,
		QueryRadius,
		AgentPositions,
		AgentRadii,
		IgnoreAgentIndex,
		[&OutOverlappingAgents](int32 HitIndex)
		{
			OutOverlappingAgents.Add(HitIndex);
		});
}

void FWSFSpatialHash2D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddVector2f(Origin2D);
	Checksum.AddFloat(CellSize);
	Checksum.AddInt32(GridWidth);
	Checksum.AddInt32(GridHeight);
	Checksum.AddInt32(IndexedAgentCount);
	Checksum.AddFloat(MaxSmallTierRadius);
	Checksum.AddInt32(CellHeads.Num());
	for (const int32 Head : CellHeads)
	{
		Checksum.AddInt32(Head);
	}
	Checksum.AddInt32(NextAgentInCell.Num());
	for (const int32 Next : NextAgentInCell)
	{
		Checksum.AddInt32(Next);
	}
	Checksum.AddInt32(LargeAgentIndices.Num());
	for (const int32 LargeIdx : LargeAgentIndices)
	{
		Checksum.AddInt32(LargeIdx);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

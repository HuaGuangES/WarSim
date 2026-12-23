// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFChecksum.h"

/**
 * @file WSFSpatialHash2D.h
 * @brief 面向 1,000 ~ 5,000+ 同屏单位的零堆分配、多线程只读安全、支持异构大体积器械的双层 2D 空间哈希索引。
 *
 * 异构半径双层分桶设计（Dual-Tier Disjoint Partitioning）：
 * 1. 常规层（Small Tier，半径 <= LargeRadiusThreshold，如 35~65cm 的步骑兵，占全场 98%+）：
 *    走 O(1) 均匀网格侵入式单向链表（CellHeads + NextAgentInCell），并精确记录常规层实际最大半径 MaxSmallTierRadius；
 * 2. 巨型层（Large Tier，半径 > LargeRadiusThreshold，如 150~250cm 的攻城冲车、井阑、战象）：
 *    剥离至独立的连续紧凑索引表 LargeAgentIndices（不撑大常规层的网格搜索外扩半径！）；
 * 3. 核心收益：
 *    - 两层严格不相交（无重复命中，无需线程不安全的 Visited 标记数组，所有 const 查询天然支持 ParallelFor 并行只读）；
 *    - 海量小步兵每帧碰撞检测仍仅扫描极窄的 2x2 邻域格，同时 100% 零漏检任何圆心在远处但车体已接触的巨型攻城器械。
 */
class WSFSPATIAL_API FWSFSpatialHash2D
{
public:
	FWSFSpatialHash2D() = default;

	/** 初始化空间网格原点、单格尺寸与行列数，并将 CellHeads 置为 INDEX_NONE。 */
	void Initialize(FVector2f InOrigin2D, float InCellSize, int32 InGridWidth, int32 InGridHeight);

	/** 预分配最多 MaxAgents 个单位的内部链表与巨型层容量，保证后续 30Hz Rebuild 全程零堆内存分配。 */
	void ReserveAgents(int32 MaxAgents, int32 ExpectedLargeAgents = 32);

	/** 清空网格维度与全部内部缓冲区。 */
	void Reset();

	/**
	 * 经典零体积圆心点模式重建：将所有单位均按圆心归入均匀网格链表，复杂度 O(NumCells + NumAgents)。
	 */
	void Rebuild(TConstArrayView<FVector2f> AgentPositions);

	/**
	 * 异构碰撞体积双层重建：
	 * - 半径 <= EffectiveThreshold 的常规单位进入均匀网格侵入式链表，并统计 MaxSmallTierRadius；
	 * - 半径 > EffectiveThreshold 的巨型器械进入紧凑表 LargeAgentIndices；
	 * @param LargeRadiusThreshold 分层半径阈值（传入 <= 0.0f 时自动采用 0.65f * CellSize）。
	 */
	void RebuildWithRadii(
		TConstArrayView<FVector2f> AgentPositions,
		TConstArrayView<float> AgentRadii,
		float LargeRadiusThreshold = 0.0f);

	/**
	 * 仅为掩码非零的圆盘入桶，返回的下标仍对应原始数组。三个视图只读取共同前缀，
	 * 因此空掩码会清空索引。常规层与巨型层的相对访问顺序等同于全量查询后过滤掩码。
	 * 预留时 MaxAgents 应覆盖原数组长度，ExpectedLargeAgents 应覆盖在场巨型单位峰值。
	 */
	void RebuildWithActiveRadii(
		TConstArrayView<FVector2f> AgentPositions,
		TConstArrayView<float> AgentRadii,
		TConstArrayView<uint8> Active,
		float LargeRadiusThreshold = 0.0f);

	/**
	 * 圆心距离查询：将圆心距离 Center 不超过 Radius 的所有单位下标追加至 OutNeighbors（不会清空 OutNeighbors 原有内容）。
	 * 多线程只读安全（无任何内部可变状态修改）。
	 */
	void QueryRadius(
		FVector2f Center,
		float Radius,
		TConstArrayView<FVector2f> AgentPositions,
		TArray<int32>& OutNeighbors,
		int32 IgnoreAgentIndex = INDEX_NONE) const;

	/**
	 * 异构圆盘体积相交查询（物理推挤与近战接触专用）：
	 * 查找所有满足 `Distance(AgentPos[i], QueryCenter) <= (QueryRadius + AgentRadii[i])` 的相交单位并追加至 OutOverlappingAgents。
	 * 自动结合常规层动态窄包络（QueryRadius + MaxSmallTierRadius）与巨型层紧凑表，100% 零漏检且多线程 ParallelFor 只读安全。
	 */
	void QueryOverlappingDiscs(
		FVector2f QueryCenter,
		float QueryRadius,
		TConstArrayView<FVector2f> AgentPositions,
		TConstArrayView<float> AgentRadii,
		TArray<int32>& OutOverlappingAgents,
		int32 IgnoreAgentIndex = INDEX_NONE) const;

	/**
	 * 零临时数组回调版异构圆盘相交遍历（适用于 ParallelFor 热路径直接累加分离推力）：
	 * @param Visitor 形如 `void(int32 NeighborIndex)` 的回调函数
	 */
	template <typename TVisitor>
	void ForEachOverlappingDisc(
		FVector2f QueryCenter,
		float QueryRadius,
		TConstArrayView<FVector2f> AgentPositions,
		TConstArrayView<float> AgentRadii,
		int32 IgnoreAgentIndex,
		TVisitor&& Visitor) const
	{
		if (!IsInitialized() || QueryRadius < 0.0f || IndexedAgentCount <= 0 || AgentPositions.IsEmpty())
		{
			return;
		}

		// 在场数量可能远小于最后一个在场对象的原始下标。
		const int32 MaxSafeCount = FMath::Min3(NextAgentInCell.Num(), AgentPositions.Num(), AgentRadii.Num());
		if (MaxSafeCount <= 0)
		{
			return;
		}

		const FVector2f* RESTRICT PosData = AgentPositions.GetData();
		const float* RESTRICT RadiiData = AgentRadii.GetData();

		// 1. 常规层按行扫描，桶内保持原始下标从大到小的头插顺序。
		const float GridReach = QueryRadius + MaxSmallTierRadius;
		const int32 MinCellX = WorldToClampedCellX(QueryCenter.X - GridReach);
		const int32 MaxCellX = WorldToClampedCellX(QueryCenter.X + GridReach);
		const int32 MinCellY = WorldToClampedCellY(QueryCenter.Y - GridReach);
		const int32 MaxCellY = WorldToClampedCellY(QueryCenter.Y + GridReach);

		const int32* RESTRICT HeadsData = CellHeads.GetData();
		const int32* RESTRICT NextData = NextAgentInCell.GetData();

		for (int32 CellY = MinCellY; CellY <= MaxCellY; ++CellY)
		{
			const int32 RowOffset = CellY * GridWidth;
			for (int32 CellX = MinCellX; CellX <= MaxCellX; ++CellX)
			{
				int32 AgentIdx = HeadsData[RowOffset + CellX];
				while (AgentIdx != INDEX_NONE)
				{
					const int32 NextIdx = NextData[AgentIdx];
					if (AgentIdx != IgnoreAgentIndex && AgentIdx < MaxSafeCount)
					{
						const float CombinedR = QueryRadius + FMath::Max(0.0f, RadiiData[AgentIdx]);
						if (FVector2f::DistSquared(PosData[AgentIdx], QueryCenter) <= (CombinedR * CombinedR))
						{
							Visitor(AgentIdx);
						}
					}
					AgentIdx = NextIdx;
				}
			}
		}

		// 2. 扫描巨型器械紧凑层
		const int32 NumLarge = LargeAgentIndices.Num();
		const int32* RESTRICT LargeData = LargeAgentIndices.GetData();
		for (int32 LargeSlot = 0; LargeSlot < NumLarge; ++LargeSlot)
		{
			const int32 AgentIdx = LargeData[LargeSlot];
			if (AgentIdx != IgnoreAgentIndex && AgentIdx >= 0 && AgentIdx < MaxSafeCount)
			{
				const float CombinedR = QueryRadius + FMath::Max(0.0f, RadiiData[AgentIdx]);
				if (FVector2f::DistSquared(PosData[AgentIdx], QueryCenter) <= (CombinedR * CombinedR))
				{
					Visitor(AgentIdx);
				}
			}
		}
	}

	FORCEINLINE bool IsInitialized() const
	{
		return GridWidth > 0 && GridHeight > 0 && CellHeads.Num() == (GridWidth * GridHeight);
	}

	FORCEINLINE FVector2f GetOrigin2D() const { return Origin2D; }
	FORCEINLINE float GetCellSize() const { return CellSize; }
	FORCEINLINE int32 GetGridWidth() const { return GridWidth; }
	FORCEINLINE int32 GetGridHeight() const { return GridHeight; }
	/** 实际入桶的对象数。稀疏掩码下的下标上界由 GetNextAgentInCell().Num() 给出。 */
	FORCEINLINE int32 GetIndexedAgentCount() const { return IndexedAgentCount; }
	FORCEINLINE int32 GetLargeTierAgentCount() const { return LargeAgentIndices.Num(); }
	FORCEINLINE float GetMaxSmallTierRadius() const { return MaxSmallTierRadius; }

	FORCEINLINE const TArray<int32>& GetCellHeads() const { return CellHeads; }
	FORCEINLINE const TArray<int32>& GetNextAgentInCell() const { return NextAgentInCell; }
	FORCEINLINE const TArray<int32>& GetLargeAgentIndices() const { return LargeAgentIndices; }

	/** 将空间哈希索引结构写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;

private:
	/** 两种体积重建共用分层与入桶规则。Active 为空指针表示全量重建。 */
	void RebuildDiscIndex(TConstArrayView<FVector2f> Positions, TConstArrayView<float> Radii,
		const uint8* Active, int32 Count, float LargeRadiusThreshold);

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
	int32 IndexedAgentCount = 0;
	float MaxSmallTierRadius = 0.0f;

	/** 每个扁平网格单元的侵入式链表头下标（空桶为 INDEX_NONE）。 */
	TArray<int32> CellHeads;

	/** 同一网格桶内的单向后继单位下标（未入桶、链表尾或巨型层均为 INDEX_NONE）。 */
	TArray<int32> NextAgentInCell;

	/** 半径超过阈值的巨型单位下标紧凑表（与网格链表层严格互斥不相交）。 */
	TArray<int32> LargeAgentIndices;
};

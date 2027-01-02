// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFChecksum.h"
#include "WSFSpatialTypes.h"

/**
 * @file WSFFlowField25D.h
 * @brief 零热路径堆分配、跨架构 100% 确定性的 2.5D 多地形加权与多格净空（True Clearance）流场寻路系统。
 */

/**
 * 2.5D 流场生成通行能力与地形行动代价参数表（复用共享 FWSFNavTerrainCostProfile，零水文/环境业务残留）。
 */
struct WSFSPATIAL_API FWSFFlowFieldCostParams
{
	/** 共享纯空间静态地形配表倍率、坡度惩罚与外部动态单格代价契约。 */
	FWSFNavTerrainCostProfile TerrainCosts;

	/** 相邻格步进允许的最大地表高程阶跃差（单位 cm，< 0 表示不限制连续坡度高差）。 */
	float MaxClimbHeightDelta = 150.0f;

	/** 按策划直观坡度角（度）设置 MaxClimbHeightDelta（使用确定性纯多项式 tan 换算）。 */
	FORCEINLINE void SetMaxWalkableSlopeDegrees(float MaxWalkableSlopeDegrees, float CellSizeCm = 100.0f)
	{
		MaxClimbHeightDelta = FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(MaxWalkableSlopeDegrees, CellSizeCm);
	}

	/**
	 * 单位通行所需的最小正方形净空跨度（格数 K，即 KxK True Clearance）：
	 * - `1`（默认）：1x1 标准单兵；
	 * - `2`：2x2 中大型单位（重装将领/轻型战车）；
	 * - `3`：3x3 巨型攻城器械/战象。
	 */
	int32 RequiredClearanceCells = 1;

	/**
	 * 可选关联的亚格三维形状与连续屏障几何场：
	 * 若非空，流场生成时会自动按 [UnitBottomClearance, UnitBodyHeight] 垂直包络检查格子中心与跨格缝步进是否被三维形状阻挡。
	 */
	const FWSFObstacleField25D* ObstacleField = nullptr;

	/** 绑定 ObstacleField 时用于探测阻塞的水平半径（单位 cm，默认 0 表示仅测格中心与格间连线）。 */
	float ObstacleProbeRadius = 0.0f;

	/** 绑定 ObstacleField 时寻路单位的底部离地净空（单位 cm，默认 0）。 */
	float UnitBottomClearance = 0.0f;

	/** 绑定 ObstacleField 时寻路单位的顶部相对身高（单位 cm，默认 180，<= 0 表示无限高）。 */
	float UnitBodyHeight = 180.0f;

	/** 绑定 ObstacleField 时判定为阻挡的 EWSFObstacleCollisionLayer 通道位掩码（默认 Movement）。 */
	uint8 ObstacleBlockingLayerMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement);
};

/**
 * 零热路径堆分配、严格确定性的 2.5D Dijkstra 积分场与平滑防卡墙导向流场。
 */
class WSFSPATIAL_API FWSFFlowField25D
{
public:
	static constexpr float UnreachableCost = FWSFNavTerrainCostProfile::UnreachableCost;

	/** 到最近目标种子的累计最优路径积分代价（不可达格为 UnreachableCost；当 K>=2 时按 KxK 足迹左上锚点 (X, Y) 存储）。 */
	TArray<float> IntegrationCost;

	/** 指向积分梯度下降方向的归一化 2D 世界空间导向矢量。 */
	TArray<FVector2f> FlowVectors;

public:
	FWSFFlowField25D() = default;

	/** 容器实际占用的堆空间，含预留容量，不含对象自身和外部地形。 */
	SIZE_T GetAllocatedSize() const;

	void ReserveForGrid(int32 InGridWidth, int32 InGridHeight);
	void Reset();

	FORCEINLINE int32 GetGridWidth() const { return GridWidth; }
	FORCEINLINE int32 GetGridHeight() const { return GridHeight; }
	FORCEINLINE int32 GetActiveClearanceCells() const { return ActiveClearanceCells; }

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

	bool IsWorldPosReachable(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const;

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

	void GenerateFlowField(
		const FWSFBattleField25D& Field,
		TConstArrayView<FIntPoint> GoalCells,
		const FWSFFlowFieldCostParams& CostParams);

	FVector2f SampleFlowVector(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const;

	static void ComputeTrueClearanceMap(
		const FWSFBattleField25D& Field,
		const FWSFFlowFieldCostParams& CostParams,
		int32 MaxClearance,
		TArray<uint8>& OutCellClearance);

	void AppendChecksum(FWSFChecksum& Checksum) const;

private:
	friend class FWSFLocalFlowField25D;

	/** 单次建场工作区，定义留在私有编译单元，不改变流场对象的持久布局。 */
	template<bool bLocal> struct FGeneration;
	FVector2f SamplePrepared(const FWSFBattleField25D& Field, FVector2f Position, const class FWSFLocalFlowField25D* Local) const;

	int32 GridWidth = 0;
	int32 GridHeight = 0;
	int32 ActiveClearanceCells = 1;
	float ActiveMaxClimbHeightDelta = 150.0f;
	TArray<float> ActivePaletteClimbScales;

	TArray<int32> OpenHeapCellIndices;
	TArray<int32> CellHeapPositions;
	TArray<float> ScratchSingleCellCosts;
	TArray<float> ScratchFootprintCosts;
	// 当前建场期间，单格锚点周围是否可能触及形状。只保留容量，不跨次复用判定。
	TArray<uint8> ScratchShapeNeighbors;

	static float EvaluateCellBaseCostMultiplier(
		const FWSFBattleField25D& Field,
		int32 CellX,
		int32 CellY,
		const FWSFFlowFieldCostParams& CostParams,
		bool& bOutPassable);
};

/**
 * 单格单位的精确局部流场。按实际触达的区块分配方向、代价和有向通行掩码，保持全图的格号、
 * 浮点运算次序和反向搜索顺序。只限制方向的采样范围，路径可以从任意远处绕行。
 * 未求解的格子没有可达性语义，因此不暴露内部数组，越界采样由调用方改查完整流场。
 */
class WSFSPATIAL_API FWSFLocalFlowField25D
{
public:
	/** 区域采用左闭右开格坐标。只有同一地图且地形、障碍、通行参数与动态代价都未变时才允许复用。 */
	void Build(const FWSFBattleField25D& Field, TConstArrayView<FIntPoint> Goals,
		const FWSFFlowFieldCostParams& Params, FIntRect Region, bool bReuseTraversal = false);

	/** 成功时四个插值角和最近格回退的结果都已确定，零向量也算成功。 */
	bool TrySample(const FWSFBattleField25D& Field, FVector2f Position, FVector2f& Out) const;

	/** 包含活动区、已复用的块和寻路工作区。 */
	SIZE_T GetAllocatedSize() const;

private:
	friend class FWSFFlowField25D;
	struct FOrder;
	static constexpr int32 Side = 16;
	static constexpr int32 Area = Side * Side;

	// 世界格号决定堆的稳定顺序。紧凑槽只决定存放位置，不能作为相同代价时的裁决依据。
	FORCEINLINE int32 Slot(int32 X, int32 Y) const
	{
		const int32 Base = TileBases[(Y / Side) * Columns + X / Side];
		checkSlow(Base >= 0);
		return Base + (Y % Side) * Side + X % Side;
	}
	FORCEINLINE FIntPoint Coordinates(int32 Index) const
	{
		return Origins[Index / Area] + FIntPoint(Index % Side, (Index / Side) % Side);
	}
	int32 Columns = 0;
	int32 LastUsed = 0;
	/** 世界块到紧凑数组首槽的映射。反向表只为访问过的块记录世界原点。 */
	TArray<int32> TileBases;
	TArray<FIntPoint> Origins;
	TArray<uint8> Checked;
	TArray<uint8> Passable;
	FWSFFlowField25D Storage;
	FIntRect Coverage = FIntRect(0, 0, 0, 0);
	/** 每块两位，分别表示通行缓存有效、本次搜索已初始化。 */
	TArray<uint8> TileState;
	bool bNoGoals = false;
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFChecksum.h"

class FWSFObstacleField25D;

/**
 * @file WSFFlowField25D.h
 * @brief 零热路径堆分配、跨架构 100% 确定性的 2.5D 多地形加权与多格净空（True Clearance）流场寻路系统。
 */

/**
 * 2.5D 流场生成通行能力与地形行动代价参数表。
 * 允许步兵、轻重骑兵、水师、山地兵及大体积攻城器械在同一张 FWSFBattleField25D 上按各自物理体量与移动类型生成专属导航场。
 */
struct WSFSPATIAL_API FWSFFlowFieldCostParams
{
	/**
	 * 按 FWSFBattleCell::TerrainPaletteIndex 索引的地形通行代价倍率表：
	 * - `<= 0.0f`：该兵种在此地形上【禁止通行】（例如战车禁入密林/沼泽）；
	 * - `< 1.0f`（如 0.75f）：官道/石板路加速偏好；
	 * - `1.0f`：标准平地代价；
	 * - `> 1.0f`（如 2.2f）：泥沼/沙地/密林减速绕行偏好。
	 */
	TConstArrayView<float> PaletteTraversalCosts;

	/** 当 PaletteTraversalCosts 为空或索引超出视图范围时的默认基础地形倍率（<= 0 视为禁行）。 */
	float DefaultTerrainCostMultiplier = 1.0f;

	/** 上坡攀爬附加代价缩放系数（按 Rise / Run 坡度比线性叠加）。 */
	float UphillSlopePenaltyScale = 2.0f;

	/** 下坡陡降附加代价缩放系数（默认 0.0；重型攻城车等可配置 > 0 以规避陡坡俯冲）。 */
	float DownhillSlopePenaltyScale = 0.0f;

	/**
	 * 外部动态单格附加代价表（长度 == Field.GetNumCells()，与 WSFSpatial 解耦）：
	 * - `> 0.0f`：叠加动态危险规避代价（如火海、火油、泥泞区）；
	 * - `< 0.0f`：动态将该格标记为【临时不可通行】（如烈焰封路或桥梁坍塌）。
	 */
	TConstArrayView<float> ExternalCellCostPenalties;

	/** 液态浅水涉水减速附加代价倍率（两栖水师可配 0.0f 无视浅水阻力，重骑兵可配 2.5f 强烈倾向走旱路/桥梁）。 */
	float LiquidWadingCostScale = 1.0f;

	/** 判定为深水的液态水深阈值（单位 cm，默认 120.0f）。 */
	float DeepWaterThreshold = 120.0f;

	/** 是否允许涉渡水深 >= DeepWaterThreshold 的液态深水区（普通陆军为 false，水师船只为 true）。 */
	bool bAllowDeepWater = false;

	/** 相邻格步进允许的最大地表高程阶跃差（单位 cm）。 */
	float MaxClimbHeightDelta = 150.0f;

	/**
	 * 判定为硬阻挡的 EWSFCellObstacleFlags 位掩码（默认包含 StaticBlock | DynamicBlock | WaterDam）。
	 * 特殊兵种可按需定制（例如攻城破障单位忽略 DynamicBlock，或战车额外将 PartialCover 拒马丛视作阻挡）。
	 */
	uint8 BlockingObstacleMask = FWSFBattleCell::DefaultBlockingMask;

	/** 穿行带有 PartialCover（半身掩体/灌木灌丛）格子时的附加行动代价（例如骑兵在掩体丛中行动迟缓）。 */
	float PartialCoverCostPenalty = 0.0f;

	/**
	 * 单位通行所需的最小正方形净空跨度（格数 K，即 KxK True Clearance）：
	 * - `1`（默认）：1x1 标准单兵（步兵/弓手，半径 <= 0.5 * CellSize）；
	 * - `2`：2x2 中大型单位（重装将领/轻型战车，自动避开 1 格窄缝，沿 2 格宽桥面中轴线行进）；
	 * - `3`：3x3 巨型攻城器械/战象（自动避开 1~2 格窄门与小桥，仅择宽阔大道通行）。
	 */
	int32 RequiredClearanceCells = 1;

	/**
	 * 可选关联的亚格三维形状与连续屏障几何场：
	 * 若非空，流场生成时会自动按 [UnitBottomClearance, UnitBodyHeight] 垂直包络检查格子中心是否被三维形状阻挡
	 * （例如：悬空高门楣对步兵流场畅通无阻，但自动阻断高大井阑流场；矮拒马阻断地面流场；边角小型碎石交由 ClipMotion 滑墙而不误封整格窄道）。
	 */
	const FWSFObstacleField25D* ObstacleField = nullptr;

	/** 绑定 ObstacleField 时用于探测格子中心阻塞的水平半径（单位 cm，默认 0 表示仅测格子中心点落入形状内部）。 */
	float ObstacleProbeRadius = 0.0f;

	/** 绑定 ObstacleField 时寻路单位的底部离地净空（单位 cm，默认 0）。 */
	float UnitBottomClearance = 0.0f;

	/** 绑定 ObstacleField 时寻路单位的顶部相对身高（单位 cm，默认 180，<= 0 表示无限高）。 */
	float UnitBodyHeight = 180.0f;
};

/**
 * 零热路径堆分配、严格确定性的 2.5D Dijkstra 积分场与平滑防卡墙导向流场。
 * 内部复用预分配的积分表、单格代价缓存、足迹代价缓存与索引二叉最小堆，在 256x256+ 战场上反复重算全程零堆内存分配。
 */
class WSFSPATIAL_API FWSFFlowField25D
{
public:
	static constexpr float UnreachableCost = 1.0e30f;

	/** 到最近目标种子的累计最优路径积分代价（不可达格为 UnreachableCost；当 K>=2 时按 KxK 足迹左上锚点 (X, Y) 存储）。 */
	TArray<float> IntegrationCost;

	/** 指向积分梯度下降方向的归一化 2D 世界空间导向矢量。 */
	TArray<FVector2f> FlowVectors;

public:
	FWSFFlowField25D() = default;

	/** 按目标战场网格分辨率预分配所有内部工作缓冲区（不收缩既有容量）。 */
	void ReserveForGrid(int32 InGridWidth, int32 InGridHeight);

	/** 重置当前有效维度与活跃状态，但保留底层已分配内存容量。 */
	void Reset();

	FORCEINLINE int32 GetGridWidth() const { return GridWidth; }
	FORCEINLINE int32 GetGridHeight() const { return GridHeight; }
	/** 获取本次流场生成所采用的 KxK 通行净空尺寸（1 / 2 / 3...）。 */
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

	/**
	 * 判断给定 2D 世界位置按当前流场的 KxK 净空规格是否可达（自动处理 K>=2 时的足迹中心偏移）。
	 */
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

	/**
	 * 从 GoalCells 反向传播 8 邻域确定性 Dijkstra 波前，支持多地形行动代价与 KxK 大体积净空过滤，
	 * 并构建防贴墙刮蹭的归一化 2D 导向流场。缓冲区就绪后全程零堆内存分配。
	 */
	void GenerateFlowField(
		const FWSFBattleField25D& Field,
		TConstArrayView<FIntPoint> GoalCells,
		const FWSFFlowFieldCostParams& CostParams);

	/**
	 * 在 WorldPos2D 处对可达邻域做悬崖兼容双线性插值采样（当 K>=2 或贴近障碍边缘时自动施加通道居中归位偏置，防止大单位刮墙角）。
	 */
	FVector2f SampleFlowVector(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const;

	/**
	 * 预计算整张战场的 True Clearance 净空等级图（O(NumCells) 动态规划）：
	 * OutCellClearance[Y * Width + X] 输出以 (X, Y) 为最小角点可完整容纳的最大正方形通行尺寸 K ∈ [0 .. MaxClearance]，
	 * 供战术 AI 评估攻城通道宽度或沙盒 F3 调试层可视化使用。
	 */
	static void ComputeTrueClearanceMap(
		const FWSFBattleField25D& Field,
		const FWSFFlowFieldCostParams& CostParams,
		int32 MaxClearance,
		TArray<uint8>& OutCellClearance);

	/** 将流场积分代价与导向矢量写入确定性状态指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;

private:
	static constexpr int32 HeapPosNotVisited = INDEX_NONE;
	static constexpr int32 HeapPosClosed = -2;

	int32 GridWidth = 0;
	int32 GridHeight = 0;
	int32 ActiveClearanceCells = 1;

	/** 按 (IntegrationCost, CellIndex) 全序排列的索引二叉最小堆。 */
	TArray<int32> OpenHeapCellIndices;

	/** 网格线性下标 -> 当前在 OpenHeapCellIndices 中的堆槽位（或 HeapPosNotVisited / HeapPosClosed）。 */
	TArray<int32> CellHeapPositions;

	/** 预分配的单格基础行动代价缓存（避免在 8 邻域循环中重复求值）。 */
	TArray<float> ScratchSingleCellCosts;

	/** 当 RequiredClearanceCells > 1 时使用的 KxK 足迹聚合代价缓存。 */
	TArray<float> ScratchFootprintCosts;

private:
	void HeapPushOrDecreaseKey(int32 CellIndex);
	int32 HeapPopMin();
	void HeapSiftUp(int32 HeapSlot);
	void HeapSiftDown(int32 HeapSlot);

	static float EvaluateCellBaseCostMultiplier(
		const FWSFBattleField25D& Field,
		int32 CellX,
		int32 CellY,
		const FWSFFlowFieldCostParams& CostParams,
		bool& bOutPassable);
};

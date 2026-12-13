// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Navigation/WSFFlowField25D.h"

/**
 * @file WSFTacticalPathfinder25D.h
 * @brief 微观连续半径 2.5D 战术 A* 寻路与动态障碍逃逸搜索器（与宏观流场 FWSFFlowField25D 构成双轨完备战术导航体系）。
 *
 * 架构分工：
 * - 宏观大军团/百人方阵：走 FWSFFlowField25D 反向积分流场；
 * - 单骑武将突击、独行巨型攻城车（冲车/井阑）、AI 迂回探路、散落单兵归队：走本模块 PlanRoute 连续半径 A*；
 * - 战时城门关闭、落石封路、军师技筑起土墙/拒马时的重叠单位挤出：走本模块 PlanEscapeFromShape / PlanEscapeToTargetField。
 */

/**
 * 战术点对点连续半径寻路结果状态。
 */
enum class EWSFTacticalPathOutcome : uint8
{
	/** 开阔走廊无阻挡且无高代价绕行需求，0 节点展开直线直达。 */
	DirectClear      = 0,
	/** 经 8 邻域防切角 A* 搜索与代价感知折线拉直（String-Pulling）后成功连通请求目标。 */
	PathFound        = 1,
	/** 起点或终点越界、处于禁行地形，或碰撞圆盘与屏障/三维障碍重叠。 */
	InvalidEndpoints = 2,
	/** 当前分辨率与单位三维体型包络下不存在通往目标的合法连通路径（严格保留上层意图，不篡改为最近点假到达）。 */
	NoRoute          = 3
};

/**
 * 动态障碍生成/关门时的单位逃逸路径搜索状态（吸收 RTSMovement EscapeSearch 三态严格区分契约）。
 */
enum class EWSFEscapeOutcome : uint8
{
	/** 单位当前位置在候选障碍生效后依然合法净空，无需让位移动。 */
	AlreadyClear     = 0,
	/** 找到一条从待生效障碍区合法退出的最近空闲出口路线。 */
	EscapeRouteFound = 1,
	/** 几何地形上存在合法出口，但所有可达出口当前均被外圈其他单位占据（暂时拥堵，可等待外圈挪动或向外传导推挤）。 */
	AllExitsOccupied = 2,
	/** 几何地形上已被彻底封死，无任何满足单位体型的合法出口（可结算掩埋/挤压伤害）。 */
	TrappedByTerrain = 3,
	/** 逃逸起点在当前旧地形中已处于非法嵌入状态，或无法附着到当前导航网格分辨率。 */
	InvalidStart     = 4
};

/**
 * 连续半径战术 A* 寻路请求参数（物理碰撞包络 + 与流场一致的多地形行动代价偏好）。
 */
struct WSFSPATIAL_API FWSFTacticalPathParams
{
	/** 寻路实体的水平圆形半径、相对身高区间、深水权限与阻挡位掩码。 */
	FWSFMovementBodySpec BodySpec;

	/** 按 TerrainPaletteIndex 索引的地形行动代价倍率表（<= 0 视为禁行，< 1 官道加速，> 1 泥沼/密林减速）。 */
	TConstArrayView<float> PaletteTraversalCosts;

	/** 未映射调色板槽位的默认地形代价倍率（<= 0 视为禁行）。 */
	float DefaultTerrainCostMultiplier = 1.0f;

	/** 上坡攀爬附加代价缩放系数。 */
	float UphillSlopePenaltyScale = 2.0f;

	/** 下坡陡降附加代价缩放系数。 */
	float DownhillSlopePenaltyScale = 0.0f;

	/** 液态浅水涉水附加代价缩放系数。 */
	float LiquidWadingCostScale = 1.0f;

	/** 穿行半身掩体（PartialCover）格的附加代价。 */
	float PartialCoverCostPenalty = 0.0f;

	/** 外部动态单格附加危险度代价表（> 0 增加绕行倾向；< 0 动态封死该格）。 */
	TConstArrayView<float> ExternalCellCostPenalties;

	/** 是否对 A* 网格路径执行代价感知的连续胶囊体折线拉直（String-Pulling）。 */
	bool bSmoothPath = true;

	/** 从宏观流场代价参数快速派生具有一致地形偏好的战术 A* 参数。 */
	static FWSFTacticalPathParams FromFlowFieldParams(
		const FWSFFlowFieldCostParams& FlowParams,
		float InUnitRadiusCm);
};

/**
 * 战术点对点连续导航路线输出。
 */
struct WSFSPATIAL_API FWSFTacticalRoute25D
{
	/** 按行进顺序排列的连续 2D 世界航点序列（首航点为首个转向拐点或直达终点，末航点恒等于请求的 Goal2D）。 */
	TArray<FVector2f> Waypoints;

	/** 请求的原始 2D 目标点。 */
	FVector2f Goal2D = FVector2f::ZeroVector;

	/** 寻路结论状态。 */
	EWSFTacticalPathOutcome Outcome = EWSFTacticalPathOutcome::NoRoute;

	/** 规划该路线时绑定的 FWSFObstacleField25D::GetGeometryRevision()（若后续地形形变或障碍变化可据此触发重规划）。 */
	uint64 GeometryRevision = 0;

	/** 本次搜索实际弹出的 A* / Dijkstra 网格节点数（DirectClear 时为 0）。 */
	int32 ExpandedNodes = 0;

	/** 整条路线的累计加权行动代价（单位：世界厘米等效代价）。 */
	float TotalCost = 0.0f;

	FORCEINLINE bool IsSuccess() const
	{
		return Outcome == EWSFTacticalPathOutcome::DirectClear
			|| Outcome == EWSFTacticalPathOutcome::PathFound;
	}

	void Reset()
	{
		Waypoints.Reset();
		Goal2D = FVector2f::ZeroVector;
		Outcome = EWSFTacticalPathOutcome::NoRoute;
		GeometryRevision = 0;
		ExpandedNodes = 0;
		TotalCost = 0.0f;
	}
};

/**
 * 逃逸搜索时用于标记周围其他单位当前占位的二维圆盘。
 */
struct WSFSPATIAL_API FWSFOccupiedDisc2D
{
	FVector2f Position2D = FVector2f::ZeroVector;
	float Radius = 35.0f;
};

/**
 * 动态障碍生效前的重叠单位逃逸规划结果。
 */
struct WSFSPATIAL_API FWSFEscapePlan25D
{
	/** 逃逸搜索三态结论。 */
	EWSFEscapeOutcome Outcome = EWSFEscapeOutcome::InvalidStart;

	/** 候选几何生效后，在地形与静态/动态障碍层面是否存在至少一个合法出口（独立于周围单位拥堵状态）。 */
	bool bHasTerrainExit = false;

	/** 当 Outcome == EscapeRouteFound 时，记录通往最近空闲合法出口的连续路线。 */
	FWSFTacticalRoute25D Route;
};

/**
 * 零热路径堆分配（工作缓冲与半径净空表全复用）、跨平台 100% 确定性的 2.5D 连续半径战术寻路器。
 * 注意：每个寻路器实例内部持有可复用的优先队列与净空缓存；多线程并发寻路时请按线程分配独立实例。
 */
class WSFSPATIAL_API FWSFTacticalPathfinder25D
{
public:
	/** 支持的最大单位碰撞半径与单格边长比值（与 RTSMovement 保持一致，最大支持半径 <= 4 * CellSize，即直径 8 格的巨型器械）。 */
	static constexpr float MaxSupportedRadiusInCells = 4.0f;

	/** 内部按体型规格缓存网格净空表的最大槽位数（有界定容 LRU，防止任意半径组合导致内存无限增长）。 */
	static constexpr int32 MaxClearanceCacheEntries = 8;

public:
	FWSFTacticalPathfinder25D() = default;

	/** 按目标战场尺寸预分配所有 A* 搜索缓冲区。 */
	void ReserveForGrid(int32 InGridWidth, int32 InGridHeight);

	/** 清空所有内部搜索缓冲与净空缓存。 */
	void Reset();

	/**
	 * 规划从 Start2D 到 Goal2D 的连续半径、三维身高感知且计入多地形权重的最优战术路线：
	 * 1. 先尝试无高代价地形损失的 IsCorridorClear 直线直达快检（0 节点展开）；
	 * 2. 按单位体型规格获取或构建有界缓存的网格中心净空表；
	 * 3. 执行 (FScore, HScore, CellIndex) 严格全序 8 邻域防切角 A* 搜索；
	 * 4. 执行代价感知的连续胶囊体折线拉直（既消除网格锯齿，又严防将绕过沼泽/火海的路线拉直穿回危险区）。
	 * @return 当找到合法直达或绕行路线时返回 true。
	 */
	bool PlanRoute(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& ObstacleField,
		FVector2f Start2D,
		FVector2f Goal2D,
		const FWSFTacticalPathParams& Params,
		FWSFTacticalRoute25D& OutRoute);

	/**
	 * 【零拷贝高频版】针对即将新增或闭合的单个候选三维形状 CandidateNewShape，为受影响单位规划最短合法逃逸挤出路线：
	 * - 在“待生效区内允许按当前旧几何退出、一旦离开待生效区禁止再次穿回”的单向退出图上执行完整确定性 Dijkstra；
	 * - 严格区分 EscapeRouteFound（有空闲出口）、AllExitsOccupied（有出口但暂被友军/敌军堵住）与 TrappedByTerrain（几何彻底封死）。
	 */
	EWSFEscapeOutcome PlanEscapeFromShape(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& CurrentObstacles,
		const FWSFObstacleShape25D& CandidateNewShape,
		FVector2f Start2D,
		const FWSFMovementBodySpec& BodySpec,
		TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
		FWSFEscapePlan25D& OutEscapePlan);

	/**
	 * 【全量对比版】对比当前障碍场 CurrentObstacles 与候选新障碍场 AfterChangeObstacles，规划最短合法逃逸路线。
	 */
	EWSFEscapeOutcome PlanEscapeToTargetField(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& CurrentObstacles,
		const FWSFObstacleField25D& AfterChangeObstacles,
		FVector2f Start2D,
		const FWSFMovementBodySpec& BodySpec,
		TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
		FWSFEscapePlan25D& OutEscapePlan);

private:
	struct FClearanceCacheKey
	{
		int32 GridWidth = 0;
		int32 GridHeight = 0;
		uint64 GeometryRevision = 0;
		int32 RadiusTenthsMm = 0;
		int32 BottomClearanceTenthsMm = 0;
		int32 BodyHeightTenthsMm = 0;
		int32 DeepWaterTenthsMm = 0;
		uint8 BlockingMask = 0;
		bool bAllowDeepWater = false;

		bool operator==(const FClearanceCacheKey& Other) const
		{
			return GridWidth == Other.GridWidth
				&& GridHeight == Other.GridHeight
				&& GeometryRevision == Other.GeometryRevision
				&& RadiusTenthsMm == Other.RadiusTenthsMm
				&& BottomClearanceTenthsMm == Other.BottomClearanceTenthsMm
				&& BodyHeightTenthsMm == Other.BodyHeightTenthsMm
				&& DeepWaterTenthsMm == Other.DeepWaterTenthsMm
				&& BlockingMask == Other.BlockingMask
				&& bAllowDeepWater == Other.bAllowDeepWater;
		}
	};

	struct FClearanceCacheSlot
	{
		FClearanceCacheKey Key;
		uint64 LastUseStamp = 0;
		TArray<uint8> CellCenterFree;
	};

	static constexpr int32 HeapPosNotVisited = INDEX_NONE;
	static constexpr int32 HeapPosClosed = -2;

	uint64 CacheAccessCounter = 0;
	TArray<FClearanceCacheSlot> ClearanceCache;

	/** A* / Dijkstra 复用工作缓冲区（全程零热路径堆内存分配）。 */
	TArray<float> GScoreBuffer;
	TArray<float> FScoreBuffer;
	TArray<float> HScoreBuffer;
	TArray<float> SingleCellCostBuffer;
	TArray<int32> ParentCellBuffer;
	TArray<int32> CellHeapPosBuffer;
	TArray<int32> OpenHeapCells;

private:
	const TArray<uint8>& GetOrBuildClearanceMap(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& ObstacleField,
		const FWSFMovementBodySpec& BodySpec);

	void HeapPushOrDecrease(int32 CellIndex);
	int32 HeapPopMin();
	void HeapSiftUp(int32 Slot);
	void HeapSiftDown(int32 Slot);
	bool IsNodeLowerPriority(int32 CellA, int32 CellB) const;

	static float EvaluateCellTraversalMultiplier(
		const FWSFBattleField25D& Field,
		int32 CellIndex,
		const FWSFTacticalPathParams& Params,
		bool& bOutPassable);

	static float EvaluateChordIntegratedCost(
		const FWSFBattleField25D& Field,
		FVector2f PointA,
		FVector2f PointB,
		const TArray<float>& CellMultipliers,
		const FWSFTacticalPathParams& Params,
		bool& bOutAllPassable);

	EWSFEscapeOutcome PlanEscapeInternal(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& CurrentObstacles,
		const FWSFObstacleField25D* OptionalAfterField,
		const FWSFObstacleShape25D* OptionalCandidateShape,
		FVector2f Start2D,
		const FWSFMovementBodySpec& BodySpec,
		TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
		FWSFEscapePlan25D& OutEscapePlan);
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Navigation/WSFFlowField25D.h"
#include "WSFSpatialTypes.h"

/**
 * @file WSFTacticalPathfinder25D.h
 * @brief 微观连续半径 2.5D 战术 A* 寻路与动态障碍逃逸搜索器（与宏观流场 FWSFFlowField25D 共享纯空间 FWSFNavTerrainCostProfile）。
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

enum class EWSFEscapeOutcome : uint8
{
	/** 单位当前位置在候选障碍生效后依然合法净空，无需让位移动。 */
	AlreadyClear     = 0,
	/** 找到一条从待生效障碍区合法退出的最近空闲出口路线。 */
	EscapeRouteFound = 1,
	/** 几何地形上存在合法出口，但所有可达出口当前均被外圈其他单位占据（暂时拥堵，可等待或向外传导推挤）。 */
	AllExitsOccupied = 2,
	/** 几何地形上已被彻底封死，无任何满足单位体型的合法出口。 */
	TrappedByTerrain = 3,
	/** 逃逸起点在当前旧地形中已处于非法嵌入状态，或无法附着到当前导航网格分辨率。 */
	InvalidStart     = 4
};

/**
 * 连续半径战术 A* 寻路请求参数（物理碰撞包络 + 共享纯空间地形行动代价偏好）。
 */
struct WSFSPATIAL_API FWSFTacticalPathParams
{
	/** 寻路实体的水平圆形半径、相对身高区间与三维碰撞通道掩码。 */
	FWSFMovementBodySpec BodySpec;

	/** 与宏观流场共享的纯空间静态地形配表倍率、坡度惩罚与外部动态单格代价契约。 */
	FWSFNavTerrainCostProfile TerrainCosts;

	/** 是否对 A* 网格路径执行代价感知的连续胶囊体折线拉直（String-Pulling）。 */
	bool bSmoothPath = true;

	/** 从宏观流场代价参数快速派生具有一致地形偏好的战术 A* 参数。 */
	static FWSFTacticalPathParams FromFlowFieldParams(
		const FWSFFlowFieldCostParams& FlowParams,
		float InUnitRadiusCm);
};

struct WSFSPATIAL_API FWSFTacticalRoute25D
{
	TArray<FVector2f> Waypoints;
	FVector2f Goal2D = FVector2f::ZeroVector;
	EWSFTacticalPathOutcome Outcome = EWSFTacticalPathOutcome::NoRoute;
	uint64 GeometryRevision = 0;
	int32 ExpandedNodes = 0;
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

struct WSFSPATIAL_API FWSFOccupiedDisc2D
{
	FVector2f Position2D = FVector2f::ZeroVector;
	float Radius = 35.0f;
};

struct WSFSPATIAL_API FWSFEscapePlan25D
{
	EWSFEscapeOutcome Outcome = EWSFEscapeOutcome::InvalidStart;
	bool bHasTerrainExit = false;
	FWSFTacticalRoute25D Route;
};

/**
 * 零热路径堆分配、跨平台 100% 确定性的 2.5D 连续半径战术寻路与动态障碍逃逸搜索器。
 */
class WSFSPATIAL_API FWSFTacticalPathfinder25D
{
public:
	static constexpr float MaxSupportedRadiusInCells = 4.0f;
	static constexpr int32 MaxClearanceCacheEntries = 8;

public:
	FWSFTacticalPathfinder25D() = default;

	void ReserveForGrid(int32 InGridWidth, int32 InGridHeight);
	void Reset();

	bool PlanRoute(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& ObstacleField,
		FVector2f Start2D,
		FVector2f Goal2D,
		const FWSFTacticalPathParams& Params,
		FWSFTacticalRoute25D& OutRoute);

	/** 同一通行规格的一批端点。结果由调用方持有，仅在同步规划期间写入。 */
	struct FRouteRequest
	{
		FVector2f Start;
		FVector2f Goal;
		FWSFTacticalRoute25D& Route;
	};

	/** 共享本批次的地表代价和有向格边净空，每个成员仍独立选择最小代价路径。 */
	void PlanRoutes(const FWSFBattleField25D& Field, const FWSFObstacleField25D& Obstacles,
		const FWSFTacticalPathParams& Params, TConstArrayView<FRouteRequest> Requests);

	EWSFEscapeOutcome PlanEscapeFromShape(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& CurrentObstacles,
		const FWSFObstacleShape25D& CandidateNewShape,
		FVector2f Start2D,
		const FWSFMovementBodySpec& BodySpec,
		TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
		FWSFEscapePlan25D& OutEscapePlan);

	EWSFEscapeOutcome PlanEscapeToTargetField(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& CurrentObstacles,
		const FWSFObstacleField25D& AfterChangeObstacles,
		FVector2f Start2D,
		const FWSFMovementBodySpec& BodySpec,
		TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
		FWSFEscapePlan25D& OutEscapePlan,
		/** 仅在地表通行性发生变化时传入。退出前沿用 BodySpec，出口及其后续路径必须满足新代价表。 */
		const FWSFNavTerrainCostProfile* AfterTerrainCosts = nullptr);

private:
	friend class FWSFTacticalRouteBatch25D;
	struct FClearanceCacheKey
	{
		int32 GridWidth = 0;
		int32 GridHeight = 0;
		float CellSize = 0.0f;
		FVector2f Origin2D = FVector2f::ZeroVector;
		uint64 GeometryHash = 0;
		// 净空取决于精确相切边界。不同体型即使只差不足 0.01cm，也不能复用同一份结果。
		float Radius = 0.0f;
		float BottomClearance = 0.0f;
		float BodyHeight = 0.0f;
		float MaxClimbHeightDelta = 0.0f;
		uint64 PaletteClimbScalesHash = 0;
		uint8 BlockingLayerMask = 0;

		bool operator==(const FClearanceCacheKey& Other) const
		{
			return GridWidth == Other.GridWidth
				&& GridHeight == Other.GridHeight
				&& CellSize == Other.CellSize
				&& Origin2D == Other.Origin2D
				&& GeometryHash == Other.GeometryHash
				&& Radius == Other.Radius
				&& BottomClearance == Other.BottomClearance
				&& BodyHeight == Other.BodyHeight
				&& MaxClimbHeightDelta == Other.MaxClimbHeightDelta
				&& PaletteClimbScalesHash == Other.PaletteClimbScalesHash
				&& BlockingLayerMask == Other.BlockingLayerMask;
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

	TArray<float> GScoreBuffer;
	TArray<float> FScoreBuffer;
	TArray<float> HScoreBuffer;
	TArray<float> SingleCellCostBuffer;
	TArray<int32> ParentCellBuffer;
	TArray<int32> CellHeapPosBuffer;
	TArray<int32> OpenHeapCells;

private:
	/** 低八位记录已测方向，高八位记录对应方向是否可通行。单次寻路不分配。 */
	TArray<uint16> CorridorMasks;

	bool PlanRouteInternal(const FWSFBattleField25D& Field, const FWSFObstacleField25D& ObstacleField,
		FVector2f Start2D, FVector2f Goal2D, const FWSFTacticalPathParams& Params,
		FWSFTacticalRoute25D& OutRoute, float& MinPositiveMultiplier, bool bBatch);

	const TArray<uint8>& GetOrBuildClearanceMap(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& ObstacleField,
		const FWSFMovementBodySpec& GeometryOnlySpec);

	void HeapPushOrDecrease(int32 CellIndex);
	int32 HeapPopMin();
	void HeapSiftUp(int32 Slot);
	void HeapSiftDown(int32 Slot);
	bool IsNodeLowerPriority(int32 CellA, int32 CellB) const;

	static float EvaluateChordIntegratedCost(
		const FWSFBattleField25D& Field,
		FVector2f PointA,
		FVector2f PointB,
		const TArray<float>& CellMultipliers,
		const FWSFNavTerrainCostProfile& TerrainCosts,
		bool& bOutAllPassable);

	EWSFEscapeOutcome PlanEscapeInternal(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& CurrentObstacles,
		const FWSFObstacleField25D* OptionalAfterField,
		const FWSFObstacleShape25D* OptionalCandidateShape,
		FVector2f Start2D,
		const FWSFMovementBodySpec& BodySpec,
		TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
		FWSFEscapePlan25D& OutEscapePlan,
		const FWSFNavTerrainCostProfile* AfterTerrainCosts = nullptr);
};

/**
 * 在线批量寻路。后一个目标依赖前一人的接敌占位时，无法预先提交整个请求数组。
 * 每次 Begin 固定地形、障碍和通行参数，只借用到本批最后一次 Plan。期间调用方不得修改
 * 这些输入及代价视图。独占工作区，不能被单次查询或其他批次覆盖；不同批次仅复用容量和几何缓存。
 */
class WSFSPATIAL_API FWSFTacticalRouteBatch25D
{
public:
	void Begin(const FWSFBattleField25D& InField, const FWSFObstacleField25D& InObstacles, const FWSFTacticalPathParams& InParams);
	bool Plan(FVector2f Start, FVector2f Goal, FWSFTacticalRoute25D& OutRoute);

private:
	FWSFTacticalPathfinder25D Solver;
	const FWSFBattleField25D* Field = nullptr;
	const FWSFObstacleField25D* Obstacles = nullptr;
	FWSFTacticalPathParams Params;
	float Minimum = 0;
};

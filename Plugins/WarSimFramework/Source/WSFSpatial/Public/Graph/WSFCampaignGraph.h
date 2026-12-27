// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFChecksum.h"
#include "GameplayTagContainer.h"
#include "Templates/Function.h"
#include "Types/WSFHandleTypes.h"
#include "WSFCampaignGraph.generated.h"

/**
 * @file WSFCampaignGraph.h
 * @brief 纯空间层点线拓扑图（Node-and-Edge Topology Graph）数据结构、多地形行动代价/禁行过滤与关隘阻断感知的确定性 A* 寻路。
 *
 * 架构边界：
 * 本文件位于纯空间算法层 WSFSpatial，不感知具体历史题材或业务实体（无“城池/势力”硬编码），
 * 仅使用通用空间拓扑节点句柄 FWSFGraphNodeId、道路地形标签 RoadTerrainTag 与整型归属组号 OwnerGroupId。
 */

/** 空间点线拓扑图节点唯一强类型句柄。 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphNodeId
{
	GENERATED_BODY()

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFGraphNodeId)
};

/**
 * 点线拓扑图中的空间节点（上层可映射为城池、关隘、渡口或道路交叉口）。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphNode
{
	GENERATED_BODY()

	/** 节点唯一强类型句柄。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	FWSFGraphNodeId NodeId;

	/** 2D 平面坐标（用于 A* 欧氏距离启发函数计算与世界地图空间落位；按 UE 5.9 UHT 铁律，FVector2f 不标记 BlueprintReadWrite）。 */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|CampaignGraph")
	FVector2f MapPos2D = FVector2f::ZeroVector;

	/** 题材无关的节点分类标签（例如 Settlement.Capital、Settlement.Pass、Settlement.Port）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	FGameplayTag NodeTypeTag;

	/** 节点当前控制方分组编号（INDEX_NONE 表示无主中立路口/野地节点）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	int32 OwnerGroupId = INDEX_NONE;

	/** 若为 true，非同组（OwnerGroupId 不同）的移动主体无法将该节点作为【途经中转点】穿行（但仍可将其作为最终目标终点 GoalNode）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	bool bBlocksForeignGroupTransit = true;
};

/**
 * 连接两个拓扑节点（FWSFGraphNode）的有向/双向道路或航道边。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphEdge
{
	GENERATED_BODY()

	/** 路段唯一整型标识（INDEX_NONE 表示无效边）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	int32 EdgeId = INDEX_NONE;

	/** 起点节点句柄（一维行军进度 Progress = 0.0 对应 NodeA）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	FWSFGraphNodeId NodeA;

	/** 终点节点句柄（一维行军进度 Progress = Length 对应 NodeB）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	FWSFGraphNodeId NodeB;

	/** 沿该边的几何行程长度；若 <= 0，则自动回退为 NodeA 与 NodeB 之间的 2D 欧氏直线距离。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	float Length = 0.0f;

	/** 题材无关的道路地形属性标签（例如 Road.Highway 官道、Road.MountainPath 蜀道栈道、Road.Waterway 水路长江）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	FGameplayTag RoadTerrainTag;

	/** 若为 false，则仅允许沿 NodeA -> NodeB 单向通行（如顺流急滩或单向栈道）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	bool bBidirectional = true;

	/** 路段固有基础通行代价倍率（默认 1.0；<= 0 表示该路段因塌方/封锁全局禁行；> 1.0 表示崎岖险道固有耗时倍率）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|CampaignGraph")
	float BaseCostMultiplier = 1.0f;
};

/**
 * 拓扑图道路地形标签对应的行动代价倍率配置项（用于表达不同军团配伍在不同道路地形上的行军速度差异与水陆禁行）。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphTerrainCostEntry
{
	GENERATED_BODY()

	/** 目标道路地形标签（支持精确匹配与父级层级匹配，精确匹配优先）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FGameplayTag RoadTerrainTag;

	/**
	 * 该军团在此类道路上的行动代价倍率：
	 * - `<= 0.0f`：【禁止通行】（例如未配备船只的纯陆军在 Road.Waterway 水路上填 0.0f）；
	 * - `< 1.0f`（如 0.65f）：擅长地形加速（如轻骑走官道、山地军走山路）；
	 * - `1.0f`：标准代价；
	 * - `> 1.0f`（如 2.4f）：重型辎重车走山路减速绕行。
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	float CostMultiplier = 1.0f;
};

/**
 * 点线拓扑图 A* 寻路策略与多地形行动代价参数包。
 */
struct WSFSPATIAL_API FWSFGraphPathParams
{
	/** 行军方所属分组编号（用于判定异组控制节点 bBlocksForeignGroupTransit 中转阻断；INDEX_NONE 表示不触发分组阻断）。 */
	int32 MovingGroupId = INDEX_NONE;

	/** 是否启用异组控制节点的途经中转阻断（特殊无视封锁通行可设为 false）。 */
	bool bRespectForeignGroupTransitBlock = true;

	/** 未在 TerrainCostMultipliers 中命中的道路地形默认代价倍率（<= 0 视为默认禁行）。 */
	float DefaultTerrainCostMultiplier = 1.0f;

	/** 按道路地形标签定制的行动代价与禁行规则列表。 */
	TConstArrayView<FWSFGraphTerrainCostEntry> TerrainCostMultipliers;

	/**
	 * 可选的动态有向边额外代价回调（签名：`float(const FWSFGraphEdge& Edge, FWSFGraphNodeId FromNode, FWSFGraphNodeId ToNode)`）：
	 * - 返回 `<= 0.0f` 表示该方向当前不可通行（如冬季大雪封山或水路封航）；
	 * - 返回 `> 0.0f` 作为额外乘算因子（如长江水路顺流 NodeA->NodeB 返回 0.7f，逆流 NodeB->NodeA 返回 1.4f）。
	 */
	TFunction<float(const FWSFGraphEdge&, FWSFGraphNodeId, FWSFGraphNodeId)> CustomEdgeCostScaleFn;

	/**
	 * 动态回调对所有可通行方向返回的倍率下界。只有能保证该下界时才填写正数。
	 * 绑定回调但未声明下界时，启发值归零，按 Dijkstra 搜索，避免低估道路加速收益。
	 * 未绑定回调时忽略此字段，仍使用道路与地形代价推导的 A* 启发值。
	 */
	float MinPossibleCustomCostScale = 0.0f;
};

/**
 * 点线式拓扑路径图：支持节点控制组变更、多地形加权/水陆禁行/关隘阻断感知的确定性 A* 最短路搜索，以及路段一维遭遇碰撞检测。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCampaignGraph
{
	GENERATED_BODY()

private:
	/** 保留存档字段名。节点和边只读展示，防止等长替换绕过索引及启发距离下界的重建。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CampaignGraph", Meta = (AllowPrivateAccess = "true"))
	TArray<FWSFGraphNode> Nodes;

	/** 连接边的端点、方向、长度及固有代价均通过 AddOrUpdateEdge 更新。 */
	UPROPERTY(VisibleAnywhere, BlueprintReadOnly, SaveGame, Category = "WSF|CampaignGraph", Meta = (AllowPrivateAccess = "true"))
	TArray<FWSFGraphEdge> Edges;

public:
	/** 非持有只读视图，仅在本次读阶段有效。修改图或读档后必须重新获取。 */
	TConstArrayView<FWSFGraphNode> GetNodes() const { return Nodes; }
	TConstArrayView<FWSFGraphEdge> GetEdges() const { return Edges; }

	/** 反射读档会直接覆盖数组，必须在恢复并行只读查询之前同步派生数据。 */
	void PostSerialize(const FArchive& Ar);

	/** 清空所有节点、边及内部缓存的邻接索引表。 */
	void Reset();

	/** 重建内部 O(1) ID 查找映射、各节点关联边邻接表及可采纳（Admissible）A* 启发距离基础缩放系数。 */
	void RebuildAdjacency();

	/** 插入新节点或更新相同 NodeId 的既有节点，并保持邻接表同步。 */
	void AddOrUpdateNode(const FWSFGraphNode& InNode);

	/** 插入新边或更新相同 EdgeId 的既有边，并保持邻接表同步。 */
	void AddOrUpdateEdge(const FWSFGraphEdge& InEdge);

	/** 更新既有节点的控制组归属（无需触发整图邻接表重建）。 */
	bool SetNodeOwner(FWSFGraphNodeId NodeId, int32 NewOwnerGroupId);

	const FWSFGraphNode* FindNode(FWSFGraphNodeId NodeId) const;
	const FWSFGraphEdge* FindEdge(int32 EdgeId) const;

	/** 获取边的有效正几何长度（优先采用显式配置的 Length，未配置时回退为两端点 2D 欧氏距离）。 */
	float GetEffectiveEdgeLength(const FWSFGraphEdge& Edge) const;

	/**
	 * 计算单条有向步进（FromNode -> ToNode）在给定 PathParams 下的实际行动代价：
	 * 若该边方向不连通、BaseCostMultiplier <= 0、地形禁行或动态回调禁行，返回 <= 0.0f（不可通行）。
	 */
	float EvaluateDirectedEdgeTraversalCost(
		const FWSFGraphEdge& Edge,
		FWSFGraphNodeId FromNode,
		FWSFGraphNodeId ToNode,
		const FWSFGraphPathParams& PathParams) const;

	/**
	 * 完整版多地形加权确定性 A* 最短路搜索：
	 * - 支持按 RoadTerrainTag 区分不同地形行动代价与水陆禁行；
	 * - 根据道路、地形和动态回调的已知倍率下界缩放欧氏距离，未知回调下界时使用零启发值；
	 * - @param OutTotalCost 可选输出整条最短路径的总加权行动代价。
	 */
	bool FindShortestPathAStar(
		FWSFGraphNodeId StartNode,
		FWSFGraphNodeId GoalNode,
		const FWSFGraphPathParams& PathParams,
		TArray<FWSFGraphNodeId>& OutNodePath,
		TArray<int32>& OutEdgePath,
		float* OutTotalCost = nullptr) const;

	/** 便捷重载：使用默认等权地形代价为指定分组 MovingGroupId 搜索最短路径。 */
	bool FindShortestPathAStar(
		FWSFGraphNodeId StartNode,
		FWSFGraphNodeId GoalNode,
		int32 MovingGroupId,
		TArray<FWSFGraphNodeId>& OutNodePath,
		TArray<int32>& OutEdgePath) const;

	/**
	 * 同一条边上两个一维位置标量的接触检测（纯空间区间重叠判定）：
	 * ProgressA_FromNodeA 与 ProgressB_FromNodeA 均以距离 NodeA 的标量行程计量，与 ContactRadius 单位一致。
	 */
	FORCEINLINE bool AreEdgePositionsWithinContact(
		float ProgressA_FromNodeA,
		float ProgressB_FromNodeA,
		float ContactRadius) const
	{
		return FMath::Abs(ProgressA_FromNodeA - ProgressB_FromNodeA) <= FMath::Max(0.0f, ContactRadius);
	}

	/** 归一化进度 [0.0 .. 1.0] 下的同边接触便捷检测（WorldContactRadius 以边的几何长度单位计量）。 */
	bool AreNormalizedEdgePositionsWithinContact(
		int32 EdgeId,
		float NormalizedProgressA_FromNodeA,
		float NormalizedProgressB_FromNodeA,
		float WorldContactRadius) const;

	/** 检查内部邻接加速索引是否已与 Nodes / Edges 同步（通过 AddOrUpdate* 或 RebuildAdjacency 维护；只读并发查询前须保持已同步）。 */
	FORCEINLINE bool IsAdjacencySynced() const
	{
		return bAdjacencyValid && CachedNodeCount == Nodes.Num() && CachedEdgeCount == Edges.Num();
	}

	/** 将拓扑图全部节点与边状态写入确定性校验指纹。 */
	void AppendChecksum(FWSFChecksum& Checksum) const;

private:
	/** 严格非 mutable 缓存成员：仅在写期（AddOrUpdate* / Reset / RebuildAdjacency）更新，保证全部 const 查询 100% 多线程 ParallelFor 安全。 */
	TMap<FWSFGraphNodeId, int32> NodeIdToIndex;
	TMap<int32, int32> EdgeIdToIndex;
	TArray<TArray<int32>> NodeIncidentEdgeIndices;
	float HeuristicDistanceScale = 1.0f;
	int32 CachedNodeCount = 0;
	int32 CachedEdgeCount = 0;
	bool bAdjacencyValid = false;
};

template <>
struct TStructOpsTypeTraits<FWSFCampaignGraph> : TStructOpsTypeTraitsBase2<FWSFCampaignGraph>
{
	enum { WithPostSerialize = true };
};

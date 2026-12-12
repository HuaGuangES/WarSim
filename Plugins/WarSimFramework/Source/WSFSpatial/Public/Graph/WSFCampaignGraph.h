// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Types/WSFHandleTypes.h"
#include "WSFCampaignGraph.generated.h"

/**
 * @file WSFCampaignGraph.h
 * @brief 纯空间层点线拓扑图（Node-and-Edge Topology Graph）数据结构与阻断感知 A* 寻路。
 *
 * 架构边界：
 * 本文件位于纯空间算法层 WSFSpatial，不感知具体历史题材或业务实体（无“城池/势力”业务耦合），
 * 仅使用通用空间拓扑节点句柄 FWSFGraphNodeId 与整型归属组号 OwnerGroupId（INDEX_NONE 表示中立/无归属）。
 * 上层战略模块（WSFCampaign）可将城池句柄 FWSFSettlementId 与势力标识映射至本拓扑图执行路径搜索与道路截击判定。
 */

/** 空间点线拓扑图节点唯一强类型句柄。 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphNodeId
{
	GENERATED_BODY()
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
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFGraphNodeId NodeId;

	/** 2D 平面坐标（用于 A* 欧氏距离启发函数计算与世界地图空间落位；注意 UE 5.9 FVector2f 不可标记 BlueprintReadWrite）。 */
	UPROPERTY(EditAnywhere, Category = "WSF|CampaignGraph")
	FVector2f MapPos2D = FVector2f::ZeroVector;

	/** 题材无关的节点分类标签（例如 Settlement.Capital、Settlement.Pass、Settlement.Port）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FGameplayTag NodeTypeTag;

	/** 节点当前控制方分组编号（INDEX_NONE 表示无主中立路口/野地节点）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	int32 OwnerGroupId = INDEX_NONE;

	/** 若为 true，非同组（OwnerGroupId 不同）的移动单位无法将该节点作为**途经中转点**穿行（但仍可将其作为最终进攻终点 GoalNode）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	bool bBlocksEnemyTransit = true;
};

/**
 * 连接两个拓扑节点（FWSFGraphNode）的有向/双向道路或航道边。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphEdge
{
	GENERATED_BODY()

	/** 路段唯一整型标识（INDEX_NONE 表示无效边）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	int32 EdgeId = INDEX_NONE;

	/** 起点节点句柄（一维行军进度 Progress = 0.0 对应 NodeA）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFGraphNodeId NodeA;

	/** 终点节点句柄（一维行军进度 Progress = Length 对应 NodeB）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFGraphNodeId NodeB;

	/** 沿该边的通行行程长度；若 <= 0，则自动回退为 NodeA 与 NodeB 之间的 2D 欧氏直线距离。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	float Length = 0.0f;

	/** 题材无关的道路地形属性标签（例如 Road.Highway、Road.MountainPath、Road.Waterway）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FGameplayTag RoadTerrainTag;

	/** 若为 false，则仅允许沿 NodeA -> NodeB 单向通行（如顺流急滩或单向栈道）。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	bool bBidirectional = true;
};

/**
 * 点线式拓扑路径图：支持节点控制组变更、关隘阻断感知的确定性 A* 最短路搜索，以及同一路段上的一维行军遭遇碰撞检测。
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCampaignGraph
{
	GENERATED_BODY()

public:
	/** 拓扑图全部节点列表。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	TArray<FWSFGraphNode> Nodes;

	/** 拓扑图全部连接边列表。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	TArray<FWSFGraphEdge> Edges;

public:
	/** 清空所有节点、边及内部缓存的邻接索引表。 */
	void Reset();

	/** 重建内部 O(1) ID 查找映射、各节点关联边邻接表及可采纳（Admissible）A* 启发距离缩放系数。 */
	void RebuildAdjacency();

	/** 插入新节点或更新相同 NodeId 的既有节点，并保持邻接表同步。 */
	void AddOrUpdateNode(const FWSFGraphNode& InNode);

	/** 插入新边或更新相同 EdgeId 的既有边，并保持邻接表同步。 */
	void AddOrUpdateEdge(const FWSFGraphEdge& InEdge);

	/** 更新既有节点的控制组归属（无需触发整图邻接表重建）。 */
	bool SetNodeOwner(FWSFGraphNodeId NodeId, int32 NewOwnerGroupId);

	const FWSFGraphNode* FindNode(FWSFGraphNodeId NodeId) const;
	FWSFGraphNode* FindNodeMutable(FWSFGraphNodeId NodeId);
	const FWSFGraphEdge* FindEdge(int32 EdgeId) const;

	/** 获取边的有效正行程长度（优先采用显式配置的 Length，未配置时回退为两端点 2D 欧氏距离）。 */
	float GetEffectiveEdgeLength(const FWSFGraphEdge& Edge) const;

	/**
	 * 使用确定性 A* 算法为指定移动分组（MovingGroupId）计算从 StartNode 到 GoalNode 的最短拓扑路径：
	 * - 严格遵守 Edge.bBidirectional 单双向约束；
	 * - 自动拦截 bBlocksEnemyTransit == true 的异组中间关隘/据点（但允许 GoalNode 本身为敌方节点以支持攻城/叩关指令）。
	 */
	bool FindShortestPathAStar(
		FWSFGraphNodeId StartNode,
		FWSFGraphNodeId GoalNode,
		int32 MovingGroupId,
		TArray<FWSFGraphNodeId>& OutNodePath,
		TArray<int32>& OutEdgePath) const;

	/**
	 * 同一条边上两支队伍的一维道路遭遇截击检测：
	 * ProgressA_FromNodeA 与 ProgressB_FromNodeA 均以距离 NodeA 的标量行程计量，与 ContactRadius 单位一致。
	 */
	FORCEINLINE bool AreArmiesCollidingOnEdge(
		float ProgressA_FromNodeA,
		float ProgressB_FromNodeA,
		float ContactRadius) const
	{
		return FMath::Abs(ProgressA_FromNodeA - ProgressB_FromNodeA) <= FMath::Max(0.0f, ContactRadius);
	}

	/**
	 * 归一化进度 [0.0 .. 1.0] 下的道路遭遇截击便捷检测（WorldContactRadius 以边的实际行程长度单位计量）。
	 */
	bool AreArmiesCollidingOnEdgeNormalized(
		int32 EdgeId,
		float NormalizedProgressA_FromNodeA,
		float NormalizedProgressB_FromNodeA,
		float WorldContactRadius) const;

private:
	void EnsureAdjacencyValid() const;

private:
	mutable TMap<FWSFGraphNodeId, int32> NodeIdToIndex;
	mutable TMap<int32, int32> EdgeIdToIndex;
	mutable TArray<TArray<int32>> NodeIncidentEdgeIndices;
	mutable float HeuristicDistanceScale = 1.0f;
	mutable int32 CachedNodeCount = 0;
	mutable int32 CachedEdgeCount = 0;
	mutable bool bAdjacencyValid = false;
};

// Copyright WarSim Team. All Rights Reserved.

#include "Graph/WSFCampaignGraph.h"

#include "Algo/Reverse.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFCampaignGraph)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaignGraphInternal
{
	/**
	 * 解析道路地形标签对应的行动代价倍率：
	 * 1. 优先匹配完全相等（Exact）的 RoadTerrainTag；
	 * 2. 若无精确匹配，选择标签层级深度最深（名称长度最长）的父级匹配项（如 Road.Mountain.Plank 匹配 Road.Mountain 优于 Road）；
	 * 3. 未命中任何条目时返回 DefaultTerrainCostMultiplier。
	 */
	static float ResolveRoadTerrainMultiplier(
		const FGameplayTag& EdgeRoadTag,
		const FWSFGraphPathParams& PathParams)
	{
		if (PathParams.TerrainCostMultipliers.IsEmpty() || !EdgeRoadTag.IsValid())
		{
			return PathParams.DefaultTerrainCostMultiplier;
		}

		bool bFoundHierarchyMatch = false;
		int32 BestMatchTagLen = -1;
		float BestHierarchyMultiplier = PathParams.DefaultTerrainCostMultiplier;

		for (const FWSFGraphTerrainCostEntry& Entry : PathParams.TerrainCostMultipliers)
		{
			if (!Entry.RoadTerrainTag.IsValid())
			{
				continue;
			}
			if (EdgeRoadTag == Entry.RoadTerrainTag)
			{
				return Entry.CostMultiplier;
			}
			if (EdgeRoadTag.MatchesTag(Entry.RoadTerrainTag))
			{
				const int32 TagLen = static_cast<int32>(Entry.RoadTerrainTag.GetTagName().GetStringLength());
				if (!bFoundHierarchyMatch || TagLen > BestMatchTagLen)
				{
					bFoundHierarchyMatch = true;
					BestMatchTagLen = TagLen;
					BestHierarchyMultiplier = Entry.CostMultiplier;
				}
			}
		}

		return bFoundHierarchyMatch ? BestHierarchyMultiplier : PathParams.DefaultTerrainCostMultiplier;
	}
}

void FWSFCampaignGraph::Reset()
{
	Nodes.Reset();
	Edges.Reset();
	NodeIdToIndex.Reset();
	EdgeIdToIndex.Reset();
	NodeIncidentEdgeIndices.Reset();
	HeuristicDistanceScale = 1.0f;
	CachedNodeCount = 0;
	CachedEdgeCount = 0;
	bAdjacencyValid = true;
}

void FWSFCampaignGraph::RebuildAdjacency()
{
	NodeIdToIndex.Reset();
	EdgeIdToIndex.Reset();

	const int32 NumNodes = Nodes.Num();
	const int32 NumEdges = Edges.Num();

	NodeIdToIndex.Reserve(NumNodes);
	EdgeIdToIndex.Reserve(NumEdges);
	NodeIncidentEdgeIndices.SetNum(NumNodes);

	for (int32 NodeIdx = 0; NodeIdx < NumNodes; ++NodeIdx)
	{
		NodeIncidentEdgeIndices[NodeIdx].Reset();
		const FWSFGraphNodeId Id = Nodes[NodeIdx].NodeId;
		if (Id.IsValid())
		{
			NodeIdToIndex.Add(Id, NodeIdx);
		}
	}

	float MinCostLengthToEuclideanRatio = TNumericLimits<float>::Max();
	bool bFoundValidEdgeRatio = false;

	for (int32 EdgeIdx = 0; EdgeIdx < NumEdges; ++EdgeIdx)
	{
		const FWSFGraphEdge& Edge = Edges[EdgeIdx];
		if (Edge.EdgeId == INDEX_NONE)
		{
			continue;
		}
		EdgeIdToIndex.Add(Edge.EdgeId, EdgeIdx);

		const int32* NodeAIdxPtr = NodeIdToIndex.Find(Edge.NodeA);
		const int32* NodeBIdxPtr = NodeIdToIndex.Find(Edge.NodeB);
		if (!NodeAIdxPtr || !NodeBIdxPtr)
		{
			continue;
		}

		const int32 NodeAIdx = *NodeAIdxPtr;
		const int32 NodeBIdx = *NodeBIdxPtr;

		NodeIncidentEdgeIndices[NodeAIdx].Add(EdgeIdx);
		if (Edge.bBidirectional && NodeBIdx != NodeAIdx)
		{
			NodeIncidentEdgeIndices[NodeBIdx].Add(EdgeIdx);
		}

		const float EuclideanDist = FVector2f::Distance(Nodes[NodeAIdx].MapPos2D, Nodes[NodeBIdx].MapPos2D);
		const float EffectiveLength = (Edge.Length > KINDA_SMALL_NUMBER)
			? Edge.Length
			: FMath::Max(KINDA_SMALL_NUMBER, EuclideanDist);
		const float IntrinsicMultiplier = (Edge.BaseCostMultiplier > KINDA_SMALL_NUMBER) ? Edge.BaseCostMultiplier : 1.0f;

		if (EuclideanDist > KINDA_SMALL_NUMBER)
		{
			const float Ratio = (EffectiveLength * IntrinsicMultiplier) / EuclideanDist;
			if (Ratio < MinCostLengthToEuclideanRatio)
			{
				MinCostLengthToEuclideanRatio = Ratio;
				bFoundValidEdgeRatio = true;
			}
		}
	}

	HeuristicDistanceScale = bFoundValidEdgeRatio ? FMath::Max(0.0f, MinCostLengthToEuclideanRatio) : 1.0f;
	CachedNodeCount = NumNodes;
	CachedEdgeCount = NumEdges;
	bAdjacencyValid = true;
}

void FWSFCampaignGraph::AddOrUpdateNode(const FWSFGraphNode& InNode)
{
	if (!InNode.NodeId.IsValid())
	{
		return;
	}

	if (!IsAdjacencySynced())
	{
		RebuildAdjacency();
	}

	if (const int32* ExistingIdx = NodeIdToIndex.Find(InNode.NodeId))
	{
		const bool bPositionChanged = !Nodes[*ExistingIdx].MapPos2D.Equals(InNode.MapPos2D, KINDA_SMALL_NUMBER);
		Nodes[*ExistingIdx] = InNode;
		if (bPositionChanged)
		{
			RebuildAdjacency();
		}
	}
	else
	{
		Nodes.Add(InNode);
		RebuildAdjacency();
	}
}

void FWSFCampaignGraph::AddOrUpdateEdge(const FWSFGraphEdge& InEdge)
{
	if (InEdge.EdgeId == INDEX_NONE || !InEdge.NodeA.IsValid() || !InEdge.NodeB.IsValid())
	{
		return;
	}

	if (!IsAdjacencySynced())
	{
		RebuildAdjacency();
	}

	if (const int32* ExistingIdx = EdgeIdToIndex.Find(InEdge.EdgeId))
	{
		Edges[*ExistingIdx] = InEdge;
	}
	else
	{
		Edges.Add(InEdge);
	}

	RebuildAdjacency();
}

bool FWSFCampaignGraph::SetNodeOwner(FWSFGraphNodeId NodeId, int32 NewOwnerGroupId)
{
	if (FWSFGraphNode* Node = FindNodeMutable(NodeId))
	{
		Node->OwnerGroupId = NewOwnerGroupId;
		return true;
	}
	return false;
}

const FWSFGraphNode* FWSFCampaignGraph::FindNode(FWSFGraphNodeId NodeId) const
{
	if (!NodeId.IsValid())
	{
		return nullptr;
	}

	if (IsAdjacencySynced())
	{
		const int32* IdxPtr = NodeIdToIndex.Find(NodeId);
		return IdxPtr ? &Nodes[*IdxPtr] : nullptr;
	}

	for (const FWSFGraphNode& Node : Nodes)
	{
		if (Node.NodeId == NodeId)
		{
			return &Node;
		}
	}
	return nullptr;
}

FWSFGraphNode* FWSFCampaignGraph::FindNodeMutable(FWSFGraphNodeId NodeId)
{
	if (!NodeId.IsValid())
	{
		return nullptr;
	}

	if (!IsAdjacencySynced())
	{
		RebuildAdjacency();
	}
	const int32* IdxPtr = NodeIdToIndex.Find(NodeId);
	return IdxPtr ? &Nodes[*IdxPtr] : nullptr;
}

const FWSFGraphEdge* FWSFCampaignGraph::FindEdge(int32 EdgeId) const
{
	if (EdgeId == INDEX_NONE)
	{
		return nullptr;
	}

	if (IsAdjacencySynced())
	{
		const int32* IdxPtr = EdgeIdToIndex.Find(EdgeId);
		return IdxPtr ? &Edges[*IdxPtr] : nullptr;
	}

	for (const FWSFGraphEdge& Edge : Edges)
	{
		if (Edge.EdgeId == EdgeId)
		{
			return &Edge;
		}
	}
	return nullptr;
}

float FWSFCampaignGraph::GetEffectiveEdgeLength(const FWSFGraphEdge& Edge) const
{
	if (Edge.Length > KINDA_SMALL_NUMBER)
	{
		return Edge.Length;
	}

	const FWSFGraphNode* NodeAPtr = FindNode(Edge.NodeA);
	const FWSFGraphNode* NodeBPtr = FindNode(Edge.NodeB);
	if (NodeAPtr && NodeBPtr)
	{
		return FMath::Max(KINDA_SMALL_NUMBER, FVector2f::Distance(NodeAPtr->MapPos2D, NodeBPtr->MapPos2D));
	}

	return 1.0f;
}

float FWSFCampaignGraph::EvaluateDirectedEdgeTraversalCost(
	const FWSFGraphEdge& Edge,
	FWSFGraphNodeId FromNode,
	FWSFGraphNodeId ToNode,
	const FWSFGraphPathParams& PathParams) const
{
	const bool bForward = (Edge.NodeA == FromNode && Edge.NodeB == ToNode);
	const bool bBackward = (Edge.bBidirectional && Edge.NodeB == FromNode && Edge.NodeA == ToNode);
	if (!bForward && !bBackward)
	{
		return -1.0f;
	}

	if (Edge.BaseCostMultiplier <= KINDA_SMALL_NUMBER)
	{
		return -1.0f;
	}

	const float TerrainMultiplier = WSFCampaignGraphInternal::ResolveRoadTerrainMultiplier(Edge.RoadTerrainTag, PathParams);
	if (TerrainMultiplier <= KINDA_SMALL_NUMBER)
	{
		return -1.0f;
	}

	float CustomScale = 1.0f;
	if (PathParams.CustomEdgeCostScaleFn)
	{
		CustomScale = PathParams.CustomEdgeCostScaleFn(Edge, FromNode, ToNode);
		if (CustomScale <= KINDA_SMALL_NUMBER)
		{
			return -1.0f;
		}
	}

	return GetEffectiveEdgeLength(Edge) * Edge.BaseCostMultiplier * TerrainMultiplier * CustomScale;
}

bool FWSFCampaignGraph::FindShortestPathAStar(
	FWSFGraphNodeId StartNode,
	FWSFGraphNodeId GoalNode,
	int32 MovingGroupId,
	TArray<FWSFGraphNodeId>& OutNodePath,
	TArray<int32>& OutEdgePath) const
{
	FWSFGraphPathParams DefaultParams;
	DefaultParams.MovingGroupId = MovingGroupId;
	return FindShortestPathAStar(StartNode, GoalNode, DefaultParams, OutNodePath, OutEdgePath, nullptr);
}

bool FWSFCampaignGraph::FindShortestPathAStar(
	FWSFGraphNodeId StartNode,
	FWSFGraphNodeId GoalNode,
	const FWSFGraphPathParams& PathParams,
	TArray<FWSFGraphNodeId>& OutNodePath,
	TArray<int32>& OutEdgePath,
	float* OutTotalCost) const
{
	OutNodePath.Reset();
	OutEdgePath.Reset();
	if (OutTotalCost != nullptr)
	{
		*OutTotalCost = 0.0f;
	}

	if (!StartNode.IsValid() || !GoalNode.IsValid() || !IsAdjacencySynced())
	{
		return false;
	}

	const int32* StartIdxPtr = NodeIdToIndex.Find(StartNode);
	const int32* GoalIdxPtr = NodeIdToIndex.Find(GoalNode);
	if (!StartIdxPtr || !GoalIdxPtr)
	{
		return false;
	}

	const int32 StartIdx = *StartIdxPtr;
	const int32 GoalIdx = *GoalIdxPtr;

	if (StartIdx == GoalIdx)
	{
		OutNodePath.Add(StartNode);
		return true;
	}

	// 计算当前 PathParams 下所有可能出现的最小正地形乘数，确保存在加速道路（如官道 0.6x 或顺流 0.7x）时 A* 启发值始终 <= 真实最短代价（可采纳）
	float MinPossibleTerrainMultiplier = (PathParams.DefaultTerrainCostMultiplier > KINDA_SMALL_NUMBER)
		? PathParams.DefaultTerrainCostMultiplier
		: TNumericLimits<float>::Max();
	for (const FWSFGraphTerrainCostEntry& Entry : PathParams.TerrainCostMultipliers)
	{
		if (Entry.CostMultiplier > KINDA_SMALL_NUMBER && Entry.CostMultiplier < MinPossibleTerrainMultiplier)
		{
			MinPossibleTerrainMultiplier = Entry.CostMultiplier;
		}
	}
	if (MinPossibleTerrainMultiplier == TNumericLimits<float>::Max())
	{
		// 所有默认及特化地形均 <= 0（完全禁行）
		return false;
	}

	const float SafeMinCustomScale = PathParams.CustomEdgeCostScaleFn
		? FMath::Max(0.0f, PathParams.MinPossibleCustomCostScale)
		: 1.0f;
	const float EffectiveHeuristicScale = HeuristicDistanceScale * MinPossibleTerrainMultiplier * SafeMinCustomScale;

	const int32 NumNodes = Nodes.Num();
	static constexpr float InfiniteScore = 1.0e30f;
	static constexpr uint8 StateUnvisited = 0;
	static constexpr uint8 StateOpen = 1;
	static constexpr uint8 StateClosed = 2;

	// 使用 128 节点栈内联缓冲区，常规战略地图（<=128 座城池/关隘）寻路全程零堆内存分配
	TArray<float, TInlineAllocator<128>> GScore;
	TArray<float, TInlineAllocator<128>> FScore;
	TArray<int32, TInlineAllocator<128>> CameFromNodeIdx;
	TArray<int32, TInlineAllocator<128>> CameFromEdgeId;
	TArray<uint8, TInlineAllocator<128>> VisitState;
	TArray<int32, TInlineAllocator<128>> OpenList;

	GScore.Init(InfiniteScore, NumNodes);
	FScore.Init(InfiniteScore, NumNodes);
	CameFromNodeIdx.Init(INDEX_NONE, NumNodes);
	CameFromEdgeId.Init(INDEX_NONE, NumNodes);
	VisitState.Init(StateUnvisited, NumNodes);

	const FVector2f GoalPos = Nodes[GoalIdx].MapPos2D;
	auto ComputeHeuristic = [&](int32 NodeIdx) -> float
	{
		return FVector2f::Distance(Nodes[NodeIdx].MapPos2D, GoalPos) * EffectiveHeuristicScale;
	};

	GScore[StartIdx] = 0.0f;
	FScore[StartIdx] = ComputeHeuristic(StartIdx);
	VisitState[StartIdx] = StateOpen;
	OpenList.Add(StartIdx);

	while (OpenList.Num() > 0)
	{
		int32 BestOpenSlot = 0;
		int32 BestNodeIdx = OpenList[0];
		float BestF = FScore[BestNodeIdx];
		for (int32 Slot = 1; Slot < OpenList.Num(); ++Slot)
		{
			const int32 CandidateNodeIdx = OpenList[Slot];
			const float CandidateF = FScore[CandidateNodeIdx];
			// 严格确定性平局决胜：若 FScore 完全相等，按 NodeId 全序择优
			if (CandidateF < BestF || (CandidateF == BestF && Nodes[CandidateNodeIdx].NodeId < Nodes[BestNodeIdx].NodeId))
			{
				BestF = CandidateF;
				BestOpenSlot = Slot;
				BestNodeIdx = CandidateNodeIdx;
			}
		}

		const int32 CurrIdx = BestNodeIdx;
		OpenList.RemoveAtSwap(BestOpenSlot, 1, EAllowShrinking::No);

		if (CurrIdx == GoalIdx)
		{
			if (OutTotalCost != nullptr)
			{
				*OutTotalCost = GScore[GoalIdx];
			}

			int32 TraceIdx = GoalIdx;
			while (TraceIdx != INDEX_NONE)
			{
				OutNodePath.Add(Nodes[TraceIdx].NodeId);
				const int32 ParentEdgeId = CameFromEdgeId[TraceIdx];
				if (ParentEdgeId != INDEX_NONE)
				{
					OutEdgePath.Add(ParentEdgeId);
				}
				TraceIdx = CameFromNodeIdx[TraceIdx];
			}

			Algo::Reverse(OutNodePath);
			Algo::Reverse(OutEdgePath);
			return true;
		}

		VisitState[CurrIdx] = StateClosed;
		const FWSFGraphNodeId CurrGraphNodeId = Nodes[CurrIdx].NodeId;
		const float CurrG = GScore[CurrIdx];

		for (const int32 EdgeIdx : NodeIncidentEdgeIndices[CurrIdx])
		{
			const FWSFGraphEdge& Edge = Edges[EdgeIdx];

			FWSFGraphNodeId NeighborGraphNodeId;
			if (Edge.NodeA == CurrGraphNodeId)
			{
				NeighborGraphNodeId = Edge.NodeB;
			}
			else if (Edge.NodeB == CurrGraphNodeId && Edge.bBidirectional)
			{
				NeighborGraphNodeId = Edge.NodeA;
			}
			else
			{
				continue;
			}

			const int32* NeighborIdxPtr = NodeIdToIndex.Find(NeighborGraphNodeId);
			if (!NeighborIdxPtr)
			{
				continue;
			}

			const int32 NeighborIdx = *NeighborIdxPtr;
			if (VisitState[NeighborIdx] == StateClosed)
			{
				continue;
			}

			// 对途经中转节点执行异组控制节点阻断检查（GoalIdx 作为直接目标时始终允许寻达）
			if (PathParams.bRespectForeignGroupTransitBlock && NeighborIdx != StartIdx && NeighborIdx != GoalIdx)
			{
				const FWSFGraphNode& NeighborNode = Nodes[NeighborIdx];
				const bool bOwnedByOtherGroup = (PathParams.MovingGroupId != INDEX_NONE)
					&& (NeighborNode.OwnerGroupId != INDEX_NONE)
					&& (NeighborNode.OwnerGroupId != PathParams.MovingGroupId);

				if (NeighborNode.bBlocksForeignGroupTransit && bOwnedByOtherGroup)
				{
					continue;
				}
			}

			const float EdgeCost = EvaluateDirectedEdgeTraversalCost(Edge, CurrGraphNodeId, NeighborGraphNodeId, PathParams);
			if (EdgeCost <= 0.0f)
			{
				continue;
			}

			const float TentativeG = CurrG + EdgeCost;
			if (TentativeG < GScore[NeighborIdx]
				|| (TentativeG == GScore[NeighborIdx] && CameFromEdgeId[NeighborIdx] != INDEX_NONE && Edge.EdgeId < CameFromEdgeId[NeighborIdx]))
			{
				CameFromNodeIdx[NeighborIdx] = CurrIdx;
				CameFromEdgeId[NeighborIdx] = Edge.EdgeId;
				GScore[NeighborIdx] = TentativeG;
				FScore[NeighborIdx] = TentativeG + ComputeHeuristic(NeighborIdx);

				if (VisitState[NeighborIdx] != StateOpen)
				{
					VisitState[NeighborIdx] = StateOpen;
					OpenList.Add(NeighborIdx);
				}
			}
		}
	}

	return false;
}

bool FWSFCampaignGraph::AreNormalizedEdgePositionsWithinContact(
	int32 EdgeId,
	float NormalizedProgressA_FromNodeA,
	float NormalizedProgressB_FromNodeA,
	float WorldContactRadius) const
{
	const FWSFGraphEdge* Edge = FindEdge(EdgeId);
	if (!Edge)
	{
		return false;
	}

	const float EffectiveLen = GetEffectiveEdgeLength(*Edge);
	const float DistA = NormalizedProgressA_FromNodeA * EffectiveLen;
	const float DistB = NormalizedProgressB_FromNodeA * EffectiveLen;
	return AreEdgePositionsWithinContact(DistA, DistB, WorldContactRadius);
}

void FWSFCampaignGraph::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(Nodes.Num());
	for (const FWSFGraphNode& Node : Nodes)
	{
		Node.NodeId.AppendChecksum(Checksum);
		Checksum.AddVector2f(Node.MapPos2D);
		Checksum.AddTag(Node.NodeTypeTag);
		Checksum.AddInt32(Node.OwnerGroupId);
		Checksum.AddBool(Node.bBlocksForeignGroupTransit);
	}
	Checksum.AddInt32(Edges.Num());
	for (const FWSFGraphEdge& Edge : Edges)
	{
		Checksum.AddInt32(Edge.EdgeId);
		Edge.NodeA.AppendChecksum(Checksum);
		Edge.NodeB.AppendChecksum(Checksum);
		Checksum.AddFloat(Edge.Length);
		Checksum.AddTag(Edge.RoadTerrainTag);
		Checksum.AddBool(Edge.bBidirectional);
		Checksum.AddFloat(Edge.BaseCostMultiplier);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

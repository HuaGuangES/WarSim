// Copyright WarSim Team. All Rights Reserved.

#include "Graph/WSFCampaignGraph.h"
#include "Algo/Reverse.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFCampaignGraph)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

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
	bAdjacencyValid = false;
	EnsureAdjacencyValid();
}

void FWSFCampaignGraph::EnsureAdjacencyValid() const
{
	if (bAdjacencyValid && CachedNodeCount == Nodes.Num() && CachedEdgeCount == Edges.Num())
	{
		return;
	}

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

	// 计算全图所有边「配置行程长度 / 2D 欧氏距离」的最小比值，作为 A* 欧氏启发函数的可采纳缩放因子，保证最短路绝不退化失真
	float MinLengthToEuclideanRatio = TNumericLimits<float>::Max();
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

		if (EuclideanDist > KINDA_SMALL_NUMBER)
		{
			const float Ratio = EffectiveLength / EuclideanDist;
			if (Ratio < MinLengthToEuclideanRatio)
			{
				MinLengthToEuclideanRatio = Ratio;
				bFoundValidEdgeRatio = true;
			}
		}
	}

	HeuristicDistanceScale = bFoundValidEdgeRatio ? FMath::Max(0.0f, MinLengthToEuclideanRatio) : 1.0f;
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

	EnsureAdjacencyValid();
	if (const int32* ExistingIdx = NodeIdToIndex.Find(InNode.NodeId))
	{
		const bool bPositionChanged = !Nodes[*ExistingIdx].MapPos2D.Equals(InNode.MapPos2D, KINDA_SMALL_NUMBER);
		Nodes[*ExistingIdx] = InNode;
		if (bPositionChanged)
		{
			bAdjacencyValid = false;
		}
	}
	else
	{
		Nodes.Add(InNode);
		bAdjacencyValid = false;
	}

	EnsureAdjacencyValid();
}

void FWSFCampaignGraph::AddOrUpdateEdge(const FWSFGraphEdge& InEdge)
{
	if (InEdge.EdgeId == INDEX_NONE || !InEdge.NodeA.IsValid() || !InEdge.NodeB.IsValid())
	{
		return;
	}

	EnsureAdjacencyValid();
	if (const int32* ExistingIdx = EdgeIdToIndex.Find(InEdge.EdgeId))
	{
		Edges[*ExistingIdx] = InEdge;
	}
	else
	{
		Edges.Add(InEdge);
	}

	bAdjacencyValid = false;
	EnsureAdjacencyValid();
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

	EnsureAdjacencyValid();
	const int32* IdxPtr = NodeIdToIndex.Find(NodeId);
	return IdxPtr ? &Nodes[*IdxPtr] : nullptr;
}

FWSFGraphNode* FWSFCampaignGraph::FindNodeMutable(FWSFGraphNodeId NodeId)
{
	if (!NodeId.IsValid())
	{
		return nullptr;
	}

	EnsureAdjacencyValid();
	const int32* IdxPtr = NodeIdToIndex.Find(NodeId);
	return IdxPtr ? &Nodes[*IdxPtr] : nullptr;
}

const FWSFGraphEdge* FWSFCampaignGraph::FindEdge(int32 EdgeId) const
{
	if (EdgeId == INDEX_NONE)
	{
		return nullptr;
	}

	EnsureAdjacencyValid();
	const int32* IdxPtr = EdgeIdToIndex.Find(EdgeId);
	return IdxPtr ? &Edges[*IdxPtr] : nullptr;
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

bool FWSFCampaignGraph::FindShortestPathAStar(
	FWSFGraphNodeId StartNode,
	FWSFGraphNodeId GoalNode,
	int32 MovingGroupId,
	TArray<FWSFGraphNodeId>& OutNodePath,
	TArray<int32>& OutEdgePath) const
{
	OutNodePath.Reset();
	OutEdgePath.Reset();

	if (!StartNode.IsValid() || !GoalNode.IsValid())
	{
		return false;
	}

	EnsureAdjacencyValid();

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
		return FVector2f::Distance(Nodes[NodeIdx].MapPos2D, GoalPos) * HeuristicDistanceScale;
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
			// 严格确定性平局决胜：若 FScore 完全相等，按 NodeId 全序择优，避免 RemoveAtSwap 顺序差异造成平局路径漂移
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

			// 对途经中转节点执行敌方关隘/城池阻断检查（GoalIdx 作为直接进攻目标时允许寻达）
			if (NeighborIdx != StartIdx && NeighborIdx != GoalIdx)
			{
				const FWSFGraphNode& NeighborNode = Nodes[NeighborIdx];
				const bool bOwnedByOtherGroup = (MovingGroupId != INDEX_NONE)
					&& (NeighborNode.OwnerGroupId != INDEX_NONE)
					&& (NeighborNode.OwnerGroupId != MovingGroupId);

				if (NeighborNode.bBlocksEnemyTransit && bOwnedByOtherGroup)
				{
					continue;
				}
			}

			const float EdgeCost = (Edge.Length > KINDA_SMALL_NUMBER)
				? Edge.Length
				: FMath::Max(KINDA_SMALL_NUMBER, FVector2f::Distance(Nodes[CurrIdx].MapPos2D, Nodes[NeighborIdx].MapPos2D));

			const float TentativeG = CurrG + EdgeCost;
			if (TentativeG < GScore[NeighborIdx])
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

bool FWSFCampaignGraph::AreArmiesCollidingOnEdgeNormalized(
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
	return AreArmiesCollidingOnEdge(DistA, DistB, WorldContactRadius);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Types/WSFHandleTypes.h"
#include "WSFCampaignGraph.generated.h"

/**
 * Strategic settlement / pass / port / junction node in the campaign topology graph.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphNode
{
	GENERATED_BODY()

	/** Strong settlement handle uniquely identifying this node. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFSettlementId NodeId;

	/** 2D strategic map coordinates used for A* Euclidean heuristic and world-map placement. */
	UPROPERTY(EditAnywhere, Category = "WSF|CampaignGraph")
	FVector2f MapPos2D = FVector2f::ZeroVector;

	/** Genre-agnostic node classification tag (e.g. Settlement.Capital, Settlement.Pass, Settlement.Port). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FGameplayTag NodeTypeTag;

	/** Controlling faction handle (Invalid if neutral/unclaimed road junction). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFFactionId OwnerFactionId;

	/** If true, armies belonging to other factions cannot march THROUGH this node as an intermediate waypoint. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	bool bBlocksEnemyTransit = true;
};

/**
 * Strategic road / river / mountain-trail edge connecting two FWSFGraphNodes.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFGraphEdge
{
	GENERATED_BODY()

	/** Unique integer identifier for this road segment. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	int32 EdgeId = INDEX_NONE;

	/** Origin endpoint (progress = 0.0 starts at NodeA). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFSettlementId NodeA;

	/** Destination endpoint (progress = Length reaches NodeB). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FWSFSettlementId NodeB;

	/** Strategic travel length along this edge. If <= 0, falls back to Euclidean distance between NodeA and NodeB. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	float Length = 0.0f;

	/** Genre-agnostic road terrain tag (e.g. Road.Highway, Road.MountainPath, Road.Waterway). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	FGameplayTag RoadTerrainTag;

	/** If false, traversal is restricted to one-way movement from NodeA -> NodeB. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	bool bBidirectional = true;
};

/**
 * Sango Heroes style node-and-edge strategic campaign topology graph.
 * Provides settlement ownership updates, intermediate-fortification-aware A* shortest pathfinding,
 * and 1D road-progress army interception checks.
 */
USTRUCT(BlueprintType)
struct WSFSPATIAL_API FWSFCampaignGraph
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	TArray<FWSFGraphNode> Nodes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|CampaignGraph")
	TArray<FWSFGraphEdge> Edges;

public:
	/** Clears all nodes, edges, and cached adjacency indices. */
	void Reset();

	/** Rebuilds internal O(1) ID lookup maps, per-node incident edge lists, and admissible A* heuristic scale. */
	void RebuildAdjacency();

	/** Inserts a new node or updates an existing node with matching NodeId, keeping adjacency synchronized. */
	void AddOrUpdateNode(const FWSFGraphNode& InNode);

	/** Inserts a new edge or updates an existing edge with matching EdgeId, keeping adjacency synchronized. */
	void AddOrUpdateEdge(const FWSFGraphEdge& InEdge);

	/** Updates faction ownership of an existing node without requiring an adjacency rebuild. */
	bool SetNodeOwner(FWSFSettlementId NodeId, FWSFFactionId NewOwnerFactionId);

	const FWSFGraphNode* FindNode(FWSFSettlementId NodeId) const;
	FWSFGraphNode* FindNodeMutable(FWSFSettlementId NodeId);
	const FWSFGraphEdge* FindEdge(int32 EdgeId) const;

	/** Returns the effective positive travel length of an edge (authored Length, or Euclidean fallback). */
	float GetEffectiveEdgeLength(const FWSFGraphEdge& Edge) const;

	/**
	 * Computes the shortest strategic path from StartNode to GoalNode for MovingFaction via A*.
	 * Respects Edge.bBidirectional and blocks transit through intermediate enemy nodes where bBlocksEnemyTransit is true
	 * (while still allowing GoalNode itself to be an enemy node for siege/attack orders).
	 */
	bool FindShortestPathAStar(
		FWSFSettlementId StartNode,
		FWSFSettlementId GoalNode,
		FWSFFactionId MovingFaction,
		TArray<FWSFSettlementId>& OutNodePath,
		TArray<int32>& OutEdgePath) const;

	/**
	 * Road interception encounter check for two armies marching on the same edge.
	 * Both ProgressA_FromNodeA and ProgressB_FromNodeA are measured from NodeA in the same scalar unit as ContactRadius.
	 */
	FORCEINLINE bool AreArmiesCollidingOnEdge(
		float ProgressA_FromNodeA,
		float ProgressB_FromNodeA,
		float ContactRadius) const
	{
		return FMath::Abs(ProgressA_FromNodeA - ProgressB_FromNodeA) <= FMath::Max(0.0f, ContactRadius);
	}

	/**
	 * Convenience road interception check when army progress values are normalized in [0.0 .. 1.0] from NodeA to NodeB
	 * and ContactRadius is specified in edge length units.
	 */
	bool AreArmiesCollidingOnEdgeNormalized(
		int32 EdgeId,
		float NormalizedProgressA_FromNodeA,
		float NormalizedProgressB_FromNodeA,
		float WorldContactRadius) const;

private:
	void EnsureAdjacencyValid() const;

private:
	mutable TMap<FWSFSettlementId, int32> NodeIdToIndex;
	mutable TMap<int32, int32> EdgeIdToIndex;
	mutable TArray<TArray<int32>> NodeIncidentEdgeIndices;
	mutable float HeuristicDistanceScale = 1.0f;
	mutable int32 CachedNodeCount = 0;
	mutable int32 CachedEdgeCount = 0;
	mutable bool bAdjacencyValid = false;
};

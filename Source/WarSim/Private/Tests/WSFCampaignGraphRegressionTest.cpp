// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Graph/WSFCampaignGraph.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringProxyArchive.h"

namespace WSFCampaignGraphTests
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
	static constexpr FWSFGraphNodeId Start(1);
	static constexpr FWSFGraphNodeId Via(2);
	static constexpr FWSFGraphNodeId Goal(3);

	/** 直达与经停两条路线均使用显式长度，便于独立改变坐标或代价并核对路径。 */
	static FWSFCampaignGraph MakeGraph(float ViaX, float FirstLength, float SecondLength, float DirectLength)
	{
		FWSFCampaignGraph Graph;
		Graph.AddOrUpdateNode({ Start, FVector2f::ZeroVector });
		Graph.AddOrUpdateNode({ Via, FVector2f(ViaX, 0.0f) });
		Graph.AddOrUpdateNode({ Goal, FVector2f(100.0f, 0.0f) });
		Graph.AddOrUpdateEdge({ 1, Start, Via, FirstLength });
		Graph.AddOrUpdateEdge({ 2, Via, Goal, SecondLength });
		Graph.AddOrUpdateEdge({ 3, Start, Goal, DirectLength });
		return Graph;
	}

	static bool TakesDetour(const FWSFCampaignGraph& Graph, const FWSFGraphPathParams& Params, float ExpectedCost)
	{
		TArray<FWSFGraphNodeId> Nodes;
		TArray<int32> Edges;
		float Cost = 0.0f;
		return Graph.FindShortestPathAStar(Start, Goal, Params, Nodes, Edges, &Cost)
			&& Nodes.Num() == 3 && Nodes[1] == Via && Edges.Num() == 2 && Edges[0] == 1 && Edges[1] == 2
			&& Cost == ExpectedCost;
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFGraphCacheTest, "WarSim.M1.SpatialRegression.GraphCache", WSFCampaignGraphTests::Flags)

bool FWSFGraphCacheTest::RunTest(const FString& Parameters)
{
	using namespace WSFCampaignGraphTests;
	// 经停路线代价始终为 100。若继续使用原来的距离下界，微小坐标变化也会让终点提前出堆。
	FWSFCampaignGraph Graph = MakeGraph(50.0f, 50.0f, 50.0f, 100.00004f);
	Graph.AddOrUpdateNode({ Via, FVector2f(49.99992f, 0.0f) });
	TestTrue(TEXT("容差内的位置变化也更新启发下界"), TakesDetour(Graph, {}, 100.0f));
	Graph.AddOrUpdateNode({ Via, FVector2f(-100.0f, 0.0f) });
	TestTrue(TEXT("节点位置改变后仍能找到经停最短路"), TakesDetour(Graph, {}, 100.0f));

	// 读入同规模旧图，旧图的第二条边不与经停节点相连。仅比较数组长度无法发现邻接关系变化。
	FWSFCampaignGraph Loaded = MakeGraph(50.0f, 50.0f, 50.0f, 120.0f);
	Loaded.AddOrUpdateEdge({ 2, Start, Goal, 160.0f });
	TestFalse(TEXT("重接端点后旧路径失效"), TakesDetour(Loaded, {}, 100.0f));
	TArray<uint8> Bytes;
	{
		FMemoryWriter Writer(Bytes);
		FNameAsStringProxyArchive Ar(Writer);
		Ar.ArIsSaveGame = true;
		FWSFCampaignGraph::StaticStruct()->SerializeItem(Ar, &Graph, nullptr);
		if (!TestTrue(TEXT("拓扑图写档成功"), !Ar.IsError() && !Bytes.IsEmpty()))
		{
			return false;
		}
	}
	FMemoryReader Reader(Bytes);
	FNameAsStringProxyArchive Ar(Reader);
	Ar.ArIsSaveGame = true;
	FWSFCampaignGraph::StaticStruct()->SerializeItem(Ar, &Loaded, nullptr);
	TestFalse(TEXT("反射读档成功"), Ar.IsError());
	TestTrue(TEXT("读档完成即可查询新的邻接关系"), Loaded.IsAdjacencySynced() && TakesDetour(Loaded, {}, 100.0f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFGraphCallbackTest, "WarSim.M1.SpatialRegression.GraphCallbackBound", WSFCampaignGraphTests::Flags)

bool FWSFGraphCallbackTest::RunTest(const FString& Parameters)
{
	using namespace WSFCampaignGraphTests;
	// 经停绕路按半价计费。若默认沿用 1 倍下界，经停节点的估价为 10 + 120，直达终点将以 100 提前出堆。
	const FWSFCampaignGraph Graph = MakeGraph(-20.0f, 20.0f, 120.0f, 100.0f);
	FWSFGraphPathParams Params;
	Params.CustomEdgeCostScaleFn = [](const FWSFGraphEdge& Edge, FWSFGraphNodeId, FWSFGraphNodeId)
	{
		return Edge.EdgeId == 3 ? 1.0f : 0.5f;
	};
	TestTrue(TEXT("未声明下界时仍能找到代价 70 的路线"), TakesDetour(Graph, Params, 70.0f));
	Params.MinPossibleCustomCostScale = 0.5f;
	TestTrue(TEXT("显式下界启用启发搜索后路径与代价不变"), TakesDetour(Graph, Params, 70.0f));
	return true;
}

#endif

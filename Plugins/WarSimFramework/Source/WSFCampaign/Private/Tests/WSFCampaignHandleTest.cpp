// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignTypes.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Graph/WSFCampaignGraph.h"
#include "Misc/AutomationTest.h"

/**
 * @file WSFCampaignHandleTest.cpp
 * @brief 验证战略句柄跨越集合与空间图边界时，槽位和世代均完整保留。
 */

#if WITH_DEV_AUTOMATION_TESTS

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCampaignHandleTest, "WarSim.M1.Campaign.HandleIdentity",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCampaignHandleTest::RunTest(const FString& Parameters)
{
	// 同一槽位复用后，旧据点不能通过空间图查到新据点。
	const FWSFSettlementId Previous(7, 4);
	const FWSFSettlementId Current(7, 5);
	FWSFGraphNode Node;
	Node.NodeId = Current.ToGraphNodeId();
	FWSFCampaignGraph Graph;
	Graph.AddOrUpdateNode(Node);
	TestNull(TEXT("旧世代无法命中新节点"), Graph.FindNode(Previous.ToGraphNodeId()));
	TestNotNull(TEXT("当前世代命中新节点"), Graph.FindNode(Current.ToGraphNodeId()));

	for (const FWSFSettlementId Id : { FWSFSettlementId::Invalid(), FWSFSettlementId(0), Current, FWSFSettlementId(MAX_int32, MAX_int32) })
	{
		const FWSFGraphNodeId NodeId = Id.ToGraphNodeId();
		TestEqual(TEXT("空间映射保留完整位模式"), NodeId.PackUInt64(), Id.PackUInt64());
		TestTrue(TEXT("往返转换保持身份"), FWSFSettlementId::FromGraphNodeId(NodeId) == Id);
		TestEqual(TEXT("转换保持有效性"), NodeId.IsValid(), Id.IsValid());
	}

	// 同一槽位的两代集团军可同时出现在历史快照中，查找和帧指纹均须区分二者。
	const FWSFArmyId OldArmy(12, 8);
	const FWSFArmyId NewArmy(12, 9);
	TMap<FWSFArmyId, FWSFSettlementId> Destinations;
	Destinations.Add(OldArmy, Previous);
	Destinations.Add(NewArmy, Current);
	TestTrue(TEXT("旧编制保留历史目的地"), Destinations.FindRef(OldArmy) == Previous);
	TestTrue(TEXT("新编制使用当前目的地"), Destinations.FindRef(NewArmy) == Current);

	FWSFChecksum OldChecksum;
	FWSFChecksum NewChecksum;
	OldArmy.AppendChecksum(OldChecksum);
	NewArmy.AppendChecksum(NewChecksum);
	TestNotEqual(TEXT("世代变化影响帧指纹"), OldChecksum.Finalize(), NewChecksum.Finalize());
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

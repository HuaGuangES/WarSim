// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Graph/WSFCampaignGraph.h"
#include "Types/WSFHandleTypes.h"
#include "WSFCampaignTypes.generated.h"

/**
 * @file WSFCampaignTypes.h
 * @brief WSFCampaign 战略大地图层专属强类型世代句柄（集团军 FWSFArmyId 与战略据点 FWSFSettlementId）。
 */

/** 战略大地图点线拓扑图上行军编制的集团军唯一标识。 */
USTRUCT(BlueprintType)
struct WSFCAMPAIGN_API FWSFArmyId
{
	GENERATED_BODY()

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFArmyId)
};

/**
 * 战略大地图据点（城池、关隘、渡口、要塞）唯一标识。
 * 提供与底层纯空间拓扑节点句柄 FWSFGraphNodeId 之间的零开销双向显式转换。
 */
USTRUCT(BlueprintType)
struct WSFCAMPAIGN_API FWSFSettlementId
{
	GENERATED_BODY()

	/** 对象池槽位或静态编号，INDEX_NONE 表示无效。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Value = INDEX_NONE;

	/** 静态编号使用第 0 代，动态槽位从第 1 代起，每次回收后递增。 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|ID")
	int32 Generation = 0;

	WSF_IMPLEMENT_ID_HANDLE_BODY(FWSFSettlementId)

	/** 显式映射为底层空间拓扑图节点句柄（保留 Value 与 Generation）。 */
	constexpr FWSFGraphNodeId ToGraphNodeId() const
	{
		return FWSFGraphNodeId(Value, Generation);
	}

	/** 从底层空间拓扑图节点句柄还原为战略据点句柄。 */
	static constexpr FWSFSettlementId FromGraphNodeId(FWSFGraphNodeId GraphNodeId)
	{
		return FWSFSettlementId(GraphNodeId.Value, GraphNodeId.Generation);
	}
};

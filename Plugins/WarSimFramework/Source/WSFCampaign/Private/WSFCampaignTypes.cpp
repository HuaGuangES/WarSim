// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignTypes.h"
#include "Determinism/WSFFloatDeterminism.h"
#include <type_traits>

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFCampaignTypes)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

// 两侧使用相同的槽位与世代布局。保持显式转换，防止把业务句柄直接传给空间算法。
static_assert(sizeof(FWSFArmyId) == sizeof(uint64));
static_assert(sizeof(FWSFSettlementId) == sizeof(uint64));
static_assert(sizeof(FWSFGraphNodeId) == sizeof(FWSFSettlementId));
static_assert(!std::is_convertible_v<FWSFSettlementId, FWSFGraphNodeId>);
static_assert(!std::is_convertible_v<FWSFGraphNodeId, FWSFSettlementId>);
static_assert(!std::is_convertible_v<FWSFArmyId, FWSFSettlementId>);

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

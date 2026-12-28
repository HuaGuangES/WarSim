// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Data/WSFUnitHandleTypes.h"
#include "WSFCampaignTypes.h"

namespace WSFCampaignBridge
{
	/** 入战和回写使用同一映射。复用槽位后，上一代军团的战报不能匹配新军团。 */
	inline FWSFSquadId SquadId(FWSFArmyId ArmyId)
	{
		return FWSFSquadId(ArmyId.Value, ArmyId.Generation);
	}
}

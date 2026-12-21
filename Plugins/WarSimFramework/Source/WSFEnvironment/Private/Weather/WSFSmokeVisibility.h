// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Elements/WSFElementReactionMatrix.h"

namespace WSFSmokeVisibility
{
	/** 全场快速排除与逐格视线查询必须采用同一判定。火光本身不遮挡视野，
	 *  同格的独立浓烟依然生效。地表对射击精度的影响另按元素配置处理。 */
	inline bool BlocksSight(const FWSFCellElementState& Cell)
	{
		return Cell.SmokeOverlayTicks > 0
			|| (Cell.bObscuredBySmoke && Cell.ElementIndex != static_cast<uint8>(EWSFBuiltinElementType::Fire));
	}
}

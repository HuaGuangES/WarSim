// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Serialization/StructuredArchive.h"

struct FWSFBattleField25D;

namespace WSFBattleFieldSerialization
{
	/** 包版本由外层分派。这里仅编解码 V1 布局，失败置归档错误，读入完整场地后才替换原值。 */
	void SerializePayload(FStructuredArchive::FSlot Slot, FWSFBattleField25D& Field);
}

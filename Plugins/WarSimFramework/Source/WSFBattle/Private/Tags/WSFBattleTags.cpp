// Copyright WarSim Team. All Rights Reserved.

#include "Tags/WSFBattleTags.h"

#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTags::Phase
{
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(PreBattle,    "WSF.Phase.PreBattle",    "战前部署阶段：调整各军团阵型位置并施放军师技");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(CombatActive, "WSF.Phase.CombatActive", "战中交锋阶段：默认 90 秒干脆决胜，下达宏观行军指令与武将技");
	UE_DEFINE_GAMEPLAY_TAG_COMMENT(Pursuit,      "WSF.Phase.Pursuit",      "追击收割阶段：敌军全线溃败后短暂追击扩大俘虏与歼敌战果");
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

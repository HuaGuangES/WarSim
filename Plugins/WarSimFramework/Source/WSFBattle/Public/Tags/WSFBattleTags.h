// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NativeGameplayTags.h"

/**
 * @file WSFBattleTags.h
 * @brief 单局战术仿真层（WSFBattle）注册导出的战斗阶段原生 GameplayTags。
 */
namespace WSFTags::Phase
{
	/** 战前布阵与军师技施放阶段（WSF.Phase.PreBattle） */
	WSFBATTLE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(PreBattle);

	/** 战中主力交锋阶段（WSF.Phase.CombatActive） */
	WSFBATTLE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(CombatActive);

	/** 胜负已分后的追击扩大战果阶段（WSF.Phase.Pursuit） */
	WSFBATTLE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Pursuit);
}

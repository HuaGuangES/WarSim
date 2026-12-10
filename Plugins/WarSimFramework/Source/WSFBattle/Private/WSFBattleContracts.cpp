// Copyright WarSim Team. All Rights Reserved.

#include "WSFBattleContracts.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleContracts)

bool UWSFBattleRuleConfig::IsSkillCategoryAllowedInPhase(
	EWSFBattlePhase Phase,
	const FGameplayTag& SkillCategoryTag) const
{
	if (!SkillCategoryTag.IsValid())
	{
		return false;
	}

	switch (Phase)
	{
	case EWSFBattlePhase::PreBattleDeployment:
		return PreBattleAllowedSkillCategories.HasTag(SkillCategoryTag);

	case EWSFBattlePhase::CombatActive:
		return CombatAllowedSkillCategories.HasTag(SkillCategoryTag);

	default:
		return false;
	}
}

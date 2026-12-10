// Copyright WarSim Team. All Rights Reserved.

#include "Environment/WSFTerrainProfile.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainProfile)

float UWSFTerrainProfile::GetTraversalCostForMoveType(const FGameplayTag& MoveTypeTag, float DefaultCost) const
{
	if (MoveTypeTag.IsValid())
	{
		if (const float* FoundCost = TraversalCostByMoveType.Find(MoveTypeTag))
		{
			return *FoundCost;
		}
	}
	return DefaultCost;
}

const FWSFElementReactionRule* UWSFElementReactionMatrix::FindMatchingRule(
	const FGameplayTag& IncomingTag,
	const FGameplayTag& TargetTag) const
{
	if (!IncomingTag.IsValid() || !TargetTag.IsValid())
	{
		return nullptr;
	}

	for (const FWSFElementReactionRule& Rule : ReactionRules)
	{
		if (Rule.IncomingElementTag == IncomingTag && Rule.TargetSurfaceOrTerrainTag == TargetTag)
		{
			return &Rule;
		}
	}

	for (const FWSFElementReactionRule& Rule : ReactionRules)
	{
		if (Rule.IncomingElementTag.IsValid()
			&& Rule.TargetSurfaceOrTerrainTag.IsValid()
			&& IncomingTag.MatchesTag(Rule.IncomingElementTag)
			&& TargetTag.MatchesTag(Rule.TargetSurfaceOrTerrainTag))
		{
			return &Rule;
		}
	}

	return nullptr;
}

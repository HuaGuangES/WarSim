// Copyright WarSim Team. All Rights Reserved.

#include "Skills/WSFSkillDataAsset.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFSkillDataAsset)

bool UWSFSkillDataAsset::IsAllowedInPhase(const FGameplayTag& PhaseTag) const
{
	if (AllowedPhaseTags.IsEmpty())
	{
		return true;
	}
	return PhaseTag.IsValid() && AllowedPhaseTags.HasTag(PhaseTag);
}

void UWSFSkillDataAsset::SortTracksByTime()
{
	auto SortByTime = [](const auto& A, const auto& B)
	{
		return A.TimeSeconds < B.TimeSeconds;
	};

	AnimTrack.Sort(SortByTime);
	HitboxTrack.Sort(SortByTime);
	EnvironmentTrack.Sort(SortByTime);
	FeelTrack.Sort(SortByTime);
}

// Copyright WarSim Team. All Rights Reserved.

#include "Data/WSFHeroTypes.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFHeroTypes)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


float FWSFHeroInstance::EvaluateHeroAttribute(const FGameplayTag& AttrTag, const FWSFHeroTableRow& BaseRow) const
{
	if (!AttrTag.IsValid())
	{
		return 0.0f;
	}

	const float BaseValue = BaseRow.BaseAttributes.GetBaseValue(AttrTag, 0.0f);
	float GrowthPerLevel = 0.0f;
	if (const float* FoundGrowth = BaseRow.AttributeGrowthPerLevel.Find(AttrTag))
	{
		GrowthPerLevel = *FoundGrowth;
	}

	const int32 EffectiveGrowthLevels = FMath::Max(0, Level - 1);
	const float LevelScaledBase = BaseValue + static_cast<float>(EffectiveGrowthLevels) * GrowthPerLevel;

	return FWSFAttributeSetData::EvaluateModifierStack(LevelScaledBase, AttrTag, ActiveModifiers, 0.0f);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

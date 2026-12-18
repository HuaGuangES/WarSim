// Copyright WarSim Team. All Rights Reserved.

#include "Data/WSFHeroTypes.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFHeroTypes)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFHeroTableRow::NormalizeParameters(TArray<FString>* OutProblems)
{
	// 反射导入直接写数组，绕过 SetBaseValue。先按输入顺序去重，再交给 Core 维护有序表。
	FWSFAttributeSetData Ordered;
	Ordered.BaseEntries.Reserve(BaseAttributes.BaseEntries.Num());
	for (const FWSFAttributeBaseEntry& Entry : BaseAttributes.BaseEntries)
	{
		if (!Entry.AttributeTag.IsValid() || !FMath::IsFinite(Entry.BaseValue))
		{
			if (OutProblems)
			{
				OutProblems->Add(TEXT("已忽略无效属性标签或非有限基础值"));
			}
			continue;
		}
		if (OutProblems && Ordered.HasAttribute(Entry.AttributeTag))
		{
			OutProblems->Add(FString::Printf(TEXT("重复属性 %s，采用最后一个有效值"), *Entry.AttributeTag.ToString()));
		}
		Ordered.SetBaseValue(Entry.AttributeTag, Entry.BaseValue);
	}
	BaseAttributes = MoveTemp(Ordered);

	const auto Normalize = [OutProblems](float& Value, float Minimum, const TCHAR* Field, float Maximum = MAX_flt)
	{
		if (!FMath::IsFinite(Value) || Value < Minimum || Value > Maximum)
		{
			Value = FMath::IsFinite(Value) ? FMath::Clamp(Value, Minimum, Maximum) : Minimum;
			if (OutProblems)
			{
				OutProblems->Add(FString::Printf(TEXT("%s 越界，已修正为 %g"), Field, Value));
			}
		}
	};
	Normalize(CollisionRadius, 1.0f, TEXT("CollisionRadius"));
	Normalize(HeroMass, 1.0f, TEXT("HeroMass"));
	Normalize(MaxAngularSpeed, 1.0f, TEXT("MaxAngularSpeed"), 3600.0f);
	Normalize(AngularAcceleration, 1.0f, TEXT("AngularAcceleration"), 36000.0f);
	Normalize(AttackArcDegrees, 1.0f, TEXT("AttackArcDegrees"), 360.0f);
	Normalize(MaxMana, 0.0f, TEXT("MaxMana"));
	Normalize(MaxRage, 0.0f, TEXT("MaxRage"));
}

void FWSFHeroTableRow::OnPostDataImport(const UDataTable* InDataTable, FName InRowName, TArray<FString>& OutCollectedImportProblems)
{
	TArray<FString> Problems;
	NormalizeParameters(&Problems);
	for (const FString& Problem : Problems)
	{
		OutCollectedImportProblems.Add(FString::Printf(TEXT("武将 %s：%s"), *InRowName.ToString(), *Problem));
	}
}

float FWSFHeroInstance::EvaluateHeroAttribute(const FGameplayTag& AttrTag, const FWSFHeroTableRow& BaseRow, int64 CurrentTick) const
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

	const int32 EffectiveGrowthLevels = FMath::Max(1, Level) - 1;
	const float LevelScaledBase = BaseValue + static_cast<float>(EffectiveGrowthLevels) * GrowthPerLevel;

	return FWSFAttributeSetData::EvaluateModifierStack(LevelScaledBase, AttrTag, ActiveModifiers, 0.0f, FMath::Max<int64>(0, CurrentTick));
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

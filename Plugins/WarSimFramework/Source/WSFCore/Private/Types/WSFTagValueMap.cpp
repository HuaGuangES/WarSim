// Copyright WarSim Team. All Rights Reserved.

#include "Types/WSFTagValueMap.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTagValueMap)

int64 FWSFResourceLedger::GetBalance(const FGameplayTag& ResourceTag) const
{
	if (const int64* Found = Balances.Find(ResourceTag))
	{
		return *Found;
	}
	return 0;
}

void FWSFResourceLedger::SetBalance(const FGameplayTag& ResourceTag, int64 NewValue)
{
	if (ResourceTag.IsValid())
	{
		Balances.FindOrAdd(ResourceTag) = NewValue;
	}
}

int64 FWSFResourceLedger::AddBalance(const FGameplayTag& ResourceTag, int64 Delta, bool bClampZero)
{
	if (!ResourceTag.IsValid())
	{
		return 0;
	}

	int64& Current = Balances.FindOrAdd(ResourceTag);
	if (Delta > 0 && Current > TNumericLimits<int64>::Max() - Delta)
	{
		Current = TNumericLimits<int64>::Max();
	}
	else if (Delta < 0 && Current < TNumericLimits<int64>::Min() - Delta)
	{
		Current = TNumericLimits<int64>::Min();
	}
	else
	{
		Current += Delta;
	}
	if (bClampZero && Current < 0)
	{
		Current = 0;
	}
	return Current;
}

bool FWSFResourceLedger::CanAfford(const FGameplayTag& ResourceTag, int64 Cost) const
{
	if (Cost <= 0)
	{
		return true;
	}
	return GetBalance(ResourceTag) >= Cost;
}

bool FWSFResourceLedger::CanAffordAll(const FWSFResourceLedger& CostBundle) const
{
	for (const TPair<FGameplayTag, int64>& Pair : CostBundle.Balances)
	{
		if (Pair.Value > 0 && GetBalance(Pair.Key) < Pair.Value)
		{
			return false;
		}
	}
	return true;
}

bool FWSFResourceLedger::TrySpend(const FGameplayTag& ResourceTag, int64 Cost)
{
	if (Cost <= 0)
	{
		return true;
	}
	if (!CanAfford(ResourceTag, Cost))
	{
		return false;
	}
	AddBalance(ResourceTag, -Cost, true);
	return true;
}

bool FWSFResourceLedger::TrySpendAll(const FWSFResourceLedger& CostBundle)
{
	if (!CanAffordAll(CostBundle))
	{
		return false;
	}
	for (const TPair<FGameplayTag, int64>& Pair : CostBundle.Balances)
	{
		if (Pair.Value > 0)
		{
			AddBalance(Pair.Key, -Pair.Value, true);
		}
	}
	return true;
}

float FWSFAttributeSetData::GetBaseValue(const FGameplayTag& AttributeTag, float DefaultValue) const
{
	if (const float* Found = BaseValues.Find(AttributeTag))
	{
		return *Found;
	}
	return DefaultValue;
}

void FWSFAttributeSetData::SetBaseValue(const FGameplayTag& AttributeTag, float Value)
{
	if (AttributeTag.IsValid())
	{
		BaseValues.FindOrAdd(AttributeTag) = Value;
	}
}

float FWSFAttributeSetData::EvaluateAttribute(
	const FGameplayTag& AttributeTag,
	TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
	float DefaultBaseValue,
	float MinClamp) const
{
	const float Base = GetBaseValue(AttributeTag, DefaultBaseValue);
	return EvaluateModifierStack(Base, AttributeTag, ActiveModifiers, MinClamp);
}

float FWSFAttributeSetData::EvaluateModifierStack(
	float BaseValue,
	const FGameplayTag& AttributeTag,
	TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
	float MinClamp)
{
	float SumFlat = 0.0f;
	float SumPercentAdd = 0.0f;
	float ProductFinalMult = 1.0f;

	for (const FWSFAttributeModifier& Mod : ActiveModifiers)
	{
		if (Mod.AttributeTag != AttributeTag)
		{
			continue;
		}

		switch (Mod.Operation)
		{
		case EWSFModifierOp::FlatAdd:
			SumFlat += Mod.Magnitude;
			break;
		case EWSFModifierOp::PercentAdd:
			SumPercentAdd += Mod.Magnitude;
			break;
		case EWSFModifierOp::FinalMultiply:
			ProductFinalMult *= Mod.Magnitude;
			break;
		default:
			break;
		}
	}

	const float EffectivePercentFactor = FMath::Max(0.0f, 1.0f + SumPercentAdd);
	const float RawResult = (BaseValue + SumFlat) * EffectivePercentFactor * ProductFinalMult;
	return FMath::Max(MinClamp, RawResult);
}

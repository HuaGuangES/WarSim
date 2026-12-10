// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/ArrayView.h"
#include "GameplayTagContainer.h"
#include "WSFTagValueMap.generated.h"

/**
 * Genre-agnostic integer resource ledger keyed by FGameplayTag
 * (e.g., Resource.Gold, Resource.Grain, Resource.TacticalPoint).
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFResourceLedger
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Resources")
	TMap<FGameplayTag, int64> Balances;

public:
	int64 GetBalance(const FGameplayTag& ResourceTag) const;
	void SetBalance(const FGameplayTag& ResourceTag, int64 NewValue);
	int64 AddBalance(const FGameplayTag& ResourceTag, int64 Delta, bool bClampZero = true);

	bool CanAfford(const FGameplayTag& ResourceTag, int64 Cost) const;
	bool CanAffordAll(const FWSFResourceLedger& CostBundle) const;

	bool TrySpend(const FGameplayTag& ResourceTag, int64 Cost);
	bool TrySpendAll(const FWSFResourceLedger& CostBundle);
};

/**
 * How a numeric modifier contributes to an attribute calculation:
 * Final = Max(MinClamp, (Base + SumFlat) * Max(0.0f, 1.0f + SumPercentAdd) * ProductFinalMult)
 */
UENUM(BlueprintType)
enum class EWSFModifierOp : uint8
{
	FlatAdd       UMETA(DisplayName = "Flat Add (+X)"),
	PercentAdd    UMETA(DisplayName = "Additive Percent (+X%)"),
	FinalMultiply UMETA(DisplayName = "Final Multiplier (*X)")
};

/**
 * Lightweight, serializable attribute modifier entry (replaces heavy GAS UGameplayEffect overhead).
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFAttributeModifier
{
	GENERATED_BODY()

	/** Source tag identifying equipment slot, title, trait, weather, or formation buff. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Attributes")
	FGameplayTag SourceTag;

	/** Target attribute tag (e.g. Attr.Hero.Command, Attr.Troop.Mass, Attr.Troop.MoveSpeed). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Attributes")
	FGameplayTag AttributeTag;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Attributes")
	EWSFModifierOp Operation = EWSFModifierOp::FlatAdd;

	/** Value: e.g., +15.0 for FlatAdd, +0.20 (+20%) for PercentAdd, 0.85 for FinalMultiply. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Attributes")
	float Magnitude = 0.0f;
};

/**
 * Genre-agnostic attribute container & modifier stack evaluator for heroes and troop squads.
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFAttributeSetData
{
	GENERATED_BODY()

public:
	/** Base attribute values keyed by GameplayTag. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Attributes")
	TMap<FGameplayTag, float> BaseValues;

public:
	float GetBaseValue(const FGameplayTag& AttributeTag, float DefaultValue = 0.0f) const;
	void SetBaseValue(const FGameplayTag& AttributeTag, float Value);

	/**
	 * Evaluates an attribute with an array view of active modifiers without heap allocations.
	 */
	float EvaluateAttribute(
		const FGameplayTag& AttributeTag,
		TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
		float DefaultBaseValue = 0.0f,
		float MinClamp = 0.0f) const;

	static float EvaluateModifierStack(
		float BaseValue,
		const FGameplayTag& AttributeTag,
		TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
		float MinClamp = 0.0f);
};

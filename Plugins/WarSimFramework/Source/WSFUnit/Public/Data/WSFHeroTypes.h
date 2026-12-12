// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Engine/DataAsset.h"
#include "Engine/DataTable.h"
#include "GameplayTagContainer.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Types/WSFTagValueMap.h"
#include "UObject/SoftObjectPtr.h"
#include "WSFHeroTypes.generated.h"

class UAnimInstance;
class USkeletalMesh;
class UWSFSkillDataAsset;

/**
 * Lightweight visual asset descriptor for hero skeletal mesh and animation blueprint.
 */
UCLASS(BlueprintType)
class WSFUNIT_API UWSFHeroVisualAsset : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Hero|Visual")
	TSoftObjectPtr<USkeletalMesh> HeroSkeletalMesh;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Hero|Visual")
	TSoftClassPtr<UAnimInstance> AnimBlueprintClass;

	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Hero|Visual", meta = (ClampMin = "0.01"))
	float ActorScale = 1.15f;
};

/**
 * DataTable row defining a hero template's base attributes, growth curves, and initial skills.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFHeroTableRow : public FTableRowBase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Identity")
	FText DisplayName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Attributes")
	FWSFAttributeSetData BaseAttributes;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Attributes")
	TMap<FGameplayTag, float> AttributeGrowthPerLevel;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Resources", meta = (ClampMin = "0.0"))
	float MaxMana = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Resources", meta = (ClampMin = "0.0"))
	float MaxRage = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Physics", meta = (ClampMin = "1.0"))
	float CollisionRadius = 65.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Physics", meta = (ClampMin = "1.0"))
	float HeroMass = 250.0f;

	/** Enemy unit count threshold triggering crowd-surround penalties on this hero. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Combat", meta = (ClampMin = "1"))
	int32 SurroundPenaltyUnitThreshold = 8;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Skills")
	TArray<TSoftObjectPtr<UWSFSkillDataAsset>> InitialSkills;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Traits")
	FGameplayTagContainer PassiveTraitTags;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Visual")
	TSoftObjectPtr<UWSFHeroVisualAsset> VisualAsset;
};

/**
 * Saveable runtime hero instance carried between strategic campaign and tactical battles.
 */
USTRUCT(BlueprintType)
struct WSFUNIT_API FWSFHeroInstance
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime")
	FWSFHeroId HeroId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime")
	FName HeroRowName;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime")
	FWSFFactionId FactionId;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime", meta = (ClampMin = "1"))
	int32 Level = 1;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime", meta = (ClampMin = "0"))
	int32 Experience = 0;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime", meta = (ClampMin = "0.0"))
	float CurrentStamina = 100.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime")
	TArray<FWSFAttributeModifier> ActiveModifiers;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Hero|Runtime")
	TArray<FPrimaryAssetId> EquippedSkillIds;

public:
	/**
	 * Evaluates a hero attribute combining BaseAttributes, level growth, and ActiveModifiers.
	 */
	float EvaluateHeroAttribute(const FGameplayTag& AttrTag, const FWSFHeroTableRow& BaseRow) const;
};

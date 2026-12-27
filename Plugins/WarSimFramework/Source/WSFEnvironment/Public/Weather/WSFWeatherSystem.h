// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Containers/ArrayView.h"
#include "Engine/DataAsset.h"
#include "GameplayTagContainer.h"
#include "WSFBattleEnvironmentState.h"
#include "WSFEnvironmentTypes.h"
#include "WSFWeatherSystem.generated.h"

/**
 * Data-driven weather profile defining ambient wetness, sub-zero coldness, day/night vision scaling,
 * and baseline wind strength for a battlefield weather state.
 */
UCLASS(BlueprintType)
class WSFENVIRONMENT_API UWSFWeatherProfile : public UPrimaryDataAsset
{
	GENERATED_BODY()

public:
	/** Weather identifier tag (e.g. WSF.Weather.Clear, WSF.Weather.HeavyRain, WSF.Weather.FreezingSnow). */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather")
	FGameplayTag WeatherTag;

	/** Localized weather display name. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather")
	FText DisplayName;

	/** Target ambient wetness [0..1] suppressing fire ignition and softening low-ground mud. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TargetWetness = 0.0f;

	/** Target ambient sub-zero coldness [0..1] enabling shallow water freezing. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float TargetColdness = 0.0f;

	/** Global vision multiplier applied during daytime battles. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.05", ClampMax = "2.0"))
	float DayVisionMultiplier = 1.0f;

	/** Global vision multiplier applied during Midnight night-raid battles. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.05", ClampMax = "2.0"))
	float NightVisionMultiplier = 0.45f;

	/** Default baseline wind strength [0..1] associated with this weather state. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "WSF|Weather", meta = (ClampMin = "0.0", ClampMax = "1.0"))
	float DefaultWindStrength = 0.2f;
};

/**
 * Decoupled weather transition & night-battle 2D illumination sub-solver.
 */
class WSFENVIRONMENT_API FWSFWeatherSystem
{
public:
	/** Applies an explicit UWSFWeatherProfile DataAsset onto EnvState while respecting FixedTimeOfDay. */
	static void ApplyWeatherProfile(
		FWSFBattleEnvironmentState& EnvState,
		const UWSFWeatherProfile& Profile);

	/**
	 * Applies a weather GameplayTag transition onto EnvState.
	 * Maps canonical WSFTags::Weather::* tags first, with clean hierarchical/keyword fallbacks
	 * for custom downstream weather tags.
	 */
	static void ApplyWeatherTagTransition(
		FWSFBattleEnvironmentState& EnvState,
		const FGameplayTag& NewWeatherTag);

	/**
	 * Builds a normalized [0..1] per-cell light-intensity grid in O(Cells + Torches) time.
	 * Reusable by both Midnight gameplay targeting ("light = vision") and WSFBattleView / WSFSandbox F5 night visualization.
	 */
	static void BuildIlluminationGrid(
		const FWSFBattleField25D& Field,
		TConstArrayView<FWSFCellElementState> ElementCells,
		const FWSFBattleEnvironmentState& EnvState,
		TConstArrayView<FVector2f> DynamicTorchPositions,
		float BrazierRadiusCells,
		float DynamicTorchRadiusCm,
		TArray<float>& OutCellLightValues);

	/**
	 * Point query checking whether WorldPos2D is illuminated (returns true immediately in non-night battles;
	 * in night battles scans cells within LightSourceRadiusCells for static LightSource or luminous active ElementCells).
	 */
	static bool IsWorldPosIlluminated(
		const FWSFBattleField25D& Field,
		TConstArrayView<FWSFCellElementState> ElementCells,
		FVector2f WorldPos2D,
		bool bIsNightBattle,
		float LightSourceRadiusCells = 6.0f);

	/** 逐格检查视线段，浓烟阻断远程索敌。火焰本身仍发光，只对命中率产生干扰。 */
	static bool IsSightBlockedBySmoke(
		const FWSFBattleField25D& Field,
		TConstArrayView<FWSFCellElementState> ElementCells,
		FVector2f Start,
		FVector2f End);
};

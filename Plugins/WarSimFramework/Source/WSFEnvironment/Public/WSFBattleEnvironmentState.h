// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFChecksum.h"
#include "GameplayTagContainer.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFBattleEnvironmentState.generated.h"

/**
 * Global battlefield environment snapshot (Weather + Wind Vector + Fixed Time-of-Day).
 * Relocated from WSFCore into WSFEnvironment so WSFCore stays 100% pure and domain-agnostic.
 * Weather & wind can be mutated mid-battle by advisor stratagems or weather shifts,
 * while FixedTimeOfDay remains locked to the battle's entry phase (e.g., Midnight night raid).
 */
USTRUCT(BlueprintType)
struct WSFENVIRONMENT_API FWSFBattleEnvironmentState
{
	GENERATED_BODY()

	/** Fixed time-of-day locked at battle initiation (e.g., Day vs Midnight night battle). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	EWSFTimeOfDay FixedTimeOfDay = EWSFTimeOfDay::Day;

	/** Active weather tag (e.g., WSF.Weather.Clear, WSF.Weather.HeavyRain, WSF.Weather.FreezingSnow). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	FGameplayTag WeatherTag;

	/** Normalized 2D wind direction on the XY battlefield plane (no BlueprintReadWrite per UE 5.9 FVector2f UHT rule). */
	UPROPERTY(EditAnywhere, SaveGame, Category = "WSF|Environment")
	FVector2f WindDirection = FVector2f(1.0f, 0.0f);

	/** Wind strength [0.0 = Calm .. 1.0 = Gale], scaling downwind fire spread and arc projectile range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float WindStrength = 0.0f;

	/** Base vision radius multiplier (e.g., 1.0 in Day/Clear, 0.45 in Midnight or HeavyFog). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float GlobalVisionMultiplier = 1.0f;

	/** Ambient wetness [0..1] driven by rain, suppressing fire ignition and softening low-ground mud. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float AmbientWetness = 0.0f;

	/** Ambient sub-zero coldness [0..1] enabling shallow water freezing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, SaveGame, Category = "WSF|Environment")
	float AmbientColdness = 0.0f;

	FVector2f GetWindVector() const { return WindDirection.GetSafeNormal() * WindStrength; }
	bool IsNightBattle() const { return FixedTimeOfDay == EWSFTimeOfDay::Midnight; }

	void AppendChecksum(FWSFChecksum& Checksum) const
	{
		Checksum.AddUInt8(static_cast<uint8>(FixedTimeOfDay));
		Checksum.AddTag(WeatherTag);
		Checksum.AddVector2f(WindDirection);
		Checksum.AddFloat(WindStrength);
		Checksum.AddFloat(GlobalVisionMultiplier);
		Checksum.AddFloat(AmbientWetness);
		Checksum.AddFloat(AmbientColdness);
	}
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "GameplayTagContainer.h"
#include "Time/WSFFixedTickClock.h"
#include "WSFEnvironmentTypes.generated.h"

/**
 * Compact per-cell physical/elemental surface state on the 2.5D battlefield grid.
 * Driven by a 5Hz cellular automata pass decoupled from 30Hz unit kinematics.
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFCellElementState
{
	GENERATED_BODY()

	/** Palette index into the active battle's element table (0 = None/Neutral). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 ElementIndex = 0;

	/** Normalized intensity [0..255] affecting DoT, morale penalty, or conduction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 Intensity = 0;

	/** Remaining fuel/duration ticks (at 5Hz env step, 255 ticks ~= 51 seconds). */
	UPROPERTY(EditAnywhere, Category = "WSF|Environment")
	uint16 RemainingTicks = 0;

	/** Anti-infinite-loop reaction cooldown ticks before accepting a new elemental reaction. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 ReactionCooldownTicks = 0;

	/**
	 * Historical-romance restraint flag: once vegetation/oil burns out, cell becomes scorched earth
	 * and cannot re-ignite endlessly during the rest of the 90s battle.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 bScorchedInert : 1;

	/** True when water surface is frozen solid (passable by cavalry, breakable by fire/boulder). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 bFrozenSurface : 1;

	/** True when dense smoke/steam/fog obscures direct line-of-sight across this cell. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 bObscuredBySmoke : 1;

	/** True when the active surface element emits illumination during night battles (e.g. fire, unlike mud/smoke). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	uint8 bEmitsLight : 1;

	FWSFCellElementState()
		: bScorchedInert(0)
		, bFrozenSurface(0)
		, bObscuredBySmoke(0)
		, bEmitsLight(0)
	{
	}

	bool HasActiveElement() const { return ElementIndex != 0 && RemainingTicks > 0; }
	void ClearActiveElement()
	{
		ElementIndex = 0;
		Intensity = 0;
		RemainingTicks = 0;
		bEmitsLight = 0;
	}
};

/**
 * Global battlefield environment snapshot (Weather + Wind Vector + Fixed Time-of-Day).
 * Weather & wind can be mutated mid-battle by advisor stratagems or weather shifts,
 * while TimeOfDay remains locked to the battle's entry phase (e.g., Midnight night raid).
 */
USTRUCT(BlueprintType)
struct WSFCORE_API FWSFBattleEnvironmentState
{
	GENERATED_BODY()

	/** Fixed time-of-day locked at battle initiation (e.g., Day vs Midnight night battle). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	EWSFTimeOfDay FixedTimeOfDay = EWSFTimeOfDay::Day;

	/** Active weather tag (e.g., Weather.Clear, Weather.HeavyRain, Weather.Fog, Weather.FreezingSnow). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	FGameplayTag WeatherTag;

	/** Normalized 2D wind direction on the XY battlefield plane. */
	UPROPERTY(EditAnywhere, Category = "WSF|Environment")
	FVector2f WindDirection = FVector2f(1.0f, 0.0f);

	/** Wind strength [0.0 = Calm .. 1.0 = Gale], scaling downwind fire spread and arc projectile range. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	float WindStrength = 0.0f;

	/** Base vision radius multiplier (e.g., 1.0 in Day/Clear, 0.45 in Midnight or HeavyFog). */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	float GlobalVisionMultiplier = 1.0f;

	/** Ambient wetness [0..1] driven by rain, suppressing fire ignition and softening low-ground mud. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	float AmbientWetness = 0.0f;

	/** Ambient sub-zero coldness [0..1] enabling shallow water freezing. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "WSF|Environment")
	float AmbientColdness = 0.0f;

	FVector2f GetWindVector() const { return WindDirection.GetSafeNormal() * WindStrength; }
	bool IsNightBattle() const { return FixedTimeOfDay == EWSFTimeOfDay::Midnight; }
};

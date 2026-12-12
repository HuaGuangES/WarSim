// Copyright WarSim Team. All Rights Reserved.

#include "Weather/WSFWeatherSystem.h"

#include "HAL/UnrealMemory.h"
#include "Tags/WSFGameplayTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWeatherSystem)

namespace WSFWeatherInternal
{
	static bool TagContainsKeyword(const FGameplayTag& Tag, const TCHAR* Keyword)
	{
		if (!Tag.IsValid() || Keyword == nullptr)
		{
			return false;
		}
		return Tag.GetTagName().ToString().Contains(Keyword, ESearchCase::IgnoreCase);
	}

	FORCEINLINE float GetStaticCellEmitterPeak(
		const FWSFBattleCell& Cell,
		int32 CellIdx,
		TConstArrayView<FWSFCellElementState> ElementCells)
	{
		if (Cell.HasObstacleFlag(EWSFCellObstacleFlags::LightSource))
		{
			return 1.0f;
		}
		if (CellIdx >= 0 && CellIdx < ElementCells.Num())
		{
			const FWSFCellElementState& Elem = ElementCells[CellIdx];
			if (Elem.HasActiveElement() && Elem.bEmitsLight != 0)
			{
				const float NormIntensity = static_cast<float>(Elem.Intensity) / 255.0f;
				return FMath::Clamp(0.65f + 0.35f * NormIntensity, 0.65f, 1.0f);
			}
		}
		return 0.0f;
	}

	static void SplatRadialLightDisc(
		const FWSFBattleField25D& Field,
		FVector2f LightWorldPos,
		float WorldRadiusCm,
		float PeakIntensity,
		float* RESTRICT OutLightData)
	{
		if (PeakIntensity <= KINDA_SMALL_NUMBER)
		{
			return;
		}

		const FIntPoint CenterCell = Field.WorldToCell(LightWorldPos);
		if (WorldRadiusCm <= KINDA_SMALL_NUMBER)
		{
			if (Field.IsValidCell(CenterCell))
			{
				const int32 CenterIdx = Field.GetCellIndex(CenterCell);
				OutLightData[CenterIdx] = FMath::Max(OutLightData[CenterIdx], PeakIntensity);
			}
			return;
		}

		const float WorldRadiusSq = WorldRadiusCm * WorldRadiusCm;
		const float InvWorldRadiusSq = 1.0f / WorldRadiusSq;
		const int32 CellRadius = FMath::CeilToInt(WorldRadiusCm / Field.CellSize);

		const int32 MinX = FMath::Clamp(CenterCell.X - CellRadius, 0, Field.GridWidth - 1);
		const int32 MaxX = FMath::Clamp(CenterCell.X + CellRadius, 0, Field.GridWidth - 1);
		const int32 MinY = FMath::Clamp(CenterCell.Y - CellRadius, 0, Field.GridHeight - 1);
		const int32 MaxY = FMath::Clamp(CenterCell.Y + CellRadius, 0, Field.GridHeight - 1);

		for (int32 Y = MinY; Y <= MaxY; ++Y)
		{
			const int32 RowOffset = Y * Field.GridWidth;
			for (int32 X = MinX; X <= MaxX; ++X)
			{
				const int32 CellIdx = RowOffset + X;
				if (OutLightData[CellIdx] >= PeakIntensity)
				{
					continue;
				}

				const float DistSq = FVector2f::DistSquared(LightWorldPos, Field.CellToWorldCenter(X, Y));
				if (DistSq > WorldRadiusSq)
				{
					continue;
				}

				// Smooth radial quadratic falloff with a 0.10 rim floor inside WorldRadiusSq so illuminated perimeter cells remain > 0
				const float Falloff = FMath::Max(0.10f, 1.0f - (DistSq * InvWorldRadiusSq) * 0.90f);
				const float Contribution = PeakIntensity * Falloff;
				if (Contribution > OutLightData[CellIdx])
				{
					OutLightData[CellIdx] = Contribution;
				}
			}
		}
	}
}

void FWSFWeatherSystem::ApplyWeatherProfile(
	FWSFBattleEnvironmentState& EnvState,
	const UWSFWeatherProfile& Profile)
{
	if (Profile.WeatherTag.IsValid())
	{
		EnvState.WeatherTag = Profile.WeatherTag;
	}

	EnvState.AmbientWetness = FMath::Clamp(Profile.TargetWetness, 0.0f, 1.0f);
	EnvState.AmbientColdness = FMath::Clamp(Profile.TargetColdness, 0.0f, 1.0f);
	EnvState.GlobalVisionMultiplier = FMath::Clamp(
		EnvState.IsNightBattle() ? Profile.NightVisionMultiplier : Profile.DayVisionMultiplier,
		0.05f,
		2.0f);

	if (EnvState.WindDirection.IsNearlyZero())
	{
		EnvState.WindDirection = FVector2f(1.0f, 0.0f);
	}
	EnvState.WindStrength = FMath::Clamp(Profile.DefaultWindStrength, 0.0f, 1.0f);
}

void FWSFWeatherSystem::ApplyWeatherTagTransition(
	FWSFBattleEnvironmentState& EnvState,
	const FGameplayTag& NewWeatherTag)
{
	EnvState.WeatherTag = NewWeatherTag;
	const float BaseTimeVision = EnvState.IsNightBattle() ? 0.45f : 1.0f;

	if (!NewWeatherTag.IsValid())
	{
		return;
	}

	// 1. Canonical WSFGameplayTags::Weather_* hierarchical match
	if (NewWeatherTag.MatchesTag(WSFGameplayTags::Weather_Clear))
	{
		EnvState.AmbientWetness = 0.0f;
		EnvState.AmbientColdness = 0.0f;
		EnvState.GlobalVisionMultiplier = BaseTimeVision;
		return;
	}

	if (NewWeatherTag.MatchesTag(WSFGameplayTags::Weather_EastGale))
	{
		EnvState.AmbientWetness = FMath::Min(EnvState.AmbientWetness, 0.15f);
		EnvState.AmbientColdness = 0.0f;
		if (EnvState.WindDirection.IsNearlyZero())
		{
			EnvState.WindDirection = FVector2f(1.0f, 0.0f);
		}
		EnvState.WindStrength = FMath::Max(EnvState.WindStrength, 0.85f);
		EnvState.GlobalVisionMultiplier = BaseTimeVision;
		return;
	}

	if (NewWeatherTag.MatchesTag(WSFGameplayTags::Weather_HeavyRain))
	{
		EnvState.AmbientWetness = FMath::Max(EnvState.AmbientWetness, 0.85f);
		EnvState.AmbientColdness = FMath::Min(EnvState.AmbientColdness, 0.25f);
		EnvState.GlobalVisionMultiplier = EnvState.IsNightBattle()
			? FMath::Min(EnvState.GlobalVisionMultiplier, 0.40f)
			: FMath::Min(BaseTimeVision, 0.85f);
		return;
	}

	if (NewWeatherTag.MatchesTag(WSFGameplayTags::Weather_FreezingSnow))
	{
		EnvState.AmbientColdness = FMath::Max(EnvState.AmbientColdness, 0.85f);
		EnvState.AmbientWetness = FMath::Min(EnvState.AmbientWetness, 0.25f);
		EnvState.GlobalVisionMultiplier = EnvState.IsNightBattle()
			? FMath::Min(EnvState.GlobalVisionMultiplier, 0.40f)
			: FMath::Min(BaseTimeVision, 0.80f);
		return;
	}

	if (NewWeatherTag.MatchesTag(WSFGameplayTags::Weather_DenseFog))
	{
		EnvState.GlobalVisionMultiplier = FMath::Min(
			EnvState.GlobalVisionMultiplier,
			EnvState.IsNightBattle() ? 0.35f : 0.50f);
		return;
	}

	// 2. Fallback keyword mapping for custom downstream project weather tags
	if (WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Rain"))
		|| WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Storm")))
	{
		EnvState.AmbientWetness = FMath::Max(EnvState.AmbientWetness, 0.85f);
	}
	else if (WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Snow"))
		|| WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Freez"))
		|| WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Cold")))
	{
		EnvState.AmbientColdness = FMath::Max(EnvState.AmbientColdness, 0.85f);
	}
	else if (WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Fog"))
		|| WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Mist")))
	{
		EnvState.GlobalVisionMultiplier = FMath::Min(EnvState.GlobalVisionMultiplier, 0.50f);
	}
	else if (WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Gale"))
		|| WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Wind")))
	{
		if (EnvState.WindDirection.IsNearlyZero())
		{
			EnvState.WindDirection = FVector2f(1.0f, 0.0f);
		}
		EnvState.WindStrength = FMath::Max(EnvState.WindStrength, 0.85f);
	}
	else if (WSFWeatherInternal::TagContainsKeyword(NewWeatherTag, TEXT("Clear")))
	{
		EnvState.AmbientWetness = 0.0f;
		EnvState.AmbientColdness = 0.0f;
		EnvState.GlobalVisionMultiplier = BaseTimeVision;
	}
}

void FWSFWeatherSystem::BuildIlluminationGrid(
	const FWSFBattleField25D& Field,
	TConstArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<FVector2f> DynamicTorchPositions,
	float BrazierRadiusCells,
	float DynamicTorchRadiusCm,
	TArray<float>& OutCellLightValues)
{
	if (!Field.IsValidGrid())
	{
		OutCellLightValues.Reset();
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	if (OutCellLightValues.Num() != NumCells)
	{
		OutCellLightValues.SetNumUninitialized(NumCells, EAllowShrinking::No);
	}

	float* RESTRICT LightData = OutCellLightValues.GetData();

	// Daytime / non-night battles enjoy full sky illumination [1.0] across the entire battlefield
	if (!EnvState.IsNightBattle())
	{
		for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
		{
			LightData[CellIdx] = 1.0f;
		}
		return;
	}

	// Midnight night battle: base darkness is 0.0, lit by static braziers, burning surface elements, and mobile torches
	FMemory::Memzero(LightData, sizeof(float) * static_cast<SIZE_T>(NumCells));

	const float StaticLightRadiusCm = FMath::Max(0.0f, BrazierRadiusCells) * Field.CellSize;
	const FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();
	const int32 Width = Field.GridWidth;
	const int32 Height = Field.GridHeight;

	// 1. O(Cells) scan for static brazier & active burning surface emitters (skipping interior full-intensity fire cells whose discs are strictly dominated by perimeter emitters)
	for (int32 Y = 0; Y < Height; ++Y)
	{
		const int32 RowOffset = Y * Width;
		for (int32 X = 0; X < Width; ++X)
		{
			const int32 CellIdx = RowOffset + X;
			const float Peak = WSFWeatherInternal::GetStaticCellEmitterPeak(CellData[CellIdx], CellIdx, ElementCells);
			if (Peak <= KINDA_SMALL_NUMBER)
			{
				continue;
			}

			if (Peak > LightData[CellIdx])
			{
				LightData[CellIdx] = Peak;
			}

			const bool bInteriorFullEmitter = (X > 0 && X + 1 < Width && Y > 0 && Y + 1 < Height)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellData[CellIdx - 1], CellIdx - 1, ElementCells) >= Peak)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellData[CellIdx + 1], CellIdx + 1, ElementCells) >= Peak)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellData[CellIdx - Width], CellIdx - Width, ElementCells) >= Peak)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellData[CellIdx + Width], CellIdx + Width, ElementCells) >= Peak);

			if (!bInteriorFullEmitter && StaticLightRadiusCm > KINDA_SMALL_NUMBER)
			{
				WSFWeatherInternal::SplatRadialLightDisc(
					Field,
					Field.CellToWorldCenter(X, Y),
					StaticLightRadiusCm,
					Peak,
					LightData);
			}
		}
	}

	// 2. O(Torches) splat for mobile torch-bearing units
	if (DynamicTorchRadiusCm > KINDA_SMALL_NUMBER)
	{
		for (const FVector2f& TorchPos : DynamicTorchPositions)
		{
			WSFWeatherInternal::SplatRadialLightDisc(
				Field,
				TorchPos,
				DynamicTorchRadiusCm,
				1.0f,
				LightData);
		}
	}
}

bool FWSFWeatherSystem::IsWorldPosIlluminated(
	const FWSFBattleField25D& Field,
	TConstArrayView<FWSFCellElementState> ElementCells,
	FVector2f WorldPos2D,
	bool bIsNightBattle,
	float LightSourceRadiusCells)
{
	if (!bIsNightBattle)
	{
		return true;
	}

	if (!Field.IsValidGrid() || LightSourceRadiusCells < 0.0f)
	{
		return false;
	}

	const float WorldRadius = LightSourceRadiusCells * Field.CellSize;
	const float WorldRadiusSq = WorldRadius * WorldRadius;

	const FIntPoint CenterCell = Field.WorldToCell(WorldPos2D);
	const int32 CellRadius = FMath::CeilToInt(LightSourceRadiusCells);

	const int32 MinX = FMath::Clamp(CenterCell.X - CellRadius, 0, Field.GridWidth - 1);
	const int32 MaxX = FMath::Clamp(CenterCell.X + CellRadius, 0, Field.GridWidth - 1);
	const int32 MinY = FMath::Clamp(CenterCell.Y - CellRadius, 0, Field.GridHeight - 1);
	const int32 MaxY = FMath::Clamp(CenterCell.Y + CellRadius, 0, Field.GridHeight - 1);

	for (int32 Y = MinY; Y <= MaxY; ++Y)
	{
		const int32 RowOffset = Y * Field.GridWidth;
		for (int32 X = MinX; X <= MaxX; ++X)
		{
			const int32 CellIdx = RowOffset + X;
			const FWSFBattleCell& Cell = Field.Cells[CellIdx];
			const bool bElemLuminous = (CellIdx < ElementCells.Num())
				&& ElementCells[CellIdx].HasActiveElement()
				&& (ElementCells[CellIdx].bEmitsLight != 0);

			if (!Cell.HasObstacleFlag(EWSFCellObstacleFlags::LightSource) && !bElemLuminous)
			{
				continue;
			}

			if ((X == CenterCell.X && Y == CenterCell.Y)
				|| FVector2f::DistSquared(WorldPos2D, Field.CellToWorldCenter(X, Y)) <= WorldRadiusSq)
			{
				return true;
			}
		}
	}

	return false;
}

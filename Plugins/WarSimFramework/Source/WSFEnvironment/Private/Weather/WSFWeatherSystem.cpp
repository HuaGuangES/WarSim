// Copyright WarSim Team. All Rights Reserved.

#include "Weather/WSFWeatherSystem.h"
#include "Weather/WSFSmokeVisibility.h"
#include "Determinism/WSFFloatDeterminism.h"

#include "Elements/WSFElementReactionMatrix.h"
#include "HAL/UnrealMemory.h"
#include "Tags/WSFEnvironmentTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWeatherSystem)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFWeatherInternal
{
	/** 原生后代继承所属天气。宿主自定义标签只识别完整旧别名，例如 Sandstorm 不能因为含 Storm 而触发降雨。 */
	static FGameplayTag ResolveWeatherSemantic(const FGameplayTag& Tag)
	{
		using namespace WSFTags::Weather;
		if (Tag.MatchesTag(Clear))        { return Clear; }
		if (Tag.MatchesTag(EastGale))     { return EastGale; }
		if (Tag.MatchesTag(HeavyRain))    { return HeavyRain; }
		if (Tag.MatchesTag(FreezingSnow)) { return FreezingSnow; }
		if (Tag.MatchesTag(DenseFog))     { return DenseFog; }

		const FName Leaf = Tag.GetTagLeafName();
		if (Leaf == TEXT("FreezingSnow") || Leaf == TEXT("Snow") || Leaf == TEXT("Cold")
			|| Leaf == TEXT("Freeze") || Leaf == TEXT("Freezing") || Leaf == TEXT("Freez"))
		{
			return FreezingSnow;
		}
		if (Leaf == TEXT("HeavyRain") || Leaf == TEXT("Rain") || Leaf == TEXT("Storm"))
		{
			return HeavyRain;
		}
		if (Leaf == TEXT("DenseFog") || Leaf == TEXT("Fog") || Leaf == TEXT("Mist"))
		{
			return DenseFog;
		}
		if (Leaf == TEXT("EastGale") || Leaf == TEXT("Gale") || Leaf == TEXT("Wind"))
		{
			return EastGale;
		}
		if (Leaf == TEXT("Clear"))
		{
			return Clear;
		}
		return FGameplayTag();
	}

	FORCEINLINE float GetStaticCellEmitterPeak(
		int32 CellIdx,
		TConstArrayView<FWSFCellElementState> ElementCells)
	{
		if (CellIdx >= 0 && CellIdx < ElementCells.Num())
		{
			const FWSFCellElementState& Elem = ElementCells[CellIdx];
			if (Elem.bStaticLightSource != 0)
			{
				return 1.0f;
			}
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

		// 正交格的 X 距离只与列有关。分段缓存平方项，任意光源半径均只使用固定大小的栈空间。
		// 坐标仍由格心函数逐列计算，不递推坐标，避免亚格火把在边界累积舍入误差。
		constexpr int32 Block = 32;
		float HorizontalSq[Block];
		for (int32 Base = MinX; Base <= MaxX; Base += Block)
		{
			const int32 Count = FMath::Min(Block, MaxX - Base + 1);
			for (int32 I = 0; I < Count; ++I)
			{
				const float DX = Field.CellToWorldCenter(Base + I, MinY).X - LightWorldPos.X;
				HorizontalSq[I] = DX * DX;
			}
			for (int32 Y = MinY; Y <= MaxY; ++Y)
			{
				const float DY = Field.CellToWorldCenter(Base, Y).Y - LightWorldPos.Y;
				const float VerticalSq = DY * DY;
				if (VerticalSq > WorldRadiusSq) { continue; }

				// 圆与一行的交集是连续区间。用和原逐格算法相同的平方和裁两端，圆周仍包含在内。
				int32 First = 0, Last = Count - 1;
				while (First <= Last && HorizontalSq[First] + VerticalSq > WorldRadiusSq) { ++First; }
				while (First <= Last && HorizontalSq[Last] + VerticalSq > WorldRadiusSq) { --Last; }
				float* Row = OutLightData + Y * Field.GridWidth + Base;
				for (int32 I = First; I <= Last; ++I)
				{
					const float DistSq = HorizontalSq[I] + VerticalSq;
					const float Falloff = FMath::Max(0.10f, 1.0f - (DistSq * InvWorldRadiusSq) * 0.90f);
					Row[I] = FMath::Max(Row[I], PeakIntensity * Falloff);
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

	// 只在计算天气效果时归类，宿主仍可通过原标签读取自定义表现。
	const FGameplayTag Semantic = WSFWeatherInternal::ResolveWeatherSemantic(NewWeatherTag);
	if (Semantic == WSFTags::Weather::Clear)
	{
		EnvState.AmbientWetness = 0.0f;
		EnvState.AmbientColdness = 0.0f;
		EnvState.GlobalVisionMultiplier = BaseTimeVision;
		return;
	}

	if (Semantic == WSFTags::Weather::EastGale)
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

	if (Semantic == WSFTags::Weather::HeavyRain)
	{
		EnvState.AmbientWetness = FMath::Max(EnvState.AmbientWetness, 0.85f);
		EnvState.AmbientColdness = FMath::Min(EnvState.AmbientColdness, 0.25f);
		EnvState.GlobalVisionMultiplier = EnvState.IsNightBattle()
			? FMath::Min(EnvState.GlobalVisionMultiplier, 0.40f)
			: FMath::Min(BaseTimeVision, 0.85f);
		return;
	}

	if (Semantic == WSFTags::Weather::FreezingSnow)
	{
		EnvState.AmbientColdness = FMath::Max(EnvState.AmbientColdness, 0.85f);
		EnvState.AmbientWetness = FMath::Min(EnvState.AmbientWetness, 0.25f);
		EnvState.GlobalVisionMultiplier = EnvState.IsNightBattle()
			? FMath::Min(EnvState.GlobalVisionMultiplier, 0.40f)
			: FMath::Min(BaseTimeVision, 0.80f);
		return;
	}

	if (Semantic == WSFTags::Weather::DenseFog)
	{
		EnvState.GlobalVisionMultiplier = FMath::Min(
			EnvState.GlobalVisionMultiplier,
			EnvState.IsNightBattle() ? 0.35f : 0.50f);
	}
}

namespace WSFWeatherInternal
{
	/** 优先恢复所有旧区域再画整批新火把。相邻和重叠火把共用原来的最大亮度规则。 */
	static void AddTorches(const FWSFBattleField25D& Field, TConstArrayView<FVector2f> Positions,
		float Radius, float* RESTRICT Light, TArray<FIntRect>* Bounds)
	{
		if (Positions.IsEmpty() || !(Radius > KINDA_SMALL_NUMBER)) { return; }
		const int32 Cells = FMath::CeilToInt(Radius / Field.CellSize);
		for (const FVector2f& Position : Positions)
		{
			SplatRadialLightDisc(Field, Position, Radius, 1.0f, Light);
			const FIntPoint Cell = Field.WorldToCell(Position);
			// 超大格内火把可能离格心超过半径，所在格始终可见。
			if (Field.IsValidCell(Cell)) { Light[Field.GetCellIndex(Cell)] = 1.0f; }
			if (Bounds)
			{
				Bounds->Emplace(FMath::Clamp(Cell.X - Cells, 0, Field.GridWidth - 1),
					FMath::Clamp(Cell.Y - Cells, 0, Field.GridHeight - 1),
					FMath::Clamp(Cell.X + Cells, 0, Field.GridWidth - 1) + 1,
					FMath::Clamp(Cell.Y + Cells, 0, Field.GridHeight - 1) + 1);
			}
		}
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

	// 非夜战时所有格均有满强度天光。
	if (!EnvState.IsNightBattle())
	{
		for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
		{
			LightData[CellIdx] = 1.0f;
		}
		return;
	}

	// 夜战从全暗开始，逐格叠加固定光源、燃烧地表与移动火把的最大亮度。
	FMemory::Memzero(LightData, sizeof(float) * static_cast<SIZE_T>(NumCells));

	const float StaticLightRadiusCm = FMath::Max(0.0f, BrazierRadiusCells) * Field.CellSize;
	const int32 Width = Field.GridWidth;
	const int32 Height = Field.GridHeight;

	for (int32 Y = 0; Y < Height; ++Y)
	{
		const int32 RowOffset = Y * Width;
		for (int32 X = 0; X < Width; ++X)
		{
			const int32 CellIdx = RowOffset + X;
			const float Peak = WSFWeatherInternal::GetStaticCellEmitterPeak(CellIdx, ElementCells);
			if (Peak <= KINDA_SMALL_NUMBER)
			{
				continue;
			}

			if (Peak > LightData[CellIdx])
			{
				LightData[CellIdx] = Peak;
			}

			const bool bInteriorFullEmitter = (X > 0 && X + 1 < Width && Y > 0 && Y + 1 < Height)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellIdx - 1, ElementCells) >= Peak)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellIdx + 1, ElementCells) >= Peak)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellIdx - Width, ElementCells) >= Peak)
				&& (WSFWeatherInternal::GetStaticCellEmitterPeak(CellIdx + Width, ElementCells) >= Peak);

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

	WSFWeatherInternal::AddTorches(Field, DynamicTorchPositions, DynamicTorchRadiusCm, LightData, nullptr);
}

void FWSFWeatherSystem::ResetIllumination()
{
	StaticLight.Empty();
	LastTorchBounds.Empty();
	LightSize = FIntPoint::ZeroValue;
	bWasNight = false;
}

void FWSFWeatherSystem::UpdateIlluminationGrid(const FWSFBattleField25D& Field,
	TConstArrayView<FWSFCellElementState> ElementCells, const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<FVector2f> Torches, float BrazierRadiusCells, float TorchRadiusCm,
	bool bStaticChanged, bool bTorchesChanged, TArray<float>& Light)
{
	if (!Field.IsValidGrid())
	{
		if (!Light.IsEmpty()) { ++IlluminationRevision; }
		Light.Reset();
		ResetIllumination();
		return;
	}
	const bool bNight = EnvState.IsNightBattle();
	const FIntPoint Size(Field.GridWidth, Field.GridHeight);
	bStaticChanged |= bWasNight != bNight || LightSize != Size || LightOrigin != Field.Origin2D
		|| LightCellSize != Field.CellSize || Light.Num() != Field.GetNumCells()
		|| (bNight && (StaticLight.Num() != Field.GetNumCells() || CachedBrazierRadius != BrazierRadiusCells));
	bTorchesChanged |= CachedTorchRadius != TorchRadiusCm;
	if (!bStaticChanged && (!bNight || !bTorchesChanged)) { return; }
	++IlluminationRevision;
	LightSize = Size;
	LightOrigin = Field.Origin2D;
	LightCellSize = Field.CellSize;
	CachedBrazierRadius = BrazierRadiusCells;
	CachedTorchRadius = TorchRadiusCm;
	bWasNight = bNight;
	if (!bNight)
	{
		StaticLight.Empty();
		LastTorchBounds.Reset();
		BuildIlluminationGrid(Field, ElementCells, EnvState, {}, BrazierRadiusCells, 0.f, Light);
		return;
	}
	if (bStaticChanged)
	{
		BuildIlluminationGrid(Field, ElementCells, EnvState, {}, BrazierRadiusCells, 0.f, StaticLight);
		Light = StaticLight;
	}
	else
	{
		for (const FIntRect& Rect : LastTorchBounds)
		{
			for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
			{
				const int32 Index = Field.GetCellIndex(Rect.Min.X, Y);
				FMemory::Memcpy(Light.GetData() + Index, StaticLight.GetData() + Index, SIZE_T(Rect.Width()) * sizeof(float));
			}
		}
	}
	LastTorchBounds.Reset(Torches.Num());
	WSFWeatherInternal::AddTorches(Field, Torches, TorchRadiusCm, Light.GetData(), &LastTorchBounds);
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
			const bool bLuminous = (CellIdx < ElementCells.Num()) && ElementCells[CellIdx].IsLuminous();

			if (!bLuminous)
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

bool FWSFWeatherSystem::IsSightBlockedBySmoke(
	const FWSFBattleField25D& Field,
	TConstArrayView<FWSFCellElementState> ElementCells,
	FVector2f Start,
	FVector2f End)
{
	FIntPoint Cell = Field.WorldToCell(Start);
	const FIntPoint Target = Field.WorldToCell(End);
	if (!Field.IsValidCell(Cell) || !Field.IsValidCell(Target) || ElementCells.Num() < Field.GetNumCells())
	{
		return false;
	}

	auto BlocksSight = [&](int32 X, int32 Y)
	{
		return WSFSmokeVisibility::BlocksSight(ElementCells[Field.GetCellIndex(X, Y)]);
	};

	// 用两轴距下一条格线的距离交叉相乘比较进入时刻，避免零方向除法。
	// 只在尚未抵达目标的轴上前进，起终点和单格宽的烟带均参与判定。
	const int32 StepX = Target.X > Cell.X ? 1 : -1;
	const int32 StepY = Target.Y > Cell.Y ? 1 : -1;
	const double DX = FMath::Abs(static_cast<double>(End.X) - Start.X);
	const double DY = FMath::Abs(static_cast<double>(End.Y) - Start.Y);
	for (;;)
	{
		if (BlocksSight(Cell.X, Cell.Y))
		{
			return true;
		}
		if (Cell == Target)
		{
			return false;
		}
		if (Cell.X == Target.X)
		{
			Cell.Y += StepY;
			continue;
		}
		if (Cell.Y == Target.Y)
		{
			Cell.X += StepX;
			continue;
		}

		const double EdgeX = Field.Origin2D.X + static_cast<double>(Cell.X + (StepX > 0)) * Field.CellSize;
		const double EdgeY = Field.Origin2D.Y + static_cast<double>(Cell.Y + (StepY > 0)) * Field.CellSize;
		const double CrossX = FMath::Abs(EdgeX - Start.X) * DY;
		const double CrossY = FMath::Abs(EdgeY - Start.Y) * DX;
		// 射线恰穿格角时，两侧同时有烟才算封住对角缝隙。
		if (CrossX == CrossY && BlocksSight(Cell.X + StepX, Cell.Y) && BlocksSight(Cell.X, Cell.Y + StepY))
		{
			return true;
		}
		if (CrossX <= CrossY)
		{
			Cell.X += StepX;
		}
		if (CrossY <= CrossX)
		{
			Cell.Y += StepY;
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

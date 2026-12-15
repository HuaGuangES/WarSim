// Copyright WarSim Team. All Rights Reserved.

#include "Elements/WSFElementReactionMatrix.h"
#include "Determinism/WSFFloatDeterminism.h"

#include "HAL/UnrealMemory.h"
#include "Misc/ScopeExit.h"
#include "Tags/WSFEnvironmentTags.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFElementReactionMatrix)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


namespace WSFElementsInternal
{
	static bool TagContainsKeyword(const FGameplayTag& Tag, const TCHAR* Keyword)
	{
		if (!Tag.IsValid() || Keyword == nullptr)
		{
			return false;
		}
		return Tag.GetTagName().ToString().Contains(Keyword, ESearchCase::IgnoreCase);
	}
}

const FWSFElementReactionRule* UWSFElementReactionMatrix::FindMatchingRule(
	const FGameplayTag& IncomingTag,
	const FGameplayTag& TargetTag) const
{
	if (!IncomingTag.IsValid() || !TargetTag.IsValid())
	{
		return nullptr;
	}

	for (const FWSFElementReactionRule& Rule : ReactionRules)
	{
		if (Rule.IncomingElementTag == IncomingTag && Rule.TargetSurfaceOrTerrainTag == TargetTag)
		{
			return &Rule;
		}
	}

	for (const FWSFElementReactionRule& Rule : ReactionRules)
	{
		if (Rule.IncomingElementTag.IsValid()
			&& Rule.TargetSurfaceOrTerrainTag.IsValid()
			&& IncomingTag.MatchesTag(Rule.IncomingElementTag)
			&& TargetTag.MatchesTag(Rule.TargetSurfaceOrTerrainTag))
		{
			return &Rule;
		}
	}

	return nullptr;
}

void FWSFElementalSurfaceSolver::ReserveBuffers(int32 NumCells)
{
	if (NumCells > 0)
	{
		ScratchNextElementBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
}

uint8 FWSFElementalSurfaceSolver::ResolveElementTagToIndex(const FGameplayTag& ElementTag)
{
	if (!ElementTag.IsValid())
	{
		return static_cast<uint8>(EWSFBuiltinElementType::None);
	}

	// 1. Canonical WSFTags::Element::* hierarchical checks
	if (ElementTag.MatchesTag(WSFTags::Element::Fire))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::Fire);
	}
	if (ElementTag.MatchesTag(WSFTags::Element::FlammableOil))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::FlammableOil);
	}
	if (ElementTag.MatchesTag(WSFTags::Element::DenseSmoke))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
	}
	if (ElementTag.MatchesTag(WSFTags::Element::MudBog))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::MudBog);
	}
	if (ElementTag.MatchesTag(WSFTags::Element::FreezeIce)
		|| ElementTag.MatchesTag(WSFTags::Element::WaterFlood)
		|| ElementTag.MatchesTag(WSFTags::Element::BoulderShock))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::None);
	}

	// 2. Fallback keyword matching for custom downstream sub-tags
	if (WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Fire"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Flame"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Burn")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::Fire);
	}

	if (WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Oil"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Pitch"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Fuel")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::FlammableOil);
	}

	if (WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Smoke"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Steam"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Mist"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Fog")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
	}

	if (WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Mud"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Bog"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Mire"))
		|| WSFElementsInternal::TagContainsKeyword(ElementTag, TEXT("Swamp")))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::MudBog);
	}

	return static_cast<uint8>(EWSFBuiltinElementType::None);
}

FGameplayTag FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType Element)
{
	switch (Element)
	{
	case EWSFBuiltinElementType::Fire:
		return WSFTags::Element::Fire;
	case EWSFBuiltinElementType::FlammableOil:
		return WSFTags::Element::FlammableOil;
	case EWSFBuiltinElementType::DenseSmoke:
		return WSFTags::Element::DenseSmoke;
	case EWSFBuiltinElementType::MudBog:
		return WSFTags::Element::MudBog;
	default:
		return FGameplayTag();
	}
}

bool FWSFElementalSurfaceSolver::ApplySurfaceElementCircle(
	const FWSFBattleField25D& Field,
	TConstArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	FVector2f Center2D,
	float Radius,
	EWSFBuiltinElementType Element,
	int32 DurationTicks,
	const UWSFElementReactionMatrix* ReactionMatrix,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette)
{
	if (!Field.IsValidGrid() || ElementCells.Num() < Field.GetNumCells() || Radius <= 0.0f)
	{
		return false;
	}

	const FIntPoint MinCell = Field.WorldToCell(Center2D - FVector2f(Radius, Radius));
	const FIntPoint MaxCell = Field.WorldToCell(Center2D + FVector2f(Radius, Radius));

	if (MaxCell.X < 0 || MaxCell.Y < 0 || MinCell.X >= Field.GridWidth || MinCell.Y >= Field.GridHeight)
	{
		return false;
	}

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const float RadiusSq = Radius * Radius;
	const uint16 Ticks = static_cast<uint16>(FMath::Clamp(DurationTicks > 0 ? DurationTicks : 50, 1, 65535));
	const FGameplayTag IncomingTag = ResolveBuiltinElementToTag(Element);

	bool bModified = false;

	for (int32 CellY = ClampedMinY; CellY <= ClampedMaxY; ++CellY)
	{
		for (int32 CellX = ClampedMinX; CellX <= ClampedMaxX; ++CellX)
		{
			if (FVector2f::DistSquared(Field.CellToWorldCenter(CellX, CellY), Center2D) > RadiusSq)
			{
				continue;
			}

			const int32 CellIdx = Field.GetCellIndex(CellX, CellY);
			const FWSFBattleCell& Cell = Field.Cells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];
			const float CellWaterDepth = (CellIdx < WaterDepthCells.Num()) ? WaterDepthCells[CellIdx] : 0.0f;

			if (Element == EWSFBuiltinElementType::None)
			{
				if (Elem.ElementIndex != 0 || Elem.RemainingTicks != 0 || Elem.bObscuredBySmoke != 0)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					bModified = true;
				}
				continue;
			}

			// Enforce historical-tactical scorched earth restraint against endless Fire re-ignition
			if (Element == EWSFBuiltinElementType::Fire && (Elem.bScorchedInert || Elem.HasHydraulicStructure()))
			{
				continue;
			}

			// Evaluate optional data-driven UWSFElementReactionMatrix rules first
			if (ReactionMatrix != nullptr && IncomingTag.IsValid() && Elem.ReactionCooldownTicks == 0)
			{
				const FWSFElementReactionRule* MatchedRule = nullptr;

				if (Elem.HasActiveElement())
				{
					const FGameplayTag ActiveElemTag = ResolveBuiltinElementToTag(static_cast<EWSFBuiltinElementType>(Elem.ElementIndex));
					if (ActiveElemTag.IsValid())
					{
						MatchedRule = ReactionMatrix->FindMatchingRule(IncomingTag, ActiveElemTag);
					}
				}

				if (MatchedRule == nullptr
					&& TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
					&& TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
				{
					const FGameplayTag& TerrainTag = TerrainPalette[Cell.TerrainPaletteIndex]->TerrainTag;
					if (TerrainTag.IsValid())
					{
						MatchedRule = ReactionMatrix->FindMatchingRule(IncomingTag, TerrainTag);
					}
				}

				if (MatchedRule != nullptr)
				{
					const uint8 ResultElemIdx = ResolveElementTagToIndex(MatchedRule->ResultingElementTag);
					if (ResultElemIdx == static_cast<uint8>(EWSFBuiltinElementType::Fire) && (Elem.bScorchedInert || Elem.HasHydraulicStructure()))
					{
						continue;
					}

					if (MatchedRule->bFreezesWater && CellWaterDepth > 5.0f)
					{
						Elem.bFrozenSurface = 1;
					}
					if (MatchedRule->bBreaksFrozenIce)
					{
						Elem.bFrozenSurface = 0;
					}

					if (ResultElemIdx != 0)
					{
						const int32 RuleDuration = (MatchedRule->ResultDurationTicks > 0) ? MatchedRule->ResultDurationTicks : static_cast<int32>(Ticks);
						Elem.ElementIndex = ResultElemIdx;
						Elem.Intensity = 220;
						Elem.RemainingTicks = static_cast<uint16>(FMath::Clamp(RuleDuration, 1, 65535));
						Elem.bEmitsLight = (ResultElemIdx == static_cast<uint8>(EWSFBuiltinElementType::Fire)) ? 1 : 0;
						Elem.bObscuredBySmoke = (MatchedRule->bCreatesSmokeOcclusion
							|| ResultElemIdx == static_cast<uint8>(EWSFBuiltinElementType::Fire)
							|| ResultElemIdx == static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke)) ? 1 : 0;
					}
					else
					{
						if (MatchedRule->bCreatesSmokeOcclusion)
						{
							Elem.bObscuredBySmoke = 1;
						}
						if (MatchedRule->bScorchesTerrainOnBurnout)
						{
							Elem.ClearActiveElement();
							Elem.bObscuredBySmoke = 0;
							Elem.bScorchedInert = 1;
						}
					}

					Elem.ReactionCooldownTicks = 2;
					bModified = true;
					continue;
				}
			}

			// Default physical surface transitions
			if (Element == EWSFBuiltinElementType::Fire)
			{
				if (Elem.bFrozenSurface)
				{
					Elem.bFrozenSurface = 0;
					bModified = true;
					continue;
				}
				if (CellWaterDepth > 25.0f)
				{
					Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
					Elem.Intensity = 200;
					Elem.RemainingTicks = 20;
					Elem.bEmitsLight = 0;
					Elem.bObscuredBySmoke = 1;
					bModified = true;
					continue;
				}

				const bool bIgnitingOil = (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::FlammableOil)) && (Elem.RemainingTicks > 0);
				uint16 EffectiveFireTicks = Ticks;
				if (DurationTicks <= 0
					&& TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
					&& TerrainPalette[Cell.TerrainPaletteIndex] != nullptr
					&& TerrainPalette[Cell.TerrainPaletteIndex]->DefaultFuelTicks > 0)
				{
					EffectiveFireTicks = static_cast<uint16>(FMath::Clamp(TerrainPalette[Cell.TerrainPaletteIndex]->DefaultFuelTicks, 1, 65535));
				}

				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::Fire);
				Elem.Intensity = bIgnitingOil ? 240 : 220;
				Elem.RemainingTicks = EffectiveFireTicks;
				Elem.bEmitsLight = 1;
				Elem.bObscuredBySmoke = 1;
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::FlammableOil)
			{
				if (Elem.HasHydraulicStructure())
				{
					continue;
				}
				if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire) && Elem.RemainingTicks > 0)
				{
					Elem.Intensity = 245;
					Elem.RemainingTicks = FMath::Max<uint16>(Elem.RemainingTicks, Ticks);
				}
				else
				{
					Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::FlammableOil);
					Elem.Intensity = 200;
					Elem.RemainingTicks = Ticks;
					Elem.bEmitsLight = 0;
					Elem.bObscuredBySmoke = 0;
				}
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::DenseSmoke)
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
				Elem.Intensity = 210;
				Elem.RemainingTicks = Ticks;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
				bModified = true;
			}
			else if (Element == EWSFBuiltinElementType::MudBog)
			{
				if (Elem.HasHydraulicStructure())
				{
					continue;
				}
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::MudBog);
				Elem.Intensity = 180;
				Elem.RemainingTicks = Ticks;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 0;
				bModified = true;
			}
		}
	}

	return bModified;
}

void FWSFElementalSurfaceSolver::StepElementalAutomata(
	const FWSFBattleField25D& Field,
	TConstArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
	FWSFDeterministicRng& RandomStream,
	const FWSFElementalStepParams& Params,
	bool& bOutVisualChanged,
	bool& bOutTopologyChanged)
{
	bOutVisualChanged = false;
	bOutTopologyChanged = false;

	if (!Field.IsValidGrid() || ElementCells.Num() < Field.GetNumCells())
	{
		return;
	}

	const int32 NumCells = Field.GetNumCells();
	if (ScratchNextElementBuffer.Num() != NumCells)
	{
		ScratchNextElementBuffer.SetNumZeroed(NumCells, EAllowShrinking::No);
	}
	else
	{
		FMemory::Memzero(ScratchNextElementBuffer.GetData(), sizeof(uint8) * static_cast<SIZE_T>(NumCells));
	}

	const bool bHeavyRainWetness = (EnvState.AmbientWetness >= 0.5f);
	const float WindStrength = FMath::Clamp(EnvState.WindStrength, 0.0f, 1.0f);
	const FVector2f WindDir = (WindStrength > KINDA_SMALL_NUMBER && !EnvState.WindDirection.IsNearlyZero())
		? EnvState.WindDirection.GetSafeNormal()
		: FVector2f::ZeroVector;
	const float DownwindBoost = FMath::Max(0.0f, Params.DownwindFireSpreadBoost);
	const float WetnessFireMult = FMath::Max(0.0f, 1.0f - EnvState.AmbientWetness * 0.8f);
	const uint16 SteamTicks = FMath::Max<uint16>(1, Params.QuenchSteamTicks);

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	// 1. Evaluate cell quenching, rain-induced MudBog, wind-biased Fire spread, and fuel burnout
	for (int32 CellY = 0; CellY < Field.GridHeight; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		for (int32 CellX = 0; CellX < Field.GridWidth; ++CellX)
		{
			const int32 CellIdx = RowOffset + CellX;
			const FWSFBattleCell& Cell = Field.Cells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];
			const float CellWaterDepth = (CellIdx < WaterDepthCells.Num()) ? WaterDepthCells[CellIdx] : 0.0f;

			if (Elem.ReactionCooldownTicks > 0)
			{
				--Elem.ReactionCooldownTicks;
			}

			// Floodwater > FireQuenchWaterDepth extinguishes active Fire into DenseSmoke steam
			if (CellWaterDepth > Params.FireQuenchWaterDepth
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
				Elem.Intensity = 210;
				Elem.RemainingTicks = SteamTicks;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
				bOutVisualChanged = true;
				bOutTopologyChanged = true;
				continue;
			}

			// Heavy rain / wetness softens dry low-ground soil (BaseHeight <= 80cm && no standing water) into MudBog
			if (bHeavyRainWetness
				&& Cell.BaseHeight <= 80.0f
				&& CellWaterDepth <= KINDA_SMALL_NUMBER
				&& !Elem.HasHydraulicStructure()
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::None)
				&& !Elem.bScorchedInert)
			{
				Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::MudBog);
				Elem.Intensity = 165;
				Elem.RemainingTicks = 25;
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 0;
				bOutVisualChanged = true;
				bOutTopologyChanged = true;
				continue;
			}

			if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				Elem.bEmitsLight = 1;
				Elem.bObscuredBySmoke = 1;
				if (Elem.bFrozenSurface)
				{
					Elem.bFrozenSurface = 0;
					bOutVisualChanged = true;
					bOutTopologyChanged = true;
				}

				// Wind-biased 8-neighbor fire spread into double-buffered ScratchNextElementBuffer
				for (int32 DirIdx = 0; DirIdx < 8; ++DirIdx)
				{
					const int32 NX = CellX + NeighborDX[DirIdx];
					const int32 NY = CellY + NeighborDY[DirIdx];
					if (!Field.IsValidCell(NX, NY))
					{
						continue;
					}

					const int32 NeighborIdx = NY * Field.GridWidth + NX;
					const FWSFBattleCell& Neighbor = Field.Cells[NeighborIdx];
					const FWSFCellElementState& NeighborElem = ElementCells[NeighborIdx];
					const float NeighborWaterDepth = (NeighborIdx < WaterDepthCells.Num()) ? WaterDepthCells[NeighborIdx] : 0.0f;
					if (NeighborElem.HasHydraulicStructure()
						|| NeighborElem.bScorchedInert
						|| NeighborElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
					{
						continue;
					}

					// Liquid water blocks fire propagation
					if (NeighborWaterDepth > KINDA_SMALL_NUMBER && !NeighborElem.bFrozenSurface)
					{
						continue;
					}

					const bool bHasOil = (NeighborElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::FlammableOil))
						&& (NeighborElem.RemainingTicks > 0);

					bool bFlammableTerrain = false;
					if (NeighborWaterDepth <= KINDA_SMALL_NUMBER
						&& TerrainPalette.IsValidIndex(Neighbor.TerrainPaletteIndex)
						&& TerrainPalette[Neighbor.TerrainPaletteIndex] != nullptr)
					{
						bFlammableTerrain = TerrainPalette[Neighbor.TerrainPaletteIndex]->bFlammable;
					}

					if (!bHasOil && !bFlammableTerrain)
					{
						continue;
					}

					FVector2f StepDir(static_cast<float>(NeighborDX[DirIdx]), static_cast<float>(NeighborDY[DirIdx]));
					StepDir.Normalize();

					float WindSpreadMult = 1.0f;
					if (WindStrength > KINDA_SMALL_NUMBER)
					{
						const float Alignment = FVector2f::DotProduct(StepDir, WindDir);
						if (Alignment >= 0.0f)
						{
							WindSpreadMult = 1.0f + Alignment * WindStrength * DownwindBoost;
						}
						else
						{
							WindSpreadMult = FMath::Max(0.05f, 1.0f + Alignment * WindStrength * 0.92f);
						}
					}

					const float BaseIgniteChance = bHasOil ? 0.58f : 0.17f;
					const float DiagonalMult = (NeighborDX[DirIdx] != 0 && NeighborDY[DirIdx] != 0) ? 0.7071f : 1.0f;
					const float IgniteProb = BaseIgniteChance * DiagonalMult * WindSpreadMult * WetnessFireMult;

					if (IgniteProb > 0.0f && RandomStream.NextFloat01() < IgniteProb)
					{
						const uint8 IgniteType = bHasOil ? 2 : 1;
						ScratchNextElementBuffer[NeighborIdx] = FMath::Max(ScratchNextElementBuffer[NeighborIdx], IgniteType);
					}
				}

				// Fuel decay (3x faster under heavy rain/wetness) -> burnout transitions permanently to bScorchedInert = 1
				const uint16 FuelDecay = bHeavyRainWetness ? 3 : 1;
				if (Elem.RemainingTicks <= FuelDecay)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					Elem.bScorchedInert = 1;
					bOutVisualChanged = true;
					bOutTopologyChanged = true;
				}
				else
				{
					Elem.RemainingTicks = static_cast<uint16>(Elem.RemainingTicks - FuelDecay);
				}
			}
			else if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke))
			{
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 1;
				if (Elem.RemainingTicks <= 1)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					bOutVisualChanged = true;
				}
				else
				{
					--Elem.RemainingTicks;
				}
			}
			else if (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog))
			{
				Elem.bEmitsLight = 0;
				Elem.bObscuredBySmoke = 0;
				if (!bHeavyRainWetness)
				{
					if (Elem.RemainingTicks <= 1)
					{
						Elem.ClearActiveElement();
						bOutVisualChanged = true;
						bOutTopologyChanged = true;
					}
					else
					{
						--Elem.RemainingTicks;
					}
				}
			}
			else if (Elem.ElementIndex != static_cast<uint8>(EWSFBuiltinElementType::None))
			{
				if (Elem.RemainingTicks <= 1)
				{
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
					bOutVisualChanged = true;
				}
				else
				{
					--Elem.RemainingTicks;
				}
			}
		}
	}

	// 2. Commit queued fire ignitions simultaneously
	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		const uint8 QueuedIgnition = ScratchNextElementBuffer[CellIdx];
		if (QueuedIgnition == 0)
		{
			continue;
		}

		const FWSFBattleCell& Cell = Field.Cells[CellIdx];
		int32 FuelTicks = (QueuedIgnition == 2) ? 65 : 75;
		if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
		{
			const UWSFTerrainProfile* Profile = TerrainPalette[Cell.TerrainPaletteIndex];
			if (Profile->bFlammable || Profile->DefaultFuelTicks > 0)
			{
				FuelTicks = (QueuedIgnition == 2)
					? FMath::Max(65, Profile->DefaultFuelTicks)
					: FMath::Max(15, Profile->DefaultFuelTicks);
			}
		}

		FWSFCellElementState& TargetElem = ElementCells[CellIdx];
		TargetElem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::Fire);
		TargetElem.Intensity = (QueuedIgnition == 2) ? 240 : 195;
		TargetElem.RemainingTicks = static_cast<uint16>(FMath::Clamp(FuelTicks, 1, 65535));
		TargetElem.bEmitsLight = 1;
		TargetElem.bObscuredBySmoke = 1;
		TargetElem.bFrozenSurface = 0;

		bOutVisualChanged = true;
		bOutTopologyChanged = true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

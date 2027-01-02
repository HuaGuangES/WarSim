// Copyright WarSim Team. All Rights Reserved.

#include "Elements/WSFElementReactionMatrix.h"
#include "Terrain/WSFSurfaceBlend.h"
#include "Hydrology/WSFHydrologySolver.h"
#include "Determinism/WSFFloatDeterminism.h"

#include "Tags/WSFEnvironmentTags.h"
#include "WSFEnvironmentRows.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFElementReactionMatrix)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFElementsInternal
{
	/** 即时施加、矩阵点火和漫灌共用蒸汽状态，避免首刻短暂照亮水面或遗留焦土标记。 */
	static void QuenchFire(FWSFCellElementState& Elem, const FWSFElementalStepParams& Params)
	{
		Elem.bSuppressScorch = 0;
		Elem.ElementIndex = static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
		Elem.Intensity = 210;
		Elem.RemainingTicks = FMath::Max<uint16>(1, Params.QuenchSteamTicks);
		Elem.bEmitsLight = 0;
		Elem.bObscuredBySmoke = 1;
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

const FWSFElementReactionRule* UWSFElementReactionMatrix::FindCellRule(
	FGameplayTag SourceTag, FGameplayTag BuiltinTag, const FWSFCellElementState& Elem,
	const UWSFTerrainProfile* Terrain) const
{
	const FGameplayTag ActiveTag = Elem.HasActiveElement()
		? FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(static_cast<EWSFBuiltinElementType>(Elem.ElementIndex))
		: FGameplayTag();

	auto MatchSurface = [&](FGameplayTag Tag) -> const FWSFElementReactionRule*
	{
		if (const FWSFElementReactionRule* Rule = FindMatchingRule(Tag, ActiveTag))
		{
			return Rule;
		}
		return Terrain ? FindMatchingRule(Tag, Terrain->TerrainTag) : nullptr;
	};

	// 编号只表示默认物理行为。宿主的精确规则和父级规则均未命中时才使用内置规则。
	if (SourceTag.IsValid() && SourceTag != BuiltinTag)
	{
		if (const FWSFElementReactionRule* Rule = MatchSurface(SourceTag))
		{
			return Rule;
		}
	}
	return BuiltinTag.IsValid() ? MatchSurface(BuiltinTag) : nullptr;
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

	// 原生标签的后代继承父级物理行为。冻结、漫灌和落石不占地表元素槽，即使其叶名恰好是旧别名。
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

	// 旧表只按完整叶名兼容。不得从宿主的命名空间或局部拼写推断行为，例如 Soil 本身不是 Oil。
	const FName Leaf = ElementTag.GetTagLeafName();
	if (Leaf == TEXT("Fire") || Leaf == TEXT("Flame") || Leaf == TEXT("Burn"))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::Fire);
	}

	if (Leaf == TEXT("FlammableOil") || Leaf == TEXT("Oil") || Leaf == TEXT("Pitch") || Leaf == TEXT("Fuel"))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::FlammableOil);
	}

	if (Leaf == TEXT("DenseSmoke") || Leaf == TEXT("Smoke") || Leaf == TEXT("Steam")
		|| Leaf == TEXT("Mist") || Leaf == TEXT("Fog"))
	{
		return static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
	}

	if (Leaf == TEXT("MudBog") || Leaf == TEXT("Mud") || Leaf == TEXT("Bog")
		|| Leaf == TEXT("Mire") || Leaf == TEXT("Swamp"))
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

bool FWSFElementalSurfaceSolver::ApplyReaction(
	FWSFCellElementState& Elem, int32 CellIndex, float Depth, const FWSFElementalStepParams& Params,
	const FWSFElementReactionRule& Rule, int32 FallbackTicks, TArray<FWSFElementReactionEvent>* OutEvents)
{
	const uint8 Result = ResolveElementTagToIndex(Rule.ResultingElementTag);
	const bool bFire = Result == static_cast<uint8>(EWSFBuiltinElementType::Fire);
	if (Elem.ReactionCooldownTicks != 0 || (bFire && (Elem.bScorchedInert || Elem.HasHydraulicStructure())))
	{
		return false;
	}

	if (Rule.bFreezesWater && FWSFHydrologyStepConfig::CanFreezeDepth(Depth, Params.MaxFreezableDepth))
	{
		Elem.bFrozenSurface = 1;
	}
	if (Rule.bBreaksFrozenIce)
	{
		Elem.bFrozenSurface = 0;
	}

	if (bFire && Depth > Params.FireQuenchWaterDepth)
	{
		WSFElementsInternal::QuenchFire(Elem, Params);
	}
	else if (Result != 0)
	{
		const int32 Duration = Rule.ResultDurationTicks > 0 ? Rule.ResultDurationTicks : FallbackTicks;
		Elem.ElementIndex = Result;
		Elem.Intensity = 220;
		Elem.RemainingTicks = static_cast<uint16>(FMath::Clamp(Duration, 1, 65535));
		Elem.bEmitsLight = bFire;
		Elem.bSuppressScorch = bFire && !Rule.bScorchesTerrainOnBurnout;
		Elem.bObscuredBySmoke = bFire
			|| Result == static_cast<uint8>(EWSFBuiltinElementType::DenseSmoke);
	}
	// 显式烟幕不借用燃料、泥沼或蒸汽的寿命。覆盖层到期后仅保留元素本身的表现。
	if (Rule.bCreatesSmokeOcclusion)
	{
		Elem.ApplySmokeOverlay(Rule.ResultDurationTicks, FallbackTicks);
	}

	// 冷却只限制重复反应。事件记录命中时的数值，避免上层持有配置或格子引用。
	Elem.ReactionCooldownTicks = 2;
	if (OutEvents && (Rule.InstantDamage > 0.0f || Rule.MoraleShock > 0.0f))
	{
		OutEvents->Add(FWSFElementReactionEvent{ CellIndex, FMath::Max(0.0f, Rule.InstantDamage), FMath::Max(0.0f, Rule.MoraleShock) });
	}
	return true;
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
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
	const FWSFElementalStepParams& Params,
	TArray<FWSFElementReactionEvent>* OutEvents,
	FGameplayTag SourceTag,
	TConstArrayView<FWSFCellGroundCover> GroundCover)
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
				if (Elem.ElementIndex != 0 || Elem.RemainingTicks != 0 || Elem.IsSmokeObscured())
				{
					Elem.ClearActiveElement();
					Elem.SmokeOverlayTicks = 0;
					Elem.bObscuredBySmoke = 0;
					bModified = true;
				}
				continue;
			}

			// 焦土不可重复引燃，水工结构也不承载火源。
			if (Element == EWSFBuiltinElementType::Fire && (Elem.bScorchedInert || Elem.HasHydraulicStructure()))
			{
				continue;
			}

			// 先匹配现有元素，再回退到地形。冷却中的命中由统一入口拦截，不能绕回默认点火。
			if (ReactionMatrix != nullptr && IncomingTag.IsValid())
			{
				const UWSFTerrainProfile* Terrain = TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex)
					? TerrainPalette[Cell.TerrainPaletteIndex].Get() : nullptr;
				const FWSFElementReactionRule* MatchedRule = ReactionMatrix->FindCellRule(SourceTag, IncomingTag, Elem, Terrain);
				if (MatchedRule != nullptr)
				{
					bModified |= ApplyReaction(Elem, CellIdx, CellWaterDepth, Params,
						*MatchedRule, Ticks, OutEvents);
					continue;
				}
			}

			// 未命中矩阵时使用内置物理反应。
			if (Element == EWSFBuiltinElementType::Fire)
			{
				if (Elem.bFrozenSurface)
				{
					Elem.bFrozenSurface = 0;
					bModified = true;
					continue;
				}
				if (CellWaterDepth > Params.FireQuenchWaterDepth)
				{
					WSFElementsInternal::QuenchFire(Elem, Params);
					bModified = true;
					continue;
				}

				const bool bIgnitingOil = (Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::FlammableOil)) && (Elem.RemainingTicks > 0);
				uint16 EffectiveFireTicks = Ticks;
				if (DurationTicks <= 0)
				{
					const int32 Fuel = WSFSurfaceBlend::At(Field, CellIdx, TerrainPalette).FuelTicks;
					if (Fuel > 0) { EffectiveFireTicks = uint16(FMath::Min(Fuel, 65535)); }
				}
				// 反应表已经在上面截获显式规则，技能明确给定时长时也无需叠加区域燃料。
				if (DurationTicks <= 0 && GroundCover.IsValidIndex(CellIdx))
				{
					EffectiveFireTicks = uint16(FMath::Min(65535, int32(EffectiveFireTicks) + GroundCover[CellIdx].FuelTicks));
				}

				Elem.bSuppressScorch = 0;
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
					Elem.bSuppressScorch = 0;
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
				Elem.bSuppressScorch = 0;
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
				Elem.bSuppressScorch = 0;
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
	bool& bOutTopologyChanged,
	TConstArrayView<FWSFCellGroundCover> GroundCover)
{
	StepActiveRows(FWSFEnvironmentRows(Field), Field, WaterDepthCells, ElementCells, EnvState, TerrainPalette,
		RandomStream, Params, bOutVisualChanged, bOutTopologyChanged, GroundCover);
}

void FWSFElementalSurfaceSolver::StepActiveRows(
	const FWSFEnvironmentRows& Rows,
	const FWSFBattleField25D& Field,
	TConstArrayView<float> WaterDepthCells,
	TArrayView<FWSFCellElementState> ElementCells,
	const FWSFBattleEnvironmentState& EnvState,
	TConstArrayView<TObjectPtr<UWSFTerrainProfile>> TerrainPalette,
	FWSFDeterministicRng& RandomStream,
	const FWSFElementalStepParams& Params,
	bool& bOutVisualChanged,
	bool& bOutTopologyChanged,
	TConstArrayView<FWSFCellGroundCover> GroundCover,
	TConstArrayView<float> SoilMm, TConstArrayView<float> RetainedMm, float SoilCapacityMm)
{
	bOutVisualChanged = false;
	bOutTopologyChanged = false;

	if (Rows.IsEmpty() || !Field.IsValidGrid() || ElementCells.Num() < Field.GetNumCells())
	{
		return;
	}

	// 本刻只提交步初火源的一圈邻格。每次先清空同一范围，换图或收缩后再扩展都不会重放旧请求。
	ScratchNextElementBuffer.SetNumUninitialized(Field.GetNumCells(), EAllowShrinking::No);
	Rows.Clear(ScratchNextElementBuffer);

	const bool bHeavyRainWetness = (EnvState.AmbientWetness >= 0.5f);
	const bool bWaterCycle = !SoilMm.IsEmpty();
	// 雨停后湿土仍难以引燃。截留达到一毫米按表面湿透处理，未启用水循环时沿用旧公式。
	auto LocalWetness = [&](int32 I)
	{
		const float Soil = SoilCapacityMm > 0.f ? SoilMm[I] / SoilCapacityMm : 0.f;
		return FMath::Min(1.f, FMath::Max(Soil, RetainedMm[I]));
	};
	const float WindStrength = FMath::Clamp(EnvState.WindStrength, 0.0f, 1.0f);
	const FVector2f WindDir = (WindStrength > KINDA_SMALL_NUMBER && !EnvState.WindDirection.IsNearlyZero())
		? EnvState.WindDirection.GetSafeNormal()
		: FVector2f::ZeroVector;
	const float DownwindBoost = FMath::Max(0.0f, Params.DownwindFireSpreadBoost);
	const float WetnessFireMult = FMath::Max(0.0f, 1.0f - EnvState.AmbientWetness * 0.8f);

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	// 第一阶段只读步初状态。即将被水淹灭的火源不传播，最后一刻的火油仍可被邻格点燃。
	// 只保存点火请求，无需复制整张元素图，也不允许新火源在本步继续传播。
	for (int32 CellY = Rows.First; CellY < Rows.End; ++CellY)
	{
		const FIntPoint Span = Rows.Range(CellY);
		for (int32 CellX = Span.X; CellX < Span.Y; ++CellX)
		{
			const int32 Source = CellY * Field.GridWidth + CellX;
			if (ElementCells[Source].ElementIndex != static_cast<uint8>(EWSFBuiltinElementType::Fire)
				|| (Source < WaterDepthCells.Num() && WaterDepthCells[Source] > Params.FireQuenchWaterDepth))
			{
				continue;
			}

			for (int32 DirIdx = 0; DirIdx < 8; ++DirIdx)
			{
				const int32 NX = CellX + NeighborDX[DirIdx];
				const int32 NY = CellY + NeighborDY[DirIdx];
				if (!Field.IsValidCell(NX, NY))
				{
					continue;
				}

				const int32 NeighborIdx = NY * Field.GridWidth + NX;
				const FWSFCellElementState& NeighborElem = ElementCells[NeighborIdx];
				const float NeighborWaterDepth = (NeighborIdx < WaterDepthCells.Num()) ? WaterDepthCells[NeighborIdx] : 0.0f;
				if (NeighborElem.HasHydraulicStructure()
					|| NeighborElem.bScorchedInert
					|| NeighborElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
				{
					continue;
				}

				// 液态水阻断传播，冰面上的火油仍可点燃。
				if (NeighborWaterDepth > KINDA_SMALL_NUMBER && !NeighborElem.bFrozenSurface)
				{
					continue;
				}

				const bool bHasOil = (NeighborElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::FlammableOil))
					&& (NeighborElem.RemainingTicks > 0);

				bool bFlammableTerrain = false;
				if (NeighborWaterDepth <= KINDA_SMALL_NUMBER)
				{
					bFlammableTerrain = WSFSurfaceBlend::At(Field, NeighborIdx, TerrainPalette).bFlammable;
				}
				// 有燃料的地表覆盖物可独立传火。冰面上的地面覆盖物仍受原来的积水判定约束。
				if (!bFlammableTerrain && NeighborWaterDepth <= KINDA_SMALL_NUMBER
					&& GroundCover.IsValidIndex(NeighborIdx) && GroundCover[NeighborIdx].FuelTicks > 0)
				{
					bFlammableTerrain = true;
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
				float IgniteProb = BaseIgniteChance * DiagonalMult * WindSpreadMult * WetnessFireMult;
				if (bWaterCycle) { IgniteProb *= 1.f - LocalWetness(NeighborIdx); }

				if (IgniteProb > 0.0f && RandomStream.NextFloat01() < IgniteProb)
				{
					const uint8 IgniteType = bHasOil ? 2 : 1;
					ScratchNextElementBuffer[NeighborIdx] = FMath::Max(ScratchNextElementBuffer[NeighborIdx], IgniteType);
				}
			}
		}
	}

	// 第二阶段仅更新本格。独立烟幕不占用燃料计时器，也不参与地表危险代价。
	for (int32 CellY = Rows.First; CellY < Rows.End; ++CellY)
	{
		const int32 RowOffset = CellY * Field.GridWidth;
		const FIntPoint Span = Rows.Range(CellY);
		for (int32 CellX = Span.X; CellX < Span.Y; ++CellX)
		{
			const int32 CellIdx = RowOffset + CellX;
			const FWSFBattleCell& Cell = Field.Cells[CellIdx];
			FWSFCellElementState& Elem = ElementCells[CellIdx];
			const float CellWaterDepth = (CellIdx < WaterDepthCells.Num()) ? WaterDepthCells[CellIdx] : 0.0f;

			if (Elem.SmokeOverlayTicks > 0 && --Elem.SmokeOverlayTicks == 0)
			{
				bOutVisualChanged = true;
			}

			if (Elem.ReactionCooldownTicks > 0)
			{
				--Elem.ReactionCooldownTicks;
			}

			// 积水严格超过灭火线才转化为蒸汽。
			if (CellWaterDepth > Params.FireQuenchWaterDepth
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire))
			{
				WSFElementsInternal::QuenchFire(Elem, Params);
				bOutVisualChanged = true;
				bOutTopologyChanged = true;
				continue;
			}

			// 暴雨使无积水的低地软化，保留水工结构和焦土。
			if (!bWaterCycle && bHeavyRainWetness
				&& Cell.BaseHeight <= 80.0f
				&& CellWaterDepth <= KINDA_SMALL_NUMBER
				&& !Elem.HasHydraulicStructure()
				&& Elem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::None)
				&& !Elem.bScorchedInert)
			{
				Elem.bSuppressScorch = 0;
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

				// 暴雨下每刻消耗三份燃料。清除元素前读取本次点火保留的焦土策略。
				const uint16 FuelDecay = (bHeavyRainWetness || (bWaterCycle && LocalWetness(CellIdx) >= 0.75f)) ? 3 : 1;
				if (Elem.RemainingTicks <= FuelDecay)
				{
					if (!Elem.bScorchedInert && !Elem.bSuppressScorch)
					{
						Elem.bScorchedInert = 1;
						++ScorchRevision;
					}
					Elem.ClearActiveElement();
					Elem.bObscuredBySmoke = 0;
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
					bOutTopologyChanged = true;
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
				if (bWaterCycle || !bHeavyRainWetness)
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
					bOutTopologyChanged = true;
				}
				else
				{
					--Elem.RemainingTicks;
				}
			}
		}
	}

	// 第三阶段统一提交点火请求，火油与地表分别计算燃料。
	for (int32 CellY = Rows.First; CellY < Rows.End; ++CellY)
	{
		const FIntPoint Span = Rows.Range(CellY);
		const int32 RowOffset = CellY * Field.GridWidth;
		for (int32 CellIdx = RowOffset + Span.X; CellIdx < RowOffset + Span.Y; ++CellIdx)
		{
			const uint8 QueuedIgnition = ScratchNextElementBuffer[CellIdx];
			if (QueuedIgnition == 0)
			{
				continue;
			}

			const auto Surface = WSFSurfaceBlend::At(Field, CellIdx, TerrainPalette);
			int32 FuelTicks = (QueuedIgnition == 2) ? 65 : 75;
			if (Surface.bFlammable || Surface.FuelTicks > 0)
			{
				FuelTicks = FMath::Max(QueuedIgnition == 2 ? 65 : 15, Surface.FuelTicks);
			}

			if (GroundCover.IsValidIndex(CellIdx))
			{
				FuelTicks = FMath::Min(65535, FuelTicks) + GroundCover[CellIdx].FuelTicks;
			}
			FWSFCellElementState& TargetElem = ElementCells[CellIdx];
			TargetElem.bSuppressScorch = 0;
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
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

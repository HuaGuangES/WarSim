// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFSurfaceBlend.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFSurfaceBlend
{
	// 权重经过合并且总量为 255。阈值对每种移动能力、拦截和引燃独立求和，绝不取某个标签的布尔平均。
	static constexpr int32 Majority = 128;

	float Traversal(const FWSFSurfaceRecipe& Recipe, TConstArrayView<float> Costs)
	{
		if (Recipe.Count > UE_ARRAY_COUNT(Recipe.Slots)) { return 0.f; }
		double Sum = 0;
		int32 Allowed = 0;
		for (int32 I = 0; I < Recipe.Count; ++I)
		{
			const int32 Slot = Recipe.Slots[I];
			const float Cost = Costs.IsValidIndex(Slot) ? Costs[Slot] : 1.f;
			if (Cost > 0.f)
			{
				Sum += double(Cost) * Recipe.Weights[I];
				Allowed += Recipe.Weights[I];
			}
		}
		return Allowed >= Majority ? float(Sum / Allowed) : 0.f;
	}

	float Climb(const FWSFSurfaceRecipe& Recipe, TConstArrayView<float> Scales)
	{
		if (Recipe.Count > UE_ARRAY_COUNT(Recipe.Slots)) { return 0.f; }
		double Sum = 0;
		for (int32 I = 0; I < Recipe.Count; ++I)
		{
			const int32 Slot = Recipe.Slots[I];
			const float Scale = Scales.IsValidIndex(Slot) ? FMath::Max(0.f, Scales[Slot]) : 1.f;
			Sum += double(Scale) * Recipe.Weights[I];
		}
		return float(Sum / 255.);
	}

	void ExtendNavigation(const FWSFBattleField25D& Field, TArray<float>& Costs, TArray<float>& Scales)
	{
		if (Field.SurfaceRecipes.IsEmpty()) { return; }
		auto Extend = [&](TArray<float>& Values, auto Evaluate)
		{
			if (Values.IsEmpty()) { return; }
			const int32 Source = FMath::Min(256, Values.Num());
			Values.SetNumUninitialized(256 + Field.SurfaceRecipes.Num(), EAllowShrinking::No);
			for (int32 I = Source; I < 256; ++I) { Values[I] = 1.f; }
			const TConstArrayView<float> Base(Values.GetData(), 256);
			for (int32 I = 0; I < Field.SurfaceRecipes.Num(); ++I)
			{
				Values[256 + I] = Evaluate(Field.SurfaceRecipes[I], Base);
			}
		};
		Extend(Costs, Traversal);
		Extend(Scales, Climb);
	}

	FWSFSurfaceProperties Resolve(const FWSFSurfaceRecipe& Recipe, TConstArrayView<TObjectPtr<UWSFTerrainProfile>> Palette)
	{
		FWSFSurfaceProperties Out;
		if (!Recipe.Count || Recipe.Count > UE_ARRAY_COUNT(Recipe.Slots)) { return Out; }
		double Defense = 0, Evasion = 0, Charge = 0;
		int64 Fuel = 0;
		int32 Flammable = 0, Blocking = 0;
		for (int32 I = 0; I < Recipe.Count; ++I)
		{
			const int32 Slot = Recipe.Slots[I], W = Recipe.Weights[I];
			const auto* P = Palette.IsValidIndex(Slot) ? Palette[Slot].Get() : nullptr;
			Defense += double(P ? P->MeleeDefenseMultiplier : 1.f) * W;
			Evasion += double(P ? P->RangedEvasionBonus : 0.f) * W;
			Charge += double(P ? P->CavalryChargeMomentumMultiplier : 1.f) * W;
			if (!P) { continue; }
			Fuel += int64(FMath::Max(0, P->DefaultFuelTicks)) * W;
			if (P->bFlammable) { Flammable += W; }
			if (P->bBlocksDirectProjectiles) { Blocking += W; }
		}
		Out.Defense = float(Defense / 255.);
		Out.Evasion = float(Evasion / 255.);
		Out.Charge = float(Charge / 255.);
		Out.FuelTicks = int32((Fuel + 127) / 255);
		Out.bFlammable = Flammable >= Majority;
		Out.bBlocksDirectProjectiles = Blocking >= Majority;
		return Out;
	}

	FWSFSurfaceProperties At(const FWSFBattleField25D& Field, int32 CellIndex,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> Palette)
	{
		if (!Field.Cells.IsValidIndex(CellIndex)) { return {}; }
		if (const auto* Recipe = Field.SurfaceRecipe(CellIndex)) { return Resolve(*Recipe, Palette); }
		const int32 Slot = Field.Cells[CellIndex].TerrainPaletteIndex;
		return FromProfile(Palette.IsValidIndex(Slot) ? Palette[Slot].Get() : nullptr);
	}

	FWSFSurfaceProperties FromProfile(const UWSFTerrainProfile* P)
	{
		FWSFSurfaceProperties Out;
		if (P)
		{
			Out.Defense = P->MeleeDefenseMultiplier;
			Out.Evasion = P->RangedEvasionBonus;
			Out.Charge = P->CavalryChargeMomentumMultiplier;
			Out.FuelTicks = P->DefaultFuelTicks;
			Out.bFlammable = P->bFlammable;
			Out.bBlocksDirectProjectiles = P->bBlocksDirectProjectiles;
		}
		return Out;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainLayers.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFSurfaceBake
{
	/** 用有理数定位格心，避免整格同分辨率下因 UV 舍入混入相邻像素。 */
	struct FAxis
	{
		int32 First, Last;
		int64 Denominator, Fraction;

		FAxis(int32 Cell, int32 GridSize, int32 MaskSize)
		{
			Denominator = 2LL * GridSize;
			const int64 Numerator = FMath::Clamp<int64>((2LL * Cell + 1) * MaskSize - GridSize,
				0, (MaskSize - 1) * Denominator);
			First = int32(Numerator / Denominator);
			Last = FMath::Min(First + 1, MaskSize - 1);
			Fraction = Numerator % Denominator;
		}
	};

	struct FPart
	{
		int64 Amount = 0;
		int64 Remainder = 0;
		uint8 Slot = 0;
	};

	/** 同一地表可映射多个通道。先合并，再与剩余底色比较，绝不能直接选最大通道。 */
	struct FMix
	{
		FPart Parts[9] = {};
		int32 Count = 0;
		int64 Total = 0;

		void Add(uint8 Slot, int64 Amount)
		{
			if (!Amount) { return; }
			int32 I = 0;
			while (I < Count && Parts[I].Slot != Slot) { ++I; }
			if (I == Count) { Parts[Count++].Slot = Slot; }
			Parts[I].Amount += Amount;
			Total += Amount;
		}

		FWSFSurfaceRecipe Finish()
		{
			// 最大余数法保证量化后恰好 255。剩余单位优先给余数大的地表，再按原覆盖和槽位裁决。
			int32 Left = 255;
			for (int32 I = 0; I < Count; ++I)
			{
				const int64 Numerator = Parts[I].Amount * 255;
				Parts[I].Remainder = Numerator % Total;
				Parts[I].Amount = Numerator / Total;
				Left -= int32(Parts[I].Amount);
			}
			auto Before = [](const FPart& A, const FPart& B)
			{
				return A.Amount != B.Amount ? A.Amount > B.Amount : A.Slot < B.Slot;
			};
			while (Left-- > 0)
			{
				int32 Best = 0;
				for (int32 I = 1; I < Count; ++I)
				{
					if (Parts[I].Remainder > Parts[Best].Remainder
						|| (Parts[I].Remainder == Parts[Best].Remainder && Before(Parts[I], Parts[Best])))
					{
						Best = I;
					}
				}
				++Parts[Best].Amount;
				Parts[Best].Remainder = -1;
			}
			// 排序仅涉及至多九个元素，输出不依赖哈希容器的迭代顺序。
			FWSFSurfaceRecipe Recipe;
			for (int32 I = 0; I < Count; ++I)
			{
				int32 Best = I;
				for (int32 J = I + 1; J < Count; ++J) { if (Before(Parts[J], Parts[Best])) { Best = J; } }
				Swap(Parts[I], Parts[Best]);
				if (!Parts[I].Amount) { break; }
				Recipe.Slots[I] = Parts[I].Slot;
				Recipe.Weights[I] = uint8(Parts[I].Amount);
				++Recipe.Count;
			}
			return Recipe;
		}
	};

	static FWSFSurfaceRecipe Pure(uint8 Slot)
	{
		FWSFSurfaceRecipe Recipe;
		Recipe.Count = 1;
		Recipe.Slots[0] = Slot;
		Recipe.Weights[0] = 255;
		return Recipe;
	}
}

FWSFSurfaceRecipe FWSFTerrainLayers::SurfaceAt(const FWSFBattleField25D& Field, int32 CellIndex, bool bVisual) const
{
	using namespace WSFSurfaceBake;
	if (!Field.IsValidGrid() || !Field.Cells.IsValidIndex(CellIndex)) { return {}; }
	const auto& Cell = Field.Cells[CellIndex];
	if (!bVisual && Cell.SurfaceMode != 1) { return Pure(Cell.TerrainPaletteIndex); }
	if (MaskWidth <= 0 || MaskHeight <= 0 || int64(MaskWidth) * MaskHeight > 16777216) { return Pure(Cell.VisualBase()); }
	const FAxis X(CellIndex % Field.GridWidth, Field.GridWidth, MaskWidth);
	const FAxis Y(CellIndex / Field.GridWidth, Field.GridHeight, MaskHeight);
	FMix Mix;
	auto Sample = [&](const TArray<FColor>& Pixels, int32 First)
	{
		if (Pixels.Num() != MaskWidth * MaskHeight) { return; }
		auto Add = [&](int32 Col, int32 Row, int64 Factor)
		{
			if (!Factor) { return; }
			const FColor Pixel = Pixels[Row * MaskWidth + Col];
			Mix.Add(Slot(First), Factor * Pixel.R);
			Mix.Add(Slot(First + 1), Factor * Pixel.G);
			Mix.Add(Slot(First + 2), Factor * Pixel.B);
			Mix.Add(Slot(First + 3), Factor * Pixel.A);
		};
		Add(X.First, Y.First, (X.Denominator - X.Fraction) * (Y.Denominator - Y.Fraction));
		Add(X.Last, Y.First, X.Fraction * (Y.Denominator - Y.Fraction));
		Add(X.First, Y.Last, (X.Denominator - X.Fraction) * Y.Fraction);
		Add(X.Last, Y.Last, X.Fraction * Y.Fraction);
	};
	Sample(Weights0, 0);
	Sample(Weights1, 4);
	const int64 Full = X.Denominator * Y.Denominator * 255;
	if (Mix.Total < Full) { Mix.Add(Cell.VisualBase(), Full - Mix.Total); }
	return Mix.Finish();
}

void FWSFTerrainLayers::BakeSurface(FWSFBattleField25D& Field, int32 CellIndex, bool bClearOverrides) const
{
	if (!Field.IsValidGrid() || !Field.Cells.IsValidIndex(CellIndex)) { return; }
	auto& Cell = Field.Cells[CellIndex];
	if (Cell.SurfaceMode == 2 && !bClearOverrides) { return; }
	Cell.BaseSurfaceIndex = Cell.VisualBase();
	Cell.SurfaceMode = 1;
	Cell.TerrainPaletteIndex = SurfaceAt(Field, CellIndex).Slots[0];
}

void FWSFTerrainLayers::BakeSurfaces(FWSFBattleField25D& Field, FIntRect DirtyCells,
	bool bClearOverrides, bool bActiveOnly) const
{
	if (!Field.IsValidGrid()) { return; }
	DirtyCells.Clip(FIntRect(0, 0, Field.GridWidth, Field.GridHeight));
	for (int32 Y = DirtyCells.Min.Y; Y < DirtyCells.Max.Y; ++Y)
	{
		for (int32 X = DirtyCells.Min.X; X < DirtyCells.Max.X; ++X)
		{
			const int32 Index = Field.GetCellIndex(X, Y);
			if (!bActiveOnly || Field.Cells[Index].SurfaceMode == 1) { BakeSurface(Field, Index, bClearOverrides); }
		}
	}
}

bool FWSFTerrainLayers::CompileSurfaces(FWSFBattleField25D& Field, FString& Error) const
{
	if (!Field.IsValidGrid()) { Error = TEXT("编译地表属性前需要有效场地"); return false; }
	// 编译顺序是场地行序。相同权重配方只存一次；没有过渡格的场地沿用原来的纯地表查表路径。
	TMap<FWSFSurfaceRecipe, uint16> Lookup;
	TArray<uint16> Keys;
	TArray<FWSFSurfaceRecipe> Recipes;
	for (int32 I = 0; I < Field.Cells.Num(); ++I)
	{
		const auto& Cell = Field.Cells[I];
		if (Cell.SurfaceMode != 1) { continue; }
		const auto Recipe = SurfaceAt(Field, I);
		if (!Recipe.Count || Recipe.Slots[0] != Cell.TerrainPaletteIndex)
		{
			Error = FString::Printf(TEXT("第 %d 格主地表与图层不一致，请重新烘焙地表属性"), I);
			return false;
		}
		if (Recipe.Count == 1) { continue; }
		if (Keys.IsEmpty())
		{
			Keys.SetNumUninitialized(Field.Cells.Num());
			for (int32 J = 0; J < Field.Cells.Num(); ++J) { Keys[J] = Field.Cells[J].TerrainPaletteIndex; }
		}
		if (const uint16* Known = Lookup.Find(Recipe)) { Keys[I] = *Known; continue; }
		if (Recipes.Num() >= 65536 - 256)
		{
			Error = TEXT("混合地表配方超过 65280 种，请减少权重噪声或简化图层。场地没有被截断。");
			return false;
		}
		Keys[I] = uint16(256 + Recipes.Add(Recipe));
		Lookup.Add(Recipe, Keys[I]);
	}
	Field.SurfaceKeys = MoveTemp(Keys);
	Field.SurfaceRecipes = MoveTemp(Recipes);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainBrush.h"

#include "Battle/WSFScenarioAssets.h"
#include "Terrain/WSFTerrainMaskRows.h"
#include "Terrain/WSFTerrainStrokeChange.h"
#include "Terrain/WSFVegetation.h"

namespace WSFTerrainBrush
{
	bool PaintVegetation(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		FIntRect& OutDirty, WSFTerrainEditor::FStrokeChange* Change)
	{
		const auto& Field = Asset.Field;
		auto& Data = Asset.Vegetation;
		auto* Layer = Data.FindLayer(Settings.VegetationId);
		if (Layer && Layer->Density.Num() != Field.Cells.Num()) { return false; }
		// 擦除和平滑都不应产生空层。首次有效的添加笔画才会分配整层密度。
		if (!Layer && (Settings.bErase || Settings.bSmooth || !Data.CanAddLayer(Field.GridWidth, Field.GridHeight)))
		{
			return false;
		}

		const double CX = (double(Center.X) - Field.Origin2D.X) / Field.CellSize - .5;
		const double CY = (double(Center.Y) - Field.Origin2D.Y) / Field.CellSize - .5;
		const double Radius = double(Settings.Radius) / Field.CellSize;
		const double Band = Radius * Settings.Falloff;
		const int32 Maximum = FMath::RoundToInt(Settings.VegetationDensity * 255.f);
		const FIntRect Bounds(
			int32(FMath::Clamp(CX - Radius, 0., double(Field.GridWidth))),
			int32(FMath::Clamp(CY - Radius, 0., double(Field.GridHeight))),
			int32(FMath::Clamp(CX + Radius + 1., 0., double(Field.GridWidth))),
			int32(FMath::Clamp(CY + Radius + 1., 0., double(Field.GridHeight))));
		if (Bounds.IsEmpty()) { return false; }

		TMaskRows<uint8> Samples;
		if (Settings.bSmooth) { Samples.Initialize(Bounds, Field.GridWidth, Field.GridHeight); }
		FIntRect Dirty(Bounds.Max, Bounds.Min);
		bool bChanged = false;
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			if (Settings.bSmooth)
			{
				Samples.Prepare(Y, [&](int32 X, int32 Row) { return Layer->Density[Field.GetCellIndex(X, Row)]; });
			}
			for (int32 X = Bounds.Min.X; X < Bounds.Max.X; ++X)
			{
				const double DistSq = FMath::Square(X - CX) + FMath::Square(Y - CY);
				if (DistSq >= Radius * Radius) { continue; }
				const double Fade = Band > 0. ? FMath::SmoothStep(0., Band, Radius - FMath::Sqrt(DistSq)) : 1.;
				const double Alpha = Settings.Strength * Fade;
				if (Alpha * 255. < .5) { continue; }
				const int32 Index = Field.GetCellIndex(X, Y);
				const uint8 Original = Layer ? Layer->Density[Index] : 0;
				double Target = Settings.bErase ? 0. : double(FMath::Max(int32(Original), Maximum));
				if (Settings.bSmooth)
				{
					int32 Sum = 0;
					const int32 Total = Samples.Accumulate(X, Y, [&Sum](uint8 Value, int32 Weight) { Sum += Weight * Value; });
					Target = double(Sum) / Total;
				}
				int32 Updated = FMath::RoundToInt32(FMath::Lerp(double(Original), Target, Alpha));
				if (Updated == Original)
				{
					// 字节取整可能在接近端点时停滞，反复擦除必须能清到 0。平滑不强推梯度。
					if (Settings.bSmooth || Original == Target) { continue; }
					Updated += Settings.bErase ? -1 : 1;
				}
				if (!bChanged)
				{
					if (Change && !Change->CaptureVegetation(Asset, Settings.VegetationId, Bounds)) { return false; }
					if (!Layer)
					{
						Layer = &Data.Layers.AddDefaulted_GetRef();
						Layer->TypeId = Settings.VegetationId;
						Layer->Density.SetNumZeroed(Field.Cells.Num());
					}
					bChanged = true;
				}
				Layer->Density[Index] = uint8(Updated);
				Dirty.Union(FIntRect(X, Y, X + 1, Y + 1));
			}
		}
		if (bChanged) { OutDirty = Dirty; }
		return bChanged;
	}
}

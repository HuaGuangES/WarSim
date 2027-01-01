// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainBrush.h"

#include "Battle/WSFScenarioAssets.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainStrokeChange.h"

namespace WSFTerrainBrush
{
	/** 场地加载时执行全量校验，拖动中只检查尺寸、工具参数和当前操作所需的配置。 */
	static bool CanApply(const UWSFBattleFieldAsset& Asset, const FSettings& Settings,
		FVector2f Center, float FlattenHeight)
	{
		const auto& Field = Asset.Field;
		if (!Field.IsValidGrid() || Field.CellSize < 1.f || !FMath::IsFinite(Field.CellSize)
			|| Field.Origin2D.ContainsNaN() || Center.ContainsNaN()
			|| (Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize).ContainsNaN()
			|| !FMath::IsFinite(Settings.Radius) || Settings.Radius <= 0.f
			|| Settings.Radius > MaxRadiusCells * double(Field.CellSize)
			|| !FMath::IsFinite(Settings.Strength) || Settings.Strength <= 0.f || Settings.Strength > 1.f
			|| !FMath::IsFinite(Settings.Falloff) || Settings.Falloff < 0.f || Settings.Falloff > 1.f)
		{
			return false;
		}

		switch (Settings.Tool)
		{
		case ETool::Sculpt:
		case ETool::Smooth:
			return true;
		case ETool::Flatten:
			return FMath::IsFinite(FlattenHeight);
		case ETool::Paint:
			if (Asset.Palette.IsEmpty() || Asset.Palette.Num() > MAX_uint8 + 1) { return false; }
			if (Settings.SurfacePaint == ESurfacePaint::ClearOverride) { return true; }
			return (Settings.SurfacePaint == ESurfacePaint::Auto || Settings.SurfacePaint == ESurfacePaint::Override)
				&& Asset.Palette.IsValidIndex(Settings.PaletteIndex) && IsValid(Asset.Palette[Settings.PaletteIndex])
				&& !Settings.LockedSurfaces.Contains(Settings.PaletteIndex);
		case ETool::Vegetation:
			return FMath::IsFinite(Settings.VegetationDensity) && Settings.VegetationDensity >= 0.f
				&& Settings.VegetationDensity <= 1.f && IsValid(Asset.Vegetation.Library) && !Settings.VegetationId.IsNone()
				&& IsValid(Asset.Vegetation.Library->Find(Settings.VegetationId));
		default:
			return false;
		}
	}

	/**
	 * 单层高度场固定格心 XY。将局部切平面沿单位法线平移 d，同一 XY 的交点升高 d / N.z。
	 * 用格长和两轴每格高差直接求格长 / N.z，避免在陡坡上除以很小的法线分量。
	 * 每轴用 minmod 限制斜率，取同号单侧差分中较缓的一侧。峰谷、台阶断点和场地边界
	 * 不外推陡坡，避免反复盖章时放大尖刺。所有邻格都取自本次盖章前的高度场。
	 */
	static double NormalStepHeight(const FWSFBattleField25D& Field, int32 X, int32 Y, double Height)
	{
		auto Rise = [Height](double Before, double After)
		{
			const double Left = Height - Before;
			const double Right = After - Height;
			return Left * Right > 0.0 ? FMath::Min(FMath::Abs(Left), FMath::Abs(Right)) : 0.0;
		};
		const double DX = X > 0 && X + 1 < Field.GridWidth
			? Rise(Field.GetCell(X - 1, Y).BaseHeight, Field.GetCell(X + 1, Y).BaseHeight) : 0.0;
		const double DY = Y > 0 && Y + 1 < Field.GridHeight
			? Rise(Field.GetCell(X, Y - 1).BaseHeight, Field.GetCell(X, Y + 1).BaseHeight) : 0.0;
		return FMath::Sqrt(FMath::Square(double(Field.CellSize)) + DX * DX + DY * DY);
	}

	/** 用 1、2、1 的二维乘积做邻域加权。边界只累加存在的邻格并重新归一化，避免边缘向零塌陷。 */
	static double SmoothHeight(const FWSFBattleField25D& Field, int32 X, int32 Y)
	{
		double Sum = 0.0;
		int32 Total = 0;
		for (int32 Row = FMath::Max(0, Y - 1); Row <= FMath::Min(Field.GridHeight - 1, Y + 1); ++Row)
		{
			for (int32 Col = FMath::Max(0, X - 1); Col <= FMath::Min(Field.GridWidth - 1, X + 1); ++Col)
			{
				const int32 Weight = (Row == Y ? 2 : 1) * (Col == X ? 2 : 1);
				Sum += double(Field.GetCell(Col, Row).BaseHeight) * Weight;
				Total += Weight;
			}
		}
		return Sum / Total;
	}

	bool Apply(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		bool bLower, float FlattenHeight, FIntRect& OutDirty, FIntRect* OutDirtyPixels,
		WSFTerrainEditor::FStrokeChange* Change, bool* bOutDominantChanged)
	{
		if (bOutDominantChanged) { *bOutDominantChanged = false; }
		OutDirty = FIntRect();
		if (OutDirtyPixels) { *OutDirtyPixels = FIntRect(); }
		if (!CanApply(Asset, Settings, Center, FlattenHeight))
		{
			return false;
		}
		if (Settings.Tool == ETool::Paint && Settings.SurfacePaint == ESurfacePaint::Auto)
		{
			return PaintWeights(Asset, Settings, Center, OutDirty, OutDirtyPixels, Change, bOutDominantChanged);
		}
		if (Settings.Tool == ETool::Vegetation)
		{
			return PaintVegetation(Asset, Settings, Center, OutDirty, Change);
		}

		// 用双精度将格心转换到整数坐标系。先裁剪再转整数，超远处的笔刷不能让索引回绕。
		auto& Field = Asset.Field;
		const double CX = (double(Center.X) - Field.Origin2D.X) / Field.CellSize - 0.5;
		const double CY = (double(Center.Y) - Field.Origin2D.Y) / Field.CellSize - 0.5;
		const double Radius = double(Settings.Radius) / Field.CellSize;
		const double Band = Radius * Settings.Falloff;
		const FIntRect Bounds(
			static_cast<int32>(FMath::Clamp(CX - Radius, 0.0, double(Field.GridWidth))),
			static_cast<int32>(FMath::Clamp(CY - Radius, 0.0, double(Field.GridHeight))),
			static_cast<int32>(FMath::Clamp(CX + Radius + 1.0, 0.0, double(Field.GridWidth))),
			static_cast<int32>(FMath::Clamp(CY + Radius + 1.0, 0.0, double(Field.GridHeight))));
		if (Bounds.Width() == 0 || Bounds.Height() == 0)
		{
			return false;
		}

		// 延迟提交使所有格子读取同一份原始高度，平滑与遍历方向无关。只暂存笔刷内的改动，
		// 任一高度超出可存储范围时可整章放弃。常用的小笔刷使用内联缓冲。
		struct FEdit
		{
			int32 Index;
			float Height;
		};
		TArray<FEdit, TInlineAllocator<128>> Edits;
		Edits.Reserve(Bounds.Area());
		FIntRect Dirty(Bounds.Max, Bounds.Min);
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			for (int32 X = Bounds.Min.X; X < Bounds.Max.X; ++X)
			{
				const double DistSq = FMath::Square(X - CX) + FMath::Square(Y - CY);
				if (DistSq >= Radius * Radius)
				{
					continue;
				}
				const double Weight = Band > 0.0 ? FMath::SmoothStep(0.0, Band, Radius - FMath::Sqrt(DistSq)) : 1.0;
				const auto& Cell = Field.GetCell(X, Y);
				double Height = Cell.BaseHeight;
				if (Settings.Tool == ETool::Paint)
				{
					// 地表编号离散，强度控制衰减带中通过阈值的区域。至少覆盖圆内距笔心半个
					// 对角线以内的格心，保证小笔刷在格子交点处连续涂绘，重复盖章也不会随机扩散。
					// 即使当前编号已相同，手动固定也会阻止后续自动烘焙改变玩法，必须记入撤销栈。
					const bool bNoChange = Settings.SurfacePaint == ESurfacePaint::ClearOverride
						? Cell.SurfaceMode != 2
						: Cell.SurfaceMode == 2 && Cell.TerrainPaletteIndex == Settings.PaletteIndex;
					if (bNoChange || Settings.LockedSurfaces.Contains(Cell.TerrainPaletteIndex)
						|| (DistSq > 0.5 && Weight < 1.0 - Settings.Strength))
					{
						continue;
					}
				}
				else
				{
					const double Alpha = Weight * Settings.Strength;
					if (Settings.Tool == ETool::Sculpt)
					{
						Height += (bLower ? -0.5 : 0.5) * Alpha * NormalStepHeight(Field, X, Y, Height);
					}
					else
					{
						const double Target = Settings.Tool == ETool::Flatten ? FlattenHeight : SmoothHeight(Field, X, Y);
						Height = Height * (1.0 - Alpha) + Target * Alpha;
					}
					if (!FMath::IsFinite(Height) || FMath::Abs(Height) > MAX_flt)
					{
						return false;
					}
					if (static_cast<float>(Height) == Cell.BaseHeight)
					{
						continue;
					}
				}
				Edits.Add(FEdit{Field.GetCellIndex(X, Y), static_cast<float>(Height)});
				Dirty.Union(FIntRect(X, Y, X + 1, Y + 1));
			}
		}

		if (Edits.IsEmpty())
		{
			return false;
		}
		if (Change) { Change->Capture(Asset, Dirty); }
		for (const FEdit& Edit : Edits)
		{
			auto& Cell = Field.Cells[Edit.Index];
			if (Settings.Tool == ETool::Paint)
			{
				const uint8 Previous = Cell.TerrainPaletteIndex;
				if (Settings.SurfacePaint == ESurfacePaint::ClearOverride)
				{
					Asset.Layers.BakeSurface(Field, Edit.Index, true);
				}
				else
				{
					Cell.BaseSurfaceIndex = Cell.VisualBase();
					Cell.SurfaceMode = 2;
					Cell.TerrainPaletteIndex = static_cast<uint8>(Settings.PaletteIndex);
				}
				if (bOutDominantChanged && Previous != Cell.TerrainPaletteIndex) { *bOutDominantChanged = true; }
			}
			else
			{
				Cell.BaseHeight = Edit.Height;
			}
		}
		OutDirty = Dirty;
		return true;
	}
}

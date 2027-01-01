// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainBrush.h"

#include "Battle/WSFScenarioAssets.h"
#include "Terrain/WSFTerrainMaskRows.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainStrokeChange.h"

namespace WSFTerrainBrush
{
	int32 PaintChannel(const UWSFBattleFieldAsset& Asset, int32 PaletteIndex)
	{
		for (int32 K = 0; K < 8; ++K)
		{
			if (Asset.Layers.Slot(K) == PaletteIndex) { return K; }
		}
		return INDEX_NONE;
	}

	/**
	 * 有映射但整张图都为零的通道可安全复用。必须检查包括非格心像素在内的全部字节，
	 * 否则细小笔触会被误判为空。先复用已经分配的图，再新增图；组内优先保留低编号的默认映射。
	 */
	static int32 FindUnusedChannel(const FWSFTerrainLayers& Layers)
	{
		for (int32 Group = 0; Group < 2; ++Group)
		{
			const auto& Pixels = Group ? Layers.Weights1 : Layers.Weights0;
			if (Pixels.IsEmpty()) { continue; }
			FColor Used(0, 0, 0, 0);
			for (const FColor& Pixel : Pixels)
			{
				Used.DWColor() |= Pixel.DWColor();
				if (Used.R && Used.G && Used.B && Used.A) { break; }
			}
			if (!Used.A) { return Group * 4 + 3; }
			if (!Used.B) { return Group * 4 + 2; }
			if (!Used.G) { return Group * 4 + 1; }
			if (!Used.R) { return Group * 4; }
		}
		if (Layers.Weights0.IsEmpty()) { return 3; }
		return Layers.Weights1.IsEmpty() ? 7 : INDEX_NONE;
	}

	static int32 ReserveChannel(const FWSFTerrainLayers& Layers, WSFTerrainEditor::FStrokeChange* Change)
	{
		auto Find = [&Layers]() { return FindUnusedChannel(Layers); };
		return Change ? Change->ReservePaintChannel(Find) : Find();
	}

	/** 已绑定共享库时，Palette 只是上次同步的快照。按本地编号的稳定标识检查现用配置。 */
	static bool HasSurface(const UWSFBattleFieldAsset& Asset, int32 PaletteIndex, WSFTerrainEditor::FStrokeChange* Change)
	{
		if (Asset.Palette.Num() > MAX_uint8 + 1 || !Asset.Palette.IsValidIndex(PaletteIndex)) { return false; }
		if (!Asset.PaletteLibrary) { return Asset.PaletteIds.IsEmpty() && IsValid(Asset.Palette[PaletteIndex]); }
		if (!IsValid(Asset.PaletteLibrary) || Asset.PaletteIds.Num() != Asset.Palette.Num()) { return false; }
		const FName Id = Asset.PaletteIds[PaletteIndex];
		if (Id.IsNone()) { return false; }
		const auto& Entries = Asset.PaletteLibrary->Entries;
		int32 Index = Change ? Change->PaletteEntryHint : INDEX_NONE;
		if (!Entries.IsValidIndex(Index) || Entries[Index].Id != Id)
		{
			Index = Entries.IndexOfByPredicate([Id](const FWSFTerrainEntry& Entry) { return Entry.Id == Id; });
			if (Change) { Change->PaletteEntryHint = Index; }
		}
		return Index != INDEX_NONE && IsValid(Entries[Index].Profile);
	}

	bool CanPaintSurface(const UWSFBattleFieldAsset& Asset, int32 PaletteIndex, WSFTerrainEditor::FStrokeChange* Change)
	{
		return HasSurface(Asset, PaletteIndex, Change)
			&& (Asset.Layers.LayerSlots.IsEmpty() || Asset.Layers.LayerSlots.Num() == 8)
			&& (PaintChannel(Asset, PaletteIndex) != INDEX_NONE || ReserveChannel(Asset.Layers, Change) != INDEX_NONE);
	}

	/**
	 * 沿用渲染层的混合规则。总量不足 255 的余量是固定底色，超量的导入像素先按比例归一。
	 * 选中通道向满权重靠拢，其余七层和底色按相同比例让出权重。按累计值量化后再作差，
	 * 避免逐层独立取整使总量偏离 255 或让本应为零的未绑定通道染色。
	 */
	static void BlendPixel(FColor& A, FColor& B, int32 Channel, double Alpha)
	{
		uint8 Values[] = { A.R, A.G, A.B, A.A, B.R, B.G, B.B, B.A };
		const int32 Total = A.R + A.G + A.B + A.A + B.R + B.G + B.B + B.A;
		const double Scale = (1.0 - Alpha) * 255.0 / FMath::Max(255, Total);
		double Sum = Alpha * 255.0 + Values[Channel] * Scale;
		int32 Previous = FMath::RoundToInt(Sum);
		Values[Channel] = uint8(Previous);
		for (int32 K = 0; K < 8; ++K)
		{
			if (K == Channel || Values[K] == 0) { continue; }
			Sum += Values[K] * Scale;
			const int32 Cumulative = FMath::RoundToInt(Sum);
			Values[K] = uint8(Cumulative - Previous);
			Previous = Cumulative;
		}
		A = FColor(Values[0], Values[1], Values[2], Values[3]);
		B = FColor(Values[4], Values[5], Values[6], Values[7]);
	}

	/** 擦除只减去所选通道的原始权重。其余通道保持不变，释放出的余量自然显露固定底色。 */
	static void ErasePixel(FColor& A, FColor& B, int32 Channel, double Alpha)
	{
		FColor& Color = Channel < 4 ? A : B;
		uint8* Components[] = { &Color.R, &Color.G, &Color.B, &Color.A };
		uint8& Value = *Components[Channel % 4];
		if (Value > 0)
		{
			// 连续轻擦不会因为字节取整而在 1 附近留下残值。
			Value = uint8(FMath::Min(int32(Value) - 1, FMath::RoundToInt32(Value * (1. - Alpha))));
		}
	}

	/** 以 255 为总量上限，余量即底色；导入图可含超量像素，按与渲染相同的规则归一。 */
	struct FMaskSample
	{
		double Layers[8];

		static FMaskSample Read(FColor A, FColor B)
		{
			const double Scale = 255. / FMath::Max(255, A.R + A.G + A.B + A.A + B.R + B.G + B.B + B.A);
			return { { A.R * Scale, A.G * Scale, A.B * Scale, A.A * Scale, B.R * Scale, B.G * Scale, B.B * Scale, B.A * Scale } };
		}
	};

	/**
	 * 平滑所选通道与周边地表的过渡。只处理含该通道的邻域，同时插值整个混合比例，
	 * 避免在原本完全覆盖底色的两种材质之间擦出一条露底的缝。取样全部来自本章写入前。
	 */
	static void SmoothPixel(FColor& A, FColor& B, TConstArrayView<int32> Channels, double Alpha,
		const TMaskRows<FMaskSample>& Rows, int32 X, int32 Y)
	{
		double Sum[8] = {};
		const int32 Total = Rows.Accumulate(X, Y, [&Sum](const FMaskSample& Sample, int32 Weight)
		{
			for (int32 K = 0; K < 8; ++K) { Sum[K] += Sample.Layers[K] * Weight; }
		});
		bool bHasSurface = false;
		for (int32 K : Channels)
		{
			if (Sum[K] > 0.) { bHasSurface = true; break; }
		}
		if (!bHasSurface) { return; }
		const auto Original = FMaskSample::Read(A, B);
		uint8 Values[8];
		double Cumulative = 0.;
		int32 Previous = 0;
		for (int32 K = 0; K < 8; ++K)
		{
			Cumulative += FMath::Lerp(Original.Layers[K], Sum[K] / Total, Alpha);
			const int32 Rounded = FMath::RoundToInt32(Cumulative);
			Values[K] = uint8(Rounded - Previous);
			Previous = Rounded;
		}
		A = FColor(Values[0], Values[1], Values[2], Values[3]);
		B = FColor(Values[4], Values[5], Values[6], Values[7]);
	}

	/**
	 * 求双线性采样中真正依赖 [P0, P1) 像素的格心范围。一个格心 X 的像素坐标为
	 * (X + 0.5) * Pixels / Cells - 0.5，只有坐标严格落在 (P0 - 1, P1) 时才有非零贡献。
	 * 整数计算保证同分辨率恰好一格对一像素。精细图可能只改外观，粗图则可能影响多格。
	 */
	static FIntRect InfluencedCells(FIntRect Pixels, const FWSFBattleField25D& Field, int32 W, int32 H)
	{
		if (W == Field.GridWidth && H == Field.GridHeight) { return Pixels; }
		auto First = [](int32 P, int32 Size, int32 Count)
		{
			const int64 Numerator = (2LL * P - 1) * Count - Size;
			return Numerator < 0 ? 0 : int32(Numerator / (2 * Size)) + 1;
		};
		auto End = [](int32 P, int32 Size, int32 Count)
		{
			const int64 Numerator = (2LL * P + 1) * Count - Size;
			return FMath::Min(Count, int32((Numerator + 2 * Size - 1) / (2 * Size)));
		};
		return FIntRect(First(Pixels.Min.X, W, Field.GridWidth), First(Pixels.Min.Y, H, Field.GridHeight),
			End(Pixels.Max.X, W, Field.GridWidth), End(Pixels.Max.Y, H, Field.GridHeight));
	}

	/** 权重不足一时，底层和显式通道一样受保护。防止从此前没有权重图的场地直接涂掉被锁的底层。 */
	static bool AffectsLockedBase(const FWSFBattleField25D& Field, FIntRect Cells, const TSet<int32>& Locked)
	{
		for (int32 Y = Cells.Min.Y; Y < Cells.Max.Y; ++Y)
		{
			for (int32 X = Cells.Min.X; X < Cells.Max.X; ++X)
			{
				if (Locked.Contains(Field.GetCell(X, Y).VisualBase())) { return true; }
			}
		}
		return false;
	}

	bool PaintWeights(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		FIntRect& OutDirty, FIntRect* OutDirtyPixels, WSFTerrainEditor::FStrokeChange* Change, bool* bOutDominantChanged)
	{
		if (!HasSurface(Asset, Settings.PaletteIndex, Change)) { return false; }
		auto& Field = Asset.Field;
		auto& L = Asset.Layers;
		// 导入允许多个通道指向同一个地表。新增时仍使用首通道，擦除和平滑则按地表匹配所有已存在的通道。
		TArray<int32, TInlineAllocator<8>> Channels;
		for (int32 K = 0; K < 8; ++K)
		{
			if (L.Slot(K) == Settings.PaletteIndex && ((!Settings.bErase && !Settings.bSmooth)
				|| !(K < 4 ? L.Weights0 : L.Weights1).IsEmpty()))
			{
				Channels.Add(K);
			}
		}
		const bool bRemap = Channels.IsEmpty();
		if (bRemap && (Settings.bErase || Settings.bSmooth)) { return false; }
		const bool bNew = L.Weights0.IsEmpty() && L.Weights1.IsEmpty();
		const int32 W = bNew ? Field.GridWidth : L.MaskWidth;
		const int32 H = bNew ? Field.GridHeight : L.MaskHeight;
		if (W <= 0 || H <= 0 || W > 16384 || H > 16384 || int64(W) * H > 16777216
			|| (!L.LayerSlots.IsEmpty() && L.LayerSlots.Num() != 8)
			|| (!L.Weights0.IsEmpty() && L.Weights0.Num() != W * H)
			|| (!L.Weights1.IsEmpty() && L.Weights1.Num() != W * H))
		{
			return false;
		}

		// 像素可以是长方形。包围盒按各轴独立换算，距离仍在世界厘米下计算，笔形始终为圆。
		const double DX = double(Field.CellSize) * Field.GridWidth / W;
		const double DY = double(Field.CellSize) * Field.GridHeight / H;
		const double CX = double(Center.X) - Field.Origin2D.X;
		const double CY = double(Center.Y) - Field.Origin2D.Y;
		const double R = Settings.Radius;
		const double Band = R * Settings.Falloff;
		const FIntRect Bounds(
			int32(FMath::Clamp((CX - R) / DX, 0.0, double(W))),
			int32(FMath::Clamp((CY - R) / DY, 0.0, double(H))),
			FMath::CeilToInt(FMath::Clamp((CX + R) / DX, 0.0, double(W))),
			FMath::CeilToInt(FMath::Clamp((CY + R) / DY, 0.0, double(H))));
		if (Bounds.IsEmpty()) { return false; }
		if (bRemap)
		{
			// 此时只预留编号。被锁层阻止、强度量化为零或没有覆盖像素时，不得修改场地。
			const int32 Free = ReserveChannel(L, Change);
			if (Free == INDEX_NONE) { return false; }
			Channels.Add(Free);
		}
		const int32 Channel = Channels[0];
		FIntRect Dirty(Bounds.Max, Bounds.Min);
		const FColor Empty(0, 0, 0, 0);
		// 预先收集受保护通道。平滑与混合会同时写多个通道，若任一锁定字节会改变则保留整个旧像素。
		TArray<int32, TInlineAllocator<8>> Protected;
		for (int32 K = 0; K < 8; ++K)
		{
			if ((!bRemap || K != Channel) && Settings.LockedSurfaces.Contains(L.Slot(K))) { Protected.Add(K); }
		}
		// 仅记录实际改变的像素所影响的格子。圆外、被锁定和未写入的旧图区域仍使用原来的地表。
		// 一个格子的四个邻像素可能先后写入，所有像素提交后统一求一次主导地表。
		const FIntRect Candidates = InfluencedCells(Bounds, Field, W, H);
		TBitArray<TInlineAllocator<8>> Touched(false, Candidates.Area());
		bool bChanged = false;
		TMaskRows<FMaskSample> Samples;
		if (Settings.bSmooth) { Samples.Initialize(Bounds, W, H); }
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			if (Settings.bSmooth)
			{
				Samples.Prepare(Y, [&](int32 X, int32 Row)
				{
					const int32 I = Row * W + X;
					return FMaskSample::Read(L.Weights0.IsEmpty() ? Empty : L.Weights0[I], L.Weights1.IsEmpty() ? Empty : L.Weights1[I]);
				});
			}
			const double Y2 = FMath::Square((Y + .5) * DY - CY);
			for (int32 X = Bounds.Min.X; X < Bounds.Max.X; ++X)
			{
				const double D2 = FMath::Square((X + .5) * DX - CX) + Y2;
				if (D2 >= R * R) { continue; }
				const double Fade = Band > 0.0 ? FMath::SmoothStep(0.0, Band, R - FMath::Sqrt(D2)) : 1.0;
				const double Alpha = Settings.Strength * Fade;
				if (Alpha * 255.0 < .5) { continue; }
				const int32 I = Y * W + X;
				const FColor OldA = L.Weights0.IsEmpty() ? Empty : L.Weights0[I];
				const FColor OldB = L.Weights1.IsEmpty() ? Empty : L.Weights1[I];
				FColor A = OldA, B = OldB;
				if (Settings.bSmooth) { SmoothPixel(A, B, Channels, Alpha, Samples, X, Y); }
				else if (Settings.bErase)
				{
					for (int32 K : Channels) { ErasePixel(A, B, K, Alpha); }
				}
				else { BlendPixel(A, B, Channel, Alpha); }
				if (A == OldA && B == OldB) { continue; }
				if (!Protected.IsEmpty())
				{
					const uint8 Before[] = { OldA.R, OldA.G, OldA.B, OldA.A, OldB.R, OldB.G, OldB.B, OldB.A };
					const uint8 After[] = { A.R, A.G, A.B, A.A, B.R, B.G, B.B, B.A };
					// 超量图的有效覆盖率还取决于分母。锁定通道不变但擦掉其他层也会令该层变浓。
					auto Denominator = [](const uint8 (&Values)[8])
					{
						int32 Sum = 0;
						for (uint8 Value : Values) { Sum += Value; }
						return FMath::Max(255, Sum);
					};
					const bool bRescaled = Denominator(Before) != Denominator(After);
					if (Protected.ContainsByPredicate([&](int32 K)
						{ return Before[K] != After[K] || (bRescaled && Before[K] != 0); })) { continue; }
				}
				const FIntRect Cells = InfluencedCells(FIntRect(X, Y, X + 1, Y + 1), Field, W, H);
				if (!Settings.LockedSurfaces.IsEmpty())
				{
					auto Total = [](FColor First, FColor Second)
					{
						return First.R + First.G + First.B + First.A + Second.R + Second.G + Second.B + Second.A;
					};
					if (FMath::Min(255, Total(OldA, OldB)) != FMath::Min(255, Total(A, B))
						&& AffectsLockedBase(Field, Cells, Settings.LockedSurfaces)) { continue; }
				}
				if (!bChanged)
				{
					// 确认有实际变化之后才创建新图。撤销记录必须先看到原有尺寸和缺失的通道组。
					if (Change) { Change->Capture(Asset, Candidates, Bounds); }
					if (bRemap)
					{
						if (Change) { Change->CaptureSlots(L.LayerSlots); }
						if (L.LayerSlots.IsEmpty()) { L.LayerSlots = { 0, 1, 2, 3, 4, 5, 6, 7 }; }
						L.LayerSlots[Channel] = uint8(Settings.PaletteIndex);
					}
					L.MaskWidth = W;
					L.MaskHeight = H;
					auto& Group = Channel < 4 ? L.Weights0 : L.Weights1;
					if (Group.IsEmpty()) { Group.SetNumZeroed(W * H); }
					bChanged = true;
				}
				if (!L.Weights0.IsEmpty()) { L.Weights0[I] = A; }
				if (!L.Weights1.IsEmpty()) { L.Weights1[I] = B; }
				Dirty.Union(FIntRect(X, Y, X + 1, Y + 1));
				if (!Cells.IsEmpty())
				{
					for (int32 Row = Cells.Min.Y; Row < Cells.Max.Y; ++Row)
					{
						const int32 Offset = (Row - Candidates.Min.Y) * Candidates.Width() + Cells.Min.X - Candidates.Min.X;
						Touched.SetRange(Offset, Cells.Width(), true);
					}
				}
			}
		}
		if (!bChanged) { return false; }
		if (OutDirtyPixels) { *OutDirtyPixels = Dirty; }
		// 高分辨率图中部分像素不会被任何格心采到，仍然要刷新相应的外观与材质。
		OutDirty = FIntRect(
			int32(int64(Dirty.Min.X) * Field.GridWidth / W),
			int32(int64(Dirty.Min.Y) * Field.GridHeight / H),
			int32((int64(Dirty.Max.X) * Field.GridWidth + W - 1) / W),
			int32((int64(Dirty.Max.Y) * Field.GridHeight + H - 1) / H));
		for (TConstSetBitIterator<TInlineAllocator<8>> It(Touched); It; ++It)
		{
			const int32 X = Candidates.Min.X + It.GetIndex() % Candidates.Width();
			const int32 Y = Candidates.Min.Y + It.GetIndex() / Candidates.Width();
			const int32 Index = Field.GetCellIndex(X, Y);
			const uint8 Previous = Field.Cells[Index].TerrainPaletteIndex;
			L.BakeSurface(Field, Index);
			if (bOutDominantChanged && Previous != Field.Cells[Index].TerrainPaletteIndex) { *bOutDominantChanged = true; }
			OutDirty.Union(FIntRect(X, Y, X + 1, Y + 1));
		}
		return true;
	}
}

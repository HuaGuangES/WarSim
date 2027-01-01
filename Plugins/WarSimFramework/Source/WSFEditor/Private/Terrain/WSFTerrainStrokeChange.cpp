// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainStrokeChange.h"

#include "Battle/WSFScenarioAssets.h"

namespace WSFTerrainEditor
{
	// 笔刷的默认直径为八格。小块限制短笔画的复制量，同一笔来回拖动时避免逐点记账。
	static constexpr int32 StrokeBlockSize = 16;

	template<typename T>
	void FStrokeChange::TBlocks<T>::Capture(const TArray<T>& Source, FIntPoint Size, FIntRect Area)
	{
		Area.Clip(FIntRect(FIntPoint::ZeroValue, Size));
		if (Area.Width() <= 0 || Area.Height() <= 0) { return; }
		const FIntPoint First = (Area.Min / StrokeBlockSize) * StrokeBlockSize;
		for (int32 Y = First.Y; Y < Area.Max.Y; Y += StrokeBlockSize)
		{
			for (int32 X = First.X; X < Area.Max.X; X += StrokeBlockSize)
			{
				// 重叠区域应保留第一章之前的值，后续盖章不能覆盖旧快照。
				const FIntPoint Origin(X, Y);
				if (Offsets.Contains(Origin)) { continue; }
				Offsets.Add(Origin, Values.Num());
				const int32 Width = FMath::Min(StrokeBlockSize, Size.X - X);
				const int32 EndY = FMath::Min(Y + StrokeBlockSize, Size.Y);
				for (int32 Row = Y; Row < EndY; ++Row)
				{
					Values.Append(Source.GetData() + Row * Size.X + X, Width);
				}
			}
		}
	}

	template<typename T>
	void FStrokeChange::TBlocks<T>::ExchangeData(TArray<T>& Target, FIntPoint Size)
	{
		for (const auto& Block : Offsets)
		{
			const FIntPoint Origin = Block.Key;
			const int32 Width = FMath::Min(StrokeBlockSize, Size.X - Origin.X);
			const int32 EndY = FMath::Min(Origin.Y + StrokeBlockSize, Size.Y);
			int32 Offset = Block.Value;
			for (int32 Row = Origin.Y; Row < EndY; ++Row)
			{
				const int32 Start = Row * Size.X + Origin.X;
				for (int32 Col = 0; Col < Width; ++Col)
				{
					Swap(Target[Start + Col], Values[Offset++]);
				}
			}
		}
	}

	FStrokeChange::FStrokeChange(const UWSFBattleFieldAsset& Asset)
		: GridSize(Asset.Field.GridWidth, Asset.Field.GridHeight)
		, MaskSize(Asset.Layers.MaskWidth, Asset.Layers.MaskHeight)
		, bHadMask{!Asset.Layers.Weights0.IsEmpty(), !Asset.Layers.Weights1.IsEmpty()}
	{
	}

	void FStrokeChange::Capture(const UWSFBattleFieldAsset& Asset, const FIntRect& Cells, const FIntRect& Pixels)
	{
		CellBlocks.Capture(Asset.Field.Cells, GridSize, Cells);
		if (Pixels.IsEmpty()) { return; }
		PendingChannel.Reset();
		bEditedMasks = true;
		if (bHadMask[0]) { MaskBlocks[0].Capture(Asset.Layers.Weights0, MaskSize, Pixels); }
		if (bHadMask[1]) { MaskBlocks[1].Capture(Asset.Layers.Weights1, MaskSize, Pixels); }
	}

	bool FStrokeChange::CaptureVegetation(const UWSFBattleFieldAsset& Asset, FName TypeId, const FIntRect& Cells)
	{
		if (TypeId.IsNone() || Cells.IsEmpty() || GridSize != FIntPoint(Asset.Field.GridWidth, Asset.Field.GridHeight)
			|| (!VegetationId.IsNone() && VegetationId != TypeId)) { return false; }
		const auto* Layer = Asset.Vegetation.FindLayer(TypeId);
		if (Layer && Layer->Density.Num() != int64(GridSize.X) * GridSize.Y) { return false; }
		if (VegetationId.IsNone())
		{
			VegetationId = TypeId;
			if (!Layer) { NewLayerIndex = Asset.Vegetation.Layers.Num(); }
		}
		if (NewLayerIndex != INDEX_NONE) { return true; }
		if (!Layer) { return false; }
		DensityBlocks.Capture(Layer->Density, GridSize, Cells);
		return true;
	}

	void FStrokeChange::ExchangeData(UObject* Object)
	{
		auto* Asset = Cast<UWSFBattleFieldAsset>(Object);
		if (!IsValid(Asset)) { return; }
		auto& Field = Asset->Field;
		auto& Layers = Asset->Layers;
		// 正常撤销顺序会先回滚后续的缩放或导入。若有外部操作绕过事务换掉布局，
		// 则拒绝整笔回放，避免把原来记录的偏移应用到长度或行跨度不同的数组。
		if (!Field.IsValidGrid() || GridSize != FIntPoint(Field.GridWidth, Field.GridHeight)) { return; }
		if (bEditedMasks && (bHadMask[0] || bHadMask[1]))
		{
			const int64 Count = int64(MaskSize.X) * MaskSize.Y;
			if (MaskSize != FIntPoint(Layers.MaskWidth, Layers.MaskHeight)
				|| (bHadMask[0] && Layers.Weights0.Num() != Count)
				|| (bHadMask[1] && Layers.Weights1.Num() != Count))
			{
				return;
			}
		}

		// 引擎交替执行撤销和重做。交换后记录恰好持有下一次回放需要的数据，
		// 松开鼠标时无需重新遍历并复制所有块。包脏状态及 PostEditUndo 由引擎维护。
		if (!VegetationId.IsNone())
		{
			auto& Vegetation = Asset->Vegetation;
			auto* Layer = Vegetation.FindLayer(VegetationId);
			if (Layer)
			{
				if (Layer->Density.Num() != Field.Cells.Num()) { return; }
				if (NewLayerIndex == INDEX_NONE)
				{
					DensityBlocks.ExchangeData(Layer->Density, GridSize);
				}
				else if (NewDensity.IsEmpty() && Vegetation.Layers.Num() == NewLayerIndex + 1 && &Vegetation.Layers.Last() == Layer)
				{
					NewDensity = MoveTemp(Layer->Density);
					Vegetation.Layers.Pop(EAllowShrinking::No);
				}
				else { return; }
			}
			else if (NewLayerIndex == Vegetation.Layers.Num() && NewDensity.Num() == Field.Cells.Num())
			{
				auto& Restored = Vegetation.Layers.AddDefaulted_GetRef();
				Restored.TypeId = VegetationId;
				Restored.Density = MoveTemp(NewDensity);
			}
			else { return; }
		}
		CellBlocks.ExchangeData(Field.Cells, GridSize);
		if (!bEditedMasks) { return; }
		if (PreviousSlots.IsSet()) { Swap(Layers.LayerSlots, PreviousSlots.GetValue()); }
		for (int32 Group = 0; Group < 2; ++Group)
		{
			auto& Weights = Group ? Layers.Weights1 : Layers.Weights0;
			if (bHadMask[Group])
			{
				MaskBlocks[Group].ExchangeData(Weights, MaskSize);
			}
			else
			{
				Swap(Weights, NewMasks[Group]);
			}
		}
		Swap(Layers.MaskWidth, MaskSize.X);
		Swap(Layers.MaskHeight, MaskSize.Y);
	}

	SIZE_T FStrokeChange::GetSize() const
	{
		return sizeof(*this) + CellBlocks.GetAllocatedSize()
			+ (PreviousSlots.IsSet() ? PreviousSlots.GetValue().GetAllocatedSize() : 0)
			+ MaskBlocks[0].GetAllocatedSize() + MaskBlocks[1].GetAllocatedSize()
			+ NewMasks[0].GetAllocatedSize() + NewMasks[1].GetAllocatedSize()
			+ DensityBlocks.GetAllocatedSize() + NewDensity.GetAllocatedSize();
	}
}

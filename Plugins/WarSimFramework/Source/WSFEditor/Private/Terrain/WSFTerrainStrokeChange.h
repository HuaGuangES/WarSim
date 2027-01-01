// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "BattleField/WSFBattleField25D.h"
#include "Misc/Change.h"

class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	/**
	 * 一笔对应一条编辑器撤销记录。落笔只记下布局，盖章写入前按需备份覆盖的块。
	 * 编辑期间由模式独占，成功收笔后转交引擎事务栈。目标资产由事务栈管理，
	 * 记录本身不保留场地、调色板或预览对象的指针。
	 */
	class FStrokeChange final : public FCommandChange
	{
	public:
		explicit FStrokeChange(const UWSFBattleFieldAsset& Asset);

		/** 两个矩形分别以格、像素计，均为左闭右开。允许只触及其中一种。 */
		void Capture(const UWSFBattleFieldAsset& Asset, const FIntRect& Cells, const FIntRect& Pixels = FIntRect());

		/** 仅在拖动期间加速共享库查找。每次使用前都核对稳定标识，无需持有资产或配置指针。 */
		int32 PaletteEntryHint = INDEX_NONE;

		/** 锁层或笔尖落在像素间隙时可能连续空刷。笔画独占期间缓存一次查找结果，直到真正落色。 */
		int32 ReservePaintChannel(TFunctionRef<int32()> FindUnused)
		{
			if (!PendingChannel.IsSet()) { PendingChannel = FindUnused(); }
			return PendingChannel.GetValue();
		}

		/** 只在自动分配改变映射前调用，空数组表示此前使用默认映射。 */
		void CaptureSlots(const TArray<uint8>& Slots)
		{
			if (!PreviousSlots.IsSet()) { PreviousSlots.Emplace(Slots); }
		}

		/** 每笔植被只编辑一种类型。必须在创建新层之前调用，布局失配或试图中途切层时返回 false。 */
		bool CaptureVegetation(const UWSFBattleFieldAsset& Asset, FName TypeId, const FIntRect& Cells);

		virtual void Apply(UObject* Object) override { ExchangeData(Object); }
		virtual void Revert(UObject* Object) override { ExchangeData(Object); }
		virtual FString ToString() const override { return TEXT("编辑战术地形"); }
		virtual SIZE_T GetSize() const override;

		int32 NumSavedCells() const { return CellBlocks.Values.Num(); }
		int32 NumSavedPixels() const { return MaskBlocks[0].Values.Num() + MaskBlocks[1].Values.Num(); }
		int32 NumSavedDensities() const { return DensityBlocks.Values.Num(); }

	private:
		/** 块左下角对应连续备份中的首个元素。边缘块只存有效行列，不补齐。 */
		template<typename T>
		struct TBlocks
		{
			TMap<FIntPoint, int32> Offsets;
			TArray<T> Values;

			void Capture(const TArray<T>& Source, FIntPoint Size, FIntRect Area);
			void ExchangeData(TArray<T>& Target, FIntPoint Size);
			SIZE_T GetAllocatedSize() const { return Offsets.GetAllocatedSize() + Values.GetAllocatedSize(); }
		};

		void ExchangeData(UObject* Object);
		FIntPoint GridSize;
		FIntPoint MaskSize;
		TBlocks<FWSFBattleCell> CellBlocks;
		TBlocks<FColor> MaskBlocks[2];
		bool bHadMask[2];
		bool bEditedMasks = false;
		TOptional<int32> PendingChannel;
		TOptional<TArray<uint8>> PreviousSlots;
		/** 首次创建的权重图在撤销时接管数组，重做时归还，不为整幅空图预分配备份。 */
		TArray<FColor> NewMasks[2];

		/** 已有密度层按块交换。新增层首笔撤销时接管数组并移除整层，重做时保留原顺序。 */
		FName VegetationId;
		int32 NewLayerIndex = INDEX_NONE;
		TBlocks<uint8> DensityBlocks;
		TArray<uint8> NewDensity;
	};
}

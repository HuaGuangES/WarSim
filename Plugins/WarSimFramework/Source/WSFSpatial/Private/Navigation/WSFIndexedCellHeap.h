// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Containers/Array.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFNavigation
{
	/** 流场按积分代价升序出堆。相同代价取较小格号，避免目标种子的插入顺序左右结果。 */
	struct FFlowCellOrder
	{
		const float* IntegrationCost;

		bool operator()(int32 A, int32 B) const
		{
			if (IntegrationCost[A] != IntegrationCost[B])
			{
				return IntegrationCost[A] < IntegrationCost[B];
			}
			return A < B;
		}
	};

	/** 战术 A* 先比较总代价 F，再比较启发代价 H，最后按格号裁决。逃逸搜索将 H 全部置零。 */
	struct FTacticalCellOrder
	{
		const float* FScore;
		const float* HScore;

		bool operator()(int32 A, int32 B) const
		{
			if (FScore[A] != FScore[B])
			{
				return FScore[A] < FScore[B];
			}
			if (HScore[A] != HScore[B])
			{
				return HScore[A] < HScore[B];
			}
			return A < B;
		}
	};

	/**
	 * 单次搜索借用求解器的开放堆、反向索引和分数缓冲。构造时重置堆与索引，整图路径直接引用分数指针，按块扩容的路径通过容器取分数。
	 * 格号是网格的线性下标，槽位是该格在堆中的位置。每格最多入堆一次，降低代价只需上移原槽。
	 */
	template<typename TOrder>
	class TIndexedCellHeap
	{
	public:
		TIndexedCellHeap(TArray<int32>& InCells, TArray<int32>& InSlots, int32 NumCells, TOrder InOrder,
			bool bInitializeByTile = false)
			: CellsBySlot(InCells), SlotByCell(InSlots), ComesBefore(InOrder)
		{
			CellsBySlot.Reset(bInitializeByTile ? 0 : NumCells);
			static_assert(Unvisited == -1, "0xFF requires an unvisited slot of -1");
			// 局部流场会在每块第一次读写之前，同时清理该块的积分和堆槽位。
			if (!bInitializeByTile)
			{
				SlotByCell.SetNumUninitialized(NumCells, EAllowShrinking::No);
				FMemory::Memset(SlotByCell.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(NumCells));
			}
		}

		bool IsEmpty() const { return CellsBySlot.IsEmpty(); }
		bool IsUnvisited(int32 Cell) const { return SlotByCell[Cell] == Unvisited; }
		bool IsClosed(int32 Cell) const { return SlotByCell[Cell] == Closed; }
		int32 PeekMin() const { return CellsBySlot[0]; }

		/** 调用前须写完本格的分数。关闭的格子由搜索算法在扩展邻居时跳过。 */
		void PushOrDecrease(int32 Cell)
		{
			checkSlow(!IsClosed(Cell));
			int32 Slot = SlotByCell[Cell];
			if (Slot == Unvisited)
			{
				Slot = CellsBySlot.AddUninitialized();
			}
			while (Slot > 0)
			{
				const int32 ParentSlot = (Slot - 1) / 2;
				const int32 ParentCell = CellsBySlot[ParentSlot];
				if (!ComesBefore(Cell, ParentCell))
				{
					break;
				}
				Place(Slot, ParentCell);
				Slot = ParentSlot;
			}
			Place(Slot, Cell);
		}

		/** 取出最小格并关闭。尾格从堆顶向下寻找空位，每次移动同步更新反向索引。 */
		int32 PopMin()
		{
			checkSlow(!IsEmpty());
			const int32 MinCell = PeekMin();
			const int32 TailCell = CellsBySlot.Pop(EAllowShrinking::No);
			SlotByCell[MinCell] = Closed;
			if (IsEmpty())
			{
				return MinCell;
			}

			int32 Slot = 0;
			const int32 Count = CellsBySlot.Num();
			while (Slot < Count / 2)
			{
				const int32 Left = Slot * 2 + 1;
				const int32 Right = Left + 1;
				int32 Best = Left;
				if (Right < Count && ComesBefore(CellsBySlot[Right], CellsBySlot[Left]))
				{
					Best = Right;
				}
				const int32 ChildCell = CellsBySlot[Best];
				if (!ComesBefore(ChildCell, TailCell))
				{
					break;
				}
				Place(Slot, ChildCell);
				Slot = Best;
			}
			Place(Slot, TailCell);
			return MinCell;
		}

	private:
		static constexpr int32 Unvisited = INDEX_NONE;
		static constexpr int32 Closed = -2;
		TArray<int32>& CellsBySlot;
		TArray<int32>& SlotByCell;
		TOrder ComesBefore;

		void Place(int32 Slot, int32 Cell)
		{
			CellsBySlot[Slot] = Cell;
			SlotByCell[Cell] = Slot;
		}
	};

	using FFlowCellHeap = TIndexedCellHeap<FFlowCellOrder>;
	using FTacticalCellHeap = TIndexedCellHeap<FTacticalCellOrder>;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

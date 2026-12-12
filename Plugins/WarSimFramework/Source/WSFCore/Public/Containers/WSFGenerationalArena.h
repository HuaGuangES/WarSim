// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Algo/BinarySearch.h"
#include "Templates/Greater.h"

/**
 * @file WSFGenerationalArena.h
 * @brief 零内存碎片、防 ABA 悬垂引用且严格保序遍历的确定性世代对象池模板。
 *
 * 适用场景：
 * 配合通过 WSFHandleTypes.h 宏（WSF_IMPLEMENT_ID_HANDLE_BODY / WSF_IMPLEMENT_RAW_ID_HANDLE_BODY）
 * 在各领域模块中声明的强类型世代句柄，管理运行期存在动态增删的仿真对象，兼具以下三大工程优势：
 * 1. O(1) 句柄随机访问与 O(1) 销毁回收，稳定容量后全程零堆内存重分配；
 * 2. 槽位回收时自动递增 Generation 世代号，任何过期句柄调用 IsValidHandle / TryGet 均安全返回 false / nullptr；
 * 3. ForEachAlive 严格按槽位物理下标 [0 .. Capacity-1] 升序遍历，彻底杜绝无序容器导致的仿真结果漂移。
 *
 * @tparam TElement 托管的元素类型（支持默认构造与移动/赋值重置）
 * @tparam THandle  关联的强类型句柄类型（需满足 THandle(int32 Index, int32 Generation)、GetIndex()、GetGeneration() 契约）
 */
template <typename TElement, typename THandle>
class TWSFGenerationalArena
{
private:
	struct FSlot
	{
		TElement Element{};
		/** 活跃槽位从世代 1 起步（与静态直填句柄的 Generation=0 自然区分）。 */
		int32 Generation = 1;
		bool bAllocated = false;
	};

public:
	TWSFGenerationalArena() = default;

	/** 预留底层连续槽位与空闲栈内存，避免战斗中途扩容。 */
	void Reserve(int32 ExpectedCapacity)
	{
		Slots.Reserve(ExpectedCapacity);
		FreeIndices.Reserve(ExpectedCapacity);
	}

	/**
	 * 清空所有存活元素：
	 * 注意：为防止清空前后外部残留的旧句柄与新分配对象发生 ABA 碰撞，
	 * 默认仅标记已有槽位为未分配并递增其 Generation，保留历史世代水位；
	 * 若需彻底释放底层内存并重置回初始帧基态（如重新开局），传入 bResetGenerationsAndShrink = true。
	 */
	void Reset(bool bResetGenerationsAndShrink = false)
	{
		if (bResetGenerationsAndShrink)
		{
			Slots.Reset();
			FreeIndices.Reset();
			AliveCount = 0;
			return;
		}

		FreeIndices.Reset();
		// 逆序压入空闲栈，使得下次 Pop 时优先复用低序号槽位（索引 0, 1, 2...），最大化 CPU 缓存局部性且保证分配序号最小确定
		for (int32 SlotIdx = Slots.Num() - 1; SlotIdx >= 0; --SlotIdx)
		{
			FSlot& Slot = Slots[SlotIdx];
			if (Slot.bAllocated)
			{
				Slot.Element = TElement{};
				Slot.bAllocated = false;
				IncrementGenerationSafe(Slot.Generation);
			}
			FreeIndices.Add(SlotIdx);
		}
		AliveCount = 0;
	}

	/**
	 * 分配一个槽位并原地构造/初始化元素，返回带当前世代号的强类型句柄。
	 * @param OutElementPtr 可选输出新分配元素的可变指针，方便调用方继续填充字段
	 */
	template <typename... TArgs>
	THandle Emplace(TElement** OutElementPtr, TArgs&&... Args)
	{
		int32 ChosenIndex = INDEX_NONE;
		if (FreeIndices.Num() > 0)
		{
			ChosenIndex = FreeIndices.Pop(EAllowShrinking::No);
		}
		else
		{
			ChosenIndex = Slots.AddDefaulted();
		}

		FSlot& Slot = Slots[ChosenIndex];
		Slot.Element = TElement(Forward<TArgs>(Args)...);
		Slot.bAllocated = true;
		++AliveCount;

		if (OutElementPtr != nullptr)
		{
			*OutElementPtr = &Slot.Element;
		}

		return THandle(ChosenIndex, Slot.Generation);
	}

	/** 简化版分配接口：默认构造一个新元素并返回其强类型句柄。 */
	THandle Allocate(TElement** OutElementPtr = nullptr)
	{
		return Emplace(OutElementPtr);
	}

	/** 拷贝/移动插入一个现成元素并返回其强类型句柄。 */
	THandle Insert(TElement InElement)
	{
		return Emplace(nullptr, MoveTemp(InElement));
	}

	/**
	 * 销毁并回收指定句柄对应的对象槽位：
	 * - 若句柄已失效或世代不匹配（二次释放 / 悬垂句柄），安全返回 false，不破坏新住户数据；
	 * - 成功释放时重置槽位数据并递增 Generation，同时保持 FreeIndices 优先弹出最小空闲索引的确定性策略。
	 */
	bool Release(THandle Handle)
	{
		if (!IsValidHandle(Handle))
		{
			return false;
		}

		const int32 SlotIdx = Handle.GetIndex();
		FSlot& Slot = Slots[SlotIdx];
		Slot.Element = TElement{};
		Slot.bAllocated = false;
		IncrementGenerationSafe(Slot.Generation);
		--AliveCount;

		// 维护空闲栈降序排列（栈顶始终是最小的空闲槽位索引），确保任意增删序列后下次分配的槽位索引严格唯一且紧凑靠前
		const int32 InsertPos = Algo::LowerBound(FreeIndices, SlotIdx, TGreater<int32>());
		FreeIndices.Insert(SlotIdx, InsertPos);
		return true;
	}

	/** 校验句柄是否指向当前存活且世代精确匹配的对象。 */
	bool IsValidHandle(THandle Handle) const
	{
		if (!Handle.IsValid())
		{
			return false;
		}
		const int32 SlotIdx = Handle.GetIndex();
		if (!Slots.IsValidIndex(SlotIdx))
		{
			return false;
		}
		const FSlot& Slot = Slots[SlotIdx];
		return Slot.bAllocated && (Slot.Generation == Handle.GetGeneration());
	}

	/** 尝试通过句柄安全获取可变元素指针；句柄无效或已过期时返回 nullptr。 */
	TElement* TryGet(THandle Handle)
	{
		return IsValidHandle(Handle) ? &Slots[Handle.GetIndex()].Element : nullptr;
	}

	/** 尝试通过句柄安全获取只读元素指针；句柄无效或已过期时返回 nullptr。 */
	const TElement* TryGet(THandle Handle) const
	{
		return IsValidHandle(Handle) ? &Slots[Handle.GetIndex()].Element : nullptr;
	}

	/** 断言句柄必定有效并返回元素引用（仅在明确已验证生命周期的热路径使用）。 */
	TElement& GetChecked(THandle Handle)
	{
		check(IsValidHandle(Handle));
		return Slots[Handle.GetIndex()].Element;
	}

	const TElement& GetChecked(THandle Handle) const
	{
		check(IsValidHandle(Handle));
		return Slots[Handle.GetIndex()].Element;
	}

	/** 当前池中存活元素总数。 */
	int32 NumAlive() const { return AliveCount; }

	/** 底层槽位数组高水位容量（含已回收空闲槽位）。 */
	int32 GetMaxSlotSpan() const { return Slots.Num(); }

	/**
	 * 确定性保序可变遍历：严格按照底层槽位索引 [0 .. Slots.Num()-1] 升序访问所有存活对象。
	 * 回调函数签名形如：void(THandle Handle, TElement& Element)
	 */
	template <typename TVisitor>
	void ForEachAlive(TVisitor&& Visitor)
	{
		const int32 NumSlots = Slots.Num();
		for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
		{
			FSlot& Slot = Slots[SlotIdx];
			if (Slot.bAllocated)
			{
				Visitor(THandle(SlotIdx, Slot.Generation), Slot.Element);
			}
		}
	}

	/**
	 * 确定性保序只读遍历：严格按照底层槽位索引 [0 .. Slots.Num()-1] 升序访问所有存活对象。
	 * 回调函数签名形如：void(THandle Handle, const TElement& Element)
	 */
	template <typename TVisitor>
	void ForEachAlive(TVisitor&& Visitor) const
	{
		const int32 NumSlots = Slots.Num();
		for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
		{
			const FSlot& Slot = Slots[SlotIdx];
			if (Slot.bAllocated)
			{
				Visitor(THandle(SlotIdx, Slot.Generation), Slot.Element);
			}
		}
	}

private:
	static void IncrementGenerationSafe(int32& InOutGen)
	{
		if (InOutGen >= MAX_int32 - 1)
		{
			InOutGen = 1;
		}
		else
		{
			++InOutGen;
		}
	}

private:
	TArray<FSlot> Slots;
	/** 保持降序排列的空闲槽位栈（Pop O(1) 始终弹出当前最小空闲下标）。 */
	TArray<int32> FreeIndices;
	int32 AliveCount = 0;
};

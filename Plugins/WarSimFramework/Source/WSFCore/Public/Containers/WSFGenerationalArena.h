// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Algo/BinarySearch.h"
#include "Determinism/WSFChecksum.h"
#include "Serialization/Archive.h"
#include "Templates/Greater.h"
#include "Templates/MemoryOps.h"
#include "Templates/TypeCompatibleBytes.h"

/**
 * @file WSFGenerationalArena.h
 * @brief 零内存碎片、防 ABA 悬垂引用、原位构造/即时析构且原生支持存读档的确定性世代对象池（又名 SlotMap / Generational Pool）。
 *
 * 适用场景：
 * 配合通过 WSFHandleTypes.h 宏（WSF_IMPLEMENT_ID_HANDLE_BODY / WSF_IMPLEMENT_RAW_ID_HANDLE_BODY）
 * 在各领域模块中声明的强类型世代句柄，管理运行期动态增删且被外部跨帧引用的仿真对象，具备四大核心能力：
 * 1. O(1) 句柄寻址与 O(1) 销毁回收，不向外暴露易因扩容悬垂的二级裸指针；
 * 2. 底层采用 TTypeCompatibleBytes 未初始化对齐槽位：Reserve 零构造开销，Emplace 仅一次原位 Placement New，Release 当帧立即析构；
 * 3. 槽位回收自动递增 Generation 世代号，彻底根除下标复用的 ABA 张冠李戴 Bug，且 ForEachAlive 严格按物理槽位升序遍历；
 * 4. 原生支持 FArchive 紧凑存读档序列化（空槽位不写元素负载、读档自动重建降序空闲栈）与 FWSFChecksum 状态指纹校验。
 *
 * @tparam TElement 托管的元素类型（使用 Emplace 带参构造时甚至无需提供默认构造函数）
 * @tparam THandle  关联的强类型句柄类型（需满足 THandle(int32 Index, int32 Generation)、GetIndex()、GetGeneration()、IsValid() 契约）
 */
template <typename TElement, typename THandle>
class TWSFGenerationalArena
{
private:
	/**
	 * 单个物理槽位：内部使用对齐裸字节块延迟管理 TElement 生命周期，完整遵循 C++ Rule of Five，
	 * 确保底层 TArray 扩容搬家及整个对象池深拷贝快照（Rollback / Snapshot）100% 内存安全。
	 */
	struct FSlot
	{
		TTypeCompatibleBytes<TElement> Storage;
		/** 活跃槽位从世代 1 起步（与静态配表直填句柄的 Generation=0 自然区分）。 */
		int32 Generation = 1;
		bool bAllocated = false;

		FSlot() = default;

		~FSlot()
		{
			DestroyIfAllocated();
		}

		FSlot(const FSlot& Other)
			: Generation(Other.Generation)
			, bAllocated(false)
		{
			if (Other.bAllocated)
			{
				ConstructInPlace(*Other.GetPtr());
			}
		}

		FSlot(FSlot&& Other) noexcept
			: Generation(Other.Generation)
			, bAllocated(false)
		{
			if (Other.bAllocated)
			{
				ConstructInPlace(MoveTemp(*Other.GetPtr()));
				Other.DestroyIfAllocated();
			}
		}

		FSlot& operator=(const FSlot& Other)
		{
			if (this != &Other)
			{
				DestroyIfAllocated();
				Generation = Other.Generation;
				if (Other.bAllocated)
				{
					ConstructInPlace(*Other.GetPtr());
				}
			}
			return *this;
		}

		FSlot& operator=(FSlot&& Other) noexcept
		{
			if (this != &Other)
			{
				DestroyIfAllocated();
				Generation = Other.Generation;
				if (Other.bAllocated)
				{
					ConstructInPlace(MoveTemp(*Other.GetPtr()));
					Other.DestroyIfAllocated();
				}
			}
			return *this;
		}

		FORCEINLINE TElement* GetPtr()
		{
			return Storage.GetTypedPtr();
		}

		FORCEINLINE const TElement* GetPtr() const
		{
			return Storage.GetTypedPtr();
		}

		template <typename... TArgs>
		TElement& ConstructInPlace(TArgs&&... Args)
		{
			check(!bAllocated);
			TElement* Constructed = new (static_cast<void*>(Storage.GetTypedPtr())) TElement(Forward<TArgs>(Args)...);
			bAllocated = true;
			return *Constructed;
		}

		void DestroyIfAllocated()
		{
			if (bAllocated)
			{
				DestructItem(Storage.GetTypedPtr());
				bAllocated = false;
			}
		}
	};

	/** RAII 遍历重入锁：防止在 ForEachAlive 回调中途触发扩容搬家或违规结构改写导致引用悬垂。 */
	struct FScopedIterationGuard
	{
		int32& DepthRef;
		explicit FScopedIterationGuard(int32& InDepthRef) : DepthRef(InDepthRef) { ++DepthRef; }
		~FScopedIterationGuard() { --DepthRef; }
	};

public:
	TWSFGenerationalArena() = default;
	~TWSFGenerationalArena() = default;
	TWSFGenerationalArena(const TWSFGenerationalArena& Other)
		: Slots(Other.Slots)
		, FreeIndices(Other.FreeIndices)
		, AliveCount(Other.AliveCount)
		, ActiveIterationDepth(0)
	{
	}
	TWSFGenerationalArena(TWSFGenerationalArena&& Other) noexcept
		: Slots(MoveTemp(Other.Slots))
		, FreeIndices(MoveTemp(Other.FreeIndices))
		, AliveCount(Other.AliveCount)
		, ActiveIterationDepth(0)
	{
		Other.AliveCount = 0;
	}
	TWSFGenerationalArena& operator=(const TWSFGenerationalArena& Other)
	{
		if (this != &Other)
		{
			checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在遍历期间覆盖赋值对象池！"));
			Slots = Other.Slots;
			FreeIndices = Other.FreeIndices;
			AliveCount = Other.AliveCount;
		}
		return *this;
	}
	TWSFGenerationalArena& operator=(TWSFGenerationalArena&& Other) noexcept
	{
		if (this != &Other)
		{
			checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在遍历期间移动赋值对象池！"));
			Slots = MoveTemp(Other.Slots);
			FreeIndices = MoveTemp(Other.FreeIndices);
			AliveCount = Other.AliveCount;
			Other.AliveCount = 0;
		}
		return *this;
	}

	/** 预留底层连续槽位与空闲栈容量（零 TElement 构造开销，避免战斗中途扩容）。 */
	void Reserve(int32 ExpectedCapacity)
	{
		checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在 ForEachAlive 遍历期间调用 Reserve！"));
		Slots.Reserve(ExpectedCapacity);
		FreeIndices.Reserve(ExpectedCapacity);
	}

	/**
	 * 清空所有存活元素：
	 * - 默认 bResetGenerationsAndShrink = false：立即析构所有存活元素并递增其槽位 Generation，保留历史世代水位防跨阶段 ABA 冲突；
	 * - bResetGenerationsAndShrink = true：彻底释放底层内存并将世代状态归零（适用于整局销毁或读档前清理）。
	 */
	void Reset(bool bResetGenerationsAndShrink = false)
	{
		checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在 ForEachAlive 遍历期间调用 Reset！"));

		if (bResetGenerationsAndShrink)
		{
			Slots.Reset();
			FreeIndices.Reset();
			AliveCount = 0;
			return;
		}

		FreeIndices.Reset();
		// 逆序压入空闲栈，使得下次 Pop 时始终优先弹出最小编号槽位（0, 1, 2...），最大化缓存局部性
		for (int32 SlotIdx = Slots.Num() - 1; SlotIdx >= 0; --SlotIdx)
		{
			FSlot& Slot = Slots[SlotIdx];
			if (Slot.bAllocated)
			{
				Slot.DestroyIfAllocated();
				IncrementGenerationSafe(Slot.Generation);
			}
			FreeIndices.Add(SlotIdx);
		}
		AliveCount = 0;
	}

	/**
	 * 分配最小空闲槽位并【原位一次构造】新元素，返回带世代号的强类型句柄。
	 * 注意：故意不向外返回裸指针参数，防止调用方跨多次分配缓存指针而在 TArray 扩容时产生悬垂野指针。
	 */
	template <typename... TArgs>
	THandle Emplace(TArgs&&... Args)
	{
		checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在 ForEachAlive 遍历期间调用 Emplace（可能引发扩容导致遍历引用悬垂）！"));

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
		Slot.ConstructInPlace(Forward<TArgs>(Args)...);
		++AliveCount;

		return THandle(ChosenIndex, Slot.Generation);
	}

	/** 默认构造一个新元素并返回其强类型句柄。 */
	THandle Allocate()
	{
		return Emplace();
	}

	/**
	 * 默认构造一个新元素并立即通过单次闭包安全初始化其字段，返回强类型句柄。
	 * 用法示例：`const auto Id = Arena.AllocateWith([](FWSFObstacleId H, FObstacle& Obs) { Obs.HP = 500; });`
	 */
	template <typename TInitializer>
	THandle AllocateWith(TInitializer&& Initializer)
	{
		const THandle NewHandle = Emplace();
		Initializer(NewHandle, *Slots[NewHandle.GetIndex()].GetPtr());
		return NewHandle;
	}

	/** 拷贝或移动插入一个现成元素并返回其强类型句柄。 */
	THandle Insert(TElement InElement)
	{
		return Emplace(MoveTemp(InElement));
	}

	/**
	 * 立即析构并回收指定句柄对应的对象槽位：
	 * - 若句柄已失效或世代不匹配（二次释放 / 悬垂旧句柄），安全返回 false，绝不误伤复用该槽位的新对象；
	 * - 成功释放时立即执行 ~TElement() 并递增 Generation，同时维护 FreeIndices 严格降序排列。
	 */
	bool Release(THandle Handle)
	{
		checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在 ForEachAlive 遍历期间调用 Release，批量条件清理请使用 ReleaseIf！"));

		if (!IsValidHandle(Handle))
		{
			return false;
		}

		const int32 SlotIdx = Handle.GetIndex();
		FSlot& Slot = Slots[SlotIdx];
		Slot.DestroyIfAllocated();
		IncrementGenerationSafe(Slot.Generation);
		--AliveCount;

		const int32 InsertPos = Algo::LowerBound(FreeIndices, SlotIdx, TGreater<int32>());
		FreeIndices.Insert(SlotIdx, InsertPos);
		return true;
	}

	/**
	 * 单趟确定性批量条件回收：按物理槽位 [0 .. Slots.Num()-1] 升序检查所有存活对象，
	 * 对 Predicate(THandle, const TElement&) 返回 true 的对象立即析构、递增世代号并重建降序空闲栈，返回本次回收总数。
	 */
	template <typename TPredicate>
	int32 ReleaseIf(TPredicate&& ShouldRelease)
	{
		checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在 ForEachAlive 遍历期间嵌套调用 ReleaseIf！"));

		int32 ReleasedCount = 0;
		{
			FScopedIterationGuard Guard(ActiveIterationDepth);
			const int32 NumSlots = Slots.Num();
			for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
			{
				FSlot& Slot = Slots[SlotIdx];
				if (Slot.bAllocated)
				{
					const THandle Handle(SlotIdx, Slot.Generation);
					if (ShouldRelease(Handle, *Slot.GetPtr()))
					{
						Slot.DestroyIfAllocated();
						IncrementGenerationSafe(Slot.Generation);
						--AliveCount;
						++ReleasedCount;
					}
				}
			}
		}

		if (ReleasedCount > 0)
		{
			RebuildFreeIndicesDescending();
		}

		return ReleasedCount;
	}

	/** 校验句柄是否指向当前存活且世代精确匹配的对象（O(1) 寻址）。 */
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
		return IsValidHandle(Handle) ? Slots[Handle.GetIndex()].GetPtr() : nullptr;
	}

	/** 尝试通过句柄安全获取只读元素指针；句柄无效或已过期时返回 nullptr。 */
	const TElement* TryGet(THandle Handle) const
	{
		return IsValidHandle(Handle) ? Slots[Handle.GetIndex()].GetPtr() : nullptr;
	}

	/** 断言句柄必定有效并返回元素引用（仅在明确已验证生命周期的热路径使用）。 */
	TElement& GetChecked(THandle Handle)
	{
		check(IsValidHandle(Handle));
		return *Slots[Handle.GetIndex()].GetPtr();
	}

	const TElement& GetChecked(THandle Handle) const
	{
		check(IsValidHandle(Handle));
		return *Slots[Handle.GetIndex()].GetPtr();
	}

	/** 当前池中存活元素总数。 */
	int32 NumAlive() const { return AliveCount; }

	/** 底层槽位数组高水位跨度（含已回收空闲槽位）。 */
	int32 GetMaxSlotSpan() const { return Slots.Num(); }

	/**
	 * 确定性保序可变遍历：严格按照底层槽位索引 [0 .. Slots.Num()-1] 升序访问所有存活对象。
	 * 回调签名：void(THandle Handle, TElement& Element)
	 */
	template <typename TVisitor>
	void ForEachAlive(TVisitor&& Visitor)
	{
		FScopedIterationGuard Guard(ActiveIterationDepth);
		const int32 NumSlots = Slots.Num();
		for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
		{
			FSlot& Slot = Slots[SlotIdx];
			if (Slot.bAllocated)
			{
				Visitor(THandle(SlotIdx, Slot.Generation), *Slot.GetPtr());
			}
		}
	}

	/**
	 * 确定性保序只读遍历：严格按照底层槽位索引 [0 .. Slots.Num()-1] 升序访问所有存活对象。
	 * 回调签名：void(THandle Handle, const TElement& Element)
	 */
	template <typename TVisitor>
	void ForEachAlive(TVisitor&& Visitor) const
	{
		FScopedIterationGuard Guard(ActiveIterationDepth);
		const int32 NumSlots = Slots.Num();
		for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
		{
			const FSlot& Slot = Slots[SlotIdx];
			if (Slot.bAllocated)
			{
				Visitor(THandle(SlotIdx, Slot.Generation), *Slot.GetPtr());
			}
		}
	}

	/**
	 * 紧凑确定性存读档序列化（要求 TElement 支持 `FArchive& operator<<`）：
	 * - 写档：完整保存每个槽位的 Generation 与占用标志，但【仅对存活槽位序列化 TElement 数据】；
	 * - 读档：原位还原所有槽位下标与 Generation（确保外部存档持有的全部句柄 100% 无缝对号），并自动重建降序 FreeIndices 与 AliveCount。
	 */
	void Serialize(FArchive& Ar)
	{
		checkf(ActiveIterationDepth == 0, TEXT("TWSFGenerationalArena: 禁止在遍历期间执行 Serialize！"));

		if (Ar.IsSaving())
		{
			int32 NumSlots = Slots.Num();
			Ar << NumSlots;
			for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
			{
				int32 SlotGen = Slots[SlotIdx].Generation;
				uint8 AllocatedFlag = Slots[SlotIdx].bAllocated ? 1 : 0;
				Ar << SlotGen;
				Ar << AllocatedFlag;
				if (AllocatedFlag != 0)
				{
					Ar << *Slots[SlotIdx].GetPtr();
				}
			}
		}
		else if (Ar.IsLoading())
		{
			Reset(/*bResetGenerationsAndShrink=*/true);

			int32 NumSlots = 0;
			Ar << NumSlots;
			check(NumSlots >= 0);

			Slots.SetNum(NumSlots);
			AliveCount = 0;

			for (int32 SlotIdx = 0; SlotIdx < NumSlots; ++SlotIdx)
			{
				int32 SlotGen = 1;
				uint8 AllocatedFlag = 0;
				Ar << SlotGen;
				Ar << AllocatedFlag;

				FSlot& Slot = Slots[SlotIdx];
				Slot.Generation = (SlotGen >= 1) ? SlotGen : 1;
				if (AllocatedFlag != 0)
				{
					TElement& LoadedElem = Slot.ConstructInPlace();
					Ar << LoadedElem;
					++AliveCount;
				}
			}

			RebuildFreeIndicesDescending();
		}
	}

	friend FArchive& operator<<(FArchive& Ar, TWSFGenerationalArena& Arena)
	{
		Arena.Serialize(Ar);
		return Ar;
	}

	/**
	 * 将对象池完整拓扑（存活数、各槽位世代水位、存活元素内容）按确定性物理槽位升序写入状态指纹。
	 * @param ElementHasher 形如 `void(FWSFChecksum& Checksum, THandle Handle, const TElement& Element)` 的哈希回调
	 */
	template <typename TElementHasher>
	void AppendChecksum(FWSFChecksum& Checksum, TElementHasher&& ElementHasher) const
	{
		Checksum.AddInt32(AliveCount);
		Checksum.AddInt32(Slots.Num());
		for (int32 SlotIdx = 0; SlotIdx < Slots.Num(); ++SlotIdx)
		{
			const FSlot& Slot = Slots[SlotIdx];
			Checksum.AddInt32(Slot.Generation);
			Checksum.AddBool(Slot.bAllocated);
			if (Slot.bAllocated)
			{
				ElementHasher(Checksum, THandle(SlotIdx, Slot.Generation), *Slot.GetPtr());
			}
		}
	}

private:
	void RebuildFreeIndicesDescending()
	{
		FreeIndices.Reset();
		FreeIndices.Reserve(FMath::Max(0, Slots.Num() - AliveCount));
		for (int32 SlotIdx = Slots.Num() - 1; SlotIdx >= 0; --SlotIdx)
		{
			if (!Slots[SlotIdx].bAllocated)
			{
				FreeIndices.Add(SlotIdx);
			}
		}
	}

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
	mutable int32 ActiveIterationDepth = 0;
};

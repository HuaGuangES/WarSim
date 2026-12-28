// Copyright WarSim Team. All Rights Reserved.

#include "Types/WSFTagValueMap.h"

#include "Algo/BinarySearch.h"
#include "Containers/ArrayView.h"
#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTagValueMap)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTagOrderingInternal
{
	/**
	 * 跨运行 100% 确定性的 GameplayTag 严格弱序比较：
	 * 注意：严禁使用 FName::FastLess（其比较的是运行时随机分配的 FNameComparisonIndex），
	 * 必须使用 LexicalLess 按标签全名的字符字典序比较，保证编辑器、无头测试与正式包顺序完全一致。
	 */
	FORCEINLINE bool TagLexicalLess(const FGameplayTag& Lhs, const FGameplayTag& Rhs)
	{
		return Lhs.GetTagName().LexicalLess(Rhs.GetTagName());
	}

	/** 反射或蓝图可以直接改写数组。严格升序同时保证标签唯一，并满足余额二分查询的前提。 */
	static bool HasValidResourceOrder(TConstArrayView<FWSFResourceEntry> Entries)
	{
		for (int32 Index = 0; Index < Entries.Num(); ++Index)
		{
			const FGameplayTag& Tag = Entries[Index].ResourceTag;
			if (!Tag.IsValid() || (Index > 0 && !TagLexicalLess(Entries[Index - 1].ResourceTag, Tag)))
			{
				return false;
			}
		}
		return true;
	}
}

// ============================================================================
// FWSFTagCountLedger 实现
// ============================================================================

int32 FWSFTagCountLedger::AddTag(const FGameplayTag& Tag, int32 DeltaCount)
{
	if (!Tag.IsValid() || DeltaCount <= 0)
	{
		return GetTagCount(Tag);
	}

	const int32 InsertIdx = Algo::LowerBoundBy(Entries, Tag, &FWSFTagCountEntry::Tag, &WSFTagOrderingInternal::TagLexicalLess);
	if (Entries.IsValidIndex(InsertIdx) && Entries[InsertIdx].Tag == Tag)
	{
		FWSFTagCountEntry& Existing = Entries[InsertIdx];
		if (Existing.Count > MAX_int32 - DeltaCount)
		{
			Existing.Count = MAX_int32;
		}
		else
		{
			Existing.Count += DeltaCount;
		}
		return Existing.Count;
	}

	FWSFTagCountEntry NewEntry;
	NewEntry.Tag = Tag;
	NewEntry.Count = DeltaCount;
	Entries.Insert(NewEntry, InsertIdx);
	return DeltaCount;
}

int32 FWSFTagCountLedger::RemoveTag(const FGameplayTag& Tag, int32 DeltaCount)
{
	if (!Tag.IsValid() || DeltaCount <= 0)
	{
		return GetTagCount(Tag);
	}

	const int32 FoundIdx = Algo::LowerBoundBy(Entries, Tag, &FWSFTagCountEntry::Tag, &WSFTagOrderingInternal::TagLexicalLess);
	if (!Entries.IsValidIndex(FoundIdx) || Entries[FoundIdx].Tag != Tag)
	{
		return 0;
	}

	FWSFTagCountEntry& Existing = Entries[FoundIdx];
	if (Existing.Count <= DeltaCount)
	{
		Entries.RemoveAt(FoundIdx, EAllowShrinking::No);
		return 0;
	}

	Existing.Count -= DeltaCount;
	return Existing.Count;
}

bool FWSFTagCountLedger::ClearTag(const FGameplayTag& Tag)
{
	if (!Tag.IsValid())
	{
		return false;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(Entries, Tag, &FWSFTagCountEntry::Tag, &WSFTagOrderingInternal::TagLexicalLess);
	if (Entries.IsValidIndex(FoundIdx) && Entries[FoundIdx].Tag == Tag)
	{
		Entries.RemoveAt(FoundIdx, EAllowShrinking::No);
		return true;
	}
	return false;
}

int32 FWSFTagCountLedger::GetTagCount(const FGameplayTag& Tag) const
{
	if (!Tag.IsValid())
	{
		return 0;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(Entries, Tag, &FWSFTagCountEntry::Tag, &WSFTagOrderingInternal::TagLexicalLess);
	if (Entries.IsValidIndex(FoundIdx) && Entries[FoundIdx].Tag == Tag)
	{
		return Entries[FoundIdx].Count;
	}
	return 0;
}

bool FWSFTagCountLedger::HasTagMatching(const FGameplayTag& ParentOrExactTag) const
{
	if (!ParentOrExactTag.IsValid())
	{
		return false;
	}

	for (const FWSFTagCountEntry& Entry : Entries)
	{
		if (Entry.Count > 0 && Entry.Tag.MatchesTag(ParentOrExactTag))
		{
			return true;
		}
	}
	return false;
}

FGameplayTagContainer FWSFTagCountLedger::BuildTagContainer() const
{
	FGameplayTagContainer OutContainer;
	for (const FWSFTagCountEntry& Entry : Entries)
	{
		if (Entry.Count > 0 && Entry.Tag.IsValid())
		{
			OutContainer.AddTag(Entry.Tag);
		}
	}
	return OutContainer;
}

void FWSFTagCountLedger::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(Entries.Num());
	for (const FWSFTagCountEntry& Entry : Entries)
	{
		Checksum.AddTag(Entry.Tag);
		Checksum.AddInt32(Entry.Count);
	}
}

// ============================================================================
// FWSFResourceLedger 实现
// ============================================================================

int64 FWSFResourceLedger::GetBalance(const FGameplayTag& ResourceTag) const
{
	if (!ResourceTag.IsValid())
	{
		return 0;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(Entries, ResourceTag, &FWSFResourceEntry::ResourceTag, &WSFTagOrderingInternal::TagLexicalLess);
	if (Entries.IsValidIndex(FoundIdx) && Entries[FoundIdx].ResourceTag == ResourceTag)
	{
		return Entries[FoundIdx].Amount;
	}
	return 0;
}

void FWSFResourceLedger::SetBalance(const FGameplayTag& ResourceTag, int64 NewValue)
{
	if (!ResourceTag.IsValid())
	{
		return;
	}

	const int32 InsertIdx = Algo::LowerBoundBy(Entries, ResourceTag, &FWSFResourceEntry::ResourceTag, &WSFTagOrderingInternal::TagLexicalLess);
	if (Entries.IsValidIndex(InsertIdx) && Entries[InsertIdx].ResourceTag == ResourceTag)
	{
		Entries[InsertIdx].Amount = NewValue;
		return;
	}

	FWSFResourceEntry NewEntry;
	NewEntry.ResourceTag = ResourceTag;
	NewEntry.Amount = NewValue;
	Entries.Insert(NewEntry, InsertIdx);
}

int64 FWSFResourceLedger::AddBalance(const FGameplayTag& ResourceTag, int64 Delta, bool bClampZero)
{
	if (!ResourceTag.IsValid())
	{
		return 0;
	}

	const int32 InsertIdx = Algo::LowerBoundBy(Entries, ResourceTag, &FWSFResourceEntry::ResourceTag, &WSFTagOrderingInternal::TagLexicalLess);
	int64* CurrentPtr = nullptr;
	if (Entries.IsValidIndex(InsertIdx) && Entries[InsertIdx].ResourceTag == ResourceTag)
	{
		CurrentPtr = &Entries[InsertIdx].Amount;
	}
	else
	{
		FWSFResourceEntry NewEntry;
		NewEntry.ResourceTag = ResourceTag;
		NewEntry.Amount = 0;
		Entries.Insert(NewEntry, InsertIdx);
		CurrentPtr = &Entries[InsertIdx].Amount;
	}

	int64& Current = *CurrentPtr;
	if (Delta > 0 && Current > TNumericLimits<int64>::Max() - Delta)
	{
		Current = TNumericLimits<int64>::Max();
	}
	else if (Delta < 0 && Current < TNumericLimits<int64>::Min() - Delta)
	{
		Current = TNumericLimits<int64>::Min();
	}
	else
	{
		Current += Delta;
	}

	if (bClampZero && Current < 0)
	{
		Current = 0;
	}
	return Current;
}

bool FWSFResourceLedger::CanAfford(const FGameplayTag& ResourceTag, int64 Cost) const
{
	if (Cost <= 0)
	{
		return true;
	}
	return GetBalance(ResourceTag) >= Cost;
}

bool FWSFResourceLedger::CanAffordAll(const FWSFResourceLedger& CostBundle) const
{
	// 同一标签的两笔开销可能各自可付、合计却超出余额。先检查双方结构，再逐项预检，失败不更改任一数组。
	if (!WSFTagOrderingInternal::HasValidResourceOrder(Entries)
		|| !WSFTagOrderingInternal::HasValidResourceOrder(CostBundle.Entries))
	{
		return false;
	}
	for (const FWSFResourceEntry& CostEntry : CostBundle.Entries)
	{
		if (CostEntry.Amount > 0 && GetBalance(CostEntry.ResourceTag) < CostEntry.Amount)
		{
			return false;
		}
	}
	return true;
}

bool FWSFResourceLedger::TrySpend(const FGameplayTag& ResourceTag, int64 Cost)
{
	if (Cost <= 0)
	{
		return true;
	}
	if (!CanAfford(ResourceTag, Cost))
	{
		return false;
	}
	AddBalance(ResourceTag, -Cost, true);
	return true;
}

bool FWSFResourceLedger::TrySpendAll(const FWSFResourceLedger& CostBundle)
{
	if (!CanAffordAll(CostBundle))
	{
		return false;
	}
	for (const FWSFResourceEntry& CostEntry : CostBundle.Entries)
	{
		if (CostEntry.Amount > 0)
		{
			AddBalance(CostEntry.ResourceTag, -CostEntry.Amount, true);
		}
	}
	return true;
}

void FWSFResourceLedger::AppendChecksum(FWSFChecksum& Checksum) const
{
	// 按实际存储顺序记录，保留既有指纹格式。这里不排序，避免掩盖手工填表时的顺序差异。
	Checksum.AddInt32(Entries.Num());
	for (const FWSFResourceEntry& Entry : Entries)
	{
		Checksum.AddTag(Entry.ResourceTag);
		Checksum.AddInt64(Entry.Amount);
	}
}

// ============================================================================
// FWSFAttributeModifier & FWSFAttributeSetData 实现
// ============================================================================

FWSFAttributeModifier FWSFAttributeModifier::MakeFlat(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InDelta,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::FlatAdd;
	Mod.Magnitude = InDelta;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	return Mod;
}

FWSFAttributeModifier FWSFAttributeModifier::MakePercentAdd(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InPercentDelta,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::PercentAdd;
	Mod.Magnitude = InPercentDelta;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	return Mod;
}

FWSFAttributeModifier FWSFAttributeModifier::MakeFinalMultiply(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InMultiplier,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::FinalMultiply;
	Mod.Magnitude = InMultiplier;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	return Mod;
}

FWSFAttributeModifier FWSFAttributeModifier::MakeFinalFlat(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InFinalDelta,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::FinalFlatAdd;
	Mod.Magnitude = InFinalDelta;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	return Mod;
}

FWSFAttributeModifier FWSFAttributeModifier::MakeClampMin(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InMinBound,
	int32 InPriority,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::ClampMin;
	Mod.Magnitude = InMinBound;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	Mod.Priority = InPriority;
	return Mod;
}

FWSFAttributeModifier FWSFAttributeModifier::MakeClampMax(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InMaxBound,
	int32 InPriority,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::ClampMax;
	Mod.Magnitude = InMaxBound;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	Mod.Priority = InPriority;
	return Mod;
}

FWSFAttributeModifier FWSFAttributeModifier::MakeOverride(
	const FGameplayTag& InSourceTag,
	const FGameplayTag& InAttributeTag,
	float InOverrideValue,
	int32 InPriority,
	int64 InExpireAtTick,
	int32 InModifierId)
{
	FWSFAttributeModifier Mod;
	Mod.SourceTag = InSourceTag;
	Mod.AttributeTag = InAttributeTag;
	Mod.Operation = EWSFModifierOp::Override;
	Mod.Magnitude = InOverrideValue;
	Mod.ExpireAtTick = InExpireAtTick;
	Mod.ModifierId = InModifierId;
	Mod.Priority = InPriority;
	return Mod;
}

void FWSFAttributeModifier::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddTag(SourceTag);
	Checksum.AddTag(AttributeTag);
	Checksum.AddUInt8(static_cast<uint8>(Operation));
	Checksum.AddFloat(Magnitude);
	Checksum.AddInt64(ExpireAtTick);
	Checksum.AddInt32(ModifierId);
	Checksum.AddInt32(Priority);
}

float FWSFAttributeSetData::GetBaseValue(const FGameplayTag& AttributeTag, float DefaultValue) const
{
	if (!AttributeTag.IsValid())
	{
		return DefaultValue;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(BaseEntries, AttributeTag, &FWSFAttributeBaseEntry::AttributeTag, &WSFTagOrderingInternal::TagLexicalLess);
	if (BaseEntries.IsValidIndex(FoundIdx) && BaseEntries[FoundIdx].AttributeTag == AttributeTag)
	{
		return BaseEntries[FoundIdx].BaseValue;
	}
	return DefaultValue;
}

void FWSFAttributeSetData::SetBaseValue(const FGameplayTag& AttributeTag, float Value)
{
	if (!AttributeTag.IsValid())
	{
		return;
	}

	const int32 InsertIdx = Algo::LowerBoundBy(BaseEntries, AttributeTag, &FWSFAttributeBaseEntry::AttributeTag, &WSFTagOrderingInternal::TagLexicalLess);
	if (BaseEntries.IsValidIndex(InsertIdx) && BaseEntries[InsertIdx].AttributeTag == AttributeTag)
	{
		BaseEntries[InsertIdx].BaseValue = Value;
		return;
	}

	FWSFAttributeBaseEntry NewEntry;
	NewEntry.AttributeTag = AttributeTag;
	NewEntry.BaseValue = Value;
	BaseEntries.Insert(NewEntry, InsertIdx);
}

bool FWSFAttributeSetData::HasAttribute(const FGameplayTag& AttributeTag) const
{
	if (!AttributeTag.IsValid())
	{
		return false;
	}

	const int32 FoundIdx = Algo::LowerBoundBy(BaseEntries, AttributeTag, &FWSFAttributeBaseEntry::AttributeTag, &WSFTagOrderingInternal::TagLexicalLess);
	return BaseEntries.IsValidIndex(FoundIdx) && BaseEntries[FoundIdx].AttributeTag == AttributeTag;
}

float FWSFAttributeSetData::EvaluateAttribute(
	const FGameplayTag& AttributeTag,
	TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
	float DefaultBaseValue,
	float MinClamp,
	int64 CurrentTick) const
{
	const float Base = GetBaseValue(AttributeTag, DefaultBaseValue);
	return EvaluateModifierStack(Base, AttributeTag, ActiveModifiers, MinClamp, CurrentTick);
}

float FWSFAttributeSetData::EvaluateModifierStack(
	float BaseValue,
	const FGameplayTag& AttributeTag,
	TConstArrayView<FWSFAttributeModifier> ActiveModifiers,
	float MinClamp,
	int64 CurrentTick)
{
	/** 按 Priority 升序排列的单层上下限钳制聚合桶（栈上内联分配，零堆内存开销）。 */
	struct FClampPriorityTier
	{
		int32 Priority = 0;
		bool bHasMin = false;
		bool bHasMax = false;
		/** 同优先级层内若同时出现矛盾的 ClampMin > ClampMax，记录最后一次压入栈的边界方向用于确定性平局决胜。 */
		bool bLastPushedWasMax = false;
		float MinBound = 0.0f;
		float MaxBound = 0.0f;
	};

	float SumFlat = 0.0f;
	float SumPercentAdd = 0.0f;
	float ProductFinalMult = 1.0f;
	float SumFinalFlat = 0.0f;

	bool bHasOverride = false;
	int32 BestOverridePriority = MIN_int32;
	float WinningOverrideValue = 0.0f;

	TArray<FClampPriorityTier, TInlineAllocator<8>> ClampTiers;
	auto FindOrInsertClampTier = [&ClampTiers](int32 InPriority) -> FClampPriorityTier&
	{
		const int32 InsertIdx = Algo::LowerBoundBy(ClampTiers, InPriority, &FClampPriorityTier::Priority);
		if (ClampTiers.IsValidIndex(InsertIdx) && ClampTiers[InsertIdx].Priority == InPriority)
		{
			return ClampTiers[InsertIdx];
		}
		FClampPriorityTier NewTier;
		NewTier.Priority = InPriority;
		ClampTiers.Insert(NewTier, InsertIdx);
		return ClampTiers[InsertIdx];
	};

	for (const FWSFAttributeModifier& Mod : ActiveModifiers)
	{
		if (Mod.AttributeTag != AttributeTag)
		{
			continue;
		}
		if (Mod.IsExpiredAtTick(CurrentTick))
		{
			continue;
		}

		switch (Mod.Operation)
		{
		case EWSFModifierOp::FlatAdd:
			SumFlat += Mod.Magnitude;
			break;
		case EWSFModifierOp::PercentAdd:
			SumPercentAdd += Mod.Magnitude;
			break;
		case EWSFModifierOp::FinalMultiply:
			ProductFinalMult *= Mod.Magnitude;
			break;
		case EWSFModifierOp::FinalFlatAdd:
			SumFinalFlat += Mod.Magnitude;
			break;
		case EWSFModifierOp::ClampMin:
		{
			FClampPriorityTier& Tier = FindOrInsertClampTier(Mod.Priority);
			Tier.MinBound = Tier.bHasMin ? FMath::Max(Tier.MinBound, Mod.Magnitude) : Mod.Magnitude;
			Tier.bHasMin = true;
			Tier.bLastPushedWasMax = false;
			break;
		}
		case EWSFModifierOp::ClampMax:
		{
			FClampPriorityTier& Tier = FindOrInsertClampTier(Mod.Priority);
			Tier.MaxBound = Tier.bHasMax ? FMath::Min(Tier.MaxBound, Mod.Magnitude) : Mod.Magnitude;
			Tier.bHasMax = true;
			Tier.bLastPushedWasMax = true;
			break;
		}
		case EWSFModifierOp::Override:
			// >= 保证同优先级时后压入栈的硬控覆写先压入栈的旧状态，顺序确定
			if (!bHasOverride || Mod.Priority >= BestOverridePriority)
			{
				bHasOverride = true;
				BestOverridePriority = Mod.Priority;
				WinningOverrideValue = Mod.Magnitude;
			}
			break;
		default:
			break;
		}
	}

	if (bHasOverride)
	{
		return FMath::Max(MinClamp, WinningOverrideValue);
	}

	const float FlatStage = BaseValue + SumFlat;
	const float PercentFactor = FMath::Max(0.0f, 1.0f + SumPercentAdd);
	const float ScaledStage = FlatStage * PercentFactor;
	const float MultipliedStage = ScaledStage * ProductFinalMult;
	float EvaluatedValue = MultipliedStage + SumFinalFlat;

	// 按 Priority 从低到高依次收紧/覆盖动态上下限约束
	for (const FClampPriorityTier& Tier : ClampTiers)
	{
		if (Tier.bHasMin && Tier.bHasMax)
		{
			if (Tier.MinBound <= Tier.MaxBound)
			{
				EvaluatedValue = FMath::Clamp(EvaluatedValue, Tier.MinBound, Tier.MaxBound);
			}
			else
			{
				// 同一优先级内保底高于封顶时，与 Override 规则一致，由后压入栈的一方胜出
				EvaluatedValue = Tier.bLastPushedWasMax ? Tier.MaxBound : Tier.MinBound;
			}
		}
		else if (Tier.bHasMin)
		{
			EvaluatedValue = FMath::Max(EvaluatedValue, Tier.MinBound);
		}
		else if (Tier.bHasMax)
		{
			EvaluatedValue = FMath::Min(EvaluatedValue, Tier.MaxBound);
		}
	}

	return FMath::Max(MinClamp, EvaluatedValue);
}

int32 FWSFAttributeSetData::PruneExpiredModifiers(TArray<FWSFAttributeModifier>& InOutModifiers, int64 CurrentTick)
{
	if (CurrentTick < 0 || InOutModifiers.IsEmpty())
	{
		return 0;
	}

	// RemoveAll 保序移动剩余元素（不使用 RemoveAtSwap），保证修饰器压栈相对顺序 100% 稳定不变
	return InOutModifiers.RemoveAll([CurrentTick](const FWSFAttributeModifier& Mod)
	{
		return Mod.IsExpiredAtTick(CurrentTick);
	});
}

int32 FWSFAttributeSetData::RemoveModifiersBySource(
	TArray<FWSFAttributeModifier>& InOutModifiers,
	const FGameplayTag& SourceTag,
	bool bExactMatchOnly)
{
	if (!SourceTag.IsValid() || InOutModifiers.IsEmpty())
	{
		return 0;
	}

	return InOutModifiers.RemoveAll([&SourceTag, bExactMatchOnly](const FWSFAttributeModifier& Mod)
	{
		return bExactMatchOnly ? (Mod.SourceTag == SourceTag) : Mod.SourceTag.MatchesTag(SourceTag);
	});
}

int32 FWSFAttributeSetData::RemoveModifierById(TArray<FWSFAttributeModifier>& InOutModifiers, int32 ModifierId)
{
	if (ModifierId == INDEX_NONE || InOutModifiers.IsEmpty())
	{
		return 0;
	}

	return InOutModifiers.RemoveAll([ModifierId](const FWSFAttributeModifier& Mod)
	{
		return Mod.ModifierId == ModifierId;
	});
}

void FWSFAttributeSetData::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(BaseEntries.Num());
	for (const FWSFAttributeBaseEntry& Entry : BaseEntries)
	{
		Checksum.AddTag(Entry.AttributeTag);
		Checksum.AddFloat(Entry.BaseValue);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

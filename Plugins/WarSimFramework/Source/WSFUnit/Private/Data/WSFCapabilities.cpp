// Copyright WarSim Team. All Rights Reserved.

#include "Data/WSFCapabilities.h"

#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCapabilitiesInternal
{
	/** 原生标签与固定能力位一一对应，按标签访问时才转换，不依赖运行时标签注册顺序。 */
	static EWSFCapability Resolve(FGameplayTag Tag)
	{
		if (Tag == WSFTags::Capability::Move)       return EWSFCapability::Move;
		if (Tag == WSFTags::Capability::Turn)       return EWSFCapability::Turn;
		if (Tag == WSFTags::Capability::Target)     return EWSFCapability::Target;
		if (Tag == WSFTags::Capability::Follow)     return EWSFCapability::Follow;
		if (Tag == WSFTags::Capability::Melee)      return EWSFCapability::Melee;
		if (Tag == WSFTags::Capability::Ranged)     return EWSFCapability::Ranged;
		if (Tag == WSFTags::Capability::MovingFire) return EWSFCapability::MovingFire;
		if (Tag == WSFTags::Capability::Charge)     return EWSFCapability::Charge;
		if (Tag == WSFTags::Capability::Brace)      return EWSFCapability::Brace;
		if (Tag == WSFTags::Capability::Shield)     return EWSFCapability::Shield;
		return EWSFCapability::None;
	}
}

void FWSFCapabilitySet::Initialize(const FWSFTroopTableRow& Row)
{
	ExtraBase.Reset();
	Granted.Reset();
	Disabled.Reset();
	BaseMask = EWSFCapability::Move | EWSFCapability::Turn | EWSFCapability::Target | EWSFCapability::Follow;

	if (!Row.bOverrideCapabilities)
	{
		// 兼容已有兵种表。只在这里根据旧字段补齐授权，行为规则不认识任何兵种行名。
		if (Row.bUseAttackModes)
		{
			for (const auto& Mode : Row.AttackModes)
			{
				BaseMask |= Mode.Trajectory == EWSFProjectileTrajectory::None ? EWSFCapability::Melee : EWSFCapability::Ranged;
			}
		}
		else
		{
			BaseMask |= Row.TrajectoryType == EWSFProjectileTrajectory::None ? EWSFCapability::Melee : EWSFCapability::Ranged;
		}
		if (Row.bIsMountedCavalry)
		{
			BaseMask |= EWSFCapability::Charge;
		}
		if (Row.TroopCategoryTag == WSFTags::Troop::Spear)
		{
			BaseMask |= EWSFCapability::Brace;
		}
	}
	for (const FGameplayTag& Tag : Row.Capabilities)
	{
		const auto Bit = WSFCapabilitiesInternal::Resolve(Tag);
		if (Bit == EWSFCapability::None)
		{
			ExtraBase.AddTag(Tag);
		}
		else
		{
			BaseMask |= Bit;
		}
	}

	OwnedMask = BaseMask;
	EnabledMask = BaseMask;
}

bool FWSFCapabilitySet::Has(FGameplayTag Tag) const
{
	const auto Bit = WSFCapabilitiesInternal::Resolve(Tag);
	return Bit == EWSFCapability::None
		? ExtraBase.HasTagExact(Tag) || Granted.HasTagExact(Tag)
		: EnumHasAllFlags(OwnedMask, Bit);
}

bool FWSFCapabilitySet::IsEnabled(FGameplayTag Tag) const
{
	const auto Bit = WSFCapabilitiesInternal::Resolve(Tag);
	return Bit == EWSFCapability::None
		? (ExtraBase.HasTagExact(Tag) || Granted.HasTagExact(Tag)) && !Disabled.HasTagExact(Tag)
		: CanUseAll(Bit);
}

bool FWSFCapabilitySet::ChangeSource(FWSFTagCountLedger& Sources, FGameplayTag Tag, bool bAdd)
{
	const int32 Count = Sources.GetTagCount(Tag);
	if (!Tag.IsValid() || (bAdd ? Count == MAX_int32 : Count == 0))
	{
		return false;
	}
	if (bAdd)
	{
		Sources.AddTag(Tag);
	}
	else
	{
		Sources.RemoveTag(Tag);
	}

	// 只更新变化的那一位。基础授权、临时授权和临时禁用不能互相抵消各自的引用计数。
	const auto Bit = WSFCapabilitiesInternal::Resolve(Tag);
	if (Bit != EWSFCapability::None)
	{
		if (EnumHasAllFlags(BaseMask, Bit) || Granted.HasTagExact(Tag))
		{
			OwnedMask |= Bit;
		}
		else
		{
			OwnedMask &= ~Bit;
		}
		EnabledMask &= ~Bit;
		if (!Disabled.HasTagExact(Tag))
		{
			EnabledMask |= OwnedMask & Bit;
		}
	}
	return true;
}

bool FWSFCapabilitySet::Grant(FGameplayTag Tag)
{
	return ChangeSource(Granted, Tag, true);
}

bool FWSFCapabilitySet::Revoke(FGameplayTag Tag)
{
	return ChangeSource(Granted, Tag, false);
}

bool FWSFCapabilitySet::Disable(FGameplayTag Tag)
{
	return ChangeSource(Disabled, Tag, true);
}

bool FWSFCapabilitySet::Enable(FGameplayTag Tag)
{
	return ChangeSource(Disabled, Tag, false);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

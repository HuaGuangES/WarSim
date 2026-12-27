// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Tags/WSFUnitTags.h"
#include "Types/WSFTagValueMap.h"

struct FWSFTroopTableRow;

/** 仅给内置动作做批量位测试。配置表与外部模块可直接使用 GameplayTag。 */
enum class EWSFCapability : uint16
{
	None       = 0,
	Move       = 1 << 0,
	Turn       = 1 << 1,
	Target     = 1 << 2,
	Follow     = 1 << 3,
	Melee      = 1 << 4,
	Ranged     = 1 << 5,
	MovingFire = 1 << 6,
	Charge     = 1 << 7,
	Brace      = 1 << 8,
	Shield     = 1 << 9
};

ENUM_CLASS_FLAGS(EWSFCapability);

/**
 * @file WSFCapabilities.h
 * @brief 单位能力快照。兵种与共有能力构成不可扣减的基础授权，装备、技能和禁用效果独立计数。
 * 内置能力使用位集合。项目增加的标签走同一接口，精确匹配，父标签不能代替一组细分授权。
 */
struct WSFUNIT_API FWSFCapabilitySet
{
	/** 开局或更换兵种时按当前行重建全部基础授权，同时清除上一名单位的临时来源。 */
	void Initialize(const FWSFTroopTableRow& Row);

	/** 拥有能力与暂时可用分别查询。能否真正执行还需判断目标、射程、地形等现场条件。 */
	bool Has(FGameplayTag Tag) const;
	bool IsEnabled(FGameplayTag Tag) const;
	bool CanUseAll(EWSFCapability Required) const { return EnumHasAllFlags(EnabledMask, Required); }

	/** 增减临时授予的一个来源。无效标签、重复撤销或计数溢出时返回 false。 */
	bool Grant(FGameplayTag Tag);
	bool Revoke(FGameplayTag Tag);

	/** 每个封禁来源分别配对。允许预先禁用尚未获得的能力，避免封禁期间装备切换绕过限制。 */
	bool Disable(FGameplayTag Tag);
	bool Enable(FGameplayTag Tag);

	/** 个人副本包含整队来源。只允许扣除超出共享计数的部分，防止个人解除整队限制。 */
	bool CanRemovePersonal(const FWSFCapabilitySet& Shared, FGameplayTag Tag, bool bGrant) const
	{
		return bGrant ? Granted.GetTagCount(Tag) > Shared.Granted.GetTagCount(Tag)
			: Disabled.GetTagCount(Tag) > Shared.Disabled.GetTagCount(Tag);
	}

private:
	/** 内置位的映射仅用于本进程内快速查询。序列化和项目接口仍然使用原生标签。 */
	EWSFCapability BaseMask = EWSFCapability::None;
	EWSFCapability OwnedMask = EWSFCapability::None;
	EWSFCapability EnabledMask = EWSFCapability::None;
	FWSFTagCountLedger ExtraBase;
	FWSFTagCountLedger Granted;
	FWSFTagCountLedger Disabled;

	bool ChangeSource(FWSFTagCountLedger& Sources, FGameplayTag Tag, bool bAdd);
};

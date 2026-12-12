// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NativeGameplayTags.h"

/**
 * @file WSFUnitTags.h
 * @brief 单位与技能数据契约层（WSFUnit）注册导出的分层嵌套原生 GameplayTags。
 * 涵盖移动介质类型、兵种战术分类、技能大类、可叠加状态标签与核心武将/部队属性标签。
 */
namespace WSFTags::MoveType
{
	/** 徒步步兵移动介质（WSF.MoveType.Infantry） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Infantry);
	/** 骑乘战马/坐骑移动介质（WSF.MoveType.Cavalry） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Cavalry);
	/** 两栖/水军移动介质（WSF.MoveType.Aquatic） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Aquatic);
	/** 重型攻城器械/辎重车移动介质（WSF.MoveType.Siege） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Siege);
}

namespace WSFTags::Troop
{
	/** 常规近战步兵（WSF.Troop.Infantry） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Infantry);
	/** 长柄反骑步兵（WSF.Troop.Spear） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Spear);
	/** 冲击/突击骑兵（WSF.Troop.Cavalry） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Cavalry);
	/** 远程投射部队（WSF.Troop.Ranged） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Ranged);
	/** 攻城器械部队（WSF.Troop.Siege） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Siege);
}

namespace WSFTags::Skill::Category
{
	/** 战前军师技（WSF.Skill.Category.AdvisorStratagem） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(AdvisorStratagem);
	/** 战中主动武将技（WSF.Skill.Category.HeroActive） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(HeroActive);
}

namespace WSFTags::State
{
	/** 隐蔽潜伏态（WSF.State.Concealed）：支持树林地形 + 军师技雾隐多源引用计数叠加 */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Concealed);
	/** 驻定结阵迎敌态（WSF.State.Braced）：大幅提升接地抗冲质量 */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Braced);
	/** 动摇溃逃态（WSF.State.Routing）：丧失阵型纪律与主动接战意愿 */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Routing);
	/** 冰冻/陷阵硬控定身态（WSF.State.Immobilized） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Immobilized);
}

namespace WSFTags::Attr::Hero
{
	/** 统率（WSF.Attr.Hero.Command） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Command);
	/** 武力（WSF.Attr.Hero.Martial） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Martial);
	/** 智力（WSF.Attr.Hero.Intellect） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Intellect);
	/** 最大生命值（WSF.Attr.Hero.MaxHealth） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MaxHealth);
	/** 基础攻击伤害（WSF.Attr.Hero.AttackDamage） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(AttackDamage);
	/** 护甲减伤值（WSF.Attr.Hero.Armor） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Armor);
	/** 基础移动速度 cm/s（WSF.Attr.Hero.MoveSpeed） */
	WSFUNIT_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveSpeed);
}

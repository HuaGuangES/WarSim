// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NativeGameplayTags.h"

/**
 * @file WSFGameplayTags.h
 * @brief WarSimFramework 核心层（WSFCore）导出的全局权威原生 GameplayTags 注册表。
 *
 * 设计规范：
 * 1. 统一消除环境层（WSFEnvironment）、单位层（WSFUnit）、战斗层（WSFBattle）与战略层（WSFCampaign）中
 *    脆弱的运行时字符串拼接或子串猜测，所有跨模块通用语义一律引用本命名空间下的强类型原生 Tag；
 * 2. 保持 100% 题材无关（Genre-Agnostic）：仅定义通用物理、移动、兵种职责、自然环境与基础属性维度，
 *    下游具体题材宿主项目（如三国、战国、奇幻历史）可在此层级树下自由扩展子标签。
 */
namespace WSFGameplayTags
{
	// --- 单位物理移动介质类型（决定地形通行代价表与涉水/攀爬规则） ---
	/** 徒步步兵移动类型 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Infantry);
	/** 骑乘战马/坐骑移动类型（平地高机动，深水/泥沼受限，可踏冰过河） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Cavalry);
	/** 两栖/水军移动类型 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Aquatic);
	/** 重型攻城器械/辎重车移动类型（大转弯半径，受斜坡与窄口通行半径严格限制） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Siege);

	// --- 兵种战术职能分类（用于战术 AI 评估、克制矩阵查询与阵型策略） ---
	/** 常规近战步兵（刀盾/重步） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Infantry);
	/** 长柄反骑步兵（长枪/戟兵，驻定结阵时具备极高接地抗冲质量壁垒） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Spear);
	/** 冲击/突击骑兵 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Cavalry);
	/** 远程投射部队（弓兵抛射 / 弩兵平射） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Ranged);
	/** 攻城器械部队（投石车 / 冲车 / 井阑） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Siege);

	// --- 基础地形原型标签 ---
	/** 开阔平原 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_Plain);
	/** 林地（提供隐蔽与远程遮挡，干燥时高度易燃） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_Forest);
	/** 浅滩/河床（减速涉水，严寒可结冰，上游决堤时作为洪峰行洪道） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_ShallowWater);
	/** 高台/坡地（提供居高临下射程与平射遮挡优势） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_HighPlateau);
	/** 焦土（火海燃尽后的惰性地表，单局内不再复燃） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_ScorchedEarth);

	// --- 地表物理/化学元素与瞬态冲击标签 ---
	/** 烈火（顺风蔓延、持续灼烧扣减士气、子夜动态发光照亮视野） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_Fire);
	/** 易燃火油（遇火爆燃并大幅延长燃烧时间） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_FlammableOil);
	/** 浓烟/水蒸气（水火交融产物，阻断远程直线索敌视线） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_DenseSmoke);
	/** 泥沼（暴雨或退水浸泡低洼地形成，大幅迟滞骑兵与重械移速） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_MudBog);
	/** 严寒冰封（冻结浅水表面供部队通行） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_FreezeIce);
	/** 洪水漫灌（灭火化烟、冲刷低洼单位） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_WaterFlood);
	/** 滚石/巨砾冲击（改变局部地形高程并砸碎冰面） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_BoulderShock);

	// --- 战场气象状态标签 ---
	/** 晴朗无云 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_Clear);
	/** 劲风/东风大作（显著加速顺风火势蔓延并影响抛射箭矢落点） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_EastGale);
	/** 倾盆暴雨（提高环境湿度抑制起火，软化低地泥沼） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_HeavyRain);
	/** 严寒暴雪（触发浅水河面结冰） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_FreezingSnow);
	/** 迷雾锁江（全局压缩白昼与夜间基础索敌视野半径） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_DenseFog);

	// --- 单局战斗生命周期阶段与技能大类标签 ---
	/** 战前阶段（布阵调整与释放军师技） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Phase_PreBattle);
	/** 战中交锋阶段（宏观行军结阵指令与释放武将技） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Phase_CombatActive);
	/** 胜负已分后的追击扩大战果阶段 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Phase_Pursuit);

	/** 战前军师技（侧重改写天时、地利、视野、全局阵法增益） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillCategory_AdvisorStratagem);
	/** 战中武将技（瞄准时触发 0.1x 战术子弹时间，侧重破阵冲击、范围杀伤与地形元素联动） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillCategory_HeroActive);

	// --- 军团/单位通用状态标签（配合 FWSFTagCountLedger 引用计数叠加使用） ---
	/** 隐蔽潜伏态（树林地形隐蔽、军师技雾隐等多源叠加） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Concealed);
	/** 驻定结阵迎敌态（大幅提升接地抗冲质量） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Braced);
	/** 动摇溃逃态（丧失阵型纪律与主动接战意愿） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Routing);
	/** 冰冻/陷阵硬控定身态 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(State_Immobilized);

	// --- 核心武将与战斗属性标签（配合 FWSFAttributeSetData 四阶段修饰器求值） ---
	/** 统率（影响麾下军团攻防加成、阵型维持力与压阵士气光环） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Command);
	/** 武力（影响武将单兵拼杀伤害、破阵冲击力与外功型武将技威力） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Martial);
	/** 智力（影响军师技策力上限、计略成功率与元素型技能持续时间/强度） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Intellect);
	/** 最大生命值/体魄上限 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_MaxHealth);
	/** 基础攻击伤害 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_AttackDamage);
	/** 护甲减伤值 */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Armor);
	/** 基础移动速度（cm/s） */
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_MoveSpeed);
}

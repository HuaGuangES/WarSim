// Copyright WarSim Team. All Rights Reserved.

#include "Tags/WSFGameplayTags.h"

/**
 * WarSimFramework 全局权威原生 GameplayTags 定义注册单元。
 * 所有标签统一挂载于顶层命名空间 "WSF.*" 之下，在模块加载阶段自动向 UGameplayTagsManager 注册。
 */
namespace WSFGameplayTags
{
	// 移动介质类型
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Infantry, "WSF.MoveType.Infantry");
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Cavalry,  "WSF.MoveType.Cavalry");
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Aquatic,  "WSF.MoveType.Aquatic");
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Siege,    "WSF.MoveType.Siege");

	// 兵种战术分类
	UE_DEFINE_GAMEPLAY_TAG(Troop_Infantry, "WSF.Troop.Infantry");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Spear,    "WSF.Troop.Spear");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Cavalry,  "WSF.Troop.Cavalry");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Ranged,   "WSF.Troop.Ranged");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Siege,    "WSF.Troop.Siege");

	// 基础地形原型
	UE_DEFINE_GAMEPLAY_TAG(Terrain_Plain,         "WSF.Terrain.Plain");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_Forest,        "WSF.Terrain.Forest");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_ShallowWater,  "WSF.Terrain.ShallowWater");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_HighPlateau,   "WSF.Terrain.HighPlateau");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_ScorchedEarth, "WSF.Terrain.ScorchedEarth");

	// 地表物理/化学元素与冲击状态
	UE_DEFINE_GAMEPLAY_TAG(Element_Fire,         "WSF.Element.Fire");
	UE_DEFINE_GAMEPLAY_TAG(Element_FlammableOil, "WSF.Element.FlammableOil");
	UE_DEFINE_GAMEPLAY_TAG(Element_DenseSmoke,   "WSF.Element.DenseSmoke");
	UE_DEFINE_GAMEPLAY_TAG(Element_MudBog,       "WSF.Element.MudBog");
	UE_DEFINE_GAMEPLAY_TAG(Element_FreezeIce,    "WSF.Element.FreezeIce");
	UE_DEFINE_GAMEPLAY_TAG(Element_WaterFlood,   "WSF.Element.WaterFlood");
	UE_DEFINE_GAMEPLAY_TAG(Element_BoulderShock, "WSF.Element.BoulderShock");

	// 战场气象状态
	UE_DEFINE_GAMEPLAY_TAG(Weather_Clear,        "WSF.Weather.Clear");
	UE_DEFINE_GAMEPLAY_TAG(Weather_EastGale,     "WSF.Weather.EastGale");
	UE_DEFINE_GAMEPLAY_TAG(Weather_HeavyRain,    "WSF.Weather.HeavyRain");
	UE_DEFINE_GAMEPLAY_TAG(Weather_FreezingSnow, "WSF.Weather.FreezingSnow");
	UE_DEFINE_GAMEPLAY_TAG(Weather_DenseFog,     "WSF.Weather.DenseFog");

	// 战局生命周期阶段与技能大类
	UE_DEFINE_GAMEPLAY_TAG(Phase_PreBattle,    "WSF.Phase.PreBattle");
	UE_DEFINE_GAMEPLAY_TAG(Phase_CombatActive, "WSF.Phase.CombatActive");
	UE_DEFINE_GAMEPLAY_TAG(Phase_Pursuit,      "WSF.Phase.Pursuit");

	UE_DEFINE_GAMEPLAY_TAG(SkillCategory_AdvisorStratagem, "WSF.Skill.Category.AdvisorStratagem");
	UE_DEFINE_GAMEPLAY_TAG(SkillCategory_HeroActive,       "WSF.Skill.Category.HeroActive");

	// 单位/军团通用状态标签
	UE_DEFINE_GAMEPLAY_TAG(State_Concealed,   "WSF.State.Concealed");
	UE_DEFINE_GAMEPLAY_TAG(State_Braced,      "WSF.State.Braced");
	UE_DEFINE_GAMEPLAY_TAG(State_Routing,     "WSF.State.Routing");
	UE_DEFINE_GAMEPLAY_TAG(State_Immobilized, "WSF.State.Immobilized");

	// 核心武将与单位属性
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Command,      "WSF.Attr.Hero.Command");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Martial,      "WSF.Attr.Hero.Martial");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Intellect,    "WSF.Attr.Hero.Intellect");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_MaxHealth,    "WSF.Attr.Hero.MaxHealth");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_AttackDamage, "WSF.Attr.Hero.AttackDamage");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Armor,        "WSF.Attr.Hero.Armor");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_MoveSpeed,    "WSF.Attr.Hero.MoveSpeed");
}

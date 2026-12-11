// Copyright WarSim Team. All Rights Reserved.

#include "Tags/WSFGameplayTags.h"

namespace WSFGameplayTags
{
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Infantry, "WSF.MoveType.Infantry");
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Cavalry,  "WSF.MoveType.Cavalry");
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Aquatic,  "WSF.MoveType.Aquatic");
	UE_DEFINE_GAMEPLAY_TAG(MoveType_Siege,    "WSF.MoveType.Siege");

	UE_DEFINE_GAMEPLAY_TAG(Troop_Infantry, "WSF.Troop.Infantry");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Spear,    "WSF.Troop.Spear");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Cavalry,  "WSF.Troop.Cavalry");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Ranged,   "WSF.Troop.Ranged");
	UE_DEFINE_GAMEPLAY_TAG(Troop_Siege,    "WSF.Troop.Siege");

	UE_DEFINE_GAMEPLAY_TAG(Terrain_Plain,         "WSF.Terrain.Plain");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_Forest,        "WSF.Terrain.Forest");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_ShallowWater,  "WSF.Terrain.ShallowWater");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_HighPlateau,   "WSF.Terrain.HighPlateau");
	UE_DEFINE_GAMEPLAY_TAG(Terrain_ScorchedEarth, "WSF.Terrain.ScorchedEarth");

	UE_DEFINE_GAMEPLAY_TAG(Element_Fire,         "WSF.Element.Fire");
	UE_DEFINE_GAMEPLAY_TAG(Element_FlammableOil, "WSF.Element.FlammableOil");
	UE_DEFINE_GAMEPLAY_TAG(Element_DenseSmoke,   "WSF.Element.DenseSmoke");
	UE_DEFINE_GAMEPLAY_TAG(Element_MudBog,       "WSF.Element.MudBog");
	UE_DEFINE_GAMEPLAY_TAG(Element_FreezeIce,    "WSF.Element.FreezeIce");
	UE_DEFINE_GAMEPLAY_TAG(Element_WaterFlood,   "WSF.Element.WaterFlood");
	UE_DEFINE_GAMEPLAY_TAG(Element_BoulderShock, "WSF.Element.BoulderShock");

	UE_DEFINE_GAMEPLAY_TAG(Weather_Clear,        "WSF.Weather.Clear");
	UE_DEFINE_GAMEPLAY_TAG(Weather_EastGale,     "WSF.Weather.EastGale");
	UE_DEFINE_GAMEPLAY_TAG(Weather_HeavyRain,    "WSF.Weather.HeavyRain");
	UE_DEFINE_GAMEPLAY_TAG(Weather_FreezingSnow, "WSF.Weather.FreezingSnow");
	UE_DEFINE_GAMEPLAY_TAG(Weather_DenseFog,     "WSF.Weather.DenseFog");

	UE_DEFINE_GAMEPLAY_TAG(Phase_PreBattle,    "WSF.Phase.PreBattle");
	UE_DEFINE_GAMEPLAY_TAG(Phase_CombatActive, "WSF.Phase.CombatActive");
	UE_DEFINE_GAMEPLAY_TAG(Phase_Pursuit,      "WSF.Phase.Pursuit");

	UE_DEFINE_GAMEPLAY_TAG(SkillCategory_AdvisorStratagem, "WSF.Skill.Category.AdvisorStratagem");
	UE_DEFINE_GAMEPLAY_TAG(SkillCategory_HeroActive,       "WSF.Skill.Category.HeroActive");

	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Command,      "WSF.Attr.Hero.Command");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Martial,      "WSF.Attr.Hero.Martial");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Intellect,    "WSF.Attr.Hero.Intellect");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_MaxHealth,    "WSF.Attr.Hero.MaxHealth");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_AttackDamage, "WSF.Attr.Hero.AttackDamage");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_Armor,        "WSF.Attr.Hero.Armor");
	UE_DEFINE_GAMEPLAY_TAG(Attr_Hero_MoveSpeed,    "WSF.Attr.Hero.MoveSpeed");
}

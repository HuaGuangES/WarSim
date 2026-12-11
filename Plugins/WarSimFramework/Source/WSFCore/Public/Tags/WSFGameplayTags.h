// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "NativeGameplayTags.h"

/**
 * Canonical native GameplayTags exported by WarSimFramework (WSFCore).
 * Eliminates fragile runtime string/substring guessing across Environment, Unit, Battle, and Campaign layers,
 * while still permitting downstream game projects to register additional custom sub-tags.
 */
namespace WSFGameplayTags
{
	// --- Movement Archetypes ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Infantry);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Cavalry);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Aquatic);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(MoveType_Siege);

	// --- Troop Combat Categories ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Infantry);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Spear);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Cavalry);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Ranged);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Troop_Siege);

	// --- Terrain Archetypes ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_Plain);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_Forest);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_ShallowWater);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_HighPlateau);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Terrain_ScorchedEarth);

	// --- Physical & Elemental Surface States ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_Fire);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_FlammableOil);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_DenseSmoke);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_MudBog);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_FreezeIce);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_WaterFlood);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Element_BoulderShock);

	// --- Weather States ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_Clear);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_EastGale);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_HeavyRain);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_FreezingSnow);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Weather_DenseFog);

	// --- Battle Lifecycle Phases & Skill Categories ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Phase_PreBattle);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Phase_CombatActive);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Phase_Pursuit);

	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillCategory_AdvisorStratagem);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(SkillCategory_HeroActive);

	// --- Core Hero & Unit Attributes ---
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Command);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Martial);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Intellect);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_MaxHealth);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_AttackDamage);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_Armor);
	WSFCORE_API UE_DECLARE_GAMEPLAY_TAG_EXTERN(Attr_Hero_MoveSpeed);
}

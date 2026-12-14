// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Data/WSFUnitHandleTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleContracts.h"

class UObject;
class UWSFSkillDataAsset;
class FWSFBattleSimulation;

/**
 * Self-contained output bundle produced by FWSFDemoBattleScenarioBuilder for launching
 * the signature M2 1,600-unit "博望河谷·水火决战" battle in PIE/Game or headless Automation Tests.
 */
struct WARSIM_API FWSFDemoScenarioPackage
{
	FWSFBattleInitContext InitContext;
	FWSFBattleField25D BattleField;
	TMap<FName, FWSFTroopTableRow> TroopTable;
	TMap<FName, FWSFHeroTableRow> HeroTable;
	TObjectPtr<UWSFElementReactionMatrix> ReactionMatrix = nullptr;

	/**
	 * Strong references to all runtime-constructed UObjects (skills, terrain profiles, rule config, reaction matrix).
	 * GameMode hosts should retain these in a UPROPERTY array to prevent garbage collection during long PIE sessions.
	 */
	TArray<TObjectPtr<UObject>> CreatedAssets;

	// --- Scenario Tactical Landmarks (World XY in cm) ---
	FVector2f CentralFordWorld2D = FVector2f(0.0f, 0.0f);
	FVector2f NorthernDamWorld2D = FVector2f(0.0f, 1650.0f);
	FVector2f BowangPineForestWorld2D = FVector2f(1350.0f, 0.0f);
};

/**
 * Zero-asset-setup procedural scenario factory constructing the playable M2 Historical-Romance
 * single-battle showcase ("博望河谷·水火决战" — ~1,600 soldiers + 4 Hero commanders) strictly via
 * public WarSimFramework APIs.
 */
class WARSIM_API FWSFDemoBattleScenarioBuilder
{
public:
	// --- Canonical Faction & Hero IDs ---
	static constexpr int32 LeftPlayerFactionValue = 1;
	static constexpr int32 RightEnemyFactionValue = 2;

	static constexpr int32 LeftStrategistHeroValue = 1;
	static constexpr int32 LeftMarshalHeroValue = 2;
	static constexpr int32 RightCommanderHeroValue = 3;
	static constexpr int32 RightVanguardHeroValue = 4;

	// --- Canonical Troop Archetype Row Names ---
	static const FName Row_HeavySpear;
	static const FName Row_ShieldInfantry;
	static const FName Row_HeavyCavalry;
	static const FName Row_Crossbowmen;
	static const FName Row_Longbowmen;

	// --- Canonical Terrain Palette Indices ---
	static constexpr uint8 PaletteIdx_Plain = 0;
	static constexpr uint8 PaletteIdx_PineForest = 1;
	static constexpr uint8 PaletteIdx_RiverFord = 2;
	static constexpr uint8 PaletteIdx_HighPlateau = 3;
	static constexpr uint8 PaletteIdx_ScorchedEarth = 4;

	// --- Left Strategist Skill Slot Indices ---
	static constexpr int32 StrategistSlot_BorrowEastWind = 0; // 奇策·借东风 (PreBattle)
	static constexpr int32 StrategistSlot_LayFireOil = 1;     // 奇策·铺设火油 (PreBattle)
	static constexpr int32 StrategistSlot_FreezeRiver = 2;    // 奇策·寒潮封河 (PreBattle)
	static constexpr int32 StrategistSlot_Firebreaker = 3;    // 武将技·烈火破军 (CombatActive)
	static constexpr int32 StrategistSlot_BreachDamFlood = 4; // 武将技·决堤水淹 (CombatActive)

	// --- Left Vanguard Marshal Skill Slot Indices ---
	static constexpr int32 MarshalSlot_RockslideBlock = 0;    // 武将技·滚石断道 (CombatActive)
	static constexpr int32 MarshalSlot_OverlordCleave = 1;    // 必杀技·霸王破阵 (CombatActive, RageCost = 45)

public:
	/** Builds the complete 1,600-soldier + 4-hero "博望河谷·水火决战" playable scenario package. */
	static void BuildBowangRiverValleyScenario(
		UObject* AssetOuter,
		FWSFDemoScenarioPackage& OutScenario,
		int32 RandomSeed = 20809);

	/**
	 * 在战斗仿真器初始化完毕后，向 WSFEnvironmentSimulator 注入博望河谷的初始水文/水坝/堤岸墙体与营地篝火光源状态。
	 * （空间高度场 WSFSpatial 不再持有水深与环境语义标志，二者彻底解耦。）
	 */
	static void ApplyBowangEnvironmentSetup(FWSFBattleSimulation& Sim);

	/** Constructs the 120x56 2.5D Bowang River Valley grid (cliffs, SC2 ramps, ford basin, reservoir basin, pine forest) and 5-entry terrain palette. */
	static void BuildBowangFieldAndTerrainPalette(
		UObject* AssetOuter,
		FWSFBattleField25D& OutField,
		TArray<TObjectPtr<UWSFTerrainProfile>>& OutTerrainPalette,
		TArray<TObjectPtr<UObject>>& OutCreatedAssets);

	/** Populates the 5 distinct historical-romance troop archetypes in OutTroopTable. */
	static void PopulateTroopTable(TMap<FName, FWSFTroopTableRow>& OutTroopTable);

	/** Constructs the pluggable soft battle rule policy configuring PreBattle vs CombatActive skill categories and tactical pacing. */
	static UWSFBattleRuleConfig* CreateDemoRuleConfig(UObject* AssetOuter, TArray<TObjectPtr<UObject>>& OutCreatedAssets);

	/** Constructs the elemental reaction matrix (including boulder/fire ice-shattering and oil ignition rules). */
	static UWSFElementReactionMatrix* CreateDemoReactionMatrix(UObject* AssetOuter, TArray<TObjectPtr<UObject>>& OutCreatedAssets);
};

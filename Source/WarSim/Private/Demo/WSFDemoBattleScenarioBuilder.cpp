// Copyright WarSim Team. All Rights Reserved.

#include "Demo/WSFDemoBattleScenarioBuilder.h"

#include "NativeGameplayTags.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "UObject/Package.h"

namespace WSFDemoTags
{
	// Terrain & Weather Tags
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Terrain_Plain, "WarSim.Terrain.Plain");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Terrain_PineForest, "WarSim.Terrain.Forest.Pine");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Terrain_RiverFord, "WarSim.Terrain.ShallowWater.Ford");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Terrain_HighPlateau, "WarSim.Terrain.HighPlateau");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Terrain_ScorchedEarth, "WarSim.Terrain.ScorchedEarth");

	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Weather_Clear, "WarSim.Weather.Clear");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Weather_FreezingSnow, "WarSim.Weather.FreezingSnow");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Weather_HeavyRain, "WarSim.Weather.HeavyRain");

	// Surface Element Tags
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Element_Fire, "WarSim.Element.Fire");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Element_FlammableOil, "WarSim.Element.Oil");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Element_DenseSmoke, "WarSim.Element.DenseSmoke");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Element_FreezeIce, "WarSim.Element.FreezeIce");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Element_BoulderShock, "WarSim.Element.BoulderShock");

	// Troop Archetype & Movement Tags
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Troop_Spear, "WarSim.Troop.Spear");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Troop_Infantry, "WarSim.Troop.Infantry");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Troop_Cavalry, "WarSim.Troop.Cavalry");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Troop_Archer, "WarSim.Troop.Archer");

	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_MoveType_Infantry, "WarSim.MoveType.Infantry");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_MoveType_Cavalry, "WarSim.MoveType.Cavalry");

	// Hero Attribute Tags
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Hero_Command, "WarSim.Attr.Hero.Command");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Hero_Martial, "WarSim.Attr.Hero.Martial");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Hero_MaxHealth, "WarSim.Attr.Hero.MaxHealth");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Hero_AttackDamage, "WarSim.Attr.Hero.AttackDamage");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Hero_Armor, "WarSim.Attr.Hero.Armor");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Attr_Hero_MoveSpeed, "WarSim.Attr.Hero.MoveSpeed");

	// Skill Category, Phase & Identity Tags
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_SkillCat_AdvisorStratagem, "WarSim.Skill.Category.AdvisorStratagem");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_SkillCat_HeroActive, "WarSim.Skill.Category.HeroActive");

	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Phase_PreBattle, "WarSim.Phase.PreBattleDeployment");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Phase_CombatActive, "WarSim.Phase.CombatActive");

	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_BorrowEastWind, "WarSim.Skill.Stratagem.BorrowEastWind");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_LayFireOil, "WarSim.Skill.Stratagem.LayFireOil");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_FreezeRiver, "WarSim.Skill.Stratagem.FreezeRiver");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_Firebreaker, "WarSim.Skill.Hero.Firebreaker");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_BreachDamFlood, "WarSim.Skill.Hero.BreachDamFlood");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_RockslideBlock, "WarSim.Skill.Hero.RockslideBlock");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Tag_Skill_OverlordCleave, "WarSim.Skill.Hero.OverlordCleave");
}

const FName FWSFDemoBattleScenarioBuilder::Row_HeavySpear(TEXT("HeavySpear"));
const FName FWSFDemoBattleScenarioBuilder::Row_ShieldInfantry(TEXT("ShieldInfantry"));
const FName FWSFDemoBattleScenarioBuilder::Row_HeavyCavalry(TEXT("HeavyCavalry"));
const FName FWSFDemoBattleScenarioBuilder::Row_Crossbowmen(TEXT("Crossbowmen"));
const FName FWSFDemoBattleScenarioBuilder::Row_Longbowmen(TEXT("Longbowmen"));

namespace WSFDemoBuilderInternal
{
	static UObject* ResolveSafeOuter(UObject* CandidateOuter)
	{
		return (CandidateOuter != nullptr) ? CandidateOuter : GetTransientPackage();
	}

	static void StampPlateauRect(
		FWSFBattleField25D& Field,
		int32 MinX,
		int32 MaxX,
		int32 MinY,
		int32 MaxY,
		float PlateauHeight,
		uint8 PlateauPaletteIndex)
	{
		for (int32 Cy = MinY; Cy <= MaxY; ++Cy)
		{
			for (int32 Cx = MinX; Cx <= MaxX; ++Cx)
			{
				if (Field.IsValidCell(Cx, Cy))
				{
					FWSFBattleCell& Cell = Field.GetCellMutable(Cx, Cy);
					Cell.BaseHeight = PlateauHeight;
					Cell.CliffLevel = 1;
					Cell.bIsRamp = 0;
					Cell.TerrainPaletteIndex = PlateauPaletteIndex;
				}
			}
		}
	}

	/** Stamps a 2-cell-deep SC2 ramp along X bridging CliffLevel 1 (HighCellX) down to CliffLevel 0 (LowCellX). */
	static void StampHorizontalSC2Ramp(
		FWSFBattleField25D& Field,
		int32 HighCellX,
		int32 LowCellX,
		int32 MinY,
		int32 MaxY,
		uint8 HighPaletteIdx,
		uint8 LowPaletteIdx)
	{
		for (int32 Cy = MinY; Cy <= MaxY; ++Cy)
		{
			if (Field.IsValidCell(HighCellX, Cy))
			{
				FWSFBattleCell& HighRamp = Field.GetCellMutable(HighCellX, Cy);
				HighRamp.BaseHeight = 148.0f;
				HighRamp.CliffLevel = 1;
				HighRamp.bIsRamp = 1;
				HighRamp.TerrainPaletteIndex = HighPaletteIdx;
			}
			if (Field.IsValidCell(LowCellX, Cy))
			{
				FWSFBattleCell& LowRamp = Field.GetCellMutable(LowCellX, Cy);
				LowRamp.BaseHeight = 74.0f;
				LowRamp.CliffLevel = 0;
				LowRamp.bIsRamp = 1;
				LowRamp.TerrainPaletteIndex = LowPaletteIdx;
			}
		}
	}

	/** Stamps a 2-cell-deep SC2 ramp along Y bridging CliffLevel 1 (HighCellY) down to CliffLevel 0 (LowCellY). */
	static void StampVerticalSC2Ramp(
		FWSFBattleField25D& Field,
		int32 MinX,
		int32 MaxX,
		int32 HighCellY,
		int32 LowCellY,
		uint8 HighPaletteIdx,
		uint8 LowPaletteIdx)
	{
		for (int32 Cx = MinX; Cx <= MaxX; ++Cx)
		{
			if (Field.IsValidCell(Cx, HighCellY))
			{
				FWSFBattleCell& HighRamp = Field.GetCellMutable(Cx, HighCellY);
				HighRamp.BaseHeight = 148.0f;
				HighRamp.CliffLevel = 1;
				HighRamp.bIsRamp = 1;
				HighRamp.TerrainPaletteIndex = HighPaletteIdx;
			}
			if (Field.IsValidCell(Cx, LowCellY))
			{
				FWSFBattleCell& LowRamp = Field.GetCellMutable(Cx, LowCellY);
				LowRamp.BaseHeight = 74.0f;
				LowRamp.CliffLevel = 0;
				LowRamp.bIsRamp = 1;
				LowRamp.TerrainPaletteIndex = LowPaletteIdx;
			}
		}
	}

	static UWSFSkillDataAsset* AllocateRuntimeSkill(
		UObject* SafeOuter,
		TArray<TObjectPtr<UObject>>& OutCreatedAssets,
		const FGameplayTag& SkillIdTag,
		const FText& DisplayName,
		const FText& Description,
		const FGameplayTag& CategoryTag,
		const FGameplayTag& AllowedPhaseTag,
		float ManaCost,
		float RageCost,
		int32 MaxUsesPerBattle,
		float CooldownSeconds,
		float CastRange,
		float TotalDuration)
	{
		UWSFSkillDataAsset* Skill = NewObject<UWSFSkillDataAsset>(SafeOuter);
		OutCreatedAssets.Add(Skill);

		Skill->SkillIdTag = SkillIdTag;
		Skill->DisplayName = DisplayName;
		Skill->Description = Description;
		Skill->SkillCategoryTag = CategoryTag;
		Skill->AllowedPhaseTags.AddTag(AllowedPhaseTag);
		Skill->ManaCost = ManaCost;
		Skill->RageCost = RageCost;
		Skill->MaxUsesPerBattle = MaxUsesPerBattle;
		Skill->CooldownSeconds = CooldownSeconds;
		Skill->CastRange = CastRange;
		Skill->TotalDuration = TotalDuration;

		FWSFSkillAnimTrackKey AnimKey;
		AnimKey.TimeSeconds = 0.0f;
		AnimKey.SectionOrSlotName = FName(TEXT("CastSkill"));
		AnimKey.PlayRate = 1.0f;
		Skill->AnimTrack.Add(AnimKey);

		return Skill;
	}
}

void FWSFDemoBattleScenarioBuilder::BuildBowangFieldAndTerrainPalette(
	UObject* AssetOuter,
	FWSFBattleField25D& OutField,
	TArray<TObjectPtr<UWSFTerrainProfile>>& OutTerrainPalette,
	TArray<TObjectPtr<UObject>>& OutCreatedAssets)
{
	using namespace WSFDemoTags;
	using namespace WSFDemoBuilderInternal;

	UObject* SafeOuter = ResolveSafeOuter(AssetOuter);
	OutTerrainPalette.Reset(5);

	// 0 = Plain (平原草地, non-flammable unless oil is spilled — keeps physical historical-romance restraint!)
	{
		UWSFTerrainProfile* Plain = NewObject<UWSFTerrainProfile>(SafeOuter);
		Plain->TerrainTag = Tag_Terrain_Plain.GetTag();
		Plain->DisplayName = FText::FromString(TEXT("平原草地"));
		Plain->TraversalCostByMoveType.Add(Tag_MoveType_Infantry.GetTag(), 1.0f);
		Plain->TraversalCostByMoveType.Add(Tag_MoveType_Cavalry.GetTag(), 1.0f);
		Plain->MeleeDefenseMultiplier = 1.0f;
		Plain->RangedEvasionBonus = 0.0f;
		Plain->CavalryChargeMomentumMultiplier = 1.0f;
		Plain->bFlammable = false;
		Plain->DefaultFuelTicks = 0;
		OutTerrainPalette.Add(Plain);
		OutCreatedAssets.Add(Plain);
	}

	// 1 = PineForest (博望密林, RangedEvasionBonus = 0.25f, bFlammable = true, DefaultFuelTicks = 85)
	{
		UWSFTerrainProfile* PineForest = NewObject<UWSFTerrainProfile>(SafeOuter);
		PineForest->TerrainTag = Tag_Terrain_PineForest.GetTag();
		PineForest->DisplayName = FText::FromString(TEXT("博望密林"));
		PineForest->TraversalCostByMoveType.Add(Tag_MoveType_Infantry.GetTag(), 1.15f);
		PineForest->TraversalCostByMoveType.Add(Tag_MoveType_Cavalry.GetTag(), 1.55f);
		PineForest->MeleeDefenseMultiplier = 1.08f;
		PineForest->RangedEvasionBonus = 0.25f;
		PineForest->CavalryChargeMomentumMultiplier = 0.65f;
		PineForest->bFlammable = true;
		PineForest->DefaultFuelTicks = 85;
		OutTerrainPalette.Add(PineForest);
		OutCreatedAssets.Add(PineForest);
	}

	// 2 = RiverFord (河谷浅滩, CavalryChargeMomentumMultiplier = 0.45f, slower cavalry traversal)
	{
		UWSFTerrainProfile* RiverFord = NewObject<UWSFTerrainProfile>(SafeOuter);
		RiverFord->TerrainTag = Tag_Terrain_RiverFord.GetTag();
		RiverFord->DisplayName = FText::FromString(TEXT("河谷浅滩"));
		RiverFord->TraversalCostByMoveType.Add(Tag_MoveType_Infantry.GetTag(), 1.25f);
		RiverFord->TraversalCostByMoveType.Add(Tag_MoveType_Cavalry.GetTag(), 1.85f);
		RiverFord->MeleeDefenseMultiplier = 0.92f;
		RiverFord->RangedEvasionBonus = 0.0f;
		RiverFord->CavalryChargeMomentumMultiplier = 0.45f;
		RiverFord->bFlammable = false;
		RiverFord->DefaultFuelTicks = 0;
		OutTerrainPalette.Add(RiverFord);
		OutCreatedAssets.Add(RiverFord);
	}

	// 3 = HighPlateau (高坡石台, MeleeDefenseMultiplier = 1.15f)
	{
		UWSFTerrainProfile* HighPlateau = NewObject<UWSFTerrainProfile>(SafeOuter);
		HighPlateau->TerrainTag = Tag_Terrain_HighPlateau.GetTag();
		HighPlateau->DisplayName = FText::FromString(TEXT("高坡石台"));
		HighPlateau->TraversalCostByMoveType.Add(Tag_MoveType_Infantry.GetTag(), 1.0f);
		HighPlateau->TraversalCostByMoveType.Add(Tag_MoveType_Cavalry.GetTag(), 1.08f);
		HighPlateau->MeleeDefenseMultiplier = 1.15f;
		HighPlateau->RangedEvasionBonus = 0.05f;
		HighPlateau->CavalryChargeMomentumMultiplier = 1.0f;
		HighPlateau->bFlammable = false;
		HighPlateau->DefaultFuelTicks = 0;
		OutTerrainPalette.Add(HighPlateau);
		OutCreatedAssets.Add(HighPlateau);
	}

	// 4 = ScorchedEarth (焦土, non-flammable)
	{
		UWSFTerrainProfile* ScorchedEarth = NewObject<UWSFTerrainProfile>(SafeOuter);
		ScorchedEarth->TerrainTag = Tag_Terrain_ScorchedEarth.GetTag();
		ScorchedEarth->DisplayName = FText::FromString(TEXT("焦土"));
		ScorchedEarth->TraversalCostByMoveType.Add(Tag_MoveType_Infantry.GetTag(), 1.0f);
		ScorchedEarth->TraversalCostByMoveType.Add(Tag_MoveType_Cavalry.GetTag(), 1.0f);
		ScorchedEarth->MeleeDefenseMultiplier = 1.0f;
		ScorchedEarth->RangedEvasionBonus = 0.0f;
		ScorchedEarth->CavalryChargeMomentumMultiplier = 1.0f;
		ScorchedEarth->bFlammable = false;
		ScorchedEarth->DefaultFuelTicks = 0;
		OutTerrainPalette.Add(ScorchedEarth);
		OutCreatedAssets.Add(ScorchedEarth);
	}

	// Initialize 120 x 56 grid centered around (0, 0) -> Origin2D = (-6000.0f, -2800.0f)
	FWSFBattleCell DefaultPlainCell;
	DefaultPlainCell.BaseHeight = 0.0f;
	DefaultPlainCell.CliffLevel = 0;
	DefaultPlainCell.TerrainPaletteIndex = PaletteIdx_Plain;
	DefaultPlainCell.bIsRamp = 0;

	OutField.Initialize(120, 56, 100.0f, FVector2f(-6000.0f, -2800.0f), DefaultPlainCell);

	// 1. Dense Bowang Pine Forest Groves on the central-right flank (primed for East-Wind +X fire tactics!)
	for (int32 Cy = 14; Cy <= 39; ++Cy)
	{
		for (int32 Cx = 65; Cx <= 80; ++Cx)
		{
			OutField.GetCellMutable(Cx, Cy).TerrainPaletteIndex = PaletteIdx_PineForest;
		}
	}
	for (int32 Cy = 18; Cy <= 35; ++Cy)
	{
		for (int32 Cx = 81; Cx <= 89; ++Cx)
		{
			OutField.GetCellMutable(Cx, Cy).TerrainPaletteIndex = PaletteIdx_PineForest;
		}
	}
	// Smaller western river-approach scout grove
	for (int32 Cy = 19; Cy <= 33; ++Cy)
	{
		for (int32 Cx = 46; Cx <= 53; ++Cx)
		{
			OutField.GetCellMutable(Cx, Cy).TerrainPaletteIndex = PaletteIdx_PineForest;
		}
	}

	// 2. Top & Bottom High-Ground Flank Plateaus (CliffLevel = 1, BaseHeight = 220.0f) + StarCraft II Ramps
	// Left-South Plateau: X in [-4600 .. -2300] (Cx 14..36), Y in [-2500 .. -1600] (Cy 3..11)
	StampPlateauRect(OutField, 14, 36, 3, 11, 220.0f, PaletteIdx_HighPlateau);
	StampHorizontalSC2Ramp(OutField, /*HighCellX=*/37, /*LowCellX=*/38, /*MinY=*/5, /*MaxY=*/9, PaletteIdx_HighPlateau, PaletteIdx_Plain);
	StampVerticalSC2Ramp(OutField, /*MinX=*/22, /*MaxX=*/28, /*HighCellY=*/12, /*LowCellY=*/13, PaletteIdx_HighPlateau, PaletteIdx_Plain);

	// Left-North Plateau: X in [-4600 .. -2300] (Cx 14..36), Y in [+1400 .. +2400] (Cy 42..51)
	StampPlateauRect(OutField, 14, 36, 42, 51, 220.0f, PaletteIdx_HighPlateau);
	StampHorizontalSC2Ramp(OutField, /*HighCellX=*/37, /*LowCellX=*/38, /*MinY=*/44, /*MaxY=*/48, PaletteIdx_HighPlateau, PaletteIdx_Plain);
	StampVerticalSC2Ramp(OutField, /*MinX=*/22, /*MaxX=*/28, /*HighCellY=*/41, /*LowCellY=*/40, PaletteIdx_HighPlateau, PaletteIdx_Plain);

	// Right-South Plateau: X in [+2300 .. +4600] (Cx 83..105), Y in [-2500 .. -1600] (Cy 3..11)
	StampPlateauRect(OutField, 83, 105, 3, 11, 220.0f, PaletteIdx_HighPlateau);
	StampHorizontalSC2Ramp(OutField, /*HighCellX=*/82, /*LowCellX=*/81, /*MinY=*/5, /*MaxY=*/9, PaletteIdx_HighPlateau, PaletteIdx_Plain);
	StampVerticalSC2Ramp(OutField, /*MinX=*/91, /*MaxX=*/97, /*HighCellY=*/12, /*LowCellY=*/13, PaletteIdx_HighPlateau, PaletteIdx_Plain);

	// Right-North Plateau: X in [+2300 .. +4600] (Cx 83..105), Y in [+1400 .. +2400] (Cy 42..51)
	StampPlateauRect(OutField, 83, 105, 42, 51, 220.0f, PaletteIdx_HighPlateau);
	StampHorizontalSC2Ramp(OutField, /*HighCellX=*/82, /*LowCellX=*/81, /*MinY=*/44, /*MaxY=*/48, PaletteIdx_HighPlateau, PaletteIdx_Plain);
	StampVerticalSC2Ramp(OutField, /*MinX=*/91, /*MaxX=*/97, /*HighCellY=*/41, /*LowCellY=*/40, PaletteIdx_HighPlateau, PaletteIdx_Plain);

	// 3. 中央南北浅滩河道（X ∈ [-300..+300] -> Cx 57..62, Y < 1600 -> Cy 0..43）
	// 河床高程 -35cm；实际 35cm 水深由 ApplyBowangEnvironmentSetup 注入 WSFEnvironmentSimulator。
	for (int32 Cy = 0; Cy <= 43; ++Cy)
	{
		for (int32 Cx = 57; Cx <= 62; ++Cx)
		{
			FWSFBattleCell& RiverCell = OutField.GetCellMutable(Cx, Cy);
			RiverCell.BaseHeight = -35.0f;
			RiverCell.CliffLevel = 0;
			RiverCell.bIsRamp = 0;
			RiverCell.TerrainPaletteIndex = PaletteIdx_RiverFord;
		}
	}

	// 4. 北部上游蓄水库（Y > 1700 -> Cy 45..54）的盆地与岩壁高程轮廓
	// 水深（135cm）、堤岸围墙（bHydraulicWall）与可决堤木坝（bWaterDamBarrier）由 ApplyBowangEnvironmentSetup 注入环境仿真器。
	for (int32 Cy = 45; Cy <= 54; ++Cy)
	{
		for (int32 Cx = 47; Cx <= 72; ++Cx)
		{
			FWSFBattleCell& ResCell = OutField.GetCellMutable(Cx, Cy);
			ResCell.BaseHeight = 45.0f;
			ResCell.CliffLevel = 0;
			ResCell.bIsRamp = 0;
			ResCell.TerrainPaletteIndex = PaletteIdx_RiverFord;
		}
	}

	// 北/西/东蓄水库堤岸岩壁高程
	for (int32 Cx = 46; Cx <= 73; ++Cx)
	{
		FWSFBattleCell& NorthWall = OutField.GetCellMutable(Cx, 55);
		NorthWall.BaseHeight = 160.0f;
		NorthWall.TerrainPaletteIndex = PaletteIdx_HighPlateau;
	}
	for (int32 Cy = 44; Cy <= 55; ++Cy)
	{
		FWSFBattleCell& WestBank = OutField.GetCellMutable(46, Cy);
		WestBank.BaseHeight = 160.0f;
		WestBank.TerrainPaletteIndex = PaletteIdx_HighPlateau;

		FWSFBattleCell& EastBank = OutField.GetCellMutable(73, Cy);
		EastBank.BaseHeight = 160.0f;
		EastBank.TerrainPaletteIndex = PaletteIdx_HighPlateau;
	}

	// 南侧挡水坝翼墙与中央决堤口高程（Cy = 44）
	for (int32 Cx = 47; Cx <= 72; ++Cx)
	{
		FWSFBattleCell& DamRowCell = OutField.GetCellMutable(Cx, 44);
		DamRowCell.CliffLevel = 0;
		DamRowCell.bIsRamp = 0;

		if (Cx >= 55 && Cx <= 64)
		{
			DamRowCell.BaseHeight = -15.0f;
			DamRowCell.TerrainPaletteIndex = PaletteIdx_RiverFord;
		}
		else
		{
			DamRowCell.BaseHeight = 150.0f;
			DamRowCell.TerrainPaletteIndex = PaletteIdx_HighPlateau;
		}
	}
}

void FWSFDemoBattleScenarioBuilder::ApplyBowangEnvironmentSetup(FWSFBattleSimulation& Sim)
{
	const FWSFBattleField25D& Field = Sim.GetBattleField();
	FWSFEnvironmentSimulator& EnvSim = Sim.GetEnvironmentSimulator();
	if (!Field.IsValidGrid() || EnvSim.GetElementCells().Num() != Field.GetNumCells())
	{
		return;
	}

	// 1. 中央河谷浅滩（35cm 浅水，水面与平原 0cm 齐平）
	for (int32 Cy = 0; Cy <= 43; ++Cy)
	{
		for (int32 Cx = 57; Cx <= 62; ++Cx)
		{
			EnvSim.SetWaterDepth(Field, Cx, Cy, 35.0f);
		}
	}

	// 2. 北部上游蓄水库（135cm 深水蓄水）
	for (int32 Cy = 45; Cy <= 54; ++Cy)
	{
		for (int32 Cx = 47; Cx <= 72; ++Cx)
		{
			EnvSim.SetWaterDepth(Field, Cx, Cy, 135.0f);
		}
	}

	// 3. 蓄水库北/西/东挡水石堤与南翼石墙（bHydraulicWall = 1，同时阻断水流与陆军通行）
	for (int32 Cx = 46; Cx <= 73; ++Cx)
	{
		if (Field.IsValidCell(Cx, 55))
		{
			EnvSim.GetCellElementMutable(Field.GetCellIndex(Cx, 55)).bHydraulicWall = 1;
		}
	}
	for (int32 Cy = 44; Cy <= 55; ++Cy)
	{
		if (Field.IsValidCell(46, Cy))
		{
			EnvSim.GetCellElementMutable(Field.GetCellIndex(46, Cy)).bHydraulicWall = 1;
		}
		if (Field.IsValidCell(73, Cy))
		{
			EnvSim.GetCellElementMutable(Field.GetCellIndex(73, Cy)).bHydraulicWall = 1;
		}
	}

	// 南侧 Cy = 44：中央 Cx 55..64 为可炸毁木坝（bWaterDamBarrier），两侧为永久石堤（bHydraulicWall）
	for (int32 Cx = 47; Cx <= 72; ++Cx)
	{
		if (!Field.IsValidCell(Cx, 44))
		{
			continue;
		}
		FWSFCellElementState& Elem = EnvSim.GetCellElementMutable(Field.GetCellIndex(Cx, 44));
		if (Cx >= 55 && Cx <= 64)
		{
			Elem.bWaterDamBarrier = 1;
		}
		else
		{
			Elem.bHydraulicWall = 1;
		}
	}

	// 4. 关键渡口与高坡斜坡口的营地篝火静态光源（不阻挡通行）
	const FIntPoint BrazierCells[] =
	{
		FIntPoint(55, 20), FIntPoint(64, 20), // 南中段渡口
		FIntPoint(55, 28), FIntPoint(64, 28), // 中段主渡口
		FIntPoint(55, 36), FIntPoint(64, 36), // 北中段渡口
		FIntPoint(39, 10), FIntPoint(80, 10), // 南高台斜坡口
		FIntPoint(39, 43), FIntPoint(80, 43)  // 北高台斜坡口
	};
	for (const FIntPoint& Coord : BrazierCells)
	{
		if (Field.IsValidCell(Coord) && !Sim.IsCellBlockedForGround(Coord.X, Coord.Y))
		{
			EnvSim.SetStaticLightSource(Field, Coord.X, Coord.Y, true);
		}
	}

	// 5. 刷新环境通行代价值表，并标记流场与地形网格需重建
	EnvSim.RefreshHazardCosts(Field);
	(void)Sim.GetBattleFieldMutable();
}

void FWSFDemoBattleScenarioBuilder::PopulateTroopTable(TMap<FName, FWSFTroopTableRow>& OutTroopTable)
{
	using namespace WSFDemoTags;

	OutTroopTable.Reset();

	// 1. HeavySpear (重甲长枪营): high BracingMassMultiplier = 3.8f, UnitMass = 115.0f, counters Cavalry!
	{
		FWSFTroopTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("重甲长枪营"));
		Row.TroopCategoryTag = Tag_Troop_Spear.GetTag();
		Row.MovementTypeTag = Tag_MoveType_Infantry.GetTag();
		Row.MaxHealth = 145.0f;
		Row.AttackDamage = 19.0f;
		Row.Armor = 9.0f;
		Row.AttackInterval = 1.15f;
		Row.MoveSpeed = 320.0f;
		Row.CollisionRadius = 40.0f;
		Row.UnitMass = 115.0f;
		Row.BracingMassMultiplier = 3.8f;
		Row.ChargeBonusMultiplier = 1.15f;
		Row.AttackRange = 155.0f;
		Row.TrajectoryType = EWSFProjectileTrajectory::None;
		Row.ProjectileSpeed = 1800.0f;
		Row.DefaultSquadSize = 70;
		Row.FormationSlotSpacing = 102.0f;
		Row.BaseMorale = 115.0f;
		Row.NightVisionRadius = 820.0f;
		Row.bCarriesTorchAtNight = false;
		Row.CounterBonusTargets.AddTag(Tag_Troop_Cavalry.GetTag());
		OutTroopTable.Add(Row_HeavySpear, Row);
	}

	// 2. ShieldInfantry (刀盾前锋营): sturdy frontline infantry, bCarriesTorchAtNight = true
	{
		FWSFTroopTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("刀盾前锋营"));
		Row.TroopCategoryTag = Tag_Troop_Infantry.GetTag();
		Row.MovementTypeTag = Tag_MoveType_Infantry.GetTag();
		Row.MaxHealth = 155.0f;
		Row.AttackDamage = 17.0f;
		Row.Armor = 11.0f;
		Row.AttackInterval = 1.10f;
		Row.MoveSpeed = 345.0f;
		Row.CollisionRadius = 40.0f;
		Row.UnitMass = 95.0f;
		Row.BracingMassMultiplier = 2.8f;
		Row.ChargeBonusMultiplier = 1.25f;
		Row.AttackRange = 125.0f;
		Row.TrajectoryType = EWSFProjectileTrajectory::None;
		Row.ProjectileSpeed = 1800.0f;
		Row.DefaultSquadSize = 75;
		Row.FormationSlotSpacing = 104.0f;
		Row.BaseMorale = 110.0f;
		Row.NightVisionRadius = 900.0f;
		Row.bCarriesTorchAtNight = true;
		Row.CounterBonusTargets.AddTag(Tag_Troop_Archer.GetTag());
		OutTroopTable.Add(Row_ShieldInfantry, Row);
	}

	// 3. HeavyCavalry (玄甲重骑营): MoveSpeed = 520.0f, UnitMass = 195.0f, ChargeBonusMultiplier = 1.7f
	{
		FWSFTroopTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("玄甲重骑营"));
		Row.TroopCategoryTag = Tag_Troop_Cavalry.GetTag();
		Row.MovementTypeTag = Tag_MoveType_Cavalry.GetTag();
		Row.MaxHealth = 185.0f;
		Row.AttackDamage = 26.0f;
		Row.Armor = 10.0f;
		Row.AttackInterval = 1.20f;
		Row.MoveSpeed = 520.0f;
		Row.CollisionRadius = 50.0f;
		Row.UnitMass = 195.0f;
		Row.BracingMassMultiplier = 1.35f;
		Row.ChargeBonusMultiplier = 1.7f;
		Row.AttackRange = 145.0f;
		Row.TrajectoryType = EWSFProjectileTrajectory::None;
		Row.ProjectileSpeed = 1800.0f;
		Row.DefaultSquadSize = 52;
		Row.FormationSlotSpacing = 136.0f;
		Row.BaseMorale = 115.0f;
		Row.NightVisionRadius = 880.0f;
		Row.bCarriesTorchAtNight = true;
		Row.bIsMountedCavalry = true;
		Row.CounterBonusTargets.AddTag(Tag_Troop_Archer.GetTag());
		OutTroopTable.Add(Row_HeavyCavalry, Row);
	}

	// 4. Crossbowmen (神臂劲弩营): TrajectoryType = DirectFlat, high bolt speed 2600.0f, range 1650.0f
	{
		FWSFTroopTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("神臂劲弩营"));
		Row.TroopCategoryTag = Tag_Troop_Archer.GetTag();
		Row.MovementTypeTag = Tag_MoveType_Infantry.GetTag();
		Row.MaxHealth = 92.0f;
		Row.AttackDamage = 22.0f;
		Row.Armor = 4.5f;
		Row.AttackInterval = 1.45f;
		Row.MoveSpeed = 330.0f;
		Row.CollisionRadius = 38.0f;
		Row.UnitMass = 72.0f;
		Row.BracingMassMultiplier = 1.6f;
		Row.ChargeBonusMultiplier = 1.0f;
		Row.AttackRange = 1650.0f;
		Row.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
		Row.ProjectileSpeed = 2600.0f;
		Row.DefaultSquadSize = 65;
		Row.FormationSlotSpacing = 110.0f;
		Row.BaseMorale = 95.0f;
		Row.NightVisionRadius = 820.0f;
		Row.bCarriesTorchAtNight = false;
		OutTroopTable.Add(Row_Crossbowmen, Row);
	}

	// 5. Longbowmen (长弓齐射营): TrajectoryType = ParabolicArc, range 1950.0f, arcs over frontlines & 220cm cliffs
	{
		FWSFTroopTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("长弓齐射营"));
		Row.TroopCategoryTag = Tag_Troop_Archer.GetTag();
		Row.MovementTypeTag = Tag_MoveType_Infantry.GetTag();
		Row.MaxHealth = 88.0f;
		Row.AttackDamage = 18.0f;
		Row.Armor = 3.5f;
		Row.AttackInterval = 1.35f;
		Row.MoveSpeed = 340.0f;
		Row.CollisionRadius = 38.0f;
		Row.UnitMass = 70.0f;
		Row.BracingMassMultiplier = 1.5f;
		Row.ChargeBonusMultiplier = 1.0f;
		Row.AttackRange = 1950.0f;
		Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Row.ProjectileSpeed = 1350.0f; // Produces ~280..380cm ballistic apex cleanly clearing 220cm CliffLevel=1 plateaus
		Row.DefaultSquadSize = 65;
		Row.FormationSlotSpacing = 112.0f;
		Row.BaseMorale = 95.0f;
		Row.NightVisionRadius = 820.0f;
		Row.bCarriesTorchAtNight = false;
		OutTroopTable.Add(Row_Longbowmen, Row);
	}
}

UWSFBattleRuleConfig* FWSFDemoBattleScenarioBuilder::CreateDemoRuleConfig(
	UObject* AssetOuter,
	TArray<TObjectPtr<UObject>>& OutCreatedAssets)
{
	using namespace WSFDemoTags;
	UObject* SafeOuter = WSFDemoBuilderInternal::ResolveSafeOuter(AssetOuter);

	UWSFBattleRuleConfig* RuleConfig = NewObject<UWSFBattleRuleConfig>(SafeOuter);
	OutCreatedAssets.Add(RuleConfig);

	RuleConfig->MaxBattleDurationSeconds = 90.0f;
	RuleConfig->PursuitPhaseDurationSeconds = 10.0f;
	RuleConfig->MacroCommandGlobalCooldown = 3.0f;
	RuleConfig->HighGroundRangeBonusPerCliff = 0.15f;
	RuleConfig->HighGroundDamageBonusPerCliff = 0.12f;
	RuleConfig->LowToHighAccuracyPenalty = 0.25f;
	RuleConfig->SurroundMoveSpeedMinRatio = 0.35f;
	RuleConfig->SurroundStaggerVulnerabilityMax = 1.75f;
	RuleConfig->FlankMoraleShockMultiplier = 1.5f;
	RuleConfig->RearMoraleShockMultiplier = 2.2f;
	RuleConfig->HeroFallenArmyMoraleShock = 24.0f;
	RuleConfig->RoutingMoraleThreshold = 15.0f;
	RuleConfig->DownwindFireSpreadBoost = 2.8f;
	RuleConfig->DownwindArcRangeBonus = 0.15f;

	RuleConfig->PreBattleAllowedSkillCategories.AddTag(Tag_SkillCat_AdvisorStratagem.GetTag());
	RuleConfig->CombatAllowedSkillCategories.AddTag(Tag_SkillCat_HeroActive.GetTag());

	return RuleConfig;
}

UWSFElementReactionMatrix* FWSFDemoBattleScenarioBuilder::CreateDemoReactionMatrix(
	UObject* AssetOuter,
	TArray<TObjectPtr<UObject>>& OutCreatedAssets)
{
	using namespace WSFDemoTags;
	UObject* SafeOuter = WSFDemoBuilderInternal::ResolveSafeOuter(AssetOuter);

	UWSFElementReactionMatrix* Matrix = NewObject<UWSFElementReactionMatrix>(SafeOuter);
	OutCreatedAssets.Add(Matrix);

	// Rule 1: Boulder / Rockslide shockwave shatters frozen river ice and raises dust smoke
	{
		FWSFElementReactionRule BoulderShatterIce;
		BoulderShatterIce.IncomingElementTag = Tag_Element_BoulderShock.GetTag();
		BoulderShatterIce.TargetSurfaceOrTerrainTag = Tag_Terrain_RiverFord.GetTag();
		BoulderShatterIce.ResultingElementTag = Tag_Element_DenseSmoke.GetTag();
		BoulderShatterIce.ResultDurationTicks = 15;
		BoulderShatterIce.bBreaksFrozenIce = true;
		BoulderShatterIce.bCreatesSmokeOcclusion = true;
		Matrix->ReactionRules.Add(BoulderShatterIce);
	}

	return Matrix;
}

void FWSFDemoBattleScenarioBuilder::BuildBowangRiverValleyScenario(
	UObject* AssetOuter,
	FWSFDemoScenarioPackage& OutScenario,
	int32 RandomSeed)
{
	using namespace WSFDemoTags;
	using namespace WSFDemoBuilderInternal;

	UObject* SafeOuter = ResolveSafeOuter(AssetOuter);

	OutScenario = FWSFDemoScenarioPackage();
	OutScenario.CentralFordWorld2D = FVector2f(0.0f, 0.0f);
	OutScenario.NorthernDamWorld2D = FVector2f(0.0f, 1650.0f);
	OutScenario.BowangPineForestWorld2D = FVector2f(1350.0f, 0.0f);

	// 1. Build 120x56 Bowang River Valley battlefield & 5-entry Terrain Palette
	BuildBowangFieldAndTerrainPalette(
		SafeOuter,
		OutScenario.BattleField,
		OutScenario.InitContext.TerrainPalette,
		OutScenario.CreatedAssets);

	// 2. Populate 5 Troop Archetypes, Rule Config, and Reaction Matrix
	PopulateTroopTable(OutScenario.TroopTable);
	OutScenario.InitContext.RuleConfigOverride = CreateDemoRuleConfig(SafeOuter, OutScenario.CreatedAssets);
	OutScenario.ReactionMatrix = CreateDemoReactionMatrix(SafeOuter, OutScenario.CreatedAssets);

	// 3. Configure Factions & Initial Battle Environment (Clear Day, mild breeze ready for Borrow East Wind)
	const FWSFFactionId LeftFaction(LeftPlayerFactionValue);
	const FWSFFactionId RightFaction(RightEnemyFactionValue);

	OutScenario.InitContext.RandomSeed = RandomSeed;
	OutScenario.InitContext.LeftSideFactionId = LeftFaction;
	OutScenario.InitContext.RightSideFactionId = RightFaction;

	OutScenario.InitContext.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Noon;
	OutScenario.InitContext.Environment.WeatherTag = Tag_Weather_Clear.GetTag();
	OutScenario.InitContext.Environment.WindDirection = FVector2f(1.0f, 0.15f).GetSafeNormal();
	OutScenario.InitContext.Environment.WindStrength = 0.25f;
	OutScenario.InitContext.Environment.GlobalVisionMultiplier = 1.0f;
	OutScenario.InitContext.Environment.AmbientWetness = 0.0f;
	OutScenario.InitContext.Environment.AmbientColdness = 0.0f;

	// 4. Construct Runtime UWSFSkillDataAsset Suite (3 Pre-Battle Advisor Stratagems + 4 Mid-Battle Hero Skills)

	// --- Pre-Battle 1: 奇策·借东风 ---
	UWSFSkillDataAsset* SkillBorrowEastWind = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_BorrowEastWind.GetTag(),
		FText::FromString(TEXT("奇策·借东风")),
		FText::FromString(TEXT("祭坛祈风，令全场刮起强劲正东疾风 (+X)，大幅加速火势向敌方密林席卷并延长顺风抛射射程。")),
		Tag_SkillCat_AdvisorStratagem.GetTag(),
		Tag_Phase_PreBattle.GetTag(),
		/*ManaCost=*/20.0f,
		/*RageCost=*/0.0f,
		/*MaxUsesPerBattle=*/1,
		/*CooldownSeconds=*/5.0f,
		/*CastRange=*/12000.0f,
		/*TotalDuration=*/0.5f);
	{
		FWSFSkillEnvironmentTrackKey WindKey;
		WindKey.TimeSeconds = 0.0f;
		WindKey.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
		WindKey.AreaShape = EWSFSkillShape25D::GlobalField;
		WindKey.NewWindVector = FVector2f(1.0f, 0.0f);
		SkillBorrowEastWind->EnvironmentTrack.Add(WindKey);
	}

	// --- Pre-Battle 2: 奇策·铺设火油 ---
	UWSFSkillDataAsset* SkillLayFireOil = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_LayFireOil.GetTag(),
		FText::FromString(TEXT("奇策·铺设火油")),
		FText::FromString(TEXT("在目标区域预埋大片易燃猛火油，遇火即刻爆燃成燎原火海。")),
		Tag_SkillCat_AdvisorStratagem.GetTag(),
		Tag_Phase_PreBattle.GetTag(),
		/*ManaCost=*/20.0f,
		/*RageCost=*/0.0f,
		/*MaxUsesPerBattle=*/2,
		/*CooldownSeconds=*/1.5f,
		/*CastRange=*/12000.0f,
		/*TotalDuration=*/0.5f);
	{
		FWSFSkillEnvironmentTrackKey OilKey;
		OilKey.TimeSeconds = 0.0f;
		OilKey.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
		OilKey.AreaShape = EWSFSkillShape25D::Circle;
		OilKey.Radius = 560.0f;
		OilKey.TargetElementOrWeatherTag = Tag_Element_FlammableOil.GetTag();
		OilKey.DurationTicks = 220;
		SkillLayFireOil->EnvironmentTrack.Add(OilKey);
	}

	// --- Pre-Battle 3: 奇策·寒潮封河 ---
	UWSFSkillDataAsset* SkillFreezeRiver = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_FreezeRiver.GetTag(),
		FText::FromString(TEXT("奇策·寒潮封河")),
		FText::FromString(TEXT("引朔风寒潮冰封博望河谷浅滩，令重骑兵得以踏冰疾驰而不受涉水减速。")),
		Tag_SkillCat_AdvisorStratagem.GetTag(),
		Tag_Phase_PreBattle.GetTag(),
		/*ManaCost=*/25.0f,
		/*RageCost=*/0.0f,
		/*MaxUsesPerBattle=*/1,
		/*CooldownSeconds=*/5.0f,
		/*CastRange=*/12000.0f,
		/*TotalDuration=*/0.5f);
	{
		FWSFSkillEnvironmentTrackKey WeatherKey;
		WeatherKey.TimeSeconds = 0.0f;
		WeatherKey.Operation = EWSFEnvironmentMutationOp::ChangeWeather;
		WeatherKey.AreaShape = EWSFSkillShape25D::GlobalField;
		WeatherKey.TargetElementOrWeatherTag = Tag_Weather_FreezingSnow.GetTag();
		SkillFreezeRiver->EnvironmentTrack.Add(WeatherKey);

		// Immediately freeze the targeted river ford disc during PreBattle deployment
		FWSFSkillEnvironmentTrackKey FreezeDiscKey;
		FreezeDiscKey.TimeSeconds = 0.05f;
		FreezeDiscKey.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
		FreezeDiscKey.AreaShape = EWSFSkillShape25D::Circle;
		FreezeDiscKey.Radius = 1400.0f;
		FreezeDiscKey.TargetElementOrWeatherTag = Tag_Element_FreezeIce.GetTag();
		FreezeDiscKey.DurationTicks = 200;
		SkillFreezeRiver->EnvironmentTrack.Add(FreezeDiscKey);
	}

	// --- Mid-Battle 1: 武将技·烈火破军 ---
	UWSFSkillDataAsset* SkillFirebreaker = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_Firebreaker.GetTag(),
		FText::FromString(TEXT("武将技·烈火破军")),
		FText::FromString(TEXT("轰击目标敌阵造成范围伤害与击退，并引燃地表火油与山林！")),
		Tag_SkillCat_HeroActive.GetTag(),
		Tag_Phase_CombatActive.GetTag(),
		/*ManaCost=*/30.0f,
		/*RageCost=*/0.0f,
		/*MaxUsesPerBattle=*/0,
		/*CooldownSeconds=*/10.0f,
		/*CastRange=*/2800.0f,
		/*TotalDuration=*/0.8f);
	{
		FWSFSkillFeelTrackKey FeelKey;
		FeelKey.TimeSeconds = 0.0f;
		FeelKey.HitStopDuration = 0.14f;
		FeelKey.EnvironmentDimmingWeight = 0.42f;
		FeelKey.CameraZoomDelta = -180.0f;
		FeelKey.ShakeIntensity = 0.55f;
		SkillFirebreaker->FeelTrack.Add(FeelKey);

		FWSFSkillHitboxTrackKey HitKey;
		HitKey.TimeSeconds = 0.05f;
		HitKey.Shape = EWSFSkillShape25D::Circle;
		HitKey.BoxExtentsOrRadiusAngle = FVector2f(420.0f, 90.0f);
		HitKey.BaseDamage = 68.0f;
		HitKey.ScalingAttributeTag = Tag_Attr_Hero_Command.GetTag();
		HitKey.ScalingCoefficient = 0.35f;
		HitKey.KnockbackImpulse = 480.0f;
		HitKey.MoraleDamage = 16.0f;
		HitKey.ElementTagToApply = Tag_Element_Fire.GetTag();
		SkillFirebreaker->HitboxTrack.Add(HitKey);

		FWSFSkillEnvironmentTrackKey IgniteKey;
		IgniteKey.TimeSeconds = 0.05f;
		IgniteKey.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
		IgniteKey.AreaShape = EWSFSkillShape25D::Circle;
		IgniteKey.Radius = 420.0f;
		IgniteKey.TargetElementOrWeatherTag = Tag_Element_Fire.GetTag();
		IgniteKey.DurationTicks = 90;
		SkillFirebreaker->EnvironmentTrack.Add(IgniteKey);
	}

	// --- Mid-Battle 2: 武将技·决堤水淹 ---
	UWSFSkillDataAsset* SkillBreachDamFlood = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_BreachDamFlood.GetTag(),
		FText::FromString(TEXT("武将技·决堤水淹")),
		FText::FromString(TEXT("轰破北侧上游水坝或目标障碍，倾泻蓄水库洪流席卷中央河谷、冲灭烈火！")),
		Tag_SkillCat_HeroActive.GetTag(),
		Tag_Phase_CombatActive.GetTag(),
		/*ManaCost=*/35.0f,
		/*RageCost=*/0.0f,
		/*MaxUsesPerBattle=*/1,
		/*CooldownSeconds=*/20.0f,
		/*CastRange=*/12000.0f,
		/*TotalDuration=*/1.0f);
	{
		FWSFSkillFeelTrackKey FeelKey;
		FeelKey.TimeSeconds = 0.0f;
		FeelKey.HitStopDuration = 0.18f;
		FeelKey.EnvironmentDimmingWeight = 0.48f;
		FeelKey.CameraZoomDelta = -220.0f;
		FeelKey.ShakeIntensity = 0.75f;
		SkillBreachDamFlood->FeelTrack.Add(FeelKey);

		// Ensure ambient thaw if cold snap was active so breached reservoir water surges freely
		FWSFSkillEnvironmentTrackKey ThawWeatherKey;
		ThawWeatherKey.TimeSeconds = 0.0f;
		ThawWeatherKey.Operation = EWSFEnvironmentMutationOp::ChangeWeather;
		ThawWeatherKey.AreaShape = EWSFSkillShape25D::GlobalField;
		ThawWeatherKey.TargetElementOrWeatherTag = Tag_Weather_Clear.GetTag();
		SkillBreachDamFlood->EnvironmentTrack.Add(ThawWeatherKey);

		FWSFSkillEnvironmentTrackKey BreachKey;
		BreachKey.TimeSeconds = 0.02f;
		BreachKey.Operation = EWSFEnvironmentMutationOp::BreachObstacleOrDam;
		BreachKey.AreaShape = EWSFSkillShape25D::Circle;
		BreachKey.Radius = 780.0f;
		SkillBreachDamFlood->EnvironmentTrack.Add(BreachKey);

		FWSFSkillHitboxTrackKey HitKey;
		HitKey.TimeSeconds = 0.06f;
		HitKey.Shape = EWSFSkillShape25D::Circle;
		HitKey.BoxExtentsOrRadiusAngle = FVector2f(540.0f, 90.0f);
		HitKey.BaseDamage = 48.0f;
		HitKey.ScalingAttributeTag = Tag_Attr_Hero_Command.GetTag();
		HitKey.ScalingCoefficient = 0.25f;
		HitKey.KnockbackImpulse = 580.0f;
		HitKey.MoraleDamage = 20.0f;
		SkillBreachDamFlood->HitboxTrack.Add(HitKey);
	}

	// --- Mid-Battle 3: 武将技·滚石断道 ---
	UWSFSkillDataAsset* SkillRockslideBlock = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_RockslideBlock.GetTag(),
		FText::FromString(TEXT("武将技·滚石断道")),
		FText::FromString(TEXT("崩落巨石隆起 +220cm 岩土高坡阻断敌军冲锋路线，震碎冰面并击退周遭敌军！")),
		Tag_SkillCat_HeroActive.GetTag(),
		Tag_Phase_CombatActive.GetTag(),
		/*ManaCost=*/30.0f,
		/*RageCost=*/0.0f,
		/*MaxUsesPerBattle=*/0,
		/*CooldownSeconds=*/12.0f,
		/*CastRange=*/2000.0f,
		/*TotalDuration=*/0.85f);
	{
		FWSFSkillFeelTrackKey FeelKey;
		FeelKey.TimeSeconds = 0.0f;
		FeelKey.HitStopDuration = 0.15f;
		FeelKey.EnvironmentDimmingWeight = 0.38f;
		FeelKey.CameraZoomDelta = -165.0f;
		FeelKey.ShakeIntensity = 0.68f;
		SkillRockslideBlock->FeelTrack.Add(FeelKey);

		FWSFSkillEnvironmentTrackKey MoundKey;
		MoundKey.TimeSeconds = 0.04f;
		MoundKey.Operation = EWSFEnvironmentMutationOp::DeformTerrainHeight;
		MoundKey.AreaShape = EWSFSkillShape25D::Circle;
		MoundKey.Radius = 320.0f;
		MoundKey.HeightDelta = 220.0f;
		SkillRockslideBlock->EnvironmentTrack.Add(MoundKey);

		FWSFSkillEnvironmentTrackKey ShatterIceKey;
		ShatterIceKey.TimeSeconds = 0.05f;
		ShatterIceKey.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
		ShatterIceKey.AreaShape = EWSFSkillShape25D::Circle;
		ShatterIceKey.Radius = 340.0f;
		ShatterIceKey.TargetElementOrWeatherTag = Tag_Element_BoulderShock.GetTag();
		ShatterIceKey.DurationTicks = 15;
		SkillRockslideBlock->EnvironmentTrack.Add(ShatterIceKey);

		FWSFSkillHitboxTrackKey HitKey;
		HitKey.TimeSeconds = 0.05f;
		HitKey.Shape = EWSFSkillShape25D::Circle;
		HitKey.BoxExtentsOrRadiusAngle = FVector2f(360.0f, 90.0f);
		HitKey.BaseDamage = 72.0f;
		HitKey.ScalingAttributeTag = Tag_Attr_Hero_Martial.GetTag();
		HitKey.ScalingCoefficient = 0.35f;
		HitKey.KnockbackImpulse = 580.0f;
		HitKey.MoraleDamage = 15.0f;
		SkillRockslideBlock->HitboxTrack.Add(HitKey);
	}

	// --- Mid-Battle 4: 必杀技·霸王破阵 (ManaCost = 0, RageCost = 45) ---
	UWSFSkillDataAsset* SkillOverlordCleave = AllocateRuntimeSkill(
		SafeOuter,
		OutScenario.CreatedAssets,
		Tag_Skill_OverlordCleave.GetTag(),
		FText::FromString(TEXT("必杀技·霸王破阵")),
		FText::FromString(TEXT("消耗前线厮杀积攒的怒气 (45怒气)，挥出广角扇形千钧横扫，造成 750 强力击飞与巨额士气崩解！")),
		Tag_SkillCat_HeroActive.GetTag(),
		Tag_Phase_CombatActive.GetTag(),
		/*ManaCost=*/0.0f,
		/*RageCost=*/45.0f,
		/*MaxUsesPerBattle=*/0,
		/*CooldownSeconds=*/9.0f,
		/*CastRange=*/700.0f,
		/*TotalDuration=*/0.9f);
	{
		FWSFSkillFeelTrackKey FeelKey;
		FeelKey.TimeSeconds = 0.0f;
		FeelKey.HitStopDuration = 0.20f;
		FeelKey.EnvironmentDimmingWeight = 0.55f;
		FeelKey.CameraZoomDelta = -260.0f;
		FeelKey.ShakeIntensity = 0.85f;
		SkillOverlordCleave->FeelTrack.Add(FeelKey);

		FWSFSkillHitboxTrackKey CleaveKey;
		CleaveKey.TimeSeconds = 0.05f;
		CleaveKey.Shape = EWSFSkillShape25D::SectorCone;
		CleaveKey.BoxExtentsOrRadiusAngle = FVector2f(580.0f, 75.0f); // 580cm reach, 150-degree frontal cone
		CleaveKey.BaseDamage = 115.0f;
		CleaveKey.ScalingAttributeTag = Tag_Attr_Hero_Martial.GetTag();
		CleaveKey.ScalingCoefficient = 0.55f;
		CleaveKey.KnockbackImpulse = 750.0f;
		CleaveKey.MoraleDamage = 28.0f;
		SkillOverlordCleave->HitboxTrack.Add(CleaveKey);
	}

	SkillBorrowEastWind->SortTracksByTime();
	SkillLayFireOil->SortTracksByTime();
	SkillFreezeRiver->SortTracksByTime();
	SkillFirebreaker->SortTracksByTime();
	SkillBreachDamFlood->SortTracksByTime();
	SkillRockslideBlock->SortTracksByTime();
	SkillOverlordCleave->SortTracksByTime();

	// 5. Populate Hero Table & Participating Hero Commander Instances (2 per side = 4 commanders)
	const FName RowName_LeftStrategist(TEXT("Hero_ZhugeStrategist"));
	const FName RowName_LeftMarshal(TEXT("Hero_ZilongMarshal"));
	const FName RowName_RightCommander(TEXT("Hero_CaoRenCommander"));
	const FName RowName_RightVanguard(TEXT("Hero_ZhangLiaoVanguard"));

	{
		FWSFHeroTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("卧龙军师"));
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Command.GetTag(), 98.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Martial.GetTag(), 68.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MaxHealth.GetTag(), 1850.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_AttackDamage.GetTag(), 65.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Armor.GetTag(), 26.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MoveSpeed.GetTag(), 410.0f);
		Row.MaxMana = 135.0f;
		Row.MaxRage = 100.0f;
		Row.CollisionRadius = 62.0f;
		Row.HeroMass = 245.0f;
		Row.SurroundPenaltyUnitThreshold = 8;
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillBorrowEastWind));
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillLayFireOil));
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillFreezeRiver));
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillFirebreaker));
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillBreachDamFlood));
		OutScenario.HeroTable.Add(RowName_LeftStrategist, Row);

		FWSFHeroInstance Inst;
		Inst.HeroId = FWSFHeroId(LeftStrategistHeroValue);
		Inst.HeroRowName = RowName_LeftStrategist;
		Inst.FactionId = LeftFaction;
		Inst.Level = 5;
		OutScenario.InitContext.ParticipatingHeroes.Add(Inst);
	}

	{
		FWSFHeroTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("常山猛将"));
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Command.GetTag(), 88.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Martial.GetTag(), 97.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MaxHealth.GetTag(), 2350.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_AttackDamage.GetTag(), 94.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Armor.GetTag(), 32.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MoveSpeed.GetTag(), 475.0f);
		Row.MaxMana = 100.0f;
		Row.MaxRage = 100.0f;
		Row.CollisionRadius = 66.0f;
		Row.HeroMass = 285.0f;
		Row.SurroundPenaltyUnitThreshold = 10;
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillRockslideBlock));
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillOverlordCleave));
		OutScenario.HeroTable.Add(RowName_LeftMarshal, Row);

		FWSFHeroInstance Inst;
		Inst.HeroId = FWSFHeroId(LeftMarshalHeroValue);
		Inst.HeroRowName = RowName_LeftMarshal;
		Inst.FactionId = LeftFaction;
		Inst.Level = 5;
		OutScenario.InitContext.ParticipatingHeroes.Add(Inst);
	}

	{
		FWSFHeroTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("北军都督"));
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Command.GetTag(), 92.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Martial.GetTag(), 86.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MaxHealth.GetTag(), 2150.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_AttackDamage.GetTag(), 82.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Armor.GetTag(), 30.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MoveSpeed.GetTag(), 430.0f);
		Row.MaxMana = 100.0f;
		Row.MaxRage = 100.0f;
		Row.CollisionRadius = 65.0f;
		Row.HeroMass = 265.0f;
		Row.SurroundPenaltyUnitThreshold = 9;
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillFirebreaker));
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillRockslideBlock));
		OutScenario.HeroTable.Add(RowName_RightCommander, Row);

		FWSFHeroInstance Inst;
		Inst.HeroId = FWSFHeroId(RightCommanderHeroValue);
		Inst.HeroRowName = RowName_RightCommander;
		Inst.FactionId = RightFaction;
		Inst.Level = 5;
		OutScenario.InitContext.ParticipatingHeroes.Add(Inst);
	}

	{
		FWSFHeroTableRow Row;
		Row.DisplayName = FText::FromString(TEXT("铁骑先锋"));
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Command.GetTag(), 85.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Martial.GetTag(), 95.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MaxHealth.GetTag(), 2250.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_AttackDamage.GetTag(), 90.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_Armor.GetTag(), 29.0f);
		Row.BaseAttributes.SetBaseValue(Tag_Attr_Hero_MoveSpeed.GetTag(), 470.0f);
		Row.MaxMana = 100.0f;
		Row.MaxRage = 100.0f;
		Row.CollisionRadius = 66.0f;
		Row.HeroMass = 280.0f;
		Row.SurroundPenaltyUnitThreshold = 10;
		Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(SkillOverlordCleave));
		OutScenario.HeroTable.Add(RowName_RightVanguard, Row);

		FWSFHeroInstance Inst;
		Inst.HeroId = FWSFHeroId(RightVanguardHeroValue);
		Inst.HeroRowName = RowName_RightVanguard;
		Inst.FactionId = RightFaction;
		Inst.Level = 5;
		OutScenario.InitContext.ParticipatingHeroes.Add(Inst);
	}

	// 6. Deploy 12 Squads Per Side (800 Left + 800 Right = 1,600 Soldiers + 4 Heroes = 1,604 Total Units!)
	int32 NextSquadId = 1;
	auto AddSquad = [&OutScenario, &NextSquadId](
		FWSFFactionId Faction,
		const FName& TroopRow,
		int32 SoldierCount,
		FVector2f DeployPos2D,
		float FacingYawDeg)
	{
		FWSFSquadSpawnSnapshot Snap;
		Snap.SquadId = FWSFSquadId(NextSquadId++);
		Snap.FactionId = Faction;
		Snap.TroopRowName = TroopRow;
		Snap.InitialSoldierCount = SoldierCount;
		Snap.DeployOffset2D = DeployPos2D;
		Snap.InitialFacingYaw = FacingYawDeg;
		OutScenario.InitContext.ParticipatingSquads.Add(Snap);
	};

	// --- Left Army (Player, 12 Squads = 800 Soldiers, Facing +X = 0 deg) ---
	// Frontline torch-bearing Shield Infantry across valley ford approaches (3 x 75 = 225)
	AddSquad(LeftFaction, Row_ShieldInfantry, 75, FVector2f(-1050.0f, -680.0f), 0.0f);
	AddSquad(LeftFaction, Row_ShieldInfantry, 75, FVector2f(-1050.0f,    0.0f), 0.0f);
	AddSquad(LeftFaction, Row_ShieldInfantry, 75, FVector2f(-1050.0f,  680.0f), 0.0f);

	// Anti-cavalry Heavy Spearmen phalanx core & wings (3 x 70 = 210)
	AddSquad(LeftFaction, Row_HeavySpear, 70, FVector2f(-1580.0f, -980.0f), 0.0f);
	AddSquad(LeftFaction, Row_HeavySpear, 70, FVector2f(-1580.0f,    0.0f), 0.0f);
	AddSquad(LeftFaction, Row_HeavySpear, 70, FVector2f(-1580.0f,  980.0f), 0.0f);

	// Direct-fire Crossbowmen behind frontline (2 x 65 = 130)
	AddSquad(LeftFaction, Row_Crossbowmen, 65, FVector2f(-2120.0f, -460.0f), 0.0f);
	AddSquad(LeftFaction, Row_Crossbowmen, 65, FVector2f(-2120.0f,  460.0f), 0.0f);

	// High-ground Plateau Parabolic Longbowmen on South & North CliffLevel=1 overlooks (2 x 65 = 130)
	AddSquad(LeftFaction, Row_Longbowmen, 65, FVector2f(-3150.0f, -2050.0f), 0.0f);
	AddSquad(LeftFaction, Row_Longbowmen, 65, FVector2f(-3150.0f,  1900.0f), 0.0f);

	// Outer-wing Heavy Cavalry strike squadrons (53 + 52 = 105)
	AddSquad(LeftFaction, Row_HeavyCavalry, 53, FVector2f(-2700.0f, -1120.0f), 0.0f);
	AddSquad(LeftFaction, Row_HeavyCavalry, 52, FVector2f(-2700.0f,  1120.0f), 0.0f);

	// --- Right Army (Opponent AI, 12 Squads = 800 Soldiers, Facing -X = 180 deg) ---
	// Frontline Shield Infantry emerging through the Bowang Pine Forest (3 x 75 = 225)
	AddSquad(RightFaction, Row_ShieldInfantry, 75, FVector2f(1050.0f, -680.0f), 180.0f);
	AddSquad(RightFaction, Row_ShieldInfantry, 75, FVector2f(1050.0f,    0.0f), 180.0f);
	AddSquad(RightFaction, Row_ShieldInfantry, 75, FVector2f(1050.0f,  680.0f), 180.0f);

	// Heavy Spearmen holding the heart of the Pine Forest (3 x 70 = 210)
	AddSquad(RightFaction, Row_HeavySpear, 70, FVector2f(1580.0f, -980.0f), 180.0f);
	AddSquad(RightFaction, Row_HeavySpear, 70, FVector2f(1580.0f,    0.0f), 180.0f);
	AddSquad(RightFaction, Row_HeavySpear, 70, FVector2f(1580.0f,  980.0f), 180.0f);

	// Direct-fire Crossbowmen supporting from eastern forest edge (2 x 65 = 130)
	AddSquad(RightFaction, Row_Crossbowmen, 65, FVector2f(2120.0f, -460.0f), 180.0f);
	AddSquad(RightFaction, Row_Crossbowmen, 65, FVector2f(2120.0f,  460.0f), 180.0f);

	// High-ground Plateau Parabolic Longbowmen on Right South & North CliffLevel=1 overlooks (2 x 65 = 130)
	AddSquad(RightFaction, Row_Longbowmen, 65, FVector2f(3150.0f, -2050.0f), 180.0f);
	AddSquad(RightFaction, Row_Longbowmen, 65, FVector2f(3150.0f,  1900.0f), 180.0f);

	// Eastern Heavy Cavalry flankers (53 + 52 = 105)
	AddSquad(RightFaction, Row_HeavyCavalry, 53, FVector2f(2700.0f, -1120.0f), 180.0f);
	AddSquad(RightFaction, Row_HeavyCavalry, 52, FVector2f(2700.0f,  1120.0f), 180.0f);
}

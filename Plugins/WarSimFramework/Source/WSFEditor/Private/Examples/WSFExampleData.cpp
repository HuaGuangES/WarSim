// Copyright WarSim Team. All Rights Reserved.

#include "Examples/WSFExampleBuilder.h"

#include "Animation/AnimBlueprint.h"
#include "Behavior/WSFBehaviorProfile.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/DataTable.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Validation/WSFAssetValidation.h"
#include "WSFBattleContracts.h"
#include "WSFEditorModule.h"

/**
 * @file WSFExampleData.cpp
 * @brief 从已导入的模型和材质构建范例配表。先写入被引用的叶资产，再用正式校验器检查跨表关系。
 */

#define LOCTEXT_NAMESPACE "WSFExampleData"

namespace WSFExamples
{
	/** 地形的地表类型与通行代价独立配置，坡度、远程遮蔽与可燃性由同一套调色板提供。 */
	static bool BuildTerrain()
	{
		using namespace WSFTags;
		auto* Plain = Create<UWSFTerrainProfile>(TEXT("Environment/Terrain/DA_Plain"));
		auto* Forest = Create<UWSFTerrainProfile>(TEXT("Environment/Terrain/DA_Forest"));
		auto* Water = Create<UWSFTerrainProfile>(TEXT("Environment/Terrain/DA_ShallowWater"));
		auto* Plateau = Create<UWSFTerrainProfile>(TEXT("Environment/Terrain/DA_HighPlateau"));
		auto* Scorched = Create<UWSFTerrainProfile>(TEXT("Environment/Terrain/DA_ScorchedEarth"));
		auto* Matrix = Create<UWSFElementReactionMatrix>(TEXT("Environment/DA_Reactions"));
		if (!Plain || !Forest || !Water || !Plateau || !Scorched || !Matrix)
		{
			return false;
		}

		auto SetTerrain = [](UWSFTerrainProfile& Profile, FGameplayTag Tag, FText Name, float FootCost, float MountedCost)
		{
			Profile.TerrainTag = Tag;
			Profile.DisplayName = MoveTemp(Name);
			Profile.TraversalCostByMoveType.Add(MoveType::Infantry, FootCost);
			Profile.TraversalCostByMoveType.Add(MoveType::Cavalry, MountedCost);
		};
		SetTerrain(*Plain, Terrain::Plain, LOCTEXT("Plain", "草原"), 1.0f, 1.0f);
		Plain->bFlammable = true;
		Plain->DefaultFuelTicks = 45;
		SetTerrain(*Forest, Terrain::Forest, LOCTEXT("Forest", "林地"), 1.3f, 2.1f);
		Forest->bFlammable = true;
		Forest->DefaultFuelTicks = 90;
		Forest->bBlocksDirectProjectiles = true;
		Forest->RangedEvasionBonus = 0.2f;
		Forest->CavalryChargeMomentumMultiplier = 0.6f;
		SetTerrain(*Water, Terrain::ShallowWater, LOCTEXT("ShallowWater", "浅滩"), 1.6f, 1.9f);
		Water->MaxClimbScale = 0.7f;
		Water->CavalryChargeMomentumMultiplier = 0.5f;
		SetTerrain(*Plateau, Terrain::HighPlateau, LOCTEXT("HighPlateau", "高地"), 1.1f, 1.2f);
		Plateau->MeleeDefenseMultiplier = 1.1f;
		SetTerrain(*Scorched, Terrain::ScorchedEarth, LOCTEXT("ScorchedEarth", "焦土"), 1.0f, 1.0f);

		// 已附着的火油优先响应。林地规则延长燃烧，水深灭火和蒸汽仍交给环境求解器。
		auto& Oil = Matrix->ReactionRules.AddDefaulted_GetRef();
		Oil.IncomingElementTag = Element::Fire;
		Oil.TargetSurfaceOrTerrainTag = Element::FlammableOil;
		Oil.ResultingElementTag = Element::Fire;
		Oil.ResultDurationTicks = 100;
		Oil.InstantDamage = 18.0f;
		Oil.MoraleShock = 5.0f;
		Oil.bScorchesTerrainOnBurnout = true;

		auto& Wood = Matrix->ReactionRules.AddDefaulted_GetRef();
		Wood.IncomingElementTag = Element::Fire;
		Wood.TargetSurfaceOrTerrainTag = Terrain::Forest;
		Wood.ResultingElementTag = Element::Fire;
		Wood.ResultDurationTicks = Forest->DefaultFuelTicks;
		Wood.bScorchesTerrainOnBurnout = true;

		return Save(Plain) && Save(Forest) && Save(Water) && Save(Plateau) && Save(Scorched) && Save(Matrix);
	}

	/** 同一军团的战斗参数与表现资产通过行名配对，缺少任一侧都不能生成有效范例。 */
	static bool BuildTroops(UDataTable& Troops)
	{
		using namespace WSFTags;
		// 行为与兵种表一起生产。多个兵种可以引用同一份规则，场景只负责决定编制和阵型。
		auto* Escort = Create<UWSFBehaviorProfile>(TEXT("Examples/Data/Tactics/DA_Behavior_Escort"));
		auto* Assault = Create<UWSFBehaviorProfile>(TEXT("Examples/Data/Tactics/DA_Behavior_Assault"));
		auto* Ranged = Create<UWSFBehaviorProfile>(TEXT("Examples/Data/Tactics/DA_Behavior_Ranged"));
		if (!Escort || !Assault || !Ranged)
		{
			return false;
		}
		Escort->SetupEscort();
		Assault->SetupAssault();
		Ranged->SetupRanged();
		if (!Save(Escort) || !Save(Assault) || !Save(Ranged))
		{
			return false;
		}
		Troops.RowStruct = FWSFTroopTableRow::StaticStruct();
		auto AddTroop = [&Troops](const TCHAR* Name, FWSFTroopTableRow& Row)
		{
			auto* Mesh = Load<UStaticMesh>(FString(TEXT("Units/SM_")) + Name);
			auto* Material = Load<UMaterialInterface>(FString(TEXT("Units/MI_")) + Name);
			auto* Visual = Create<UWSFTroopVisualAsset>(FString(TEXT("Units/DA_")) + Name);
			if (!Mesh || !Material || !Visual)
			{
				return false;
			}
			Visual->VATStaticMesh = Mesh;
			Visual->VATMaterial = Material;
			Row.VisualAsset = Visual;
			Row.MovementTypeTag = Row.bIsMountedCavalry ? MoveType::Cavalry.GetTag() : MoveType::Infantry.GetTag();
			Troops.AddRow(FName(Name), Row);
			return Save(Visual);
		};

		FWSFTroopTableRow Infantry;
		Infantry.BehaviorProfile = Escort;
		Infantry.DisplayName = LOCTEXT("Infantry", "步兵");
		Infantry.TroopCategoryTag = Troop::Infantry;
		Infantry.MaxWalkableSlopeDegrees = 40.0f;
		Infantry.bCarriesTorchAtNight = true;
		// 步兵额外具备举盾能力，卫队、弓手和骑兵沿用长枪、弹道与骑乘属性提供的默认能力。
		Infantry.Capabilities.AddTag(Capability::Shield);

		FWSFTroopTableRow Guard;
		Guard.BehaviorProfile = Escort;
		Guard.DisplayName = LOCTEXT("Guard", "卫队");
		Guard.TroopCategoryTag = Troop::Spear;
		Guard.MaxHealth = 135.0f;
		Guard.Armor = 8.0f;
		// 以卫队和弓手分别示范重甲与轻甲的侧背防护。护甲值只参与基础减伤，不推算方向倍率。
		Guard.FrontDefenseArcDegrees = 160.0f;
		Guard.RearDefenseArcDegrees = 80.0f;
		Guard.FlankDamageMultiplier = 1.05f;
		Guard.RearDamageMultiplier = 1.15f;
		Guard.FlankMoraleShockMultiplier = 1.2f;
		Guard.RearMoraleShockMultiplier = 1.6f;
		Guard.MoveSpeed = 280.0f;
		Guard.MaxWalkableSlopeDegrees = 35.0f;
		Guard.BracingMassMultiplier = 4.0f;
		Guard.CounterBonusTargets.AddTag(Troop::Cavalry);

		FWSFTroopTableRow Archer;
		Archer.BehaviorProfile = Ranged;
		Archer.DisplayName = LOCTEXT("Archer", "弓手");
		Archer.TroopCategoryTag = Troop::Ranged;
		Archer.MaxHealth = 75.0f;
		Archer.Armor = 2.0f;
		Archer.FrontDefenseArcDegrees = 90.0f;
		Archer.RearDefenseArcDegrees = 140.0f;
		Archer.FlankDamageMultiplier = 1.2f;
		Archer.RearDamageMultiplier = 1.4f;
		Archer.FlankMoraleShockMultiplier = 1.8f;
		Archer.RearMoraleShockMultiplier = 2.6f;
		Archer.AttackRange = 1800.0f;
		Archer.AttackInterval = 2.2f;
		Archer.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Archer.MaxWalkableSlopeDegrees = 40.0f;

		FWSFTroopTableRow Cavalry;
		Cavalry.BehaviorProfile = Assault;
		Cavalry.DisplayName = LOCTEXT("Cavalry", "骑兵");
		Cavalry.TroopCategoryTag = Troop::Cavalry;
		Cavalry.bIsMountedCavalry = true;
		Cavalry.UnitMass = 390.0f;
		Cavalry.MaxHealth = 155.0f;
		Cavalry.MoveSpeed = 580.0f;
		Cavalry.MaxWalkableSlopeDegrees = 28.0f;
		Cavalry.ChargeBonusMultiplier = 1.8f;
		Cavalry.AttackRange = 180.0f;
		Cavalry.CollisionRadius = 72.0f;
		Cavalry.FormationSlotSpacing = 210.0f;
		Cavalry.DefaultSquadSize = 30;

		// 木傀儡只用于交互测试。保留寻敌、普通近战、受击与士气结算，使用独立表行和表现，
		// 以低频轻击和高耐久延长观察时间，不借用玩家兵种的装备或改变通用战斗规则。
		FWSFTroopTableRow WoodenDummy;
		WoodenDummy.BehaviorProfile = Escort;
		WoodenDummy.DisplayName = LOCTEXT("WoodenDummy", "木傀儡");
		WoodenDummy.TroopCategoryTag = Troop::Infantry;
		WoodenDummy.MaxWalkableSlopeDegrees = 40.0f;
		WoodenDummy.MaxHealth = 3000.0f;
		WoodenDummy.BaseMorale = 1000.0f;
		WoodenDummy.UnitMass = 165.0f;
		WoodenDummy.MoveSpeed = 310.0f;
		WoodenDummy.AttackDamage = 1.0f;
		WoodenDummy.AttackInterval = 3.5f;

		return AddTroop(TEXT("Infantry"), Infantry) && AddTroop(TEXT("Guard"), Guard)
			&& AddTroop(TEXT("Archer"), Archer) && AddTroop(TEXT("Cavalry"), Cavalry)
			&& AddTroop(TEXT("WoodenDummy"), WoodenDummy);
	}

	/** 初始技能顺序即仿真槽位顺序。技能标识沿用主资产名，不在编辑器模块注册运行时标签。 */
	static bool BuildHeroTable(UDataTable& Heroes)
	{
		using namespace WSFTags;
		auto* Mesh = Load<USkeletalMesh>(TEXT("Units/SK_Hero"));
		auto* Visual = Create<UWSFHeroVisualAsset>(TEXT("Units/DA_Hero"));
		auto* Sweep = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Sweep"));
		auto* Ignite = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Ignite"));
		auto* Wind = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Wind"));
		auto* Rain = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Rain"));
		if (!Mesh || !Visual || !Sweep || !Ignite || !Wind || !Rain)
		{
			return false;
		}
		auto* Anim = Load<UAnimBlueprint>(TEXT("Units/Animations/ABP_Hero"));
		if (!Anim || !Anim->GeneratedClass)
		{
			return false;
		}
		Visual->AnimBlueprintClass = Anim->GeneratedClass;
		Visual->HeroSkeletalMesh = Mesh;
		Visual->ActorScale = 1.0f;

		for (auto* SkillAsset : { Sweep, Ignite })
		{
			SkillAsset->SkillCategoryTag = Skill::Category::HeroActive;
			SkillAsset->AllowedPhaseTags.AddTag(Phase::CombatActive);
			SkillAsset->ManaCost = 20.0f;
			SkillAsset->TotalDuration = 1.0f;
			SkillAsset->AnimTrack.AddDefaulted_GetRef().SectionOrSlotName = TEXT("Attack");
		}
		Sweep->DisplayName = LOCTEXT("Sweep", "震慑");
		Sweep->Description = LOCTEXT("SweepHelp", "对落点周围的敌军造成范围伤害和士气冲击。");
		Sweep->CastRange = 750.0f;
		Sweep->CooldownSeconds = 6.0f;
		auto& Hit = Sweep->HitboxTrack.AddDefaulted_GetRef();
		Hit.TimeSeconds = 0.3f;
		Hit.BoxExtentsOrRadiusAngle = FVector2f(320.0f, 0.0f);
		Hit.BaseDamage = 20.0f;
		Hit.ScalingAttributeTag = Attr::Hero::Martial;
		Hit.ScalingCoefficient = 0.25f;
		Hit.MoraleDamage = 8.0f;
		Hit.KnockbackImpulse = 240.0f;
		auto& Feel = Sweep->FeelTrack.AddDefaulted_GetRef();
		Feel.TimeSeconds = Hit.TimeSeconds;
		Feel.HitStopDuration = 0.06f;
		Feel.CameraZoomDelta = -80.0f;
		Feel.ShakeIntensity = 0.25f;

		Ignite->DisplayName = LOCTEXT("Ignite", "引燃");
		Ignite->Description = LOCTEXT("IgniteHelp", "点燃落点地表，蔓延方向受风向影响。");
		Ignite->CastRange = 1800.0f;
		auto& FireKey = Ignite->EnvironmentTrack.AddDefaulted_GetRef();
		FireKey.TimeSeconds = 0.4f;
		FireKey.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
		FireKey.TargetElementOrWeatherTag = Element::Fire;
		FireKey.Radius = 260.0f;
		FireKey.DurationTicks = 45;

		// 战前军师技由仿真一次性执行整条时间轴，每种每场限一次。
		for (auto* SkillAsset : { Wind, Rain })
		{
			SkillAsset->SkillCategoryTag = Skill::Category::AdvisorStratagem;
			SkillAsset->AllowedPhaseTags.AddTag(Phase::PreBattle);
			SkillAsset->MaxUsesPerBattle = 1;
			SkillAsset->ManaCost = 15.0f;
			SkillAsset->bInfiniteCastRange = true;
		}
		Wind->DisplayName = LOCTEXT("Wind", "起风");
		Wind->Description = LOCTEXT("WindHelp", "使全场风向沿战场正 X 轴，风力提升至八成。");
		auto& WindKey = Wind->EnvironmentTrack.AddDefaulted_GetRef();
		WindKey.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
		WindKey.NewWindVector = FVector2f(0.8f, 0.0f);

		Rain->DisplayName = LOCTEXT("Rain", "骤雨");
		Rain->Description = LOCTEXT("RainHelp", "将天气切换为暴雨，提高湿度并压缩视距。");
		auto& RainKey = Rain->EnvironmentTrack.AddDefaulted_GetRef();
		RainKey.Operation = EWSFEnvironmentMutationOp::ChangeWeather;
		RainKey.TargetElementOrWeatherTag = Weather::HeavyRain;

		FWSFHeroTableRow Row;
		Row.DisplayName = LOCTEXT("Commander", "统领");
		Row.VisualAsset = Visual;
		Row.BaseAttributes.SetBaseValue(Attr::Hero::Command, 85.0f);
		Row.BaseAttributes.SetBaseValue(Attr::Hero::Martial, 80.0f);
		Row.BaseAttributes.SetBaseValue(Attr::Hero::Intellect, 80.0f);
		Row.BaseAttributes.SetBaseValue(Attr::Hero::MaxHealth, 1800.0f);
		Row.BaseAttributes.SetBaseValue(Attr::Hero::AttackDamage, 65.0f);
		Row.BaseAttributes.SetBaseValue(Attr::Hero::Armor, 24.0f);
		Row.BaseAttributes.SetBaseValue(Attr::Hero::MoveSpeed, 415.0f);
		Row.AttributeGrowthPerLevel.Add(Attr::Hero::Martial, 2.0f);
		Row.AttributeGrowthPerLevel.Add(Attr::Hero::MaxHealth, 80.0f);
		for (auto* SkillAsset : { Sweep, Ignite, Wind, Rain })
		{
			if (!Save(SkillAsset))
			{
				return false;
			}
			Row.InitialSkills.Emplace(SkillAsset);
		}
		Heroes.RowStruct = FWSFHeroTableRow::StaticStruct();
		Heroes.AddRow(TEXT("Commander"), Row);
		return Save(Visual);
	}

	/** 补充可供任意剧本引用的技能与武将表，不改写基础表，原有实战演示的槽序保持不变。 */
	bool BuildSkillLibrary()
	{
		using namespace WSFTags;
		auto* Base = Load<UDataTable>(TEXT("Examples/Data/DT_Heroes"));
		const auto* Original = Base ? Base->FindRow<FWSFHeroTableRow>(TEXT("Commander"), TEXT("SkillLibrary")) : nullptr;
		auto* Table = Create<UDataTable>(TEXT("Examples/Data/DT_SkillHeroes"));
		auto* Boost = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Empower"));
		auto* Raise = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Earthwork"));
		auto* Freeze = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Freeze"));
		auto* Impact = Create<UWSFSkillDataAsset>(TEXT("Battle/Skills/DA_Shatter"));
		if (!Table || !Original || Original->InitialSkills.IsEmpty() || !Boost || !Raise || !Freeze || !Impact) { return false; }
		for (auto* Item : { Boost, Raise, Freeze, Impact })
		{
			Item->SkillCategoryTag = Skill::Category::HeroActive;
			Item->AllowedPhaseTags.AddTag(Phase::CombatActive);
			Item->ManaCost = 10;
			Item->CooldownSeconds = 2;
			Item->CastRange = 1800;
			Item->TotalDuration = 1;
			Item->AnimTrack.AddDefaulted_GetRef().SectionOrSlotName = TEXT("Attack");
			if (Item != Boost)
			{
				auto& Key = Item->EnvironmentTrack.AddDefaulted_GetRef();
				Key.TimeSeconds = .2f;
				Key.Radius = 210;
			}
		}
		Boost->DisplayName = LOCTEXT("Empower", "激励");
		Boost->Description = LOCTEXT("EmpowerDesc", "三秒内自身技能伤害计算时武力增加四十。同源逐层到期。");
		Boost->CastRange = 0;
		auto& Effect = Boost->CustomPayloads.AddDefaulted_GetRef().InitializeAs<FWSFSkillScalingEffect>();
		Effect.Status = Status::Empowered;
		Effect.Attribute = Attr::Hero::Martial;
		Effect.Magnitude = 40;
		Effect.DurationSteps = 90;
		Raise->DisplayName = LOCTEXT("Earthwork", "筑台");
		Raise->EnvironmentTrack[0].Operation = EWSFEnvironmentMutationOp::DeformTerrainHeight;
		Raise->EnvironmentTrack[0].HeightDelta = 60;
		Freeze->DisplayName = LOCTEXT("Freeze", "凝冰");
		Freeze->EnvironmentTrack[0].TargetElementOrWeatherTag = Element::FreezeIce;
		Impact->DisplayName = LOCTEXT("Shatter", "破冰");
		Impact->EnvironmentTrack[0].Operation = EWSFEnvironmentMutationOp::ShatterIce;
		for (auto* Item : { Boost, Raise, Freeze, Impact })
		{
			if (!Item->HasValidCastParameters() || !Save(Item)) { return false; }
		}
		Table->RowStruct = FWSFHeroTableRow::StaticStruct();
		Table->AddRow(TEXT("Commander"), *Original);
		auto Specialist = *Original;
		Specialist.DisplayName = LOCTEXT("Engineer", "工师");
		Specialist.InitialSkills.Reset();
		Specialist.InitialSkills.Emplace(Boost);
		Specialist.InitialSkills.Add(Original->InitialSkills[0]);
		for (auto* Item : { Raise, Freeze, Impact }) { Specialist.InitialSkills.Emplace(Item); }
		Table->AddRow(TEXT("Engineer"), Specialist);
		return Save(Table);
	}

	bool BuildData()
	{
		auto* Rules = Create<UWSFBattleRuleConfig>(TEXT("Battle/DA_BattleRules"));
		auto* Troops = Create<UDataTable>(TEXT("Examples/Data/DT_Troops"));
		auto* Heroes = Create<UDataTable>(TEXT("Examples/Data/DT_Heroes"));
		if (!Rules || !Troops || !Heroes || !BuildTerrain() || !BuildTroops(*Troops) || !BuildHeroTable(*Heroes))
		{
			return false;
		}

		Rules->PreBattleAllowedSkillCategories.AddTag(WSFTags::Skill::Category::AdvisorStratagem);
		Rules->CombatAllowedSkillCategories.AddTag(WSFTags::Skill::Category::HeroActive);

		// 两张表负责追踪所有软引用。范例不接受警告，以免初始技能在默认规则下不可用。
		TArray<UObject*> Roots = { Rules, Troops, Heroes };
		const auto Report = WSFAssetValidation::Check(Roots);
		for (const auto& Issue : Report.Issues)
		{
			UE_LOG(LogWSFEditor, Error, TEXT("%s"), *Issue.Format().ToString());
		}
		return Report.NumChecked == Roots.Num() && Report.Issues.IsEmpty()
			&& Save(Rules) && Save(Troops) && Save(Heroes);
	}
}

#undef LOCTEXT_NAMESPACE

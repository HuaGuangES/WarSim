// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Behavior/WSFBehaviorProfile.h"
#include "Data/WSFCapabilities.h"
#include "Data/WSFHeroTypes.h"
#include "Data/WSFTroopTypes.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/DataTable.h"
#include "Examples/WSFExampleBuilder.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Validation/WSFAssetValidation.h"

/**
 * @file WSFExampleDataTest.cpp
 * @brief 从插件挂载点读回已保存的范例，不依赖生成进程的临时对象。检查引用与战斗中的实际执行结果。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleDataTest, "WarSim.M3.Examples.Data",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleDataTest::RunTest(const FString& Parameters)
{
	using namespace WSFExamples;
	auto* Troops = Load<UDataTable>(TEXT("Examples/Data/DT_Troops"));
	auto* Heroes = Load<UDataTable>(TEXT("Examples/Data/DT_Heroes"));
	auto* Rules = Load<UWSFBattleRuleConfig>(TEXT("Battle/DA_BattleRules"));
	auto* Matrix = Load<UWSFElementReactionMatrix>(TEXT("Environment/DA_Reactions"));
	if (!TestTrue(TEXT("可读取兵种、武将、战斗规则和反应矩阵"), Troops && Heroes && Rules && Matrix))
	{
		return false;
	}

	TArray<UObject*> Roots = { Troops, Heroes, Rules };
	const auto Report = WSFAssetValidation::Check(Roots);
	TestEqual(TEXT("两张表与规则均被校验"), Report.NumChecked, Roots.Num());
	for (const auto& Issue : Report.Issues)
	{
		AddError(Issue.Format().ToString());
	}

	// 校验器允许宿主省略软引用，范例则要求每一行都有真实可用的表现资源。
	TMap<FName, FWSFTroopTableRow> Rows;
	for (const TCHAR* Name : { TEXT("Infantry"), TEXT("Guard"), TEXT("Archer"), TEXT("Cavalry"), TEXT("WoodenDummy") })
	{
		const auto* Row = Troops->FindRow<FWSFTroopTableRow>(FName(Name), TEXT("WSFExamples"));
		const auto* Visual = Row ? Row->VisualAsset.LoadSynchronous() : nullptr;
		if (!TestTrue(FString::Printf(TEXT("%s 表现资源完整"), Name), Visual
			&& !Visual->VATStaticMesh.IsNull() && !Visual->VATMaterial.IsNull()))
		{
			return false;
		}
		Rows.Add(FName(Name), *Row);
	}
	// 共享护卫规则不会改变兵种的基础能力，木傀儡没有步兵和卫队的专属装备。
	const auto* Escort = Load<UWSFBehaviorProfile>(TEXT("Examples/Data/Tactics/DA_Behavior_Escort"));
	const auto* Assault = Load<UWSFBehaviorProfile>(TEXT("Examples/Data/Tactics/DA_Behavior_Assault"));
	const auto* Ranged = Load<UWSFBehaviorProfile>(TEXT("Examples/Data/Tactics/DA_Behavior_Ranged"));
	TestTrue(TEXT("兵种表持有三份共享战术行为"), Escort && Assault && Ranged
		&& Rows.FindChecked(TEXT("Infantry")).BehaviorProfile.Get() == Escort
		&& Rows.FindChecked(TEXT("Guard")).BehaviorProfile.Get() == Escort
		&& Rows.FindChecked(TEXT("WoodenDummy")).BehaviorProfile.Get() == Escort
		&& Rows.FindChecked(TEXT("Cavalry")).BehaviorProfile.Get() == Assault
		&& Rows.FindChecked(TEXT("Archer")).BehaviorProfile.Get() == Ranged);

	FWSFCapabilitySet Abilities;
	const auto& Dummy = Rows.FindChecked(TEXT("WoodenDummy"));
	Abilities.Initialize(Dummy);
	TestTrue(TEXT("测试兵种有独立表现，仅使用低频普通近战"), Dummy.VisualAsset != Rows.FindChecked(TEXT("Infantry")).VisualAsset
		&& Dummy.MaxHealth >= 1000.0f && Dummy.AttackInterval >= 3.0f && Dummy.AttackDamage > 0.0f && Dummy.AttackDamage <= 1.0f
		&& Abilities.Has(WSFTags::Capability::Melee) && !Abilities.Has(WSFTags::Capability::Shield)
		&& !Abilities.Has(WSFTags::Capability::Brace) && !Abilities.Has(WSFTags::Capability::Charge));
	Abilities.Initialize(Rows.FindChecked(TEXT("Infantry")));
	TestTrue(TEXT("步兵额外拥有举盾能力"), Abilities.Has(WSFTags::Capability::Shield) && !Abilities.Has(WSFTags::Capability::Brace));
	Abilities.Initialize(Rows.FindChecked(TEXT("Guard")));
	TestTrue(TEXT("卫队可驻定架枪"), Abilities.Has(WSFTags::Capability::Brace) && !Abilities.Has(WSFTags::Capability::Shield));
	Abilities.Initialize(Rows.FindChecked(TEXT("Archer")));
	TestTrue(TEXT("弓手可以远程攻击"), Abilities.Has(WSFTags::Capability::Ranged) && !Abilities.Has(WSFTags::Capability::Charge));
	Abilities.Initialize(Rows.FindChecked(TEXT("Cavalry")));
	TestTrue(TEXT("骑兵可发起冲锋"), Abilities.Has(WSFTags::Capability::Charge) && !Abilities.Has(WSFTags::Capability::Ranged));

	const FName Commander(TEXT("Commander"));
	const auto* Template = Heroes->FindRow<FWSFHeroTableRow>(Commander, TEXT("WSFExamples"));
	const auto* HeroVisual = Template ? Template->VisualAsset.LoadSynchronous() : nullptr;
	if (!TestTrue(TEXT("主将具有骨骼网格和四个技能槽"), HeroVisual && !HeroVisual->HeroSkeletalMesh.IsNull()
		&& Template->InitialSkills.Num() == 4))
	{
		return false;
	}
	int32 Slot = 0;
	for (const TCHAR* Name : { TEXT("DA_Sweep"), TEXT("DA_Ignite"), TEXT("DA_Wind"), TEXT("DA_Rain") })
	{
		const auto* Skill = Template->InitialSkills[Slot].LoadSynchronous();
		if (!TestTrue(FString::Printf(TEXT("技能槽 %d 对应 %s"), Slot, Name), Skill && Skill->GetFName() == FName(Name)))
		{
			return false;
		}
		if (Slot < 2)
		{
			TestTrue(TEXT("战中技能指定武将攻击段落"), !Skill->AnimTrack.IsEmpty()
				&& Skill->AnimTrack[0].SectionOrSlotName == TEXT("Attack"));
		}
		++Slot;
	}

	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	Context.RuleConfigOverride = Rules;
	for (const TCHAR* Name : { TEXT("Plain"), TEXT("Forest"), TEXT("ShallowWater"), TEXT("HighPlateau"), TEXT("ScorchedEarth") })
	{
		auto* Terrain = Load<UWSFTerrainProfile>(FString(TEXT("Environment/Terrain/DA_")) + Name);
		if (!TestNotNull(FString::Printf(TEXT("读取地表 %s"), Name), Terrain))
		{
			return false;
		}
		Context.TerrainPalette.Add(Terrain);
	}

	// 交战双方保持间距，避免普通近战伤害掩盖范围判定。另设一处林地验证反应矩阵覆盖默认持续期。
	FWSFBattleField25D Field;
	Field.Initialize(32, 20, 100.0f, FVector2f(-1600, -1000));
	Field.GetCellMutable(16, 16).TerrainPaletteIndex = 1;
	Context.ParticipatingSquads.Add({ FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Infantry"), 1, FVector2f(-500, 0), 0.0f });
	Context.ParticipatingSquads.Add({ FWSFSquadId(2), Context.RightSideFactionId, TEXT("Guard"), 1, FVector2f(350, 0), 180.0f });
	auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
	Hero.HeroId = FWSFHeroId(1);
	Hero.HeroRowName = Commander;
	Hero.FactionId = Context.LeftSideFactionId;
	TMap<FName, FWSFHeroTableRow> HeroRows;
	HeroRows.Add(Commander, *Template);
	FWSFBattleSimulation Sim;
	if (!TestTrue(TEXT("使用范例资产创建独立战局"), Sim.InitializeBattle(Context, Field, Rows, HeroRows, Matrix)))
	{
		return false;
	}

	TestFalse(TEXT("布阵阶段拒绝交战技能"), Sim.CanCastHeroSkill(Hero.HeroId, 0));
	TestTrue(TEXT("战前改变风向和风力"), Sim.TryCastHeroSkill(Hero.HeroId, 2, FVector2f::ZeroVector)
		&& Sim.GetEnvironment().GetWindVector().Equals(FVector2f(0.8f, 0.0f)));
	TestTrue(TEXT("战前切换暴雨并提高湿度"), Sim.TryCastHeroSkill(Hero.HeroId, 3, FVector2f::ZeroVector)
		&& Sim.GetEnvironment().WeatherTag == WSFTags::Weather::HeavyRain && Sim.GetEnvironment().AmbientWetness >= 0.85f);
	TestTrue(TEXT("切换到交战阶段"), Sim.StartCombat());
	TestFalse(TEXT("交战阶段拒绝军师技"), Sim.IsSkillAllowedInPhase(*Template->InitialSkills[2].Get(), EWSFBattlePhase::CombatActive));

	const auto& Units = Sim.GetUnits();
	const int32 Enemy = Units.FactionId.IndexOfByKey(Context.RightSideFactionId);
	if (!TestTrue(TEXT("敌军位于场内"), Units.Health.IsValidIndex(Enemy)))
	{
		return false;
	}
	const float Before = Units.Health[Enemy];
	TestTrue(TEXT("施放震慑"), Sim.TryCastHeroSkill(Hero.HeroId, 0, Units.Pos2D[Enemy]));
	TestTrue(TEXT("施放引燃"), Sim.TryCastHeroSkill(Hero.HeroId, 1, Field.CellToWorldCenter(16, 16)));
	TestFalse(TEXT("冷却期间不能重复施放"), Sim.CanCastHeroSkill(Hero.HeroId, 1));
	TestEqual(TEXT("判定帧之前没有伤害"), Units.Health[Enemy], Before);
	for (int32 Frame = 0; Frame < 14; ++Frame)
	{
		Sim.StepFixedTick(1.0f / 30.0f);
	}
	TestTrue(TEXT("范围判定生效"), Units.Health[Enemy] < Before);
	const auto& Fire = Sim.GetCellElement(16, 16);
	TestTrue(TEXT("林地引燃采用矩阵持续期"), Fire.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)
		&& Fire.RemainingTicks > 45);
	return true;
}

#endif

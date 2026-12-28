// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "NativeGameplayTags.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTagResolutionTests
{
	// 仅测试构建注册这些标签。在原生父类下故意选取与旧别名冲突的叶名，验证层级优先。
	UE_DEFINE_GAMEPLAY_TAG_STATIC(AntiCavalry, "WSFTest.Role.AntiCavalry");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Dismounted, "WSFTest.Motion.Dismounted");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(InfantryChild, "WSF.Troop.Infantry.WSFTest.Mounted");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(MountedChild, "WSF.MoveType.Cavalry.WSFTest.Scout");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyMounted, "WSFTest.Motion.Mounted");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacySiege, "WSFTest.Role.Catapult");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(AntiSiege, "WSFTest.Siege.Defender");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(AttackSpeed, "WSFTest.Attribute.AttackSpeed");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacySpeed, "WSFTest.Attribute.MoveSpeed");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyHP, "WSFTest.Attribute.MaxHealth");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyAdvisor, "WSFTest.Skill.AdvisorStratagem");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(LegacyIce, "WSFTest.Element.FreezeIce");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(Damage, "WSFTest.Element.Damage");

	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTagResolution, "WarSim.M2.Battle.TagResolution", Flags)

	bool FTagResolution::RunTest(const FString&)
	{
		using namespace WSFBattleSimInternal;
		FWSFBattleField25D Field;
		Field.Initialize(44, 26, 100, FVector2f(-2200, -1300));
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);

		// 只改变兵种行名或授权不应改变运动学物理分类。复用实际部署入口与完整武将属性账本。
		FWSFTroopTableRow Foot, Rider;
		Foot.TroopCategoryTag = AntiCavalry;
		Foot.MovementTypeTag = Dismounted;
		Foot.bOverrideCapabilities = true;
		Foot.Capabilities.AddTag(WSFTags::Capability::Charge);
		Rider.bOverrideCapabilities = true;
		Rider.bIsMountedCavalry = true;
		Rider.TroopCategoryTag = AntiSiege;
		Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("A"), 1, {-900, -300}, 0});
		Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.LeftSideFactionId, TEXT("Mounted"), 1, {-900, 300}, 0});
		Context.ParticipatingSquads.Add({FWSFSquadId(3), Context.RightSideFactionId, TEXT("B"), 1, {900, 0}, 180});

		auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroRowName = TEXT("Hero");
		Hero.FactionId = Context.LeftSideFactionId;
		FWSFHeroTableRow HeroRow;
		HeroRow.BaseAttributes.SetBaseValue(LegacySpeed, 355);
		HeroRow.BaseAttributes.SetBaseValue(AttackSpeed, 790);
		HeroRow.BaseAttributes.SetBaseValue(LegacyHP, 940);
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("不同物理与授权组合均能入场"), Sim.InitializeBattle(Context, Field,
			{{TEXT("A"), Foot}, {TEXT("Mounted"), Foot}, {TEXT("B"), Rider}}, {{TEXT("Hero"), HeroRow}})
			&& Sim.GetSquads().Num() == 3 && Sim.GetHeroes().Num() == 1))
		{
			return false;
		}

		const auto& Squads = Sim.GetSquads();
		TestTrue(TEXT("反骑、下马与兵种改名不触发骑乘，非骑乘仍能具备冲锋授权"),
			!IsCavalrySquad(Squads[0]) && !IsCavalrySquad(Squads[1])
			&& Squads[0].BaseCapabilities.IsEnabled(WSFTags::Capability::Charge));
		TestTrue(TEXT("显式骑乘不强制授予冲锋，父级命名空间不产生攻城能力"),
			IsCavalrySquad(Squads[2]) && !IsSiegeSquad(Squads[2])
			&& !Squads[2].BaseCapabilities.IsEnabled(WSFTags::Capability::Charge));
		const auto& Commander = Sim.GetHeroes()[0];
		TestTrue(TEXT("旧表移速与生命正常生效，扩展攻速只保留在账本"),
			Sim.GetUnits().MoveSpeed[Commander.UnitSoAIndex] == 355 && Sim.GetUnits().MaxHealth[Commander.UnitSoAIndex] == 940
			&& Commander.EvaluatedAttributes.GetBaseValue(AttackSpeed) == 790);

		TestTrue(TEXT("原生父类优先，旧表只匹配完整叶名"),
			ClassifyTroopPhysics(InfantryChild, false) == ETroopPhysicsTag::Neutral
			&& ClassifyTroopPhysics(MountedChild, true) == ETroopPhysicsTag::Mounted
			&& ClassifyTroopPhysics(LegacyMounted, true) == ETroopPhysicsTag::Mounted
			&& ClassifyTroopPhysics(LegacySiege, false) == ETroopPhysicsTag::Siege);
		TestTrue(TEXT("兼容原有复合叶名，伤害不能因名称片段被判断为水坝"),
			IsAdvisorStratagemSkillCategory(LegacyAdvisor) && IsFreezeIceElementTag(LegacyIce)
			&& !IsWaterDamSemanticTag(Damage));
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

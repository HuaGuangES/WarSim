// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Misc/AutomationTest.h"
#include "Tags/WSFUnitTags.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFDeathSettlementTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 命中框先扣血，再触发同格即时反应。两条伤害路径都能致死，编制和士气只能结算一次。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSkillReactionDeath, "WarSim.M2.Battle.Combat.SkillReactionDeath", Flags)

	bool FSkillReactionDeath::RunTest(const FString&)
	{
		auto* Matrix = NewObject<UWSFElementReactionMatrix>();
		auto& Reaction = Matrix->ReactionRules.AddDefaulted_GetRef();
		Reaction.IncomingElementTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::Fire);
		Reaction.TargetSurfaceOrTerrainTag = FWSFElementalSurfaceSolver::ResolveBuiltinElementToTag(EWSFBuiltinElementType::FlammableOil);
		Reaction.InstantDamage = 100000.0f;
		Reaction.MoraleShock = 6.0f;

		auto* Skill = NewObject<UWSFSkillDataAsset>();
		Skill->bInfiniteCastRange = true;
		Skill->CooldownSeconds = 0.0f;
		Skill->ManaCost = 0.0f;
		auto& Hit = Skill->HitboxTrack.AddDefaulted_GetRef();
		Hit.BoxExtentsOrRadiusAngle.X = 10.0f;
		Hit.BaseDamage = 100000.0f;
		Hit.MoraleDamage = 0.0f;
		Hit.ElementTagToApply = Reaction.IncomingElementTag;

		FWSFBattleField25D Field;
		Field.Initialize(40, 24, 100, FVector2f(-2000, -1200));
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Unit"), 1, {-900, 0}, 0});
		Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Unit"), 1, {850, -450}, 180});
		Context.ParticipatingSquads.Add({FWSFSquadId(3), Context.RightSideFactionId, TEXT("Unit"), 1, {850, 450}, 180});
		auto& Caster = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Caster.HeroId = FWSFHeroId(1);
		Caster.FactionId = Context.LeftSideFactionId;
		Caster.HeroRowName = TEXT("Caster");
		auto& Defender = Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Defender.HeroId = FWSFHeroId(2);
		Defender.FactionId = Context.RightSideFactionId;
		Defender.HeroRowName = TEXT("Defender");
		FWSFHeroTableRow CasterRow;
		CasterRow.InitialSkills.Emplace(Skill);
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("建立两支相隔的守军和双方主将"), Sim.InitializeBattle(Context, Field,
			{{TEXT("Unit"), FWSFTroopTableRow()}}, {{TEXT("Caster"), CasterRow}, {TEXT("Defender"), FWSFHeroTableRow()}}, Matrix)
			&& Sim.StartCombat()))
		{
			return false;
		}

		// 零时刻直接结算，排除逻辑步中的自然恢复、普通攻击和溃逃判定。
		Sim.GetRuleConfigMutable()->HeroFallenArmyMoraleShock = 17.0f;
		const auto& Squads = Sim.GetSquads();
		const auto& Heroes = Sim.GetHeroes();
		const auto& Units = Sim.GetUnits();
		const int32 Soldier = Squads[1].MemberUnitIndices[0];
		const float OriginalMorale = Squads[1].CurrentMorale;
		const float ReserveMorale = Squads[2].CurrentMorale;
		const auto Ignite = [&](int32 Unit)
		{
			const auto Position = Units.Pos2D[Unit];
			Sim.ApplySurfaceElementCircle(Field.CellToWorldCenter(Field.WorldToCell(Position)), 40.0f,
				EWSFBuiltinElementType::FlammableOil, 30);
			return Sim.TryCastHeroSkill(Heroes[0].HeroId, 0, Position);
		};
		if (!TestTrue(TEXT("命中士兵并引燃其脚下的油"), Ignite(Soldier)))
		{
			return false;
		}
		TestTrue(TEXT("致死后清除击退速度和目标"), !Units.bAlive[Soldier] && Units.Health[Soldier] == 0.0f
			&& Units.Vel2D[Soldier].IsZero() && Units.LastTargetUnitIndex[Soldier] == INDEX_NONE
			&& Units.AnimState[Soldier] == EWSFUnitAnimState::Dead);
		TestEqual(TEXT("守军只减少一人"), Squads[1].AliveCount, 0);
		TestEqual(TEXT("先受反应冲击，再扣一次阵亡士气"), Squads[1].CurrentMorale, OriginalMorale - 6.0f - 5.8f);
		TestEqual(TEXT("远处守军不受士兵阵亡影响"), Squads[2].CurrentMorale, ReserveMorale);

		const int32 HeroUnit = Heroes[1].UnitSoAIndex;
		TestTrue(TEXT("同一种复合伤害击倒主将"), Ignite(HeroUnit) && !Units.bAlive[HeroUnit]);
		TestEqual(TEXT("存活友军只受到一次主将阵亡冲击"), Squads[2].CurrentMorale, ReserveMorale - 17.0f);
		TestEqual(TEXT("全灭军团不再承受主将阵亡冲击"), Squads[1].CurrentMorale, OriginalMorale - 6.0f - 5.8f);
		TestEqual(TEXT("技能和反应不增加军团击杀"), Squads[0].KillCount, 0);
		TestTrue(TEXT("技能和反应不产生普攻怒气"), Heroes[0].CurrentRage == 0.0f && Heroes[1].CurrentRage == 0.0f);
		return true;
	}

	/** 同一击依次命中两名仅剩一点生命的武将。首名武将收到本次受击怒气，阵亡后不再分得第二次。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCleaveRageOrder, "WarSim.M2.Battle.Combat.CleaveRageOrder", Flags)

	bool FCleaveRageOrder::RunTest(const FString&)
	{
		// 空场双方相距 200 厘米，次目标横向偏移 160 厘米。两名守将均在扇区内，主目标更近。
		FWSFBattleField25D Field;
		Field.Initialize(4, 12, 100, FVector2f(-200, -600));
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		for (int32 Id = 1; Id <= 3; ++Id)
		{
			auto& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(Id);
			Hero.FactionId = Id == 1 ? Context.LeftSideFactionId : Context.RightSideFactionId;
			Hero.HeroRowName = Id == 1 ? TEXT("Attacker") : TEXT("Defender");
		}
		FWSFHeroTableRow Attacker;
		Attacker.CollisionRadius = 60.0f;
		Attacker.MaxRage = 2.0f;
		Attacker.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::MoveSpeed, 0.0f);
		Attacker.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::AttackDamage, 1000.0f);
		FWSFHeroTableRow Defender;
		Defender.CollisionRadius = 60.0f;
		Defender.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::MoveSpeed, 0.0f);
		Defender.BaseAttributes.SetBaseValue(WSFTags::Attr::Hero::MaxHealth, 1.0f);
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("仅武将参战"), Sim.InitializeBattle(Context, Field, {},
			{{TEXT("Attacker"), Attacker}, {TEXT("Defender"), Defender}}) && Sim.StartCombat()))
		{
			return false;
		}
		Sim.SetOpponentOrdersEnabled(false);
		Sim.StepFixedTick(1.0f / 30.0f);
		const auto& Heroes = Sim.GetHeroes();
		const auto& Units = Sim.GetUnits();
		TestTrue(TEXT("同一步内两名守将均已阵亡"), !Units.bAlive[Heroes[1].UnitSoAIndex] && !Units.bAlive[Heroes[2].UnitSoAIndex]);
		constexpr float RagePerHit = 1.0f * 0.08f + 1.2f;
		TestEqual(TEXT("进攻方两次入账后封顶"), Heroes[0].CurrentRage, Attacker.MaxRage);
		TestEqual(TEXT("先阵亡者只收到首次受击怒气"), Heroes[1].CurrentRage, RagePerHit);
		TestEqual(TEXT("后阵亡者收到两次受击怒气"), Heroes[2].CurrentRage, RagePerHit + RagePerHit);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

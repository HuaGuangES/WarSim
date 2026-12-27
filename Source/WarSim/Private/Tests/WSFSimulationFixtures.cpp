// Copyright WarSim Team. All Rights Reserved.

#include "WSFSimulationFixtures.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "NativeGameplayTags.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFBattleTags.h"
#include "Tags/WSFEnvironmentTags.h"
#include "WSFEnvironmentSimulator.h"

namespace WarSimFixtures
{
	// 宿主命名空间与插件原生标签必须能独立注册，以覆盖跨命名空间匹配和优先级。
	UE_DEFINE_GAMEPLAY_TAG_STATIC(HostPhase, "WarSim.Phase.PreBattleDeployment");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(HostOil, "WarSim.Element.Oil");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(HostIce, "WarSim.Element.FreezeIce");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(HostCold, "WarSim.Weather.FreezingSnow");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(HostRain, "WarSim.Weather.HeavyRain");
	UE_DEFINE_GAMEPLAY_TAG_STATIC(ChargeCategory, "WarSim.Test.Charge");

	void BuildTroops(TMap<FName, FWSFTroopTableRow>& Rows)
	{
		// 用例只对比架枪质量、冲锋和两种弹道。行名仅供测试定位，正式仿真只接收能力参数。
		auto& Foot = Rows.Add(Heavy);
		Foot.MaxHealth = 145; Foot.AttackDamage = 19; Foot.Armor = 9; Foot.AttackInterval = 1.15f;
		Foot.MoveSpeed = 320; Foot.CollisionRadius = 40; Foot.FormationSlotSpacing = 102;
		Foot.UnitMass = 115; Foot.BracingMassMultiplier = 3.8f; Foot.ChargeBonusMultiplier = 1.15f;
		Foot.AttackRange = 155; Foot.NightVisionRadius = 820; Foot.BaseMorale = 115;
		Foot.CounterBonusTargets.AddTag(ChargeCategory);
		auto& Line = Rows.Add(Shield);
		Line.UnitMass = 95; Line.BracingMassMultiplier = 2.8f; Line.MoveSpeed = 345;
		Line.CollisionRadius = 40; Line.MaxHealth = 155; Line.FormationSlotSpacing = 104;
		auto& Fast = Rows.Add(Charge);
		Fast.TroopCategoryTag = ChargeCategory;
		Fast.bIsMountedCavalry = true;
		Fast.UnitMass = 195; Fast.BracingMassMultiplier = 1.35f; Fast.ChargeBonusMultiplier = 1.7f;
		Fast.MoveSpeed = 520; Fast.CollisionRadius = 50; Fast.FormationSlotSpacing = 136;
		Fast.MaxHealth = 180; Fast.AttackDamage = 24; Fast.AttackRange = 145;
		for (bool bArc : {false, true})
		{
			auto& Ranged = Rows.Add(bArc ? Arc : Direct);
			Ranged.TrajectoryType = bArc ? EWSFProjectileTrajectory::ParabolicArc : EWSFProjectileTrajectory::DirectFlat;
			Ranged.ProjectileSpeed = bArc ? 1350 : 2600;
			Ranged.AttackRange = bArc ? 1950 : 1650;
			Ranged.MaxHealth = bArc ? 88 : 92;
			Ranged.AttackDamage = bArc ? 18 : 22;
			Ranged.AttackInterval = bArc ? 1.35f : 1.45f;
			Ranged.BracingMassMultiplier = bArc ? 1.5f : 1.6f;
			Ranged.ChargeBonusMultiplier = 1.f;
			Ranged.NightVisionRadius = 820; Ranged.UnitMass = bArc ? 70 : 72; Ranged.MoveSpeed = 340;
			Ranged.FormationSlotSpacing = 112; Ranged.CollisionRadius = 38;
		}
	}

	void BuildPalette(TArray<TObjectPtr<UWSFTerrainProfile>>& Palette)
	{
		for (const auto Tag : {WSFTags::Terrain::Plain.GetTag(), WSFTags::Terrain::Forest.GetTag(),
			WSFTags::Terrain::ShallowWater.GetTag()})
		{
			auto* Terrain = NewObject<UWSFTerrainProfile>();
			Terrain->TerrainTag = Tag;
			Terrain->bFlammable = Tag == WSFTags::Terrain::Forest;
			Palette.Add(Terrain);
		}
	}

	FWaterTest::FWaterTest()
	{
		BattleField.Initialize(32, 20, 100.f, FVector2f(-1600,-1000));
		BuildPalette(InitContext.TerrainPalette);
		WaterTarget = BattleField.CellToWorldCenter(X, DamY-3);
		DamTarget = BattleField.CellToWorldCenter(X, DamY);
		InitContext.LeftSideFactionId = FWSFFactionId(1);
		InitContext.RightSideFactionId = FWSFFactionId(2);
		TroopTable.Add(Heavy);
		InitContext.ParticipatingSquads.Add({FWSFSquadId(1), FWSFFactionId(1), Heavy, 4, FVector2f(-950, 0), 0});
		InitContext.ParticipatingSquads.Add({FWSFSquadId(2), FWSFFactionId(2), Heavy, 4, FVector2f(950, 0), 180});
		auto& Hero = InitContext.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(Caster);
		Hero.FactionId = FWSFFactionId(1);
		Hero.HeroRowName = TEXT("Operator");
		auto& Row = HeroTable.Add(Hero.HeroRowName);
		for (int32 Slot = Freeze; Slot <= Breach; ++Slot)
		{
			auto* Skill = NewObject<UWSFSkillDataAsset>();
			Skill->AllowedPhaseTags.AddTag(Slot == Breach ? WSFTags::Phase::CombatActive.GetTag() : WSFTags::Phase::PreBattle.GetTag());
			Skill->bInfiniteCastRange = true;
			Skill->TotalDuration = .12f;
			Skill->ManaCost = Skill->RageCost = 0.f;
			Row.InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(Skill));
			// 先改变天气，再由局部技能轨道落到目标格，保留真实时间轴触发顺序。
			if (Slot == Freeze || Slot == Breach)
			{
				auto& Weather = Skill->EnvironmentTrack.AddDefaulted_GetRef();
				Weather.Operation = EWSFEnvironmentMutationOp::ChangeWeather;
				Weather.AreaShape = EWSFSkillShape25D::GlobalField;
				Weather.TargetElementOrWeatherTag = Slot == Freeze ? HostCold.GetTag() : WSFTags::Weather::Clear.GetTag();
			}
			auto& Key = Skill->EnvironmentTrack.AddDefaulted_GetRef();
			Key.Operation = EWSFEnvironmentMutationOp::ApplyElementSurface;
			Key.AreaShape = EWSFSkillShape25D::Circle;
			Key.Radius = 120;
			Key.DurationTicks = 220;
			if (Slot == Freeze) { Key.TimeSeconds = .05f; Key.TargetElementOrWeatherTag = HostIce; }
			else if (Slot == Oil) { Key.TargetElementOrWeatherTag = HostOil; }
			else if (Slot == Wind)
			{
				Key.Operation = EWSFEnvironmentMutationOp::ChangeWindVector;
				Key.AreaShape = EWSFSkillShape25D::GlobalField;
				Key.NewWindVector = FVector2f(1,0);
			}
			else { Key.TimeSeconds = .02f; Key.Operation = EWSFEnvironmentMutationOp::BreachObstacleOrDam; }
		}
	}

	void FWaterTest::FillChannel(FWSFBattleSimulation& Sim)
	{
		const auto& Field = Sim.GetBattleField();
		auto& Env = Sim.GetEnvironmentSimulator();
		// 两侧设置不可渗透边界。上下游等高，破坝后的输水只来自水位差。
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 Side : {X-1, X+1})
			{
				Env.GetCellElementMutable(Field.GetCellIndex(Side,Y)).bHydraulicWall = 1;
			}
			if (Y == DamY) { Env.GetCellElementMutable(Field.GetCellIndex(X,Y)).bWaterDamBarrier = 1; }
			else { Env.SetWaterDepth(Field, X, Y, Y < DamY ? 35.f : 135.f); }
		}
	}
}
#endif

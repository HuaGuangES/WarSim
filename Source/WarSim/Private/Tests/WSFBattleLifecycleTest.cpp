// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFChecksum.h"
#include "Misc/CommandLine.h"
#include "UObject/GarbageCollection.h"
#include "Simulation/WSFBattleSimulation.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

namespace WSFBattleLifecycleTests
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
	static constexpr float FixedDt = 1.0f / 30.0f;

	/** 小型平地只放两个方阵。关闭默认对手 AI，所有决策来自测试按逻辑帧发出的输入。 */
	struct FScenario
	{
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		TMap<FName, FWSFTroopTableRow> Troops;
		TMap<FName, FWSFHeroTableRow> Heroes;
		const FName TroopName = TEXT("LifecycleTroop");

		FScenario()
		{
			Field.Initialize(24, 12, 100.0f, FVector2f(-1200.0f, -600.0f));
			Context.RandomSeed = 24019;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingSquads.Add({ FWSFSquadId(11), Context.LeftSideFactionId, TroopName, 3, FVector2f(-600.0f, 0.0f), 0.0f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(22), Context.RightSideFactionId, TroopName, 4, FVector2f(600.0f, 0.0f), 180.0f });
			Troops.Add(TroopName, FWSFTroopTableRow());
		}

		void Initialize(FWSFBattleSimulation& Simulation, const UWSFElementReactionMatrix* Matrix = nullptr) const
		{
			Simulation.InitializeBattle(Context, Field, Troops, Heroes, Matrix);
			Simulation.SetOpponentAIDirector(nullptr);
		}
	};

	/** 校验逐帧公开的逻辑状态。跳过地址、字节填充、显示文本和依赖渲染帧率的表现计时器。 */
	static uint64 FrameChecksum(const FWSFBattleSimulation& Simulation)
	{
		FWSFChecksum Sum;
		Sum.AddUInt8(static_cast<uint8>(Simulation.GetPhase()));
		Sum.AddFloat(Simulation.GetElapsedCombatSeconds());
		for (const FWSFFactionId Side : { Simulation.GetLeftFactionId(), Simulation.GetRightFactionId() })
		{
			Sum.AddUInt8(static_cast<uint8>(Simulation.GetFactionMacroCommand(Side)));
			Sum.AddFloat(Simulation.GetFactionCommandCooldown(Side));
		}
		for (const FWSFSquadRuntime& Squad : Simulation.GetSquads())
		{
			Squad.SquadId.AppendChecksum(Sum);
			Sum.AddVector2f(Squad.AnchorPos2D);
			Sum.AddVector2f(Squad.TargetAnchorPos2D);
			Sum.AddFloat(Squad.CurrentMorale);
			Sum.AddInt32(Squad.AliveCount);
			Sum.AddBool(Squad.bIsRouting);
			Sum.AddBool(Squad.bIsBracing);
		}
		const FWSFUnitSoA& Units = Simulation.GetUnits();
		Sum.AddInt32(Units.NumUnits);
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			Sum.AddVector2f(Units.Pos2D[I]);
			Sum.AddVector2f(Units.Vel2D[I]);
			Sum.AddFloat(Units.FacingRad[I]);
			Sum.AddFloat(Units.Health[I]);
			Sum.AddFloat(Units.AttackCooldown[I]);
			Sum.AddFloat(Units.StaggerTimer[I]);
			Sum.AddInt32(Units.LastTargetUnitIndex[I]);
			Sum.AddUInt8(Units.bAlive[I]);
		}
		Sum.AddInt32(Simulation.GetProjectiles().Num());
		for (const FWSFProjectileInstance& Projectile : Simulation.GetProjectiles())
		{
			Sum.AddInt32(Projectile.SourceUnitIndex);
			Sum.AddVector3f(Projectile.Pos3D);
			Sum.AddVector3f(Projectile.Vel3D);
			Sum.AddFloat(Projectile.RemainingLifetime);
		}
		Simulation.GetEnvironment().AppendChecksum(Sum);
		for (const FWSFCellElementState& Cell : Simulation.GetEnvironmentSimulator().GetElementCells())
		{
			Cell.AppendChecksum(Sum);
		}
		return Sum.Finalize();
	}

	/** 只统计仿真对象主动上报的强引用，不在编辑器进程中强制全局垃圾回收。 */
	struct FAssetReferenceCounter final : FReferenceCollector
	{
		TMap<const UObject*, int32> Counts;
		virtual bool IsIgnoringArchetypeRef() const override { return false; }
		virtual bool IsIgnoringTransient() const override { return false; }
		virtual void HandleObjectReference(UObject*& Object, const UObject*, const FProperty*) override
		{
			if (Object)
			{
				++Counts.FindOrAdd(Object);
			}
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2InputReplayTest,
	"WarSim.M2.SameSeedInputReplay",
	WSFBattleLifecycleTests::Flags)

bool FWSFM2InputReplayTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario Scenario;
	FWSFTroopTableRow& Troop = Scenario.Troops.FindChecked(Scenario.TroopName);
	Troop.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
	Troop.AttackRange = 1800.0f;
	Troop.MaxHealth = 10000.0f;

	FWSFBattleSimulation A;
	FWSFBattleSimulation B;
	Scenario.Initialize(A);
	// 不同种子应能改变随机初始冷却，避免指纹遗漏随机状态仍然通过测试。
	++Scenario.Context.RandomSeed;
	Scenario.Initialize(B);
	TestTrue(TEXT("初始冷却能区分不同种子"), FrameChecksum(A) != FrameChecksum(B));
	--Scenario.Context.RandomSeed;
	Scenario.Initialize(B);
	TestEqual(TEXT("相同种子重新初始化后状态一致"), FrameChecksum(A), FrameChecksum(B));
	if (!TestTrue(TEXT("双实例均可开战"), A.StartCombat() && B.StartCombat()))
	{
		return false;
	}

	bool bSawProjectile = false;
	for (int32 Tick = 0; Tick < 150; ++Tick)
	{
		for (FWSFBattleSimulation* Sim : { &A, &B })
		{
			if (Tick == 0)
			{
				TestTrue(TEXT("开场驻定"), Sim->IssueMacroCommand(Sim->GetLeftFactionId(), EWSFMacroCommandType::HoldAndBrace));
			}
			if (Tick == 30)
			{
				Sim->ApplySurfaceElementCircle(FVector2f(50.0f, 350.0f), 90.0f, EWSFBuiltinElementType::Fire, 12);
			}
			if (Tick == 100)
			{
				TestTrue(TEXT("冷却结束后变更军令"), Sim->IssueMacroCommand(Sim->GetLeftFactionId(), EWSFMacroCommandType::AllOutCharge));
			}
			Sim->StepFixedTick(FixedDt);
		}
		bSawProjectile |= !A.GetProjectiles().IsEmpty();
		const uint64 StateA = FrameChecksum(A);
		const uint64 StateB = FrameChecksum(B);
		if (StateA != StateB)
		{
			AddError(FString::Printf(TEXT("输入重放首次分叉于第 %d 帧，指纹 %llu 与 %llu"), Tick + 1, StateA, StateB));
			return false;
		}
	}
	TestTrue(TEXT("重放覆盖实际的随机索敌和飞行轨迹"), bSawProjectile);
	TestTrue(TEXT("双实例均完成 150 个交战帧"), A.GetPhase() == EWSFBattlePhase::CombatActive && B.GetPhase() == EWSFBattlePhase::CombatActive);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFM2FullDurationSettlementTest,
	"WarSim.M2.FullDurationSettlementAndReferences",
	WSFBattleLifecycleTests::Flags)

bool FWSFM2FullDurationSettlementTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario Scenario;
	auto* Rules = NewObject<UWSFBattleRuleConfig>(GetTransientPackage());
	auto* Terrain = NewObject<UWSFTerrainProfile>(GetTransientPackage());
	auto* Matrix = NewObject<UWSFElementReactionMatrix>(GetTransientPackage());
	auto* Skill = NewObject<UWSFSkillDataAsset>(GetTransientPackage());
	Scenario.Context.RuleConfigOverride = Rules;
	Scenario.Context.TerrainPalette.Add(Terrain);
	FWSFHeroInstance& Hero = Scenario.Context.ParticipatingHeroes.AddDefaulted_GetRef();
	Hero.HeroId = FWSFHeroId(1);
	Hero.FactionId = Scenario.Context.LeftSideFactionId;
	Hero.HeroRowName = TEXT("LifecycleHero");
	Scenario.Heroes.FindOrAdd(Hero.HeroRowName).InitialSkills.Emplace(Skill);

	// 第 60 秒附近让一条时间轴跨过引用枚举点，延迟命中一个静止士兵。其余兵员应存活至超时。
	Skill->bInfiniteCastRange = true;
	FWSFSkillHitboxTrackKey& Hit = Skill->HitboxTrack.AddDefaulted_GetRef();
	Hit.TimeSeconds = 0.75f;
	Hit.BoxExtentsOrRadiusAngle = FVector2f(35.0f, 0.0f);
	Hit.BaseDamage = 1000.0f;
	Hit.KnockbackImpulse = 0.0f;

	FWSFBattleSimulation Sim;
	Scenario.Initialize(Sim, Matrix);
	if (!TestTrue(TEXT("双方开战后原地驻定"), Sim.StartCombat()
		&& Sim.IssueMacroCommand(Sim.GetLeftFactionId(), EWSFMacroCommandType::HoldAndBrace)
		&& Sim.IssueMacroCommand(Sim.GetRightFactionId(), EWSFMacroCommandType::HoldAndBrace)))
	{
		return false;
	}

	constexpr int32 TimeoutTick = 90 * 30;
	for (int32 Tick = 1; Tick <= TimeoutTick; ++Tick)
	{
		if (Tick == 60 * 30 - 10)
		{
			if (!TestTrue(TEXT("右侧方阵仍有目标"), Sim.GetSquads().Num() == 2 && !Sim.GetSquads()[1].MemberUnitIndices.IsEmpty()))
			{
				return false;
			}
			const int32 Target = Sim.GetSquads()[1].MemberUnitIndices[0];
			if (!TestTrue(TEXT("第 60 秒前启动技能"), Sim.TryCastHeroSkill(Hero.HeroId, 0, Sim.GetUnits().Pos2D[Target])))
			{
				return false;
			}
		}
		Sim.StepFixedTick(FixedDt);
		if (Tick == 60 * 30)
		{
			// 仅显式启用的独立无头进程执行全局回收，普通编辑器测试只检查引用上报。
			if (FParse::Param(FCommandLine::Get(), TEXT("WSFTestGC")) && FParse::Param(FCommandLine::Get(), TEXT("NullRHI")))
			{
				const TWeakObjectPtr<UWSFSkillDataAsset> WeakSkill(Skill);
				const TWeakObjectPtr<UWSFTerrainProfile> WeakTerrain(Terrain);
				const TWeakObjectPtr<UWSFElementReactionMatrix> WeakMatrix(Matrix);
				const TWeakObjectPtr<UWSFBattleRuleConfig> WeakRules(Rules);
				CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
				if (!TestTrue(TEXT("强制 GC 后规则、地形、反应矩阵及时间轴资产均有效"),
					WeakSkill.IsValid() && WeakTerrain.IsValid() && WeakMatrix.IsValid() && WeakRules.IsValid()))
				{
					return false;
				}
				AddInfo(TEXT("WSFTestGC 第 1800 帧全量 GC 已通过"));
			}
			FAssetReferenceCounter Collector;
			Sim.AddReferencedObjects(Collector);
			TestTrue(TEXT("上报规则资产"), Collector.Counts.Contains(Rules));
			TestTrue(TEXT("上报地形调色板"), Collector.Counts.Contains(Terrain));
			TestTrue(TEXT("上报元素反应矩阵"), Collector.Counts.Contains(Matrix));
			TestEqual(TEXT("武将和执行中的时间轴均上报技能"), Collector.Counts.FindRef(Skill), 2);
		}
		if (Tick < TimeoutTick && Sim.GetPhase() != EWSFBattlePhase::CombatActive)
		{
			AddError(FString::Printf(TEXT("第 %d 帧提前结束交战"), Tick));
			return false;
		}
	}

	if (!TestTrue(TEXT("第 2700 帧进入结算"), Sim.GetPhase() == EWSFBattlePhase::Settlement))
	{
		return false;
	}
	const FWSFBattleResult& Result = Sim.GetSettlementResult();
	TestTrue(TEXT("超时平局无胜方"), Result.bIsDrawTimeout && !Result.WinnerFactionId.IsValid());
	TestEqual(TEXT("默认时限为 90 秒"), Result.ElapsedBattleSeconds, 90.0f, 0.0001f);
	TestEqual(TEXT("左侧人数排除武将"), Sim.GetTotalAliveSoldiers(Sim.GetLeftFactionId()), 3);
	TestEqual(TEXT("右侧恰有一个士兵阵亡"), Sim.GetTotalAliveSoldiers(Sim.GetRightFactionId()), 3);
	TestEqual(TEXT("每个方阵恰有一份结算"), Result.SquadOutcomes.Num(), 2);
	for (const FWSFSquadSpawnSnapshot& Spawn : Scenario.Context.ParticipatingSquads)
	{
		const FWSFSquadBattleOutcome* Outcome = Result.SquadOutcomes.FindByPredicate(
			[&Spawn](const FWSFSquadBattleOutcome& Item) { return Item.SquadId == Spawn.SquadId; });
		if (TestNotNull(TEXT("按方阵句柄找到结算"), Outcome))
		{
			TestEqual(TEXT("平局无俘虏"), Outcome->CapturedCount, 0);
			TestEqual(TEXT("结算存活数与士兵状态一致"), Outcome->SurvivingCount, Sim.GetTotalAliveSoldiers(Spawn.FactionId));
			TestEqual(TEXT("存活、阵亡和被俘人数守恒"),
				Outcome->SurvivingCount + Outcome->KilledCount + Outcome->CapturedCount, Spawn.InitialSoldierCount);
		}
	}
	FAssetReferenceCounter Settled;
	Sim.AddReferencedObjects(Settled);
	TestEqual(TEXT("时间轴结束后仍由武将持有技能"), Settled.Counts.FindRef(Skill), 1);
	Sim.StepFixedTick(FixedDt);
	TestEqual(TEXT("结算后不再累计交战时间"), Sim.GetElapsedCombatSeconds(), Result.ElapsedBattleSeconds);
	return true;
}

#endif

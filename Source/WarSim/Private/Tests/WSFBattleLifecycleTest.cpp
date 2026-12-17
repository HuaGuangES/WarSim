// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Determinism/WSFChecksum.h"
#include "Engine/World.h"
#include "WSFBattleWorldSubsystem.h"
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
			Sum.AddUInt8(Units.bWithdrawn[I]);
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


IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleSquadIdentityTest,
	"WarSim.M2.Battle.SquadIdentity",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleSquadIdentityTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (const int32 ExplicitIndex : { 0, 1 })
	{
		FScenario S;
		FWSFBattleSimulation Sim;
		auto& Squads = S.Context.ParticipatingSquads;
		Squads[ExplicitIndex].SquadId = FWSFSquadId(1000);
		Squads[1 - ExplicitIndex].SquadId = FWSFSquadId::Invalid();
		if (!TestTrue(TEXT("显式与缺省编号均可入战"), Sim.InitializeBattle(S.Context, S.Field, S.Troops, {})))
		{
			return false;
		}
		TestTrue(TEXT("缺省项跳过后续已预留的编号"), Sim.GetSquads()[1 - ExplicitIndex].SquadId == FWSFSquadId(1001));
		Squads[1 - ExplicitIndex].SquadId = FWSFSquadId(1000);
		TestFalse(TEXT("显式冲突拒绝整次重开"), Sim.InitializeBattle(S.Context, S.Field, S.Troops, {}));
		TestTrue(TEXT("增援也不得复用现有句柄"), !Sim.SpawnSquad(Squads[0], S.Troops.FindChecked(S.TroopName)).IsValid());
		Squads[1 - ExplicitIndex].SquadId = FWSFSquadId(1000, 1);
		TestTrue(TEXT("世代不同的句柄可区分"), Sim.InitializeBattle(S.Context, S.Field, S.Troops, {}));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleFactionValidationTest,
	"WarSim.M2.Battle.FactionValidation",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleFactionValidationTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario S;
	FWSFBattleSimulation Sim;
	S.Initialize(Sim);
	const uint64 Before = FrameChecksum(Sim);
	auto Context = S.Context;
	Context.RightSideFactionId = Context.LeftSideFactionId;
	TestFalse(TEXT("同一阵营不可自战"), Sim.InitializeBattle(Context, S.Field, S.Troops, {}));
	Context = S.Context;
	Context.LeftSideFactionId = FWSFFactionId::Invalid();
	TestFalse(TEXT("缺少一方拒绝入战"), Sim.InitializeBattle(Context, S.Field, S.Troops, {}));
	Context = S.Context;
	Context.ParticipatingSquads[0].FactionId = FWSFFactionId(3);
	TestFalse(TEXT("第三方小队拒绝入战"), Sim.InitializeBattle(Context, S.Field, S.Troops, {}));
	TestFalse(TEXT("增援同样检查归属"), Sim.SpawnSquad(Context.ParticipatingSquads[0], S.Troops.FindChecked(S.TroopName)).IsValid());
	Context = S.Context;
	Context.ParticipatingHeroes.AddDefaulted_GetRef().FactionId = FWSFFactionId(1, 1);
	TestFalse(TEXT("武将阵营必须匹配世代"), Sim.InitializeBattle(Context, S.Field, S.Troops, {}));
	TestEqual(TEXT("所有拒绝路径保持原局"), FrameChecksum(Sim), Before);
	TestTrue(TEXT("空场景可预览环境"), Sim.InitializeBattle({}, S.Field, {}, {}));
	TestFalse(TEXT("预览不能开战"), Sim.StartCombat());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleReinforcementClearanceTest,
	"WarSim.M2.Battle.ReinforcementClearance",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleReinforcementClearanceTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario S;
	FWSFBattleSimulation Sim;
	FWSFBattleSimulation Control;
	S.Initialize(Sim);
	S.Initialize(Control);
	auto Snap = S.Context.ParticipatingSquads[0];
	Snap.SquadId = FWSFSquadId::Invalid();
	Snap.DeployOffset2D = FVector2f::ZeroVector;
	auto& Row = S.Troops.FindChecked(S.TroopName);
	const FVector2f LastSlot(0.0f, Row.FormationSlotSpacing);
	auto& Obstacles = Sim.GetObstacleFieldMutable();
	const auto Post = Obstacles.AddObstacle(S.Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(
		S.Field, LastSlot + FVector2f(30.0f, 0.0f), 5.0f));
	const uint64 Before = FrameChecksum(Sim);
	TestFalse(TEXT("末位圆盘触碰障碍拒绝整队"), Sim.SpawnSquad(Snap, Row).IsValid());
	TestEqual(TEXT("拒绝时没有写入前排"), FrameChecksum(Sim), Before);
	Obstacles.RemoveObstacle(S.Field, Post);
	Sim.GetEnvironmentSimulator().SetHydraulicWallRect(S.Field, LastSlot, LastSlot, true);
	TestFalse(TEXT("水工禁行格拒绝增援"), Sim.SpawnSquad(Snap, Row).IsValid());
	Sim.GetEnvironmentSimulator().SetHydraulicWallRect(S.Field, LastSlot, LastSlot, false);
	const auto Expected = Control.SpawnSquad(Snap, Row);
	const auto Actual = Sim.SpawnSquad(Snap, Row);
	TestTrue(TEXT("解除障碍后可加入且未浪费编号"), Actual.IsValid() && Actual == Expected);
	TestTrue(TEXT("失败不消耗随机流"), Sim.GetUnits().AttackCooldown == Control.GetUnits().AttackCooldown);
	TestTrue(TEXT("所有士兵均已加入"), Sim.GetUnits().NumUnits == 10 && Sim.GetUnits().Pos2D.Last().Equals(LastSlot, 0.001f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleSettlementLockTest,
	"WarSim.M2.Battle.SettlementLock",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleSettlementLockTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario S;
	FWSFBattleSimulation Sim;
	S.Initialize(Sim);
	Sim.GetRuleConfigMutable()->MaxBattleDurationSeconds = 1.0f;
	Sim.StartCombat();
	for (int32 I = 0; I < 31; ++I)
	{
		Sim.StepFixedTick(FixedDt);
	}
	const auto& Result = Sim.GetSettlementResult();
	TestTrue(TEXT("时限到达"), Result.EndReason == EWSFBattleEndReason::Timeout && Result.bIsDrawTimeout);
	const uint64 Before = FrameChecksum(Sim);
	auto Snap = S.Context.ParticipatingSquads[1];
	Snap.SquadId = FWSFSquadId(55);
	TestFalse(TEXT("终局拒绝增援"), Sim.SpawnSquad(Snap, S.Troops.FindChecked(S.TroopName)).IsValid());
	TestFalse(TEXT("终局拒绝造障"), Sim.TryPlaceObstacle(FWSFObstacleShape25D::MakeGroundRelativeCircle(S.Field, FVector2f::ZeroVector, 25.0f)));
	Sim.SandboxSetTimeOfDayNormalized(0.37f);
	Sim.ApplySurfaceElementCircle(FVector2f::ZeroVector, 200.0f, EWSFBuiltinElementType::Fire, 50);
	TestEqual(TEXT("终局快照不变"), FrameChecksum(Sim), Before);
	TestEqual(TEXT("小队数量与结算报告一致"), Sim.GetSquads().Num(), Result.SquadOutcomes.Num());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleEndReasonTest,
	"WarSim.M2.Battle.EndReason",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleEndReasonTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (const bool bPursuit : { false, true })
	{
		FScenario S;
		FWSFBattleSimulation Sim;
		const FName LowMorale(TEXT("LowMorale"));
		S.Troops.Add(LowMorale).BaseMorale = 1.0f;
		S.Context.ParticipatingSquads[1].TroopRowName = LowMorale;
		S.Initialize(Sim);
		Sim.GetRuleConfigMutable()->PursuitPhaseDurationSeconds = bPursuit ? 0.1f : 0.0f;
		Sim.StartCombat();
		for (int32 I = 0; I < 6; ++I)
		{
			Sim.StepFixedTick(FixedDt);
		}
		const auto& Result = Sim.GetSettlementResult();
		TestTrue(TEXT("区分直接溃退和追击结束"), Result.WinnerFactionId == S.Context.LeftSideFactionId
			&& Result.EndReason == (bPursuit ? EWSFBattleEndReason::PursuitEnded : EWSFBattleEndReason::Rout));
	}

	FScenario S;
	FWSFBattleSimulation Sim;
	S.Troops.FindChecked(S.TroopName).BaseMorale = 1.0f;
	S.Initialize(Sim);
	Sim.StartCombat();
	Sim.StepFixedTick(FixedDt);
	const auto& Result = Sim.GetSettlementResult();
	TestTrue(TEXT("双方首帧同时溃退不计为超时"), Result.EndReason == EWSFBattleEndReason::MutualDefeat
		&& !Result.bIsDrawTimeout && !Result.WinnerFactionId.IsValid());
	S.Context.ParticipatingSquads.Pop();
	S.Troops.FindChecked(S.TroopName).BaseMorale = 100.0f;
	S.Initialize(Sim);
	Sim.StartCombat();
	Sim.StepFixedTick(FixedDt);
	TestTrue(TEXT("无敌方幸存者按歼灭结算"), Sim.GetSettlementResult().EndReason == EWSFBattleEndReason::Elimination);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleIndependentSkillPacingTest,
	"WarSim.M2.Battle.IndependentSkillPacing",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleIndependentSkillPacingTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (const int32 Caster : { 1, 2 })
	{
		FScenario S;
		FWSFBattleSimulation Sim;
		for (int32 Id = 1; Id <= 2; ++Id)
		{
			auto& Hero = S.Context.ParticipatingHeroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(Id);
			Hero.FactionId = FWSFFactionId(Id);
			Hero.HeroRowName = Id == 1 ? TEXT("Left") : TEXT("Right");
			auto* Skill = NewObject<UWSFSkillDataAsset>();
			Skill->TotalDuration = 5.0f;
			Skill->CooldownSeconds = 0.0f;
			Skill->bInfiniteCastRange = true;
			S.Heroes.FindOrAdd(Hero.HeroRowName).InitialSkills.Emplace(Skill);
		}
		S.Initialize(Sim);
		auto AI = MakeUnique<FWSFDefaultBattleAIDirector>();
		AI->InitialSkillWarmupSeconds = 0.0f;
		Sim.SetOpponentAIDirector(MoveTemp(AI));
		Sim.StartCombat();
		TestTrue(TEXT("启动持续技能"), Sim.TryCastHeroSkill(FWSFHeroId(Caster), 0, FVector2f::ZeroVector));
		Sim.StepFixedTick(FixedDt);
		TestEqual(TEXT("敌方时间轴不阻塞 AI，本方时间轴仍阻止连放"), Sim.GetHeroes()[1].SkillUsesCount[0], 1);
	}
	return true;
}

namespace WSFBattleLifecycleTests
{
	/** 两侧各配一名武将用于观察怒气与技能。关闭普通攻击，测试按需放行单次伤害。 */
	static void StartCombatScene(FWSFBattleSimulation& Sim, UWSFSkillDataAsset* Skill = nullptr)
	{
		FScenario Scene;
		Scene.Context.Environment.FixedTimeOfDayNormalized = 0.5f;
		Scene.Context.Environment.WindStrength = 0.0f;
		Scene.Troops.FindChecked(Scene.TroopName).MoveSpeed = 0.0f;
		for (int32 Id = 1; Id <= 2; ++Id)
		{
			auto& Hero = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(Id);
			Hero.FactionId = FWSFFactionId(Id);
			Hero.HeroRowName = Id == 1 ? TEXT("Left") : TEXT("Right");
			auto& Row = Scene.Heroes.FindOrAdd(Hero.HeroRowName);
			if (Skill && Id == 2)
			{
				Row.InitialSkills.Emplace(Skill);
			}
		}
		Scene.Initialize(Sim);
		Sim.StartCombat();
		auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
		for (float& Cooldown : Units.AttackCooldown)
		{
			Cooldown = 10.0f;
		}
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleEffectiveRageTest,
	"WarSim.M2.Battle.EffectiveRage",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleEffectiveRageTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (bool bCollision : { false, true })
	{
		FWSFBattleSimulation Sim;
		StartCombatScene(Sim);
		auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
		const int32 Victim = Sim.GetSquads()[1].MemberUnitIndices[0];
		Units.Pos2D[0] = FVector2f(-40.0f, 0.0f);
		Units.Pos2D[Victim] = FVector2f(40.0f, 0.0f);
		Units.Health[Victim] = 1.0f;
		Units.Armor[Victim] = 0.0f;
		Units.AttackDamage[0] = 10000.0f;
		if (bCollision)
		{
			// 留出超过一个直径的助跑距离，缩短武器触及范围以保证主动撞上目标。
			// 双方普攻仍在冷却，只让本次冲击结算伤害与怒气。
			Units.Pos2D[0] = FVector2f(-185.0f, 0.0f);
			Units.BaseMass[0] = 5000.0f;
			Units.MoveSpeed[0] = 640.0f;
			Units.AttackRange[0] = 10.0f;
		}
		else
		{
			Units.AttackCooldown[0] = 0.0f;
		}
		for (int32 Step = 0; Step < (bCollision ? 30 : 1) && Units.bAlive[Victim]; ++Step)
		{
			Sim.StepFixedTick(FixedDt);
		}
		TestEqual(TEXT("只结算一次击杀"), Sim.GetSquads()[0].KillCount, 1);
		TestEqual(TEXT("进攻怒气按一点实际伤害折算"), Sim.GetHeroes()[0].CurrentRage, bCollision ? 0.03f : 0.022f);
		TestEqual(TEXT("受击怒气不计溢出"), Sim.GetHeroes()[1].CurrentRage, bCollision ? 0.035f : 0.025f);
	}
	return true;
}

/** 硬直期间保留击退速度。即使重型单位撞上敌人，也只处理身体分离，不能替它触发一次主动践踏。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattlePassiveImpactTest,
	"WarSim.M2.Battle.PassiveImpact",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattlePassiveImpactTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FWSFBattleSimulation Sim;
	StartCombatScene(Sim);
	auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
	const int32 Victim = Sim.GetSquads()[1].MemberUnitIndices[0];
	Units.Pos2D[0] = FVector2f(-40.0f, 0.0f);
	Units.Pos2D[Victim] = FVector2f(40.0f, 0.0f);
	Units.BaseMass[0] = 5000.0f;
	Units.AttackDamage[0] = 10000.0f;
	Units.StaggerTimer[0] = 0.2f;
	Units.Vel2D[0] = FVector2f(1550.0f, 0.0f);
	const float Health = Units.Health[Victim];
	Sim.StepFixedTick(FixedDt);
	TestTrue(TEXT("实际发生了被动推挤"), Units.Pos2D[Victim].X > 40.0f);
	TestEqual(TEXT("被推挤者没有受到践踏伤害"), Units.Health[Victim], Health);
	TestEqual(TEXT("被动碰撞不产生进攻怒气"), Sim.GetHeroes()[0].CurrentRage, 0.0f);
	TestEqual(TEXT("被动碰撞不产生受击怒气"), Sim.GetHeroes()[1].CurrentRage, 0.0f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleIceCreditTest,
	"WarSim.M2.Battle.IceCredit",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleIceCreditTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (bool bAlly : { true, false })
	{
		FWSFBattleSimulation Sim;
		StartCombatScene(Sim);
		const int32 Victim = Sim.GetSquads()[bAlly ? 0 : 1].MemberUnitIndices[1];
		auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
		const FVector2f Center(50.0f, 50.0f);
		Units.Pos2D[Victim] = Center;
		Units.Health[Victim] = 1.0f;

		// 只冻结落点一格，弹体本身不造成伤害，确保伤亡来自破冰。
		const auto& Field = Sim.GetBattleField();
		const FIntPoint Cell = Field.WorldToCell(Center);
		auto& Env = Sim.GetEnvironmentSimulator();
		Env.SetWaterDepth(Field, Cell.X, Cell.Y, 300.0f);
		Env.GetCellElementMutable(Field.GetCellIndex(Cell.X, Cell.Y)).bFrozenSurface = 1;
		auto& Shots = const_cast<TArray<FWSFProjectileInstance>&>(Sim.GetProjectiles());
		auto& Shot = Shots.AddDefaulted_GetRef();
		Shot.SourceFactionId = Sim.GetLeftFactionId();
		Shot.SourceUnitIndex = 0;
		Shot.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Shot.bBreaksFrozenIce = true;
		Shot.Damage = 0.0f;
		Shot.Pos3D = FVector3f(Center.X, Center.Y, 0.0f);
		Sim.StepFixedTick(FixedDt);
		TestFalse(TEXT("双方均会落水"), Units.bAlive[Victim] != 0);
		TestEqual(TEXT("只有敌方伤亡计入击杀"), Sim.GetSquads()[0].KillCount, bAlly ? 0 : 1);
		TestEqual(TEXT("友方只获得受击怒气"), Sim.GetHeroes()[0].CurrentRage, bAlly ? 0.025f : 0.022f);
		TestEqual(TEXT("对方仅在受伤时积攒怒气"), Sim.GetHeroes()[1].CurrentRage, bAlly ? 0.0f : 0.025f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleSkillFrameTest,
	"WarSim.M2.Battle.SkillFrame",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleSkillFrameTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FWSFBattleSimulation Sim;
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->TotalDuration = 2.0f;
	for (float Time : { 0.0f, 0.101f, 2.0f, 2.0f })
	{
		Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = Time;
	}
	Skill->FeelTrack.AddDefaulted_GetRef().TimeSeconds = 2.0f;
	Skill->FeelTrack[0].CameraZoomDelta = 0.5f;
	StartCombatScene(Sim, Skill);
	int32 Frame = 0;
	TArray<int32> Fired;
	Sim.OnSkillAnimation.AddLambda([&](FWSFHeroId, const FWSFSkillAnimTrackKey&)
	{
		if (Frame == 60)
		{
			TestEqual(TEXT("同刻反馈先于动画生效"), Sim.GetFeelFeedback().CameraZoomDelta, 0.5f);
		}
		Fired.Add(Frame);
	});
	TestTrue(TEXT("启动两秒时间轴"), Sim.TryCastHeroSkill(FWSFHeroId(2), 0, FVector2f::ZeroVector));
	for (Frame = 1; Frame <= 61; ++Frame)
	{
		Sim.StepFixedTick(FixedDt);
		TestEqual(TEXT("末帧执行后立即退出"), Sim.GetActiveSkills().Num(), Frame < 60 ? 1 : 0);
	}
	const TArray<int32> Expected = { 0, 4, 60, 60 };
	TestTrue(TEXT("零时刻、非整帧、同刻末帧各执行一次"), Fired == Expected);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleAIRangeTest,
	"WarSim.M2.Battle.AIRange",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleAIRangeTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	struct FCase
	{
		float Range;
		float Radius;
		bool bInfinite;
		bool bExpected;
	};
	const FCase Cases[] = {
		{ 1.0f, 15.0f, false, false },
		{ 250.0f, 15.0f, false, true },
		{ 0.0f, 15.0f, false, false },
		{ 0.0f, 260.0f, false, true },
		{ 0.0f, 15.0f, true, true }
	};
	for (const FCase& Case : Cases)
	{
		FWSFBattleSimulation Sim;
		auto* Skill = NewObject<UWSFSkillDataAsset>();
		Skill->CastRange = Case.Range;
		Skill->bInfiniteCastRange = Case.bInfinite;
		Skill->CooldownSeconds = 6.0f;
		auto& Key = Skill->HitboxTrack.AddDefaulted_GetRef();
		Key.BoxExtentsOrRadiusAngle.X = Case.Radius;
		Key.BaseDamage = 20.0f;
		StartCombatScene(Sim, Skill);
		auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
		const int32 Target = Sim.GetHeroes()[0].UnitSoAIndex;
		Units.Pos2D[Target] = FVector2f(-125.0f, 0.0f);
		Units.Pos2D[Sim.GetHeroes()[1].UnitSoAIndex] = FVector2f(125.0f, 0.0f);
		const float Before = Units.Health[Target];
		FWSFDefaultBattleAIDirector AI;
		AI.InitialSkillWarmupSeconds = 0.0f;
		AI.EvaluateAndIssueOrders(Sim, Sim.GetRightFactionId(), FixedDt);
		TestEqual(TEXT("只有能命中时才消耗次数"), Sim.GetHeroes()[1].SkillUsesCount[0], Case.bExpected ? 1 : 0);
		TestEqual(TEXT("射程外不进入冷却"), Sim.GetHeroes()[1].SkillCooldownRemaining[0], Case.bExpected ? 6.0f : 0.0f);
		TestEqual(TEXT("零时刻判定实际命中"), Units.Health[Target] < Before, Case.bExpected);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleAIVisibilityTest,
	"WarSim.M2.Battle.AIVisibility",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleAIVisibilityTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (bool bNight : { true, false })
	{
		FScenario Scene;
		Scene.Context.Environment.FixedTimeOfDayNormalized = bNight ? WSFTimeOfDayNormalized::Midnight : 0.5f;
		Scene.Troops.FindChecked(Scene.TroopName).NightVisionRadius = 100.0f;
		Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 12;
		FWSFBattleSimulation Sim;
		Scene.Initialize(Sim);
		Sim.StartCombat();
		TestEqual(TEXT("远处军团仅白昼可见"), bool(Sim.GetSquads()[0].bVisibleToEnemy), !bNight);
		FWSFDefaultBattleAIDirector AI;
		AI.EvaluateAndIssueOrders(Sim, Sim.GetRightFactionId(), FixedDt);
		TestTrue(TEXT("无视野保持进军，看见优势敌军才固守"),
			Sim.GetFactionMacroCommand(Sim.GetRightFactionId()) == (bNight
				? EWSFMacroCommandType::AdvanceAndEngage : EWSFMacroCommandType::HoldAndBrace));
	}

	// 同时存在明暗两支敌队时，远处的隐蔽优势兵力不能压制对近处孤军的冲锋决策。
	FScenario Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
	Scene.Context.Environment.GlobalVisionMultiplier = 1.0f;
	Scene.Troops.FindChecked(Scene.TroopName).NightVisionRadius = 500.0f;
	Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 12;
	Scene.Context.ParticipatingSquads.Add({ FWSFSquadId(33), Scene.Context.LeftSideFactionId,
		Scene.TroopName, 1, FVector2f(400.0f, 0.0f), 0.0f });
	FWSFBattleSimulation Sim;
	Scene.Initialize(Sim);
	Sim.StartCombat();
	TestTrue(TEXT("仅近处孤军暴露"), !Sim.GetSquads()[0].bVisibleToEnemy && Sim.GetSquads()[2].bVisibleToEnemy);
	FWSFDefaultBattleAIDirector AI;
	AI.EvaluateAndIssueOrders(Sim, Sim.GetRightFactionId(), FixedDt);
	TestTrue(TEXT("兵力比只统计可见敌军"),
		Sim.GetFactionMacroCommand(Sim.GetRightFactionId()) == EWSFMacroCommandType::AllOutCharge);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleWithdrawalTest,
	"WarSim.M2.Battle.Withdrawal",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleWithdrawalTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (int32 Side : { 0, 1 })
	{
		FScenario Scene;
		Scene.Field.Initialize(60, 40, 100.0f, FVector2f(-3000.0f, -2000.0f));
		auto& Squads = Scene.Context.ParticipatingSquads;
		Squads[Side].InitialSoldierCount = 75;
		Squads[0].DeployOffset2D.X = -1400.0f;
		Squads[1].DeployOffset2D.X = 1400.0f;
		FWSFBattleSimulation Sim;
		Scene.Initialize(Sim);
		Sim.StartCombat();
		Sim.IssueMacroCommand(Squads[1 - Side].FactionId, EWSFMacroCommandType::HoldAndBrace);
		Sim.IssueMacroCommand(Squads[Side].FactionId, EWSFMacroCommandType::SoundRetreat);

		// 大编制前排先越线，后排仍在行军。离场人员不能因推挤或阵型追随重新入场。
		int32 Previous = 75;
		bool bPartial = false;
		for (int32 I = 0; I < 600 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I)
		{
			Sim.StepFixedTick(FixedDt);
			const int32 OnField = Sim.GetSquads()[Side].AliveCount;
			TestTrue(TEXT("在场人数单调递减"), OnField <= Previous);
			bPartial |= OnField > 0 && OnField < 75;
			Previous = OnField;
		}
		const auto& Result = Sim.GetSettlementResult();
		TestTrue(TEXT("整队分批撤出"), bPartial && Previous == 0);
		TestTrue(TEXT("撤离不计全灭或超时"), Result.EndReason == EWSFBattleEndReason::Rout
			&& Result.WinnerFactionId == Squads[1 - Side].FactionId);
		if (TestTrue(TEXT("生成撤离方结算"), Result.SquadOutcomes.IsValidIndex(Side)))
		{
			const auto& Outcome = Result.SquadOutcomes[Side];
			TestTrue(TEXT("全部生还且无俘虏"), Outcome.SurvivingCount == 75
				&& Outcome.CapturedCount == 0 && Outcome.KilledCount == 0);
		}
	}

	// 先头武将和士兵已越线，随后改令。留在场内的士兵可以继续行动，离场者不能重新参战。
	FScenario Scene;
	auto& Hero = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
	Hero.HeroId = FWSFHeroId(1);
	Hero.FactionId = Scene.Context.LeftSideFactionId;
	Hero.HeroRowName = TEXT("Withdrawal");
	Scene.Heroes.Add(Hero.HeroRowName);
	FWSFBattleSimulation Sim;
	Scene.Initialize(Sim);
	Sim.StartCombat();
	auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
	const int32 Commander = Sim.GetHeroes()[0].UnitSoAIndex;
	Units.Pos2D[Commander] = FVector2f(-1050.0f, 250.0f);
	Units.Pos2D[0] = FVector2f(-1050.0f, -250.0f);
	Sim.IssueMacroCommand(Hero.FactionId, EWSFMacroCommandType::SoundRetreat, true);
	Sim.StepFixedTick(FixedDt);
	Sim.IssueMacroCommand(Hero.FactionId, EWSFMacroCommandType::AllOutCharge, true);
	Sim.StepFixedTick(FixedDt);
	TestTrue(TEXT("改令不召回已撤出的士兵和武将"), Units.bWithdrawn[0] && Units.bWithdrawn[Commander]
		&& !Units.bAlive[0] && !Units.bAlive[Commander] && Sim.GetSquads()[0].AliveCount == 2);
	Sim.IssueMacroCommand(Hero.FactionId, EWSFMacroCommandType::SoundRetreat, true);
	for (int32 I = 0; I < 300 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I)
	{
		Sim.StepFixedTick(FixedDt);
	}
	TestTrue(TEXT("撤离武将不计入俘虏候选"), Sim.GetPhase() == EWSFBattlePhase::Settlement
		&& Sim.GetSettlementResult().CapturedHeroCandidates.IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleHiddenNavigationTest,
	"WarSim.M2.Battle.HiddenNavigation",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleHiddenNavigationTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	for (float Y : { -450.0f, 450.0f })
	{
		FScenario Scene;
		Scene.Context.ParticipatingSquads[0].DeployOffset2D.Y = Y;
		Scene.Context.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
		Scene.Troops.FindChecked(Scene.TroopName).NightVisionRadius = 50.0f;
		FWSFBattleSimulation Sim;
		Scene.Initialize(Sim);
		Sim.StartCombat();
		Sim.StepFixedTick(FixedDt);
		const auto& Observer = Sim.GetSquads()[1];
		const auto& Flow = Sim.GetSquadFlowField(Observer.SquadId);
		TestFalse(TEXT("镜像敌队均未暴露"), Sim.GetSquads()[0].bVisibleToEnemy);
		TestEqual(TEXT("不锁定暗处目标"), Observer.TargetEnemySquadIndex, INDEX_NONE);
		TestTrue(TEXT("无情报时沿战场纵深搜索"), Observer.TargetAnchorPos2D.X < 600.0f
			&& FMath::IsNearlyZero(Observer.TargetAnchorPos2D.Y));
		Sim.SandboxSetTimeOfDayNormalized(0.5f);
		Sim.StepFixedTick(FixedDt);
		TestEqual(TEXT("恢复可见后立即重新索敌"), Observer.TargetEnemySquadIndex, 0);
		TestTrue(TEXT("可见目标参与流场"), Flow.SampleFlowVector(Sim.GetBattleField(), Observer.AnchorPos2D).Y * Y > 0.0f);
		Sim.SandboxSetTimeOfDayNormalized(WSFTimeOfDayNormalized::Midnight);
		Sim.StepFixedTick(FixedDt);
		TestEqual(TEXT("再次隐蔽时解除锁定"), Observer.TargetEnemySquadIndex, INDEX_NONE);
		TestTrue(TEXT("不残留前一轮目标种子"), Flow.SampleFlowVector(Sim.GetBattleField(), Observer.AnchorPos2D).IsNearlyZero());
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleDeploymentLightTest,
	"WarSim.M2.Battle.DeploymentLight",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleDeploymentLightTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::Midnight;
	auto& Torch = Scene.Context.ParticipatingSquads[0];
	Torch.InitialSoldierCount = 1;
	Torch.DeployOffset2D.X = -1000.0f;
	Scene.Troops.FindChecked(Scene.TroopName).bCarriesTorchAtNight = true;
	FWSFBattleSimulation Sim;
	Scene.Initialize(Sim);
	const FVector2f Destination(-240.0f, 0.0f);
	TestFalse(TEXT("目的地最初未照亮"), Sim.IsWorldPosIlluminated(Destination));
	TestTrue(TEXT("移动持炬军团"), Sim.SetSquadDeploymentPosition(Torch.SquadId, Destination));
	// 不推进逻辑步，模拟暂停中拖动后立即读取光照网格。
	TestTrue(TEXT("新位置立即照亮"), Sim.IsWorldPosIlluminated(Destination));
	TestFalse(TEXT("旧位置立即熄灭"), Sim.IsWorldPosIlluminated(Torch.DeployOffset2D));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleSlotClearanceTest,
	"WarSim.M2.Battle.SlotClearance",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleSlotClearanceTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario Scene;
	FWSFBattleSimulation Sim;
	Scene.Initialize(Sim);
	auto Extra = Scene.Context.ParticipatingSquads[0];
	Extra.SquadId = FWSFSquadId::Invalid();
	Extra.InitialSoldierCount = 2;
	Extra.DeployOffset2D = FVector2f(-220.0f, 0.0f);
	FWSFTroopTableRow Row;
	Row.FormationSlotSpacing = 110.0f;
	Row.CollisionRadius = 60.0f;
	const uint64 Before = FrameChecksum(Sim);
	TestFalse(TEXT("槽距不足拒绝增援"), Sim.SpawnSquad(Extra, Row).IsValid());
	TestTrue(TEXT("失败不修改战局"), Before == FrameChecksum(Sim));
	Row.CollisionRadius = 54.0f;
	const auto Id = Sim.SpawnSquad(Extra, Row);
	if (!TestTrue(TEXT("合法增援仍使用首个动态编号"), Id == FWSFSquadId(1000)))
	{
		return false;
	}
	const auto Positions = Sim.GetUnits().Pos2D;
	TestFalse(TEXT("战前拒绝内部重叠的锋矢阵"), Sim.SetSquadFormation(Id, EWSFFormationType::ChargeWedge));
	TestTrue(TEXT("变阵失败位置不变"), Sim.GetUnits().Pos2D == Positions);
	Sim.StartCombat();
	TestFalse(TEXT("战中不追随重叠槽位"), Sim.SetSquadFormation(Id, EWSFFormationType::ChargeWedge));
	TestTrue(TEXT("仍能切换为疏阵"), Sim.SetSquadFormation(Id, EWSFFormationType::LooseSkirmish));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleInitialOverlapTest,
	"WarSim.M2.Battle.InitialOverlap",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleInitialOverlapTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	FScenario Scene;
	for (auto& Squad : Scene.Context.ParticipatingSquads)
	{
		Squad.InitialSoldierCount = 1;
		Squad.DeployOffset2D = FVector2f::ZeroVector;
	}
	FWSFBattleSimulation Sim;
	Scene.Initialize(Sim);
	TestEqual(TEXT("同一冲突只统计一次"), Sim.GetInitialOverlapCount(), 1);
	TestTrue(TEXT("保留预设坐标供诊断"), Sim.GetUnits().Pos2D[0] == Sim.GetUnits().Pos2D[1]);
	Scene.Context.ParticipatingSquads[1].DeployOffset2D.X = 500.0f;
	Scene.Initialize(Sim);
	TestEqual(TEXT("下一局清空旧诊断"), Sim.GetInitialOverlapCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
	FWSFBattleWorldClockTest,
	"WarSim.M2.Battle.WorldClock",
	WSFBattleLifecycleTests::Flags)

bool FWSFBattleWorldClockTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleLifecycleTests;
	// 必须经过世界子系统的渲染帧入口，直接调用仿真单步无法覆盖预扣逻辑帧的问题。
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	auto* System = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestNotNull(TEXT("创建独立战斗子系统"), System))
	{
		World->DestroyWorld(false);
		return false;
	}

	for (int32 Frames : { 1, 3 })
	{
		FScenario Scene;
		auto* Skill = NewObject<UWSFSkillDataAsset>();
		auto& Feel = Skill->FeelTrack.AddDefaulted_GetRef();
		Feel.TimeSeconds = FixedDt;
		Feel.HitStopDuration = 0.2f;
		auto& Hero = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(1);
		Hero.FactionId = Scene.Context.LeftSideFactionId;
		Hero.HeroRowName = TEXT("Clock");
		Scene.Heroes.FindOrAdd(Hero.HeroRowName).InitialSkills.Emplace(Skill);
		System->StartNewBattleSession(Scene.Context, Scene.Field, Scene.Troops, Scene.Heroes);
		System->BeginCombatPhase();
		auto& Sim = System->GetSimulation();
		TestTrue(TEXT("首步触发顿帧"), Sim.TryCastHeroSkill(Hero.HeroId, 0, FVector2f::ZeroVector));
		for (int32 I = 0; I < Frames; ++I)
		{
			System->Tick(Frames == 1 ? 3.0f * FixedDt : FixedDt);
		}
		TestEqual(TEXT("合帧和分帧均仅执行一步"), System->GetStepAccumulator().CurrentTickIndex, int64(1));
		TestEqual(TEXT("仿真时间同步"), Sim.GetElapsedCombatSeconds(), FixedDt);
		// 合帧只做一次减法，分帧有两次舍入。表现秒数容许单精度尾差，逻辑帧数仍严格相等。
		const float Remaining = Sim.GetFeelFeedback().HitStopRemainingSeconds;
		TestEqual(TEXT("顿帧按真实时间消耗"), Remaining, 0.2f - 2.0f * FixedDt, 1.0e-7f);
		System->Tick(Remaining + 1.5f * FixedDt);
		TestEqual(TEXT("跨过顿帧尾部只执行剩余的一步"), System->GetStepAccumulator().CurrentTickIndex, int64(2));
		TestEqual(TEXT("剩余半步用于插值"), System->GetRenderInterpolationAlpha(), 0.5f, 1.0e-5f);
		System->SetBattlePaused(true);
		System->Tick(0.25f);
		TestEqual(TEXT("暂停期间不补帧"), System->GetStepAccumulator().CurrentTickIndex, int64(2));
		System->SetBattleTimeScale(2.0f);
		System->Tick(FixedDt);
		TestEqual(TEXT("恢复后按双倍速推进"), System->GetStepAccumulator().CurrentTickIndex, int64(4));
	}

	FScenario Scene;
	System->StartNewBattleSession(Scene.Context, Scene.Field, Scene.Troops, Scene.Heroes);
	System->GetSimulation().GetRuleConfigMutable()->MaxBattleDurationSeconds = FixedDt;
	System->BeginCombatPhase();
	System->Tick(3.0f * FixedDt);
	TestTrue(TEXT("首步结算"), System->GetSimulation().GetPhase() == EWSFBattlePhase::Settlement);
	TestEqual(TEXT("结算后不预扣后两步"), System->GetStepAccumulator().CurrentTickIndex, int64(1));
	World->DestroyWorld(false);
	return true;
}

#endif

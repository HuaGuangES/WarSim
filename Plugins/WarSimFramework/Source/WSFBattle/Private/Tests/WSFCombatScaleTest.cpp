// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "AI/WSFBattleAIDirector.h"

#include "Determinism/WSFChecksum.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCombatScaleTests
{
	constexpr int32 Lanes = 8;
	constexpr int32 Members = 100;
	constexpr int32 Population = 2 * Lanes * Members;
	constexpr int32 Frequency = 30;
	constexpr float Dt = 1.0f / Frequency;
	constexpr int32 FullSteps = Frequency * 90;

	enum class ELoad : uint8 { Short, Endurance, NormalHealth, Flood };

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatSlotCenter, "WarSim.M2.Battle.Tactics.SurvivingSlots",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCombatSlotCenter::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(80, 40, 100.f, FVector2f(-4000, -2000));
		FWSFBattleInitContext Context;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		Context.ParticipatingSquads.Add({ FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Line"), 2, FVector2f(-1800, 0), 0.f });
		Context.ParticipatingSquads.Add({ FWSFSquadId(2), Context.RightSideFactionId, TEXT("Line"), 1, FVector2f(1800, 0), 180.f });
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("建立残阵"), Sim.InitializeBattle(Context, Field, {{ TEXT("Line"), FWSFTroopTableRow{} }}, {})
			&& Sim.StartCombat())) { return false; }
		Sim.SetOpponentAIDirector(nullptr);
		Sim.IssueMacroCommand(Context.RightSideFactionId, EWSFMacroCommandType::HoldAndBrace);
		// 模拟纵深长阵只剩后排，士兵已在阵心，但原槽位在前导点之后。
		auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
		auto& Squad = const_cast<FWSFSquadRuntime&>(Sim.GetSquads()[0]);
		Units.bAlive[1] = 0;
		Units.Pos2D[0] = Squad.AnchorPos2D;
		Squad.LocalSlotOffsets[Units.SlotIndexInSquad[0]] = FVector2f(-550, 0);
		const float Before = Units.Pos2D[0].X;
		for (int32 Tick = 0; Tick < 60; ++Tick) { Sim.StepFixedTick(Dt); }
		return TestTrue(TEXT("幸存者服从推进且不向旧后排漂移"), Units.Pos2D[0].X > Before + 100);
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatRally, "WarSim.M2.Battle.Tactics.RallyStrength",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCombatRally::RunTest(const FString&)
	{
		// 两团都超过原有最低人数门槛，预置等比例伤亡，隔离自然回升与主将鼓舞。
		for (const int32 Size : { 16, 32 })
		{
			FWSFBattleField25D Field;
			Field.Initialize(64, 64, 100.f, FVector2f(-3200, -3200));
			FWSFBattleInitContext Context;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			for (int32 I = 0; I < 3; ++I)
			{
				Context.ParticipatingSquads.Add({ FWSFSquadId(I + 1), Context.LeftSideFactionId,
					TEXT("Line"), Size, FVector2f(-1800, (I - 1) * 1800.f), 0.f });
			}
			Context.ParticipatingSquads.Add({ FWSFSquadId(4), Context.RightSideFactionId, TEXT("Line"), 1, FVector2f(2500, 0), 180.f });
			FWSFBattleSimulation Sim;
			FWSFTroopTableRow Row;
			Row.FormationSlotSpacing = 120;
			if (!TestTrue(TEXT("建立重整对照"), Sim.InitializeBattle(Context, Field, {{ TEXT("Line"), Row }}, {})
				&& Sim.StartCombat())) { return false; }
			Sim.SetOpponentAIDirector(nullptr);
			Sim.IssueMacroCommand(Context.LeftSideFactionId, EWSFMacroCommandType::HoldAndBrace);
			Sim.IssueMacroCommand(Context.RightSideFactionId, EWSFMacroCommandType::HoldAndBrace);
			auto& Squads = const_cast<TArray<FWSFSquadRuntime>&>(Sim.GetSquads());
			auto& Units = const_cast<FWSFUnitSoA&>(Sim.GetUnits());
			for (int32 I = 0; I < 2; ++I)
			{
				Squads[I].CurrentMorale = 14;
				for (int32 J = Size / (I ? 2 : 4); J < Size; ++J)
				{
					Units.bAlive[Squads[I].MemberUnitIndices[J]] = 0;
				}
			}
			for (int32 Step = 0; Step < 660; ++Step) { Sim.StepFixedTick(Dt); }
			TestTrue(TEXT("四分之一编制无法仅靠等待回战，半编可以重整"),
				Squads[0].bIsRouting && FMath::IsNearlyEqual(Squads[0].CurrentMorale, .25f * Row.BaseMorale)
				&& !Squads[1].bIsRouting && Squads[1].CurrentMorale >= 37);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatFront, "WarSim.M2.Battle.Tactics.RoutingFront",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCombatFront::RunTest(const FString&)
	{
		// 近侧溃兵已越过我方阵线，远侧仍有主力。换边复测，避免把世界坐标的固定方向当作推进。
		for (const float Sign : { -1.f, 1.f })
		{
			FWSFBattleField25D Field;
			Field.Initialize(64, 32, 100.f, FVector2f(-3200, -1600));
			FWSFBattleInitContext Context;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			const FWSFFactionId Own(Sign > 0 ? 1 : 2), Enemy(Sign > 0 ? 2 : 1);
			Context.ParticipatingSquads.Add({ FWSFSquadId(1), Own, TEXT("Line"), 1, FVector2f::ZeroVector, 0.f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(2), Enemy, TEXT("Broken"), 1, FVector2f(-Sign * 650, 0), 0.f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(3), Enemy, TEXT("Line"), 1, FVector2f(Sign * 2400, 0), 0.f });
			FWSFBattleSimulation Sim;
			FWSFTroopTableRow Broken;
			Broken.BaseMorale = 1;
			if (!TestTrue(TEXT("相向部署"), Sim.InitializeBattle(Context, Field,
				{{ TEXT("Line"), FWSFTroopTableRow{} }, { TEXT("Broken"), Broken }}, {}) && Sim.StartCombat())) { return false; }
			Sim.SetOpponentAIDirector(nullptr);
			for (int32 Frame = 0; Frame < 24; ++Frame) { Sim.StepFixedTick(Dt); }
			const auto& Squads = Sim.GetSquads();
			const auto& Flow = Sign > 0 ? Sim.GetLeftToRightFlowField() : Sim.GetRightToLeftFlowField();
			TestTrue(TEXT("近敌溃退，军团目标与导航仍指向远处战团"), Squads[1].bIsRouting
				&& Squads[0].TargetEnemySquadIndex == 2
				&& Sign * Flow.SampleFlowVector(Field, FVector2f::ZeroVector).X > 0);
			Sim.IssueMacroCommand(Own, EWSFMacroCommandType::FlankManeuver, true);
			FWSFDefaultBattleAIDirector Director;
			Director.EvaluateAndIssueOrders(Sim, Own, Dt);
			TestTrue(TEXT("单团退出迂回，近侧溃兵不再计入敌军战力"),
				Sim.GetFactionMacroCommand(Own) == EWSFMacroCommandType::AdvanceAndEngage);
		}
		return true;
	}

	/** 复用兵种行为作为单阶段规则。所有军团都要实际走策略采样，避免测到未编组的旧战斗路径。 */
	static FWSFTroopTableRow MakeTroop(bool bRanged)
	{
		FWSFTroopTableRow Row;
		Row.MaxHealth = 10000.0f;
		Row.FormationSlotSpacing = 100.0f;
		auto* Profile = NewObject<UWSFBehaviorProfile>();
		if (bRanged)
		{
			Row.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
			Row.AttackRange = 1800.0f;
			Profile->SetupRanged();
			Profile->AvoidDistance = 300.0f;
			Profile->SafeDistance = 700.0f;
		}
		else
		{
			Profile->SetupEscort();
		}
		Profile->Discipline.FreeRadius = 500.0f;
		Profile->Discipline.Limit = 1000.0f;
		Profile->Discipline.ReleaseRadius = 300.0f;
		auto* Plan = NewObject<UWSFTactic>();
		Plan->Name = bRanged ? TEXT("远射") : TEXT("接战");
		auto& Stage = Plan->Stages.AddDefaulted_GetRef();
		Stage.Name = TEXT("交锋");
		Stage.Rules = Profile->Rules;
		Stage.SupportLimit = bRanged ? 0 : 4;
		Profile->Tactics.Add(Plan);
		Row.BehaviorProfile = Profile;
		return Row;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatScale, "WarSim.M2.Battle.Tactics.CombatScale",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatPassages, "WarSim.M2.Battle.Tactics.CombatPassages",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatLongRange, "WarSim.M2.Battle.Tactics.CombatLongRange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	/** 同一份编制和部署供短测、稳定负载和真实减员对照。短测沿用原有的全部数值。 */
	static bool Start(FAutomationTestBase& Test, FWSFBattleSimulation& Sim, bool bPassages, bool bLongRange, ELoad Load, int32 Seed = 2718)
	{
		FWSFBattleField25D Field;
		Field.Initialize(64, 144, 100.0f, FVector2f(-3200, -7200));
		FWSFBattleInitContext Context;
		Context.RandomSeed = Seed;
		Context.LeftSideFactionId = FWSFFactionId(1);
		Context.RightSideFactionId = FWSFFactionId(2);
		// 两侧各八个百人横阵。远射军团错开部署，同时覆盖近战对冲和远射受压。
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 Lane = 0; Lane < Lanes; ++Lane)
			{
				const FName Row = Lane % 4 == Side ? TEXT("Ranged") : TEXT("Melee");
				const FVector2f Pos(Side ? 560.0f : -560.0f, (Lane - 3.5f) * 1600.0f);
				Context.ParticipatingSquads.Add({ FWSFSquadId(1 + Side * Lanes + Lane), FWSFFactionId(1 + Side),
					Row, Members, Pos, Side ? 180.0f : 0.0f });
			}
		}

		auto Ranged = MakeTroop(true);
		auto Melee = MakeTroop(false);
		if (Load == ELoad::Flood)
		{
			// 体型与武器分别取自表行，不向移动和通行算法传递兵种名称。
			Ranged.CollisionRadius = 30;
			Melee.CollisionRadius = 45;
		}
		if (Load == ELoad::Endurance || Load == ELoad::Flood)
		{
			// 长测只允许计划内的增减员。保留攻击与弹丸结算，隔离伤亡和侧背士气冲击引起的降载。
			Melee.MaxHealth = Ranged.MaxHealth = 1000000.0f;
			Context.RuleConfigOverride = NewObject<UWSFBattleRuleConfig>();
			Context.RuleConfigOverride->FlankMoraleShockMultiplier = 0.0f;
			Context.RuleConfigOverride->RearMoraleShockMultiplier = 0.0f;
		}
		else if (Load == ELoad::NormalHealth)
		{
			Melee.MaxHealth = Ranged.MaxHealth = FWSFTroopTableRow{}.MaxHealth;
		}
		if (bLongRange)
		{
			Ranged.AttackRange *= 2;
			Ranged.bUseAttackModes = true;
			auto& Mode = Ranged.AttackModes.AddDefaulted_GetRef();
			Mode.Trajectory = Ranged.TrajectoryType;
			Mode.Range = Ranged.AttackRange;
			Mode.PrepareFrames = 2;
		}
		if (!Test.TestTrue(TEXT("建立千人混合战场"), Sim.InitializeBattle(Context, Field,
			{{ TEXT("Melee"), Melee }, { TEXT("Ranged"), Ranged }}, {})))
		{
			return false;
		}
		Sim.SetOpponentAIDirector(nullptr);
		auto* Layout = NewObject<UWSFFormationProfile>();
		Layout->Layout = EWSFSlotLayout::Line;
		Layout->Columns = 14;
		Layout->Spacing = Layout->RowSpacing = 100.0f;
		for (const auto& Squad : Sim.GetSquads())
		{
			auto* Group = NewObject<UWSFGroupDefinition>();
			Group->Squads.Add({ Squad.SquadId.Value, FVector2D::ZeroVector, Layout });
			FString Error;
			if (!Sim.ConfigureGroup(*Group, Error))
			{
				Test.AddError(Error);
				return false;
			}
		}
		if (bPassages)
		{
			for (int32 I = 0; I <= Lanes; ++I)
			{
				// 间隔 16 米布置挡墙，留下 4 米宽的开口。
				Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
					Field, FVector2f(0, (I - 4) * 1600.0f), FVector2f(10, 600), 0, -100, 300));
			}
		}
		return Test.TestTrue(TEXT("1600 人全部入场并开战"), Sim.GetUnits().NumUnits == Population && Sim.StartCombat());
	}

	static bool Measure(FAutomationTestBase& Test, bool bPassages, bool bLongRange)
	{
		FWSFBattleSimulation Sim;
		if (!Start(Test, Sim, bPassages, bLongRange, ELoad::Short))
		{
			return false;
		}

		// 只计完整仿真步。预热、诊断快照和排序不计入耗时，机器时钟不参与决策或通过条件。
		constexpr int32 Warmup = 15;
		constexpr int32 Samples = 120;
		TArray<double> Milliseconds;
		Milliseconds.Reserve(Samples);
		double Total = 0.0;
		int32 Strikes = 0;
		int32 Shots = 0;
		int32 PeakAvoiding = 0;
		for (int32 Frame = -Warmup; Frame < Samples; ++Frame)
		{
			const double Start = FPlatformTime::Seconds();
			Sim.StepFixedTick(1.0f / 30.0f);
			const double Elapsed = (FPlatformTime::Seconds() - Start) * 1000.0;
			if (Frame < 0)
			{
				continue;
			}
			Milliseconds.Add(Elapsed);
			Total += Elapsed;
			int32 Avoiding = 0;
			for (const auto& Squad : Sim.GetSquads())
			{
				FWSFTacticStatus State;
				if (!Sim.GetSquadTactic(Squad.SquadId, State) || State.StrategyIndex != 0
					|| State.StageIndex != 0 || State.Facts.Alive != Members)
				{
					Test.AddError(FString::Printf(TEXT("采样 %d，军团 %d 未全员参与策略"), Frame, Squad.SquadId.Value));
					return false;
				}
				Avoiding += State.Facts.Avoiding;
				for (int32 I = 0; I < Members; ++I)
				{
					FWSFTacticalStatus Unit;
					if (!Sim.GetTacticalStatus(Squad.SquadId, I, Unit))
					{
						Test.AddError(TEXT("未能读取参测成员的实际动作"));
						return false;
					}
					Strikes += Unit.ExecutedAttack == EWSFBehaviorAttack::Melee;
					Shots += Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged;
				}
			}
			PeakAvoiding = FMath::Max(PeakAvoiding, Avoiding);
		}
		Milliseconds.Sort();
		const auto Percentile = [&](int32 P) { return Milliseconds[(Samples * P + 99) / 100 - 1]; };
		Test.AddInfo(FString::Printf(TEXT("1600 人战术 %s | 预热 %d 步，实测 %d 步 | 平均 %.3f ms，P95 %.3f ms，P99 %.3f ms | 近战 %d，远射 %d，退避峰值 %d"),
			bPassages ? TEXT("狭道") : bLongRange ? TEXT("远射") : TEXT("混战"),
			Warmup, Samples, Total / Samples, Percentile(95), Percentile(99), Strikes, Shots, PeakAvoiding));
		Test.TestTrue(TEXT("近战与远射均有实际出手"), Strikes > 0 && Shots > 0);
		return true;
	}

	bool FCombatScale::RunTest(const FString&) { return Measure(*this, false, false); }
	bool FCombatPassages::RunTest(const FString&) { return Measure(*this, true, false); }
	bool FCombatLongRange::RunTest(const FString&) { return Measure(*this, false, true); }

	/** 长测逐帧比较流场与可观测战斗状态。避免将指针、结构体填充和性能计数混入指纹。 */
	static uint64 Snapshot(const FWSFBattleSimulation& Sim, int32& Alive, int32& Strikes, int32& Shots)
	{
		FWSFChecksum Sum;
		Sum.AddUInt8(static_cast<uint8>(Sim.GetPhase()));
		Sum.AddUInt8(Sim.GetIssuedCommandMask());
		Sum.AddFloat(Sim.GetElapsedCombatSeconds());
		Sum.AddUInt8(static_cast<uint8>(Sim.GetSettlementResult().EndReason));
		Sum.AddInt32(Sim.GetTerrainRenderRevision());
		// 本场两种表行的体型与通行能力相同。按阵营各取一个实际使用中的导航组。
		Sim.GetSquadFlowField(FWSFSquadId(1)).AppendChecksum(Sum);
		Sim.GetSquadFlowField(FWSFSquadId(1 + Lanes)).AppendChecksum(Sum);
		const auto& Units = Sim.GetUnits();
		Sum.AddInt32(Units.NumUnits);
		for (const auto& Squad : Sim.GetSquads())
		{
			FWSFTacticStatus Plan;
			Sum.AddBool(Sim.GetSquadTactic(Squad.SquadId, Plan));
			Sum.AddVector2f(Squad.AnchorPos2D);
			Sum.AddVector2f(Squad.TargetAnchorPos2D);
			Sum.AddFloat(Squad.FacingRad);
			Sum.AddFloat(Squad.CurrentMorale);
			Sum.AddInt32(Squad.AliveCount);
			Sum.AddInt32(Squad.TargetEnemySquadIndex);
			Sum.AddInt32(Plan.StrategyIndex);
			Sum.AddInt32(Plan.StageIndex);
			Sum.AddInt32(Plan.SupportCount);
			const auto& Sight = Plan.Facts.Situation;
			Sum.AddInt32(Sight.EnemySquad);
			Sum.AddInt32(Sight.ObservedUnit);
			Sum.AddInt32(Sight.Observers);
			Sum.AddInt32(Sight.Front);
			Sum.AddInt32(Sight.Left);
			Sum.AddInt32(Sight.Right);
			Sum.AddInt32(Sight.Rear);
			Sum.AddUInt8(static_cast<uint8>(Sight.Action));
			Sum.AddInt32(Sight.Available);
			Sum.AddInt32(Sight.Coverage);
			Sum.AddFloat(Sight.NearDistance);
			Sum.AddFloat(Sight.FarDistance);
			Sum.AddFloat(Sight.Distance);
			Sum.AddFloat(Sight.DetectionDistance);
			Sum.AddFloat(Sight.EngagementDistance);
			Sum.AddFloat(Sight.Advanced);
			Sum.AddFloat(Sight.PursuitLimit);
			Sum.AddInt32(Sight.InBand);
			Sum.AddInt32(Sight.InsideMinimum);
			Sum.AddInt32(Sight.Melee);
			Sum.AddInt32(Sight.Ranged);
			Sum.AddBool(Sight.bFireLine);
			Sum.AddInt32(Plan.Facts.Shooters);
			Sum.AddVector2f(Sight.Position);
			Sum.AddInt64(Plan.SampleFrame);
			for (int32 I = 0; I < Squad.MemberUnitIndices.Num(); ++I)
			{
				const int32 U = Squad.MemberUnitIndices[I];
				Sum.AddInt32(U);
				Sum.AddBool(Units.bAlive[U] != 0);
				Sum.AddInt32(Units.SlotIndexInSquad[U]);
				Sum.AddVector2f(Units.Pos2D[U]);
				Sum.AddVector2f(Units.Vel2D[U]);
				Sum.AddFloat(Units.FacingRad[U]);
				Sum.AddFloat(Units.AngularVelocity[U]);
				Sum.AddFloat(Units.Health[U]);
				Sum.AddFloat(Units.StaggerTimer[U]);
				Sum.AddFloat(Units.AttackCooldown[U]);
				Sum.AddInt32(Units.LastTargetUnitIndex[U]);
				FWSFTacticalStatus Status;
				if (!Sim.GetTacticalStatus(Squad.SquadId, I, Status))
				{
					Alive = INDEX_NONE;
					return 0;
				}
				Alive += Status.bAlive;
				Strikes += Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
				Shots += Status.ExecutedAttack == EWSFBehaviorAttack::Ranged;
				Sum.AddVector2f(FVector2f(Status.Slot));
				Sum.AddVector2f(FVector2f(Status.CombatAnchor));
				Sum.AddInt32(Status.TargetUnit);
				Sum.AddInt32(Status.RuleIndex);
				Sum.AddInt64(Status.DecisionFrame);
				Sum.AddInt32(Status.AttackMode);
				Sum.AddInt32(Status.PreparingFrames);
				Sum.AddInt32(Status.SwitchRemaining);
				Sum.AddBool(Status.bSupporting);
				Sum.AddBool(Status.bFallingBack);
				Sum.AddBool(Status.bFaceTarget);
				Sum.AddBool(Status.bRegrouping);
				Sum.AddBool(Status.bUnderMeleePressure);
				Sum.AddBool(Status.bMarchOrdered);
				Sum.AddUInt8(static_cast<uint8>(Status.ExecutedMove));
				Sum.AddUInt8(static_cast<uint8>(Status.ExecutedAttack));
				Sum.AddInt32(Status.ExecutedTarget);
			}
		}
		Sum.AddInt32(Sim.GetProjectiles().Num());
		for (const auto& Shot : Sim.GetProjectiles())
		{
			Sum.AddInt32(Shot.SourceUnitIndex);
			Sum.AddVector3f(Shot.Pos3D);
			Sum.AddVector3f(Shot.Vel3D);
			Sum.AddFloat(Shot.RemainingLifetime);
			Sum.AddBool(Shot.bActive);
		}
		return Sum.Finalize();
	}

	/** 每个实例独立计时，避免将另一实例的逻辑步、校验、编辑器刷新或测试等待计入仿真成本。 */
	struct FDurationSample
	{
		FWSFBattleSimulation Sim;
		TArray<double> Steps;
		double Total = 0;
		double Peak = 0, PeakInput = 0;
		int32 PeakFrame = 0, InputFrame = 0;
		FString PeakDetails;
		int32 Overruns = 0;
		int32 OverWithPairs = 0;
		int32 OverWithPaths = 0;
		int32 OverWithBoth = 0;
		int32 Consecutive = 0;
		int32 Longest = 0;
		int32 Strikes = 0;
		int32 Shots = 0;

		bool Initialize(FAutomationTestBase& Test, bool bPassages, bool bLongRange, bool bSerial)
		{
			Steps.Reserve(FullSteps);
			Sim.TestProbe.bForceSerialFlow = bSerial;
			if (!Start(Test, Sim, bPassages, bLongRange, ELoad::Endurance))
			{
				return false;
			}
			Sim.TestProbe = {};
			Sim.TestProbe.bForceSerialFlow = bSerial;
			return true;
		}

		// 输入按仿真帧执行。战中借用通用造障与破障入口，避免直接启用压在单位脚下的测试墙。
		bool ApplyInput(int32 Frame, FString& Error)
		{
			const FVector2f Gate(0, -800);
			switch (Frame)
			{
			case 1:
				Error = TEXT("未能关闭中央通道");
				return Sim.TryPlaceObstacle(FWSFObstacleShape25D::MakeGroundRelativeBox(Sim.GetBattleField(), Gate,
					FVector2f(10, 200), 0, -100, 300, WSFDefaultFullObstacleLayers | WSFBattleSimInternal::DestructibleObstacleLayerBit));
			case 15 * Frequency:
				return Sim.RequestSquadMarch(FWSFSquadId(4), FVector2f(-1900, -800), &Error);
			case 16 * Frequency:
				return Sim.RequestSquadMarch(FWSFSquadId(4), FVector2f(1550, -800), &Error);
			case 18 * Frequency:
			{
				Error = TEXT("通道重开未更新几何");
				const auto Previous = Sim.GetObstacleField().GetGeometryRevision();
				Sim.BreachObstacleRect(Gate - FVector2f(5, 50), Gate + FVector2f(5, 50));
				return Sim.GetObstacleField().GetGeometryRevision() != Previous;
			}
			case 30 * Frequency:
				return Sim.ChangeSquadStrength(FWSFSquadId(5), 4, Error);
			case 45 * Frequency:
				return Sim.ChangeSquadStrength(FWSFSquadId(5), -4, Error);
			case 60 * Frequency:
				return Sim.RequestSquadMarch(FWSFSquadId(10), FVector2f(1800, -4000), &Error);
			case 61 * Frequency:
				return Sim.RequestSquadMarch(FWSFSquadId(10), FVector2f(1200, -4200), &Error);
			default:
				return true;
			}
		}

		bool Tick(FAutomationTestBase& Test, int32 Frame, uint64& Checksum)
		{
			FString Error;
			const double InputBegin = FPlatformTime::Seconds();
			if (Sim.GetPhase() != EWSFBattlePhase::CombatActive || !ApplyInput(Frame, Error))
			{
				Test.AddError(FString::Printf(TEXT("长测第 %d 帧，阶段 %d，输入失败 %s"), Frame, int32(Sim.GetPhase()), *Error));
				return false;
			}
			const double InputTime = (FPlatformTime::Seconds() - InputBegin) * 1000;
			if (InputTime > PeakInput) { PeakInput = InputTime; InputFrame = Frame; }
			const auto Before = Sim.TestProbe;
			const auto Pairs = Sim.TestProbe.FlowPairs;
			const auto Plans = Sim.TestProbe.PathRebuilds;
			const double Begin = FPlatformTime::Seconds();
			Sim.StepFixedTick(Dt);
			const double Time = (FPlatformTime::Seconds() - Begin) * 1000.0;
			if (Time > Peak)
			{
				Peak = Time;
				PeakFrame = Frame;
				const auto& Now = Sim.TestProbe;
				PeakDetails = FString::Printf(TEXT("几何 %llu 危险代价 %llu 方向 %lld 路径 %lld 跟随 %.3f 流场 %.3f 行军重算 %.3f 脱困 %.3f 推挤 %.3f 战斗 %.3f ms"),
					Sim.GetObstacleField().GetGeometryRevision(), Sim.GetEnvironmentSimulator().GetHazardCostRevision(),
					Now.FlowDirections - Before.FlowDirections, Now.PathRebuilds - Before.PathRebuilds,
					1000 * (Now.FollowSeconds - Before.FollowSeconds),
					1000 * (Now.FlowSeconds - Before.FlowSeconds), 1000 * (Now.MarchSeconds - Before.MarchSeconds),
					1000 * (Now.EscapeSeconds - Before.EscapeSeconds), 1000 * (Now.PushSeconds - Before.PushSeconds),
					1000 * (Now.CombatSeconds - Before.CombatSeconds));
			}
			Steps.Add(Time);
			Total += Time;
			const bool bOver = Time > 1000.0 / Frequency;
			Overruns += bOver;
			// 同一步可同时有多种重算。只做关联统计，不能据此推断各项耗时。
			const bool bPair = Sim.TestProbe.FlowPairs != Pairs;
			const bool bPath = Sim.TestProbe.PathRebuilds != Plans;
			OverWithPairs += bOver && bPair;
			OverWithPaths += bOver && bPath;
			OverWithBoth += bOver && bPair && bPath;
			Consecutive = bOver ? Consecutive + 1 : 0;
			Longest = FMath::Max(Longest, Consecutive);

			int32 Alive = 0;
			Checksum = Snapshot(Sim, Alive, Strikes, Shots);
			const int32 Expected = Population + (Frame >= 30 * Frequency && Frame < 45 * Frequency ? 4 : 0);
			if (Alive != Expected)
			{
				Test.AddError(FString::Printf(TEXT("长测第 %d 帧，预期在场 %d 人，实得 %d（-1 表示读取快照失败）"), Frame, Expected, Alive));
				return false;
			}
			return true;
		}

		void Report(FAutomationTestBase& Test, const TCHAR* Scene)
		{
			Steps.Sort();
			const auto Percentile = [&](int32 P) { return Steps[(Steps.Num() * P + 99) / 100 - 1]; };
			const auto& Probe = Sim.TestProbe;
			Test.AddInfo(FString::Printf(TEXT("峰值分段 %s %s | 命令帧 %d %.3f ms | 步帧 %d %.3f ms | %s"),
				Scene, Probe.bForceSerialFlow ? TEXT("串行") : TEXT("并行"), InputFrame, PeakInput, PeakFrame, Peak, *PeakDetails));
			Test.AddInfo(FString::Printf(TEXT("1600 人长测 %s %s | %d 步 | 均值 %.3f ms，P95 %.3f ms，P99 %.3f ms，峰值 %.3f ms | 超时 %d，最长连续 %d | 近战 %d，远射 %d | 采样邻域访问 %lld，路径重算 %lld，临时缓冲扩容 %lld，双向流场 %lld"),
				Scene, Probe.bForceSerialFlow ? TEXT("串行") : TEXT("并行"), Steps.Num(),
				Total / Steps.Num(), Percentile(95), Percentile(99), Steps.Last(), Overruns, Longest,
				Strikes, Shots, Probe.NeighborVisits, Probe.PathRebuilds, Probe.ScratchGrowth, Probe.FlowPairs));
			Test.AddInfo(FString::Printf(TEXT("超时步关联 %s %s | 含双向流场 %d，含路径重算 %d，两者兼有 %d，均无 %d"),
				Scene, Probe.bForceSerialFlow ? TEXT("串行") : TEXT("并行"), OverWithPairs, OverWithPaths,
				OverWithBoth, Overruns - OverWithPairs - OverWithPaths + OverWithBoth));
			Test.TestTrue(TEXT("长测包含真实攻击和多次双向流场更新"), Shots > 0 && Strikes > 0 && Probe.FlowPairs > 1);
		}
	};

	/** 每次只推进少量逻辑步，让引擎有机会处理消息与 GC。两条路径每步使用相同输入和固定步长。 */
	class FEnduranceCommand final : public IAutomationLatentCommand
	{
	public:
		FEnduranceCommand(FAutomationTestBase& InTest, bool bPassages, bool bLongRange)
			: Test(InTest), Scene(bPassages ? TEXT("狭道") : bLongRange ? TEXT("远射") : TEXT("混战"))
		{
			bStarted = Parallel.Initialize(Test, bPassages, bLongRange, false)
				&& Serial.Initialize(Test, bPassages, bLongRange, true);
		}

		virtual bool Update() override
		{
			if (!bStarted)
			{
				return true;
			}
			const int32 End = FMath::Min(Frame + 12, FullSteps);
			for (; Frame < End; ++Frame)
			{
				uint64 A = 0, B = 0;
				if (!Parallel.Tick(Test, Frame, A) || !Serial.Tick(Test, Frame, B))
				{
					return true;
				}
				if (A != B)
				{
					Test.AddError(FString::Printf(TEXT("%s 串并行首次分歧在第 %d 帧，并行 %016llx，串行 %016llx"), Scene, Frame, A, B));
					return true;
				}
				Timeline.AddUInt64(A);
			}
			if (Frame < FullSteps)
			{
				return false;
			}
			Parallel.Report(Test, Scene);
			Serial.Report(Test, Scene);
			Test.AddInfo(FString::Printf(TEXT("1600 人长测 %s 串并行 %d 步逐帧一致，序列指纹 %016llx"),
				Scene, Frame, Timeline.Finalize()));
			return true;
		}

	private:
		FAutomationTestBase& Test;
		const TCHAR* Scene;
		FDurationSample Parallel;
		FDurationSample Serial;
		FWSFChecksum Timeline;
		int32 Frame = 0;
		bool bStarted = false;
	};

	/** 正常耐久对局使用原始士气、伤害与时限，无人为补员。记录超时前末段的实际机会分布。 */
	class FNormalHealthCommand final : public IAutomationLatentCommand
	{
	public:
		FNormalHealthCommand(FAutomationTestBase& InTest, int32 InSeed) : Test(InTest), Seed(InSeed) {}

		virtual bool Update() override
		{
			if (Frame == 0 && !Start(Test, Sim, false, false, ELoad::NormalHealth, Seed))
			{
				return true;
			}
			for (int32 I = 0; I < 24 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I)
			{
				const bool bFighting = Sim.GetPhase() == EWSFBattlePhase::CombatActive;
				Sim.StepFixedTick(Dt);
				++Frame;
				if (Frame > 120 * Frequency)
				{
					Test.AddError(TEXT("默认时限与追击结束后仍未结算"));
					return true;
				}
				if (!bFighting)
				{
					continue;
				}
				for (const auto& Squad : Sim.GetSquads())
				{
					for (int32 M = 0; M < Squad.MemberUnitIndices.Num(); ++M)
					{
						FWSFTacticalStatus Unit;
						if (!Sim.GetTacticalStatus(Squad.SquadId, M, Unit))
						{
							Test.AddError(TEXT("正常耐久对局读取战术快照失败"));
							return true;
						}
						if (!Unit.bAlive)
						{
							continue;
						}
						const bool bAttack = Unit.ExecutedAttack == EWSFBehaviorAttack::Melee
							|| Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged;
						if (bAttack)
						{
							LastAttack = Frame;
						}
						// 同一人帧只记一个原因。射程内未攻击仍可能在转向或缺少射界，不能据此判定卡死。
						if (Frame > FullSteps - 15 * Frequency)
						{
							if (bAttack) { ++Attacks; }
							else if (Unit.bRouting || Unit.bStaggered || Unit.bRegrouping) { ++Recovering; }
							else if (Unit.TargetUnit == INDEX_NONE)
							{
								++NoTarget;
								const int32 Enemy = Squad.TargetEnemySquadIndex;
								VisibleElsewhere += Sim.GetSquads().IsValidIndex(Enemy)
									&& Sim.GetSquads()[Enemy].bVisibleToEnemy && Sim.GetSquads()[Enemy].AliveCount > 0;
							}
							else if (Unit.TargetDistance > Unit.AttackRange) { ++OutOfRange; }
							else if (Unit.AttackCooldown > 0) { ++Cooling; }
							else { ++Other; }
						}
					}
				}
			}
			if (Sim.GetPhase() != EWSFBattlePhase::Settlement)
			{
				return false;
			}
			const auto& Result = Sim.GetSettlementResult();
			Test.AddInfo(FString::Printf(TEXT("1600 人正常耐久混战 | 种子 %d | 正式交战 %.2f 秒，含追击 %d 步，结算 %s | 左右存活 %d / %d，最后出手 %d"),
				Seed, Result.ElapsedBattleSeconds, Frame, *UEnum::GetValueAsString(Result.EndReason),
				Sim.GetTotalAliveSoldiers(Sim.GetLeftFactionId()), Sim.GetTotalAliveSoldiers(Sim.GetRightFactionId()), LastAttack));
			if (Result.EndReason == EWSFBattleEndReason::Timeout)
			{
				Test.AddInfo(FString::Printf(TEXT("超时前 15 秒存活人帧 | 出手 %d，溃逃硬直归队 %d，无目标 %d，射程外 %d，射程内冷却 %d，其余 %d"),
					Attacks, Recovering, NoTarget, OutOfRange, Cooling, Other));
				Test.AddInfo(FString::Printf(TEXT("无个人目标但军团仍能看见敌军 %d 人帧"), VisibleElsewhere));
				// 旧检查会被少量归队成员掩盖。持续看见其他军团时，即使有人正在归队，也必须恢复交战。
				if (Attacks == 0 && VisibleElsewhere > 0)
				{
					for (const auto& Squad : Sim.GetSquads())
					{
						FWSFTacticStatus Team;
						if (Squad.AliveCount <= 0 || !Sim.GetSquadTactic(Squad.SquadId, Team)) { continue; }
						const auto& Facts = Team.Facts;
						const auto& Sight = Facts.Situation;
						Test.AddInfo(FString::Printf(TEXT("末段军团 %d 在场 %d 溃逃 %d 全局目标 %d 本队主敌 %d 行动 %d 观察 %d 外圈 %d 行程 %.1f/%.1f 阵心 (%.0f,%.0f)"),
							int32(Squad.SquadId.Value), Squad.AliveCount, int32(Squad.bIsRouting), Squad.TargetEnemySquadIndex,
							Sight.EnemySquad, int32(Sight.Action), Sight.Observers, Facts.Outside, Sight.Advanced, Sight.PursuitLimit,
							Squad.AnchorPos2D.X, Squad.AnchorPos2D.Y));
					}
					Test.AddError(TEXT("开阔地混战在可见敌军尚存时连续十五秒无人出手"));
				}
				Test.TestTrue(TEXT("末段不能全员看到敌军却一直没有个人目标"),
					VisibleElsewhere == 0 || Attacks + Recovering + OutOfRange + Cooling + Other > 0 || VisibleElsewhere < NoTarget);
			}
			Test.TestTrue(TEXT("正常阵容产生过交战并有明确终局"), LastAttack > 0 && Result.EndReason != EWSFBattleEndReason::None);
			return true;
		}

	private:
		FAutomationTestBase& Test;
		FWSFBattleSimulation Sim;
		int32 Frame = 0;
		int32 LastAttack = 0;
		const int32 Seed;
		int32 VisibleElsewhere = 0;
		int32 Attacks = 0, Recovering = 0, NoTarget = 0, OutOfRange = 0, Cooling = 0, Other = 0;
	};

	constexpr auto EnduranceFlags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	/** 真实军令与动态水体的混合负载。两列水柱只写入一次，之后完全由 5 Hz 求解器扩散。
	 *  保留干燥缺口，分别统计军令失效、脱困、流场更新和耗时。计时排除输入和指纹读取。
	 */
	struct FFloodRun
	{
		FWSFBattleSimulation Sim;
		TArray<double> Times;
		bool bEngineering = false;
		bool bIce = false, bShattered = false;
		int32 IcePeak = 0, IceCount = 0;
		double ImpactMs = 0;
		double EditMs = 0;
		int32 Slow = 0, Longest = 0, Streak = 0, PeakInvalid = 0, DeepSteps = 0;
		int32 Attacks = 0, Shots = 0;
		double Total = 0;

		bool StartRun(FAutomationTestBase& Test, bool bSerial)
		{
			Sim.TestProbe.bForceSerialFlow = bSerial;
			if (!Start(Test, Sim, false, false, ELoad::Flood)) { return false; }
			for (int32 I = 0; I < 2 * Lanes; ++I)
			{
				FString Reason;
				const FVector2f Goal(I < Lanes ? 1750.f : -1750.f, (I % Lanes - 3.5f) * 1600.f);
				if (!Sim.RequestSquadMarch(FWSFSquadId(I + 1), Goal, &Reason))
				{
					Test.AddError(Reason);
					return false;
				}
			}
			Sim.TestProbe = {};
			Sim.TestProbe.bForceSerialFlow = bSerial;
			return true;
		}

		uint64 Tick(int32 Frame)
		{
			const auto& Field = Sim.GetBattleField();
			auto& Env = Sim.GetEnvironmentSimulator();
			if (bIce && (Frame == 48 || Frame == 72))
			{
				const auto& State = Sim.GetEnvironment();
				Sim.SandboxSetWeatherAndWind(State.WeatherTag, State.WindDirection,
					State.WindStrength, State.AmbientWetness, Frame == 48 ? 1.f : 0.f);
			}
			if (bIce && Frame == 60)
			{
				for (int32 Index = 0; Index < Field.GetNumCells(); ++Index)
				{
					if (Env.GetCellElement(Index).bFrozenSurface && Env.GetWaterDepth(Index) >= Env.HydrologyConfig.IceShatterMinWaterDepth)
					{
						const auto Center = Field.CellToWorldCenter(Index % Field.GridWidth, Index / Field.GridWidth);
						const double StartImpact = FPlatformTime::Seconds();
						bShattered = Sim.ShatterIceCircle(Center, Field.CellSize * 1.5f);
						ImpactMs = (FPlatformTime::Seconds() - StartImpact) * 1000.0;
						break;
					}
				}
			}
			if (bEngineering && Frame == 55)
			{
				TArray<FVector2f, TInlineAllocator<32>> Line;
				for (int32 Y = 8; Y < 32; ++Y) { Line.Add(Field.CellToWorldCenter(31, Y)); }
				const double StartEdit = FPlatformTime::Seconds();
				Sim.DeformTerrainCircles(Line, Field.CellSize * .9f, Field.CellSize * 3);
				EditMs = (FPlatformTime::Seconds() - StartEdit) * 1000.0;
			}
			if (Frame == 35)
			{
				for (int32 Y = 0; Y < Field.GridHeight; ++Y)
				{
					if (Y % 36 < 4 || Y % 36 >= 32) { continue; }
					Env.SetWaterDepth(Field, 31, Y, 420);
					Env.SetWaterDepth(Field, 32, Y, 420);
				}
			}
			const double Begin = FPlatformTime::Seconds();
			Sim.StepFixedTick(Dt);
			const double Ms = (FPlatformTime::Seconds() - Begin) * 1000.0;
			Times.Add(Ms);
			Total += Ms;
			const bool bSlow = Ms > 1000.0 / Frequency;
			Slow += bSlow;
			Streak = bSlow ? Streak + 1 : 0;
			Longest = FMath::Max(Longest, Streak);
			int32 Alive = 0, Invalid = 0;
			FWSFChecksum Sum;
			Sum.AddUInt64(Snapshot(Sim, Alive, Attacks, Shots));
			for (float D : Env.GetWaterDepthCells()) { Sum.AddFloat(D); }
			Env.AppendWaterCycleChecksum(Sum);
			if (bEngineering)
			{
				for (const auto& C : Field.Cells) { Sum.AddFloat(C.BaseHeight); }
				if (bIce)
				{
					IceCount = 0;
					for (int32 I = 0; I < Field.GetNumCells(); ++I)
					{
						const bool bFrozen = Env.GetCellElement(I).bFrozenSurface;
						IceCount += bFrozen;
						Sum.AddBool(bFrozen);
					}
					IcePeak = FMath::Max(IcePeak, IceCount);
					Sum.AddBool(bShattered);
				}
			}
			for (const auto& Squad : Sim.GetSquads())
			{
				const auto* Order = Sim.GetSquadMarch(Squad.SquadId);
				Sum.AddBool(Order != nullptr);
				if (Order) { Order->GetFlow().AppendChecksum(Sum); }
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetSquadMovementBody(Squad.SquadId, Costs);
				for (int32 I : Squad.MemberUnitIndices)
				{
					Invalid += !Sim.GetObstacleField().IsFree(Field, Sim.GetUnits().Pos2D[I], Body);
				}
			}
			PeakInvalid = FMath::Max(PeakInvalid, Invalid);
			DeepSteps += Env.IsCellDeepLiquidWater(Field.GetCellIndex(31, 18));
			Sum.AddInt32(Invalid);
			return Sum.Finalize();
		}

		void Report(FAutomationTestBase& Test, const TCHAR* Mode)
		{
			Times.Sort();
			Test.AddInfo(FString::Printf(TEXT("涨水负载 | %s | 1600 人 %d 步 平均 %.3f P99 %.3f 峰值 %.3f 超时 %d 连续 %d 重算 %lld 流场 %lld 禁行峰值 %d 深水步 %d"),
				Mode, Times.Num(), Total / Times.Num(), Times[(Times.Num() * 99 + 99) / 100 - 1], Times.Last(),
				Slow, Longest, Sim.TestProbe.PathRebuilds, Sim.TestProbe.FlowPairs, PeakInvalid, DeepSteps));
			if (bEngineering)
			{
				const auto& Field = Sim.GetBattleField();
				Test.TestTrue(TEXT("整条堤身成立，端点外未抬升"), Field.GetCell(31, 8).BaseHeight == 3 * Field.CellSize
					&& Field.GetCell(31, 31).BaseHeight == 3 * Field.CellSize && Field.GetCell(31, 32).BaseHeight == 0);
				Test.AddInfo(FString::Printf(TEXT("河床 | %s 24 格整笔提交 %.3f ms"), Mode, EditMs));
			}
			if (bIce)
			{
				Test.TestTrue(TEXT("千人战有冰、破冰且最终全融"), IcePeak > 0 && bShattered && !IceCount);
				Test.AddInfo(FString::Printf(TEXT("冰面 | %s 冻结峰值 %d 破冰 %.3f ms"), Mode, IcePeak, ImpactMs));
			}
			Test.TestTrue(TEXT("涨水确实封路并触发水下成员处理"), DeepSteps > 0 && PeakInvalid > 0 && Sim.TestProbe.PathRebuilds > 0);
		}
	};

	class FFloodCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FFloodCommand(FAutomationTestBase& InTest, bool bEdit = false, bool bCold = false) : Test(InTest)
		{
			Parallel.bEngineering = Serial.bEngineering = bEdit;
			Parallel.bIce = Serial.bIce = bCold;
		}
		bool Update() override
		{
			if (Frame == 0 && (!Parallel.StartRun(Test, false) || !Serial.StartRun(Test, true))) { return true; }
			const int32 End = FMath::Min(180, Frame + 6);
			for (; Frame < End; ++Frame)
			{
				const uint64 Hash = Parallel.Tick(Frame);
				if (Hash != Serial.Tick(Frame))
				{
					Test.AddError(FString::Printf(TEXT("涨水负载第 %d 帧串并行分歧"), Frame));
					return true;
				}
				Timeline.AddUInt64(Hash);
			}
			if (Frame < 180) { return false; }
			Parallel.Report(Test, TEXT("并行"));
			Serial.Report(Test, TEXT("串行"));
			Test.AddInfo(FString::Printf(TEXT("涨水负载 | 逐步一致 %016llx"), Timeline.Finalize()));
			return true;
		}
	private:
		FAutomationTestBase& Test;
		FFloodRun Parallel, Serial;
		FWSFChecksum Timeline;
		int32 Frame = 0;
	};

	/** 在同一水平面隔离相变与扩散。独立宿主也能复核冰面上下界和落水风险线。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFloodLimits, "WarSim.M2.Battle.Hydrology.Limits",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

	bool FFloodLimits::RunTest(const FString&)
	{
		TArray<float> Depths = {5, 5.1f, 39.9f, 40, 119.9f, 120, 139.9f, 140};
		FWSFBattleField25D Field;
		Field.Initialize(Depths.Num(), 1, 100, FVector2f::ZeroVector);
		TArray<FWSFCellElementState> Cells;
		Cells.SetNum(Depths.Num());
		FWSFBattleEnvironmentState Weather;
		FWSFHydrologyStepConfig Config;
		Config.FloodSubSteps = 0;
		Config.JacobiFlowRate = 0;
		Weather.AmbientColdness = Config.FreezingColdThreshold;
		FWSFHydrologySolver Solver;
		bool bVisual = false, bTopology = false;
		Solver.StepHydrology(Field, Depths, Cells, Weather, Config, bVisual, bTopology);
		TestTrue(TEXT("冻结同时刷新表现与通行"), bVisual && bTopology);
		TArray<FIntPoint> Risks;
		for (int32 I = 0; I < Cells.Num(); ++I)
		{
			const bool bIce = Depths[I] > 5 && Depths[I] < 140;
			TestEqual(TEXT("冻结上下界都不含端点"), !!Cells[I].bFrozenSurface, bIce);
			const bool bChanged = Solver.ShatterFrozenIceCircle(Field, Depths, Cells, Field.CellToWorldCenter(I,0),
				40, Config.IceShatterMinWaterDepth, Risks);
			TestEqual(TEXT("局部破冰只作用于已有冰格"), bChanged, bIce);
			TestEqual(TEXT("40 厘米起上报落水"), Risks.Num(), bIce && Depths[I] >= 40 ? 1 : 0);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFloodScale, "WarSim.M2.Battle.Endurance.Flood", EnduranceFlags)
	bool FFloodScale::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFloodCommand>(*this));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFloodEngineering, "WarSim.M2.Battle.Endurance.FloodEngineering", EnduranceFlags)
	bool FFloodEngineering::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFloodCommand>(*this, true));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFloodIce, "WarSim.M2.Battle.Endurance.FloodIce", EnduranceFlags)
	bool FFloodIce::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FFloodCommand>(*this, true, true));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnduranceMixed, "WarSim.M2.Battle.Endurance.Mixed", EnduranceFlags)
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEndurancePassages, "WarSim.M2.Battle.Endurance.Passages", EnduranceFlags)
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnduranceLongRange, "WarSim.M2.Battle.Endurance.LongRange", EnduranceFlags)
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnduranceNormal, "WarSim.M2.Battle.Endurance.NormalHealth", EnduranceFlags)

	bool FEnduranceMixed::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FEnduranceCommand>(*this, false, false));
		return true;
	}

	bool FEndurancePassages::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FEnduranceCommand>(*this, true, false));
		return true;
	}

	bool FEnduranceLongRange::RunTest(const FString&)
	{
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FEnduranceCommand>(*this, false, true));
		return true;
	}

	bool FEnduranceNormal::RunTest(const FString&)
	{
		// 每局使用独立仿真实例。既覆盖历史基准，也避免只在一条随机序列中恰好接续成功。
		for (int32 Seed = 2716; Seed <= 2720; ++Seed)
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FNormalHealthCommand>(*this, Seed));
		}
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

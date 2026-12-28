// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFSquadMarch.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCombatCapabilityMatrix
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	constexpr float Dt = 1.0f / 30.0f;
	using EAttack = EWSFBehaviorAttack;
	using EChange = EWSFCapabilityChange;

	/** 守点只负责保持位置，能否发射必须交由实际战斗系统裁决。靶子显式使用空攻击列表。 */
	static FWSFTroopTableRow MakeRow(TArray<FWSFAttackMode> Modes, bool bSamplePressure = false)
	{
		FWSFTroopTableRow Row;
		Row.MaxHealth = 10000;
		Row.CollisionRadius = 40;
		Row.MoveSpeed = 360;
		Row.bUseAttackModes = true;
		Row.AttackModes = MoveTemp(Modes);
		auto* Behavior = NewObject<UWSFBehaviorProfile>();
		auto& Rule = Behavior->Rules.AddDefaulted_GetRef();
		Rule.Name = TEXT("守点");
		Rule.Move = EWSFBehaviorMove::Hold;
		Rule.Attack = Row.AttackModes.IsEmpty() ? EAttack::None : EAttack::Auto;
		Rule.bFaceTarget = !Row.AttackModes.IsEmpty();
		if (bSamplePressure)
		{
			auto* Tactic = NewObject<UWSFTactic>();
			Tactic->Name = TEXT("观察近战压力");
			auto& Stage = Tactic->Stages.AddDefaulted_GetRef();
			Stage.Name = TEXT("据守");
			Stage.Rules = Behavior->Rules;
			Behavior->Tactics.Add(Tactic);
		}
		Row.BehaviorProfile = Behavior;
		return Row;
	}

	static FWSFAttackMode MakeShot()
	{
		FWSFAttackMode Mode;
		Mode.Trajectory = EWSFProjectileTrajectory::ParabolicArc;
		Mode.MinimumRange = 300;
		Mode.Range = 2000;
		Mode.ArcDegrees = 360;
		Mode.Interval = 0.2f;
		Mode.PrepareFrames = 3;
		return Mode;
	}

	/** 每个军团独立编组。所有目标和出手都从正式仿真读取，测试只配置入场表、军令与场地。 */
	struct FTrial
	{
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		FWSFBattleSimulation Sim;
		TMap<FName, FWSFTroopTableRow> Table;
		const FWSFSquadId Shooter{1};
		const FWSFSquadId Target{2};
		const FWSFSquadId Threat{3};

		FTrial()
		{
			Field.Initialize(49, 25, 100, FVector2f(-2450, -1250));
			Context.RandomSeed = 239;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
		}

		void Add(FWSFSquadId Id, FName Name, FWSFTroopTableRow Row, FVector2f Pos, int32 Count = 1, float Yaw = 0)
		{
			const auto Side = Id == Shooter ? Context.LeftSideFactionId : Context.RightSideFactionId;
			Context.ParticipatingSquads.Add({ Id, Side, Name, Count, Pos, Yaw });
			Row.DisplayName = FText::FromName(Name);
			Table.Add(Name, MoveTemp(Row));
		}

		bool Start(FAutomationTestBase& Test, EWSFSlotLayout Layout = EWSFSlotLayout::Line)
		{
			if (!Test.TestTrue(TEXT("按能力组合装配试验场"), Sim.InitializeBattle(Context, Field, Table, {})))
			{
				return false;
			}
			Sim.SetOpponentAIDirector(nullptr);
			for (const auto& Squad : Context.ParticipatingSquads)
			{
				auto* Definition = NewObject<UWSFGroupDefinition>();
				auto* Formation = NewObject<UWSFFormationProfile>();
				Formation->Layout = Layout;
				Definition->Squads.Add({ Squad.SquadId.Value, FVector2D::ZeroVector, Formation });
				FString Reason;
				if (!Sim.ConfigureGroup(*Definition, Reason))
				{
					Test.AddError(Reason);
					return false;
				}
			}
			return Test.TestTrue(TEXT("独立编组开战"), Sim.StartCombat());
		}

		bool Sample(FAutomationTestBase& Test, FWSFTacticalStatus& Out)
		{
			Sim.StepFixedTick(Dt);
			return Test.TestTrue(TEXT("射手处于可观测的存活状态"), Sim.GetTacticalStatus(Shooter, 0, Out) && Out.bAlive);
		}
	};

	/** 增援会把武将的临时观测槽向后挪。跨步主敌和实际射击对象仍须指向原单位。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEnemyIdentity, "WarSim.M2.Battle.Tactics.Matrix.EnemyIdentity", Flags)

	bool FEnemyIdentity::RunTest(const FString&)
	{
		for (const bool bHero : {false, true})
		{
			FTrial Trial;
			auto Row = MakeRow({MakeShot()}, true);
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->DetectionDistance = 1800;
			Profile->EngagementDistance = 1700;
			Trial.Add(Trial.Shooter, TEXT("Watch"), Row, {0, 0});
			if (bHero)
			{
				auto& Hero = Trial.Context.ParticipatingHeroes.AddDefaulted_GetRef();
				Hero.HeroId = FWSFHeroId(7);
				Hero.FactionId = Trial.Context.RightSideFactionId;
			}
			else
			{
				Trial.Add(Trial.Target, TEXT("Front"), MakeRow({}), {1225, 0});
			}

			auto& Sim = Trial.Sim;
			if (!Trial.Start(*this))
			{
				return false;
			}
			Sim.IssueMacroCommand(Trial.Context.RightSideFactionId, EWSFMacroCommandType::HoldAndBrace, true);
			for (const bool bReinforced : {false, true})
			{
				if (bReinforced)
				{
					FWSFTroopTableRow Reserve;
					Reserve.MoveSpeed = 0;
					Reserve.bUseAttackModes = true;
					if (!TestTrue(TEXT("友方增援追加军团"), Sim.SpawnSquad(
						{FWSFSquadId(3), Trial.Context.LeftSideFactionId, TEXT("Reserve"), 1, {-1600, 0}, 0}, Reserve).IsValid()))
					{
						return false;
					}
				}
				bool bFired = false;
				for (int32 Tick = 0; Tick < 24; ++Tick)
				{
					FWSFTacticalStatus Unit;
					if (!Trial.Sample(*this, Unit))
					{
						return false;
					}
					bFired |= Unit.ExecutedAttack == EAttack::Ranged && Unit.ExecutedTarget == 1;
				}
				FWSFTacticStatus State;
				TestTrue(FString::Printf(TEXT("%s增援%s，观测与实射指向同一个敌人"),
					bHero ? TEXT("独立武将") : TEXT("军团"), bReinforced ? TEXT("后") : TEXT("前")),
					Sim.GetSquadTactic(Trial.Shooter, State) && State.Facts.Situation.ObservedUnit == 1
					&& State.Facts.Situation.EnemySquad == (bHero ? INDEX_NONE : 1) && bFired);
			}
		}
		return true;
	}

	/** 沿用两翼掩护的九米间距。一翼有更近的无害目标，另一翼被近战压迫。
	 *  两次只改变是否把近战方式插在表首，安全成员均应实际转射威胁同伴的远敌。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSecondaryCover, "WarSim.M2.Battle.Tactics.Matrix.SecondaryCover", Flags)

	bool FSecondaryCover::RunTest(const FString&)
	{
		for (const bool bSecondary : {false, true})
		{
			FTrial Trial;
			auto Row = MakeRow({MakeShot()}, true);
			if (bSecondary)
			{
				Row.AttackModes.Insert(FWSFAttackMode{}, 0);
			}
			Row.FormationSlotSpacing = 900;
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->AvoidDistance = 300;
			Profile->SafeDistance = 700;
			Trial.Add(Trial.Shooter, TEXT("Pair"), Row, {0, 0}, 2);
			Trial.Add(Trial.Target, TEXT("Decoy"), MakeRow({}), {600, -450});
			Trial.Add(Trial.Threat, TEXT("Flank"), MakeRow({FWSFAttackMode{}}), {150, 450}, 1, 180);
			if (!Trial.Start(*this))
			{
				return false;
			}
			bool bCovered = false;
			FWSFTacticalStatus Safe, Pressed;
			for (int32 Tick = 0; Tick < 36; ++Tick)
			{
				if (!Trial.Sample(*this, Safe) || !Trial.Sim.GetTacticalStatus(Trial.Shooter, 1, Pressed))
				{
					return false;
				}
				// 只有这名安全成员能接单。要求已分派掩护，避免普通索敌偶然命中同一人时误判。
				bCovered |= Trial.Sim.TestProbe.CoverAssignments > 0 && Pressed.bUnderMeleePressure && !Safe.bUnderMeleePressure
					&& Safe.AttackMode == int32(bSecondary) && Safe.TargetUnit == 3
					&& Safe.ExecutedAttack == EAttack::Ranged && Safe.ExecutedTarget == 3;
			}
			TestTrue(bSecondary ? TEXT("切入副远射后转火掩护同伴") : TEXT("单远射转火掩护同伴"), bCovered);
		}
		return true;
	}

	/** 观察目标与攻击目标分开。背面近敌更近，面前稍远的目标仍在武器扇区内。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FArcAlternative, "WarSim.M2.Battle.Tactics.Matrix.ArcAlternative", Flags)

	bool FArcAlternative::RunTest(const FString&)
	{
		FTrial Trial;
		FWSFAttackMode Strike;
		Strike.ArcDegrees = 100;
		auto Row = MakeRow({Strike});
		CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get())->Rules[0].bFaceTarget = false;
		Trial.Add(Trial.Shooter, TEXT("Guard"), Row, {0, 0});
		Trial.Add(Trial.Target, TEXT("Front"), MakeRow({}), {175, 0});
		Trial.Add(Trial.Threat, TEXT("Behind"), MakeRow({}), {-115, 0});
		if (!Trial.Start(*this) || !Trial.Sim.ChangeCapability(Trial.Shooter, 0, WSFTags::Capability::Turn, EChange::Disable))
		{
			return false;
		}
		FWSFTacticalStatus Status;
		for (int32 Tick = 0; Tick < 30; ++Tick)
		{
			if (!Trial.Sample(*this, Status)) { return false; }
			if (Status.ExecutedAttack == EAttack::Melee)
			{
				return TestTrue(TEXT("背后目标只供观察，实际击打前方目标"), Status.ExecutedTarget == 1 && Status.TargetUnit == 2);
			}
		}
		AddError(TEXT("背后更近的敌人挡住了对前方合法对象的攻击"));
		return false;
	}

	/** 原接触对象被消灭后，另一支可见敌军在个人索敌范围内或范围外。只允许独立推进军团重新行军。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNextContact, "WarSim.M2.Battle.Tactics.Matrix.NextContact", Flags)

	bool FNextContact::RunTest(const FString&)
	{
		for (const float Rear : {900.0f, 1900.0f})
		for (const bool bHold : {true, false})
		{
			FTrial Trial;
			auto Row = MakeRow({FWSFAttackMode{}});
			auto* Behavior = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Behavior->SetupEscort();
			Behavior->Discipline.FreeRadius = 150;
			Behavior->Discipline.ReleaseRadius = 70;
			Behavior->Discipline.Limit = 300;
			auto* Tactic = NewObject<UWSFTactic>();
			Tactic->Name = TEXT("连续接敌");
			auto& Stage = Tactic->Stages.AddDefaulted_GetRef();
			Stage.Name = TEXT("交锋");
			Stage.Rules = Behavior->Rules;
			Behavior->Tactics.Add(Tactic);
			auto Nearby = MakeRow({});
			Nearby.MaxHealth = 1;
			Trial.Add(Trial.Shooter, TEXT("Vanguard"), Row, {0, 0});
			Trial.Add(Trial.Target, TEXT("Front"), Nearby, {150, 0});
			Trial.Add(Trial.Threat, TEXT("Rear"), MakeRow({}), {Rear, 0});
			if (!Trial.Start(*this) || !Trial.Sim.IssueMacroCommand(Trial.Context.LeftSideFactionId,
				bHold ? EWSFMacroCommandType::HoldAndBrace : EWSFMacroCommandType::AdvanceAndEngage, true))
			{
				return false;
			}
			bool bNext = false;
			for (int32 Tick = 0; Tick < 360; ++Tick)
			{
				FWSFTacticalStatus State;
				if (!Trial.Sample(*this, State)) { return false; }
				bNext |= State.ExecutedAttack == EAttack::Melee && State.ExecutedTarget == 2;
			}
			const auto& Units = Trial.Sim.GetUnits();
			TestTrue(TEXT("前队消灭，后队仍可见"), !Units.bAlive[1] && Trial.Sim.GetSquads()[2].bVisibleToEnemy);
			TestTrue(FString::Printf(TEXT("驻守 %d，前锋位置 %.1f，接战后队 %d"), int32(bHold), Units.Pos2D[0].X, int32(bNext)),
				bHold ? !bNext && Units.Pos2D[0].X < 150 : bNext);
		}
		return true;
	}

	/** 先发生一次真实接触，再让对手退到个人索敌圈内、离阵圈外持续射击。
	 *  检查推进令下可重整接敌、驻守令下绝不擅离。无需向战局注入阵心或计时值。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReformWhileTracked, "WarSim.M2.Battle.Tactics.Matrix.ReformWhileTracked", Flags)

	bool FReformWhileTracked::RunTest(const FString&)
	{
		for (const bool bHold : {true, false})
		{
			FTrial Trial;
			auto Row = MakeRow({FWSFAttackMode{}});
			auto* Behavior = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Behavior->SetupEscort();
			Behavior->Discipline.FreeRadius = 150;
			Behavior->Discipline.ReleaseRadius = 70;
			Behavior->Discipline.Limit = 300;
			Row.MoveSpeed = 260;
			auto Shot = MakeShot();
			Shot.MinimumRange = 0;
			Shot.bNeedsFiringSpace = false;
			Shot.Damage = 1;
			auto Runner = MakeRow({Shot});
			Runner.MoveSpeed = 600;
			Trial.Add(Trial.Shooter, TEXT("Guard"), Row, {0, 0});
			Trial.Add(Trial.Target, TEXT("Runner"), Runner, {150, 0}, 1, 180);
			if (!Trial.Start(*this)) { return false; }
			auto& Sim = Trial.Sim;
			FWSFTacticalStatus Status;
			for (int32 Tick = 0; Tick < 30; ++Tick)
			{
				if (!Trial.Sample(*this, Status)) { return false; }
			}
			if (!TestTrue(TEXT("双方已接触，目标开始后撤"), Status.AttacksExecuted > 0
				&& Sim.IssueMacroCommand(FWSFFactionId(1), bHold ? EWSFMacroCommandType::HoldAndBrace : EWSFMacroCommandType::AdvanceAndEngage, true)
				&& Sim.RequestSquadMarch(Trial.Target, FVector2f(1100, 0))))
			{
				return false;
			}
			bool bReengaged = false, bExposed = false;
			float Furthest = 0;
			for (int32 Tick = 0; Tick < 330; ++Tick)
			{
				if (!Trial.Sample(*this, Status)) { return false; }
				Furthest = FMath::Max(Furthest, Sim.GetUnits().Pos2D[0].X);
				if (Sim.GetUnits().Pos2D[1].X > 1000)
				{
					bExposed |= Status.TargetUnit == 1 && Sim.GetUnits().Health[0] < Row.MaxHealth;
					bReengaged |= Status.ExecutedAttack == EAttack::Melee;
				}
			}
			TestTrue(FString::Printf(TEXT("驻守 %d，受压 %d，最远 %.1f，目标 %.1f，再接战 %d"),
				int32(bHold), int32(bExposed), Furthest, Sim.GetUnits().Pos2D[1].X, int32(bReengaged)),
				bExposed && (bHold ? !bReengaged && Furthest < 100 : bReengaged));
		}
		return true;
	}

	/** 近身者始终位于投射盲区，即使个人首选目标是近身者，候补目标也只有远靶。
	 *  同一时刻分别观测近战事实、准备进度、实际出手与目标，避免只统计近距离射击而漏掉转射。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRemoteShotPressure, "WarSim.M2.Battle.Tactics.Matrix.RemoteShotPressure", Flags)

	bool FRemoteShotPressure::RunTest(const FString&)
	{
		enum class ECase { Open, Wall, Inner, Free };
		for (const auto Case : { ECase::Open, ECase::Wall, ECase::Inner, ECase::Free })
		{
			FTrial Trial;
			auto Shot = MakeShot();
			Shot.bNeedsFiringSpace = Case != ECase::Free;
			FWSFAttackMode Pole;
			Pole.Range = 130;
			Pole.MinimumRange = Case == ECase::Inner ? 100 : 0;
			Pole.Damage = 0;
			Trial.Add(Trial.Shooter, TEXT("Launcher"), MakeRow({Shot}, true), {0, 0});
			Trial.Add(Trial.Target, TEXT("Far"), MakeRow({}), {1300, 0});
			Trial.Add(Trial.Threat, TEXT("Side"), MakeRow({Pole}), {0, -160}, 1, 90);
			if (!Trial.Start(*this))
			{
				return false;
			}
			auto& Sim = Trial.Sim;
			if (Case == ECase::Wall)
			{
				// 墙只隔在侧面两人之间，不横穿正向弹道。
				Sim.GetObstacleFieldMutable().AddObstacle(Trial.Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
					Trial.Field, {0, -80}, {90, 10}, 0, -100, 300));
			}
			const bool bExposed = Case == ECase::Open || Case == ECase::Free;
			const auto Observe = [&](bool bPressed, bool bCanShoot)
			{
				FWSFTacticalStatus Status;
				int32 Fired = 0;
				for (int32 Tick = 0; Tick < 24; ++Tick)
				{
					if (!Trial.Sample(*this, Status))
					{
						return false;
					}
					if (Status.ExecutedAttack != EAttack::None)
					{
						++Fired;
						if (!TestTrue(TEXT("实际发射只能锁定正前方远靶"),
							Status.ExecutedAttack == EAttack::Ranged && Status.ExecutedTarget == 1))
						{
							return false;
						}
					}
					if (!bCanShoot && Status.PreparingFrames != 0)
					{
						AddError(TEXT("近身压制期间仍能向远靶推进准备"));
						return false;
					}
				}
				return TestTrue(FString::Printf(TEXT("侧方对照 %d，近战压力 %d，允许发射 %d，实际 %d 次"),
					int32(Case), int32(bPressed), int32(bCanShoot), Fired),
					Status.bUnderMeleePressure == bPressed && (Fired > 0) == bCanShoot);
			};
			if (!Observe(bExposed, Case != ECase::Open))
			{
				return false;
			}
			if (Case == ECase::Open)
			{
				// 只撤销近身者的攻击资格，不移除其身体。解除后必须恢复，重新授予后立即停止。
				const FGameplayTag Melee = WSFTags::Capability::Melee;
				if (!TestTrue(TEXT("撤销侧方近战能力"), Sim.ChangeCapability(Trial.Threat, 0, Melee, EChange::Disable))
					|| !Observe(false, true)
					|| !TestTrue(TEXT("恢复侧方近战能力"), Sim.ChangeCapability(Trial.Threat, 0, Melee, EChange::Enable))
					|| !Observe(true, false))
				{
					return false;
				}
			}
		}
		return true;
	}

	/** 初筛和出手使用不同的时点。准备期中已经有稳定覆盖，直到完成整段准备才允许离弦。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShotReadout, "WarSim.M2.Battle.Tactics.Matrix.ShotReadout", Flags)

	bool FShotReadout::RunTest(const FString&)
	{
		FTrial Trial;
		auto Shot = MakeShot();
		Shot.PrepareFrames = 9;
		Trial.Add(Trial.Shooter, TEXT("Battery"), MakeRow({Shot}, true), {-550, 0});
		Trial.Add(Trial.Target, TEXT("Marker"), MakeRow({}), {550, 0});
		if (!Trial.Start(*this)) { return false; }
		auto& Sim = Trial.Sim;
		Sim.ObserveCombat(0);
		int32 Overlap = 0;
		for (int32 Step = 1; Step <= 60; ++Step)
		{
			FWSFTacticalStatus Unit;
			FWSFTacticStatus Team;
			if (!Trial.Sample(*this, Unit) || !Sim.GetSquadTactic(Trial.Shooter, Team)) { return false; }
			const auto Check = Sim.GetCombatTrace().Check;
			if (Check == FWSFCombatTrace::ECheck::Preparing)
			{
				if (!TestTrue(TEXT("准备中实际攻击计数仍为零"), Unit.PreparingFrames > 0 && !Unit.AttacksExecuted))
				{
					return false;
				}
				Overlap += Team.Facts.Shooters == 1 && Team.Facts.Situation.Coverage == 1;
			}
			if (Check == FWSFCombatTrace::ECheck::Released)
			{
				AddInfo(FString::Printf(TEXT("战术读数 | 准备与初筛重叠 %d 首发 %d"), Overlap, Step));
				return TestTrue(TEXT("实际出手读数与攻击执行同步"), Overlap > 0 && Unit.AttacksExecuted == 1
					&& Unit.ExecutedAttack == EAttack::Ranged);
			}
		}
		AddError(TEXT("无遮挡且准备完成后没有实际出手"));
		return false;
	}

	/** 不改变压制方的授权或生命。先在侧翼近战压力下守位，再用两条真实军令撤离。
	 *  阵外有正面远靶。退路被堵时必须保持禁射，打开通路后按当前武器的驻定和准备规则恢复。
	 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPressureRelease, "WarSim.M2.Battle.Tactics.Matrix.PressureRelease", Flags)

	bool FPressureRelease::RunTest(const FString&)
	{
		for (int32 Variant = 0; Variant < 3; ++Variant)
		{
			FTrial Trial;
			auto Shot = MakeShot();
			Shot.bStationary = Variant == 1;
			Shot.bNeedsFiringSpace = true;
			Shot.Trajectory = Variant == 0 ? EWSFProjectileTrajectory::ParabolicArc : EWSFProjectileTrajectory::DirectFlat;
			auto Row = MakeRow({Shot}, true);
			Row.Capabilities.AddTag(WSFTags::Capability::MovingFire);
			FWSFAttackMode Strike;
			Strike.Range = 130;
			Strike.Damage = 0;
			Trial.Add(Trial.Shooter, TEXT("Observer"), Row, {0, 0}, 1, Variant == 0 ? 0 : 75);
			Trial.Add(Trial.Target, TEXT("Receiver"), MakeRow({}), {1000, 0});
			Trial.Add(Trial.Threat, TEXT("Pin"), MakeRow({Strike}), {0, -160}, 1, 90);
			if (!Trial.Start(*this)) { return false; }
			auto& Sim = Trial.Sim;
			if (Variant == 2 && !TestTrue(TEXT("撤销移动射击授权"), Sim.ChangeCapability(
				Trial.Shooter, 0, WSFTags::Capability::MovingFire, EChange::Disable))) { return false; }

			// 横贯场地的移动屏位于身后，不能替射手隔开身边的威胁。
			auto& Field = Sim.GetObstacleFieldMutable();
			const auto Barrier = Field.AddObstacle(Trial.Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
				Trial.Field, {-100, 0}, {10, 1250}, 0, 0, 300, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)));
			FWSFTacticalStatus Unit;
			if (!TestTrue(TEXT("封锁退路"), Barrier.IsValid())) { return false; }
			if (!Trial.Sample(*this, Unit) || !TestTrue(TEXT("军令前侧翼确实受压"), Unit.bUnderMeleePressure)) { return false; }
			// 目标合法时可先接令再等待通道，是否穿墙必须以实际位置判断。
			Sim.RequestSquadMarch(Trial.Shooter, {-450, 0});
			for (int32 Step = 0; Step < 30; ++Step)
			{
				if (!Trial.Sample(*this, Unit) || !TestTrue(TEXT("屏障有效时留在原侧"),
					Sim.GetUnits().Pos2D[0].X >= -51)) { return false; }
			}
			if (!TestTrue(TEXT("侧面仍受压时不能向远靶发射或预备"), !Unit.AttacksExecuted && !Unit.PreparingFrames
				&& FVector2f::Distance(Sim.GetUnits().Pos2D[0], Sim.GetUnits().Pos2D[2]) <= 210)) { return false; }
			if (!TestTrue(TEXT("解除封锁后接受撤离命令"), Field.RemoveObstacle(Trial.Field, Barrier)
				&& Sim.RequestSquadMarch(Trial.Shooter, {-450, 0}))) { return false; }
			int32 First = 0, Mobile = 0, Still = 0, Clear = 0;
			const auto& Units = Sim.GetUnits();
			for (int32 Step = 1; Step <= 140; ++Step)
			{
				if (Step == 12 && !TestTrue(TEXT("行进中可重新指定侧后方落点"),
					Sim.RequestSquadMarch(Trial.Shooter, {-650, 200}))) { return false; }
				if (!Trial.Sample(*this, Unit)) { return false; }
				// 行军暂停战术采样。以本例近战净距 130 加双方半径各 40 验证实际脱压。
				const bool bClear = FVector2f::Distance(Units.Pos2D[0], Units.Pos2D[2]) > 210;
				if (!Clear && bClear) { Clear = Step; }
				if (Unit.ExecutedAttack != EAttack::Ranged) { continue; }
				if (!First) { First = Step; }
				// 撤离后原近战威胁也可能成为合法射击目标，允许自主转火。
				const int32 Victim = Unit.ExecutedTarget;
				const float Range = Victim == 1 || Victim == 2
					? FVector2f::Distance(Units.Pos2D[0], Units.Pos2D[Victim]) : -1;
				if (!TestTrue(FString::Printf(TEXT("组 %d 步 %d 实射目标 %d 距 %.1f 脱压 %d 准备 %d"),
					Variant, Step, Victim, Range, int32(bClear), Unit.PreparingFrames), Range >= Shot.MinimumRange
					&& Range <= Shot.Range && bClear && Unit.PreparingFrames == 0)) { return false; }
				if (Units.Vel2D[0].SizeSquared() > 400) { ++Mobile; } else { ++Still; }
			}
			const FString Result = FString::Printf(TEXT("脱压 | 组 %d | 脱压 %d 恢复 %d 移动 %d 驻定 %d"),
				Variant, Clear, First, Mobile, Still);
			AddInfo(Result);
			TestTrue(Result, Clear > 0 && First >= Clear && Still > 0 && (Mobile > 0) == (Variant == 0)
				&& !Unit.bMarchOrdered && FVector2f::Distance(Units.Pos2D[0], {-650, 200}) < 60);
		}
		return true;
	}

	/** 投射下限为中心距 300，近战上限为净距 300，两个半径均为 40。两种方式在 300～380 内同时可用。
	 *  目标只靠真实行军往返。已有手段仍可用时保持，离开重叠带后切换；每次换装均保留原攻击间隔。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FModeOverlap, "WarSim.M2.Battle.Tactics.Matrix.ModeOverlap", Flags)

	bool FModeOverlap::RunTest(const FString&)
	{
		FTrial Trial;
		auto Shot = MakeShot();
		FWSFAttackMode Strike;
		Strike.Range = 300;
		Strike.ArcDegrees = 360;
		Shot.Interval = Strike.Interval = 0.8f;
		Shot.SwitchFrames = Strike.SwitchFrames = 4;
		Trial.Add(Trial.Shooter, TEXT("Mixed"), MakeRow({Shot, Strike}), {0, 0});
		Trial.Add(Trial.Target, TEXT("Runner"), MakeRow({}), {240, 0}, 1, 180);
		if (!Trial.Start(*this))
		{
			return false;
		}

		int32 Frame = 0, LastAttack = INDEX_NONE, LastSwitch = INDEX_NONE;
		int32 Mode = 0, Changes = 0, Strikes = 0, Shots = 0;
		bool bSwitchedDuringCooldown = false;
		FWSFTacticalStatus Status;
		const auto& Positions = Trial.Sim.GetUnits().Pos2D;
		const float Outer = Strike.Range + Trial.Sim.GetUnits().Radius[0] + Trial.Sim.GetUnits().Radius[1];
		// 交还军令后会按惯性减速，检查连续多个逻辑步的真实间距，不能把指定落点当作最终坐标。
		constexpr int32 Legs[] = {240, 340, 240, 340, 240, 480, 340, 480};
		for (int32 Leg = 0; Leg < UE_ARRAY_COUNT(Legs); ++Leg)
		{
			const int32 Goal = Legs[Leg];
			if (Frame > 0 && !TestTrue(TEXT("靶子接受行军令"), Trial.Sim.RequestSquadMarch(
				Trial.Target, Positions[0] + FVector2f(float(Goal), 0))))
			{
				return false;
			}
			int32 InBand = 0;
			for (int32 Tick = 0; Tick < 72; ++Tick)
			{
				++Frame;
				if (!Trial.Sample(*this, Status))
				{
					return false;
				}
				const float Distance = (Positions[0] - Positions[1]).Size();
				const bool bInBand = Goal < Shot.MinimumRange ? Distance < Shot.MinimumRange
					: Goal > Outer ? Distance > Outer && Distance < Shot.Range
					: Distance >= Shot.MinimumRange && Distance <= Outer;
				InBand = bInBand ? InBand + 1 : 0;
				if (Status.AttackMode != Mode)
				{
					Mode = Status.AttackMode;
					LastSwitch = Frame;
					++Changes;
					bSwitchedDuringCooldown |= LastAttack != INDEX_NONE && Status.AttackCooldown > 0;
				}
				if (Status.ExecutedAttack != EAttack::None)
				{
					if (!TestTrue(TEXT("出手须完成换装，前一次攻击的冷却不会因切换而消失"),
						Status.SwitchRemaining == 0 && Frame - LastSwitch >= Shot.SwitchFrames
						&& (LastAttack == INDEX_NONE || Frame - LastAttack >= 24)))
					{
						return false;
					}
					LastAttack = Frame;
					Strikes += Status.ExecutedAttack == EAttack::Melee;
					Shots += Status.ExecutedAttack == EAttack::Ranged;
				}
				// 第五段近战出手后立即远离，保证下一次换装确实发生在冷却期内。
				if (InBand >= 12 && !Trial.Sim.GetSquadMarch(Trial.Target)
					&& (Leg != 4 || Status.ExecutedAttack == EAttack::Melee))
				{
					break;
				}
			}
			if (!TestTrue(FString::Printf(TEXT("第 %d 段目标 %d，实距 %.1f，已在预定区间停留 %d 帧"),
				Leg + 1, Goal, (Positions[0] - Positions[1]).Size(), InBand),
				InBand >= 12 && !Trial.Sim.GetSquadMarch(Trial.Target)))
			{
				return false;
			}
		}
		TestTrue(TEXT("两种方式均有出手，且发生过冷却中换装"), Shots > 0 && Strikes > 0 && bSwitchedDuringCooldown);
		TestEqual(TEXT("首次切入短兵器，出圈后切回投射，重叠带内不反复换装"), Changes, 2);
		return true;
	}

	/** 三组共享完全相同的正向军令。即使规则允许原地射击，行军期间也必须同时检查
	 *  身体实际速度、移动射击授权和武器驻定条件。到位后用连续准备帧数复核准备未被偷跑。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMovingPreparation, "WarSim.M2.Battle.Tactics.Matrix.MovingPreparation", Flags)

	bool FMovingPreparation::RunTest(const FString&)
	{
		for (const int32 Scenario : {0, 1, 2})
		{
			FTrial Trial;
			auto Shot = MakeShot();
			Shot.bStationary = Scenario == 2;
			Shot.PrepareFrames = 5;
			auto Row = MakeRow({Shot});
			Row.Capabilities.AddTag(WSFTags::Capability::MovingFire);
			Trial.Add(Trial.Shooter, TEXT("Shooter"), Row, {-900, 0});
			Trial.Add(Trial.Target, TEXT("Still"), MakeRow({}), {900, 0});
			if (!Trial.Start(*this))
			{
				return false;
			}
			auto& Sim = Trial.Sim;
			if (Scenario == 1 && !TestTrue(TEXT("仅撤销移动射击授权"), Sim.ChangeCapability(
				Trial.Shooter, 0, WSFTags::Capability::MovingFire, EChange::Disable)))
			{
				return false;
			}
			if (!TestTrue(TEXT("接到向前行军命令"), Sim.RequestSquadMarch(Trial.Shooter, {0, 0})))
			{
				return false;
			}

			int32 MobileShots = 0, StillShots = 0, MovingFrames = 0, PreviousPreparation = 0;
			const auto& Units = Sim.GetUnits();
			const auto Start = Units.Pos2D[0];
			bool bReached = false;
			for (int32 Tick = 0; Tick < 135; ++Tick)
			{
				FWSFTacticalStatus Status;
				if (!Trial.Sample(*this, Status))
				{
					return false;
				}
				// 以实验中的实际速度判断是否驻定。途中必须抵达过落点，交令后的减速距离不计作未到达。
				bReached |= Units.Pos2D[0].SizeSquared() <= 1;
				const bool bMoving = Units.Vel2D[0].SizeSquared() > 400.0f;
				MovingFrames += bMoving;
				if (bMoving && Scenario != 0 && Status.PreparingFrames > 0)
				{
					AddError(TEXT("未获移动射击许可或武器要求驻定，仍在行军中推进准备"));
					return false;
				}
				if (Status.ExecutedAttack == EAttack::Ranged)
				{
					if (!TestEqual(TEXT("每次出手前完整准备"), PreviousPreparation, Shot.PrepareFrames))
					{
						return false;
					}
					MobileShots += bMoving;
					StillShots += !bMoving;
				}
				PreviousPreparation = Status.PreparingFrames;
			}
			const float Travel = (Units.Pos2D[0] - Start).Size();
			TestTrue(FString::Printf(TEXT("对照 %d，行进 %d 帧，位移 %.1f，移动射击 %d 次，驻定射击 %d 次"),
				Scenario, MovingFrames, Travel, MobileShots, StillShots), MovingFrames > 30 && StillShots > 0
				&& (MobileShots > 0) == (Scenario == 0) && bReached && Travel > 800
				&& !Sim.GetSquadMarch(Trial.Shooter) && Units.Vel2D[0].SizeSquared() <= 400.0f);
		}
		return true;
	}

	/** 同一条窄门、同一逻辑步发令，直径 80 和 180 的成员分别走在队列前后。
	 *  路线必须按本人体型判断。门宽从 140 增大后，大体型沿原令恢复，不能提前穿墙。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBodyClearance, "WarSim.M2.Battle.Tactics.Matrix.BodyClearance", Flags)

	bool FBodyClearance::RunTest(const FString&)
	{
		FTrial Trial;
		const FWSFSquadId Small(1), Large(2);
		auto Heavy = MakeRow({});
		Heavy.CollisionRadius = 90;
		Heavy.FormationSlotSpacing = 240;
		Trial.Add(Small, TEXT("Small"), MakeRow({}), {-600, 0});
		Trial.Add(Large, TEXT("Large"), Heavy, {-950, 0});
		Trial.Context.ParticipatingSquads[1].FactionId = Trial.Context.LeftSideFactionId;
		auto& Sim = Trial.Sim;
		const auto& Field = Trial.Field;
		if (!TestTrue(TEXT("两支同阵营军团布阵"), Sim.InitializeBattle(Trial.Context, Field, Trial.Table, {})))
		{
			return false;
		}
		const auto Wall = [&](float Y)
		{
			return Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
				Field, {0, Y}, {35, 590}, 0, -100, 300));
		};
		Wall(-660);
		const auto Gate = Wall(660);
		if (!TestTrue(TEXT("同时下达穿门军令"), Sim.RequestSquadMarch(Small, {950, 0})
			&& Sim.RequestSquadMarch(Large, {400, 0})))
		{
			return false;
		}
		const auto& Positions = Sim.GetUnits().Pos2D;
		for (int32 Tick = 0; Tick < 180; ++Tick)
		{
			Sim.StepFixedTick(Dt);
			if (Positions[1].X >= 0)
			{
				AddError(TEXT("大体型在拓宽前穿过窄门"));
				return false;
			}
		}
		const auto* Order = Sim.GetSquadMarch(Large);
		TestTrue(TEXT("小体型先到，大体型保留受阻军令"), Positions[0].X > 940 && Order
			&& Order->GetMembers().Num() == 1 && Order->GetMembers()[0].IsBlocked());
		Sim.GetObstacleFieldMutable().RemoveObstacle(Field, Gate);
		Wall(780);
		for (int32 Tick = 0; Tick < 180; ++Tick)
		{
			Sim.StepFixedTick(Dt);
		}
		TestTrue(TEXT("门宽增至 260 后大体型不用重新发令即可到达"), Positions[1].Equals(FVector2f(400, 0), 1.0f));
		return true;
	}

	/** 留出一组斜向出生的楔阵。两个实例只改表行名和显示名，逐步对照选择和执行，
	 *  同时要求有行军与实际发射，避免两个空场景碰巧一致。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FRenamedRows, "WarSim.M2.Battle.Tactics.Matrix.RenamedRows", Flags)

	bool FRenamedRows::RunTest(const FString&)
	{
		FTrial A, B;
		const auto Prepare = [&](FTrial& Trial, FName Attacker, FName Defender)
		{
			auto Shot = MakeShot();
			Shot.ArcDegrees = 100;
			auto Row = MakeRow({Shot}, true);
			Row.Capabilities.AddTag(WSFTags::Capability::MovingFire);
			Trial.Add(Trial.Shooter, Attacker, Row, {-900, -280}, 5, 37);
			Trial.Add(Trial.Target, Defender, MakeRow({}), {730, 180}, 3, -143);
			return Trial.Start(*this, EWSFSlotLayout::Wedge)
				&& TestTrue(TEXT("斜向行进"), Trial.Sim.RequestSquadMarch(Trial.Shooter, {-380, 90}));
		};
		if (!Prepare(A, TEXT("Ranged"), TEXT("Guard")) || !Prepare(B, TEXT("Amber"), TEXT("Slate")))
		{
			return false;
		}
		int32 Shots = 0, Steps = 0;
		for (int32 Frame = 1; Frame <= 140; ++Frame)
		{
			A.Sim.StepFixedTick(Dt);
			B.Sim.StepFixedTick(Dt);
			for (int32 Unit = 0; Unit < 5; ++Unit)
			{
				FWSFTacticalStatus Left, Right;
				if (!A.Sim.GetTacticalStatus(A.Shooter, Unit, Left) || !B.Sim.GetTacticalStatus(B.Shooter, Unit, Right)
					|| !Left.bAlive || !Right.bAlive || Left.Move != Right.Move || Left.Rule != Right.Rule
					|| Left.Attack != Right.Attack || Left.TargetUnit != Right.TargetUnit
					|| Left.ExecutedAttack != Right.ExecutedAttack || Left.ExecutedTarget != Right.ExecutedTarget
					|| Left.PreparingFrames != Right.PreparingFrames || Left.FacingDegrees != Right.FacingDegrees
					|| Left.Slot != Right.Slot || A.Sim.GetUnits().Pos2D[Unit] != B.Sim.GetUnits().Pos2D[Unit])
				{
					AddError(FString::Printf(TEXT("仅更换表行名称后，第 %d 帧成员 %d 状态不同"), Frame, Unit));
					return false;
				}
				Steps += Left.bMoving;
				Shots += Left.ExecutedAttack == EAttack::Ranged;
			}
		}
		TestTrue(TEXT("斜向楔阵实际行进并射击"), Steps > 0 && Shots > 0);
		return true;
	}

	/** 只改变观察者的几何位置和选敌授权。固定站位，消除行军、冷却和命中率对军团报告的影响。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSquadSight, "WarSim.M2.Battle.Tactics.Matrix.SquadSight", Flags)

	bool FSquadSight::RunTest(const FString&)
	{
		const auto Observe = [this](FTrial& Trial, FWSFTacticStatus& State, int32 Frames = 3)
		{
			for (int32 I = 0; I < Frames; ++I)
			{
				Trial.Sim.StepFixedTick(Dt);
			}
			return TestTrue(TEXT("读取本队最近一次敌情采样"), Trial.Sim.GetSquadTactic(Trial.Shooter, State));
		};
		{
			// 三人横队，左端独自看到更近的侧向诱饵。其余两人指向同一正面目标。
			FTrial Trial;
			auto Row = MakeRow({MakeShot()}, true);
			Row.FormationSlotSpacing = 600;
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->DetectionDistance = 900;
			Profile->EngagementDistance = 400;
			Trial.Add(Trial.Shooter, TEXT("Watch"), Row, {0, 0}, 3);
			Trial.Add(Trial.Target, TEXT("Front"), MakeRow({}), {500, 0});
			Trial.Add(Trial.Threat, TEXT("Lure"), MakeRow({}), {50, -850});
			FWSFTacticStatus State;
			if (!Trial.Start(*this) || !Observe(Trial, State)) { return false; }
			const auto& Sight = State.Facts.Situation;
			TestTrue(TEXT("少数成员看到的近敌不能牵走正面，多名目击者只计一个主敌"),
				Sight.EnemySquad == 1 && Sight.ObservedUnit == 3 && Sight.Observers == 2
				&& Sight.Front == 2 && Sight.Left == 1 && !Sight.Right && !Sight.Rear
				&& Sight.Distance == 500 && Sight.Distance > Sight.EngagementDistance
				&& Sight.EngagementDistance == 400 && Sight.DetectionDistance == 900);
			if (!Observe(Trial, State, 24)) { return false; }
			TestTrue(TEXT("接战圈外两名目击者不等于已派靶"), Sight.Observers == 2 && !State.Facts.Targets);
			AddInfo(FString::Printf(TEXT("战术读数 | 圈外 目击 %d 有目标 %d 初筛 %d"),
				Sight.Observers, State.Facts.Targets, State.Facts.Shooters));
			for (int32 I = 0; I < 3; ++I)
			{
				FWSFTacticalStatus Unit;
				TestTrue(TEXT("无离阵限制也必须遵守接战上限"), Trial.Sim.GetTacticalStatus(Trial.Shooter, I, Unit)
					&& !Unit.AttacksExecuted && !Unit.PreparingFrames && !State.Facts.Shooters);
			}
			FString Reason;
			if (!TestTrue(TEXT("减少一名本队成员"), Trial.Sim.ChangeSquadStrength(Trial.Shooter, -1, Reason))
				|| !Observe(Trial, State)) { return false; }
			TestTrue(TEXT("不复用阵亡者的目击报告"), State.Facts.Alive == 2
				&& Sight.Left + Sight.Right + Sight.Front + Sight.Rear == 2);
		}
		{
			// 对称两翼各有独立目标。先只让右侧报告，再恢复左侧，平票时应续用原敌而非退回低编号。
			FTrial Trial;
			auto Row = MakeRow({MakeShot()}, true);
			Row.FormationSlotSpacing = 900;
			Trial.Add(Trial.Shooter, TEXT("Pair"), Row, {0, 0}, 2);
			// 两翼目标均在正面扇区内，宏观朝向逐步转向其中一队也不会改变双方的正面权重。
			Trial.Add(Trial.Target, TEXT("Left"), MakeRow({}), {1500, -500});
			Trial.Add(Trial.Threat, TEXT("Right"), MakeRow({}), {1500, 500});
			FWSFTacticStatus State;
			const auto SetTargeting = [&](int32 Member, EChange Change)
			{
				return TestTrue(TEXT("切换本队成员的选敌授权"),
					Trial.Sim.ChangeCapability(Trial.Shooter, Member, WSFTags::Capability::Target, Change))
					&& Observe(Trial, State);
			};
			if (!Trial.Start(*this) || !SetTargeting(0, EChange::Disable)) { return false; }
			const auto& Sight = State.Facts.Situation;
			TestTrue(TEXT("失去左侧报告后立即改用右侧目标"), Sight.EnemySquad == 2 && Sight.Front == 1);
			if (!SetTargeting(0, EChange::Enable) || !Observe(Trial, State, 6)) { return false; }
			TestTrue(TEXT("两翼各一票时超过保持期仍不抢占主敌"),
				Sight.EnemySquad == 2 && Sight.Front == 2 && Sight.Observers == 1);
			if (!SetTargeting(1, EChange::Disable)) { return false; }
			TestTrue(TEXT("原主敌无人观察，切到另一侧"), Sight.EnemySquad == 1 && Sight.Front == 1);
			if (!SetTargeting(0, EChange::Disable)) { return false; }
			TestTrue(TEXT("没有观察者时清空主敌与坐标"), Sight.EnemySquad == INDEX_NONE
				&& Sight.ObservedUnit == INDEX_NONE && Sight.Distance < 0 && !Sight.Observers && Sight.Position.IsZero());
		}
		for (const int32 Distance : {900, 901})
		{
			FTrial Trial;
			auto Row = MakeRow({MakeShot()}, true);
			CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get())->DetectionDistance = 900;
			Trial.Add(Trial.Shooter, TEXT("Range"), Row, {0, 0});
			Trial.Add(Trial.Target, TEXT("Visible"), MakeRow({}), {float(Distance), 0});
			FWSFTacticStatus State;
			if (!Trial.Start(*this) || !Observe(Trial, State)) { return false; }
			const auto& Sight = State.Facts.Situation;
			TestTrue(TEXT("感知边界含等号，武器射程更远也不扩大本队目视"),
				Sight.Observers == int32(Distance == 900) && Sight.EnemySquad == (Distance == 900 ? 1 : INDEX_NONE));
			Trial.Sim.ApplySurfaceElementCircle({400, 0}, 120, EWSFBuiltinElementType::DenseSmoke, 80);
			if (!Observe(Trial, State)) { return false; }
			TestTrue(TEXT("烟幕切断观察后不再更新主敌位置"), Sight.ObservedUnit == INDEX_NONE
				&& !Sight.Observers && Sight.Distance < 0 && Sight.Position.IsZero());
		}
		return true;
	}

	/** 短射程内圈贯穿感知、交令、驻定准备和出手。保持空地、无风和单一攻击方式，排除换装影响。 */
	static FWSFTroopTableRow MakeNarrowBand(bool bStrategy = true)
	{
		auto Shot = MakeShot();
		Shot.MinimumRange = 1800;
		Shot.Range = 2000;
		Shot.Interval = 2.0f;
		Shot.bStationary = true;
		auto Row = MakeRow({Shot}, bStrategy);
		auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
		Profile->AvoidDistance = 300;
		Profile->SafeDistance = 700;
		Profile->Discipline.FreeRadius = 150;
		Profile->Discipline.ReleaseRadius = 70;
		Profile->Discipline.Limit = 300;
		return Row;
	}

	/** 冷却不能让队伍反复接近；只挡移动的障碍不能被当作视野屏。以同一主敌验证射程下限。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSquadBand, "WarSim.M2.Battle.Tactics.Matrix.SquadBand", Flags)

	bool FSquadBand::RunTest(const FString&)
	{
		// 单独验证“保持距离”的执行边界。关掉阵心接管和攻击，避免整队驻射、准备动作或
		// 冷却恰好把成员留在原地。保持同一把武器，只改起始距离、近端比值或规则的指定距离。
		const auto CheckSpacing = [&](float Distance, float NearRatio, float Specified, bool bStrategy, int32 Direction)
		{
			FTrial Trial;
			auto Row = MakeNarrowBand(bStrategy);
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->Discipline = {};
			Profile->NearRatio = NearRatio;
			auto& Rule = bStrategy ? Profile->Tactics[0]->Stages[0].Rules[0] : Profile->Rules[0];
			Rule.Move = EWSFBehaviorMove::KeepDistance;
			Rule.Distance = Specified;
			Rule.Attack = EAttack::None;
			Trial.Add(Trial.Shooter, TEXT("Mobile"), Row, {-1000, 0});
			Trial.Add(Trial.Target, TEXT("Marker"), MakeRow({}), {Distance - 1000, 0});
			if (!Trial.Start(*this)) { return false; }
			FWSFTacticalStatus Unit;
			for (int32 I = 0; I < 6; ++I)
			{
				if (!Trial.Sample(*this, Unit)) { return false; }
			}
			const float Delta = Trial.Sim.GetUnits().Pos2D[0].X + 1000;
			const FString Result = FString::Printf(TEXT("维距实测 | 起距 %.0f | 近端 %.2f | 指定 %.0f | 策略 %d | 前移 %.2f"),
				Distance, NearRatio, Specified, int32(bStrategy), Delta);
			AddInfo(Result);
			return TestTrue(Result, Unit.TargetUnit == 1 && !Unit.AttacksExecuted
				&& (Direction == 0 ? FMath::Abs(Delta) < 0.1f : Delta * Direction > 0.1f));
		};
		// 18～20 米的有效区间内，默认维距带为 19.2～19.7 米。收紧近端后同一位置需要后撤。
		if (!CheckSpacing(1900, 0.6f, 0, true, -1) || !CheckSpacing(1940, 0.6f, 0, true, 0)
			|| !CheckSpacing(1990, 0.6f, 0, true, 1) || !CheckSpacing(1940, 0.75f, 0, true, -1)
			|| !CheckSpacing(1900, 0.6f, 1950, true, 0) || !CheckSpacing(1900, 0.6f, 0, false, 0))
		{
			return false;
		}
		// 重用同一资产重新套用模板时，新配置的追击距离不能泄漏到下一种行为。
		auto* ResetProfile = NewObject<UWSFBehaviorProfile>();
		ResetProfile->PursuitDistance = 180;
		ResetProfile->SetupRanged();
		TestEqual(TEXT("模板还原默认跟进上限"), ResetProfile->PursuitDistance, 0.0f);
		for (const int32 Distance : {1950, 1800, 1799})
		{
			FTrial Trial;
			Trial.Add(Trial.Shooter, TEXT("Observer"), MakeNarrowBand(), {-1000, 0});
			Trial.Add(Trial.Target, TEXT("Marker"), MakeRow({}), {float(Distance - 1000), 0});
			if (!Trial.Start(*this)) { return false; }
			auto& Sim = Trial.Sim;
			// 在内圈边界固定观察位置，杜绝主动退避改变测量距离。
			if (Distance != 1950 && !TestTrue(TEXT("驻守原位检查最小射程"),
				Sim.IssueMacroCommand(Trial.Context.LeftSideFactionId, EWSFMacroCommandType::HoldAndBrace, true)))
			{
				return false;
			}
			const auto Screen = [&](EWSFObstacleCollisionLayer Layer)
			{
				return Sim.GetObstacleFieldMutable().AddObstacle(Trial.Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
					Trial.Field, {0, 0}, {10, 300}, 0, 0, 500, WSFToObstacleMask(Layer))).IsValid();
			};
			if (!TestTrue(TEXT("设置仅挡移动的障碍"), Screen(EWSFObstacleCollisionLayer::Movement))) { return false; }
			FWSFTacticStatus State;
			FWSFTacticalStatus Unit;
			const auto Advance = [&](int32 Count)
			{
				for (int32 I = 0; I < Count; ++I) { Sim.StepFixedTick(Dt); }
				return TestTrue(TEXT("同步查询军团与个人快照"),
					Sim.GetSquadTactic(Trial.Shooter, State) && Sim.GetTacticalStatus(Trial.Shooter, 0, Unit));
			};
			// 初始冷却至多 21 帧，另留足连续准备与军团重新采样时间，仍早于第二发。
			if (!Advance(36)) { return false; }
			const auto& Sight = State.Facts.Situation;
			TestTrue(FString::Printf(TEXT("中心距 %d cm，覆盖 %d/%d，出手 %d"), Distance, Sight.Coverage,
				Sight.Available, Unit.AttacksExecuted), Sight.Available == 1 && Sight.Coverage == int32(Distance >= 1800)
				&& Unit.AttacksExecuted == int32(Distance >= 1800) && Sight.ObservedUnit == 1);
			if (Distance != 1950) { continue; }
			TestTrue(TEXT("只在有效射程跨度内插值，冷却期仍然覆盖且保持射击阵位"),
				FMath::Abs(Sight.NearDistance - 1920) < 0.1f && FMath::Abs(Sight.FarDistance - 1970) < 0.1f
				&& Unit.AttackCooldown > 0 && State.Facts.Shooters == 0 && Sight.Coverage == 1
				&& Sight.Action == EWSFSquadAction::Engage && Sim.GetUnits().Pos2D[0].Equals(FVector2f(-1000, 0), 1.0f));
			if (!TestTrue(TEXT("同一位置再加视野屏"), Screen(EWSFObstacleCollisionLayer::Vision)) || !Advance(6)) { return false; }
			TestTrue(TEXT("视野屏使同一方向失去有效覆盖"), !Sim.HasUnitSight(0, 1) && Sight.Coverage == 0
				&& Sight.ObservedUnit == INDEX_NONE && Unit.AttacksExecuted == 1);
		}
		return true;
	}

	/** 目标在行军线上，终点位于其后方。近似停靠只在战中主动接战时才可交令。
	 *  对照组在穿过射程内圈后即结束观察，无需用碰撞把靶子挤开。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSquadBandMarch, "WarSim.M2.Battle.Tactics.Matrix.SquadBandMarch", Flags)

	bool FSquadBandMarch::RunTest(const FString&)
	{
		enum class EOrder { Approach, Exact, Facing, Legacy, Deployment };
		for (const auto Order : {EOrder::Approach, EOrder::Exact, EOrder::Facing, EOrder::Legacy, EOrder::Deployment})
		{
			FTrial Trial;
			Trial.Add(Trial.Shooter, TEXT("Line"), MakeNarrowBand(Order != EOrder::Legacy), {-1100, 0});
			Trial.Add(Trial.Target, TEXT("Marker"), MakeRow({}), {1100, 0});
			auto& Sim = Trial.Sim;
			if (Order == EOrder::Deployment)
			{
				// 复用试验场数据，特意跳过开战调用。布阵时不允许战中停步条件接管。
				if (!TestTrue(TEXT("布阵装配"), Sim.InitializeBattle(Trial.Context, Trial.Field, Trial.Table, {}))) { return false; }
				auto* Group = NewObject<UWSFGroupDefinition>();
				Group->Squads.Add({Trial.Shooter.Value, FVector2D::ZeroVector, NewObject<UWSFFormationProfile>()});
				FString Reason;
				if (!Sim.ConfigureGroup(*Group, Reason)) { AddError(Reason); return false; }
			}
			else if (!Trial.Start(*this)) { return false; }

			TOptional<float> Facing;
			if (Order == EOrder::Facing) { Facing = 0.0f; }
			if (!TestTrue(TEXT("从射程外向敌军后方行进"), Sim.RequestSquadMarch(Trial.Shooter,
				{1500, 0}, nullptr, Order != EOrder::Exact, Facing))) { return false; }
			const bool bMayStop = Order == EOrder::Approach;
			const auto& Units = Sim.GetUnits();
			float Closest = 2200, Release = -1;
			bool bShot = false, bPassed = false;
			for (int32 I = 0; I < 150; ++I)
			{
				FWSFTacticalStatus Status;
				if (!Trial.Sample(*this, Status)) { return false; }
				const float Distance = (Units.Pos2D[0] - Units.Pos2D[1]).Size();
				Closest = FMath::Min(Closest, Distance);
				if (!Sim.GetSquadMarch(Trial.Shooter) && Release < 0) { Release = Distance; }
				bShot |= Status.ExecutedAttack == EAttack::Ranged && Status.ExecutedTarget == 1;
				if (!bMayStop && Distance < 1650)
				{
					bPassed = true;
					break;
				}
			}
			const FString Result = FString::Printf(TEXT("窄射程行军 | 组 %d | 交令 %.1f | 最近 %.1f | 实射 %d"),
				int32(Order), Release, Closest, int32(bShot));
			AddInfo(Result);
			TestTrue(Result, bMayStop ? Release >= 1800 && Release <= 2000 && Closest >= 1800 && bShot
				: bPassed && Release < 0 && !bShot);
		}
		return true;
	}

	/** 三名成员都只会原地等待并准备射击。除军令和移动授权外完全相同，只有推进组应能自行接近。
	 *  射程 18～20 米，起步时全员看得到但打不到。用实测位置、速度与实际发射验证队伍状态确实落实。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSquadOrders, "WarSim.M2.Battle.Tactics.Matrix.SquadOrders", Flags)

	bool FSquadOrders::RunTest(const FString&)
	{
		enum class EOrder { Advance, Hold, Locked };
		for (const auto Order : {EOrder::Advance, EOrder::Hold, EOrder::Locked})
		{
			FTrial Trial;
			Trial.Add(Trial.Shooter, TEXT("Line"), MakeNarrowBand(), {-1150, 0}, 3);
			Trial.Add(Trial.Target, TEXT("Marker"), MakeRow({}), {1100, 0});
			auto& Sim = Trial.Sim;
			const auto Command = Order == EOrder::Hold ? EWSFMacroCommandType::HoldAndBrace
				: EWSFMacroCommandType::AdvanceAndEngage;
			if (!Trial.Start(*this) || !TestTrue(TEXT("下达军团行动命令"),
				Sim.IssueMacroCommand(Trial.Context.LeftSideFactionId, Command, true))) { return false; }
			if (Order == EOrder::Locked && !TestTrue(TEXT("保留推进令但禁止整队主动移动"),
				Sim.ChangeCapability(Trial.Shooter, INDEX_NONE, WSFTags::Capability::Move, EChange::Disable))) { return false; }

			const auto& Units = Sim.GetUnits();
			const auto Start = Units.Pos2D;
			FWSFTacticStatus State;
			bool bClosing = false, bLine = false;
			float Peak = 0;
			int32 Fired = 0;
			for (int32 Tick = 0; Tick < 150; ++Tick)
			{
				Sim.StepFixedTick(Dt);
				if (!Sim.GetSquadTactic(Trial.Shooter, State)) { AddError(TEXT("军团状态不可读")); return false; }
				const auto& Sight = State.Facts.Situation;
				bClosing |= Sight.Action == EWSFSquadAction::Close && Sight.EnemySquad == 1;
				bLine |= Sight.Action == EWSFSquadAction::Engage && Sight.Coverage >= 2;
				for (int32 I = 0; I < 3; ++I)
				{
					FWSFTacticalStatus Unit;
					if (!Sim.GetTacticalStatus(Trial.Shooter, I, Unit)) { AddError(TEXT("成员状态不可读")); return false; }
					Peak = FMath::Max(Peak, FVector2f::Distance(Units.Pos2D[I], Start[I]));
					if (Unit.ExecutedAttack == EAttack::Ranged)
					{
						const float Distance = FVector2f::Distance(Units.Pos2D[I], Units.Pos2D[3]);
						if (!TestTrue(TEXT("驻定后向射程内的正面目标实射"), Unit.ExecutedTarget == 3
							&& Units.Vel2D[I].SizeSquared() <= 400 && Distance >= 1800 && Distance <= 2000))
						{
							return false;
						}
						Fired |= 1 << I;
					}
				}
			}
			const FString Result = FString::Printf(TEXT("整队接近 | 组 %d | 接近 %d | 形成射击线 %d | 最大位移 %.1f | 实射掩码 %d"),
				int32(Order), int32(bClosing), int32(bLine), Peak, Fired);
			AddInfo(Result);
			TestTrue(Result, Order == EOrder::Advance ? bClosing && bLine && Peak >= 250 && Fired == 7
				: Peak <= 1 && !Fired && !bLine);
		}
		return true;
	}

	/** 正前方两票，左翼一票。左端个人会主动追向更近的无害侧靶，但整队应向正面靠拢。
	 *  全员武器可用，阶段只授权接近。行进时可自然转身，但不能强制对敌朝向或擅自开火。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSquadFocus, "WarSim.M2.Battle.Tactics.Matrix.SquadFocus", Flags)

	bool FSquadFocus::RunTest(const FString&)
	{
		FTrial Trial;
		auto Row = MakeNarrowBand();
		Row.FormationSlotSpacing = 290;
		Row.AttackModes[0].MinimumRange = 100;
		Row.AttackModes[0].Range = 600;
		auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
		// 左翼独立报告侧方诱饵，但能看到正面。按分配后的主敌计入覆盖，不能只计两名原始报告者。
		Profile->FormedFireRatio = 1;
		auto& Rule = Profile->Tactics[0]->Stages[0].Rules[0];
		Rule.Move = EWSFBehaviorMove::Approach;
		Rule.Attack = EAttack::None;
		Rule.bFaceTarget = false;
		Trial.Add(Trial.Shooter, TEXT("Line"), Row, {0, 0}, 3);
		Trial.Add(Trial.Target, TEXT("Front"), MakeRow({}), {865, 0});
		Trial.Add(Trial.Threat, TEXT("Lure"), MakeRow({}), {0, -1030});
		auto& Sim = Trial.Sim;
		if (!Trial.Start(*this) || !TestTrue(TEXT("全队向前接战"), Sim.IssueMacroCommand(
			Trial.Context.LeftSideFactionId, EWSFMacroCommandType::AdvanceAndEngage, true))) { return false; }

		const auto& Units = Sim.GetUnits();
		const float Left = Units.Pos2D[0].Y;
		float Drift = 0;
		bool bTwoDirections = false, bLine = false, bOpportunity = false;
		FWSFTacticStatus State;
		for (int32 Tick = 0; Tick < 120; ++Tick)
		{
			Sim.StepFixedTick(Dt);
			if (!Sim.GetSquadTactic(Trial.Shooter, State)) { AddError(TEXT("军团状态不可读")); return false; }
			const auto& Sight = State.Facts.Situation;
			bTwoDirections |= Sight.EnemySquad == 1 && Sight.Observers == 2 && Sight.Left == 1;
			bLine |= Sight.EnemySquad == 1 && Sight.Action == EWSFSquadAction::Engage && Sight.Coverage == 3;
			bOpportunity |= State.Facts.Shooters > 0;
			for (int32 I = 0; I < 3; ++I)
			{
				FWSFTacticalStatus Unit;
				if (!Sim.GetTacticalStatus(Trial.Shooter, I, Unit) || Unit.bFaceTarget || Unit.Attack != EAttack::None
					|| Unit.AttacksExecuted || Unit.PreparingFrames)
				{
					AddError(FString::Printf(TEXT("第 %d 步成员 %d 未遵守阶段的朝向或攻击限制"), Tick, I));
					return false;
				}
				Drift = FMath::Max(Drift, Left - Units.Pos2D[I].Y);
			}
		}
		TestTrue(TEXT("通过射击初筛也不能越过只接近的阶段许可"), bOpportunity);
		AddInfo(FString::Printf(TEXT("战术读数 | 只接近 初筛 %d 实射 0"), State.Facts.Shooters));
		const FString Result = FString::Printf(TEXT("正面接战 | 两向报告 %d | 形成射击线 %d | 阵心前进 %.1f | 左翼外移 %.1f"),
			int32(bTwoDirections), int32(bLine), Sim.GetSquads()[0].AnchorPos2D.X, Drift);
		AddInfo(Result);
		return TestTrue(Result, bTwoDirections && bLine && Sim.GetSquads()[0].AnchorPos2D.X > 250 && Drift <= 80);
	}


	/** 两翼各有一个正前方目标，物理部署和军令相同。先只改变两靶是否同队，
	 *  再交换两名成员的远射授权，检查分母、主敌连续性和射程内重新下令的优先级。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchFireTarget, "WarSim.M2.Battle.Tactics.Matrix.MarchFireTarget", Flags)

	bool FMarchFireTarget::RunTest(const FString&)
	{
		enum class ECase { United, Divided, Switch };
		for (const auto Case : {ECase::United, ECase::Divided, ECase::Switch})
		{
			FTrial Trial;
			auto Row = MakeNarrowBand();
			Row.FormationSlotSpacing = 210;
			Row.AttackModes[0].MinimumRange = 300;
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->FormedFireRatio = 1.0f;
			Profile->DetectionDistance = 2000;
			const auto& Mode = Row.AttackModes[0];
			const float Far = FMath::Lerp(Mode.MinimumRange, Mode.Range, Profile->FarRatio);
			Trial.Add(Trial.Shooter, TEXT("Line"), Row, {-1100, 0}, 2);
			auto Marker = MakeRow({});
			// 左右靶分开十米，即使交战前全队曾盯住一人，行军时两名成员也能超过续瞄容差，各自观察同侧目标。
			Marker.FormationSlotSpacing = 1000;
			if (Case == ECase::United)
			{
				Trial.Add(Trial.Target, TEXT("Pair"), Marker, {1100, 0}, 2);
			}
			else
			{
				Trial.Add(Trial.Target, TEXT("Left"), Marker, {1100, -500});
				Trial.Add(Trial.Threat, TEXT("Right"), Marker, {1100, 500});
			}
			if (!Trial.Start(*this)) { return false; }
			auto& Sim = Trial.Sim;
			const auto EnableShot = [&](int32 Index, EChange Change)
			{
				return TestTrue(TEXT("只调整一名成员的远射授权"),
					Sim.ChangeCapability(Trial.Shooter, Index, WSFTags::Capability::Ranged, Change));
			};
			if (Case == ECase::Switch && !EnableShot(1, EChange::Disable)) { return false; }
			const auto March = [&]()
			{
				return TestTrue(TEXT("允许自动交战的正向行军"), Sim.RequestSquadMarch(Trial.Shooter, {1500, 0}, nullptr, true));
			};
			if (!March()) { return false; }
			const auto& Pos = Sim.GetUnits().Pos2D;
			int32 Inside = 0;
			bool bDistinct = false;
			for (int32 Tick = 0; Tick < 120 && Inside < 16 && Sim.GetSquadMarch(Trial.Shooter); ++Tick)
			{
				Sim.StepFixedTick(Dt);
				if (FVector2f::DistSquared(Pos[0], Pos[2]) > FMath::Square(Far)
					|| FVector2f::DistSquared(Pos[1], Pos[3]) > FMath::Square(Far))
				{
					continue;
				}
				++Inside;
				if (Inside == 3)
				{
					FWSFTacticalStatus Left, Right;
					bDistinct = Sim.GetTacticalStatus(Trial.Shooter, 0, Left) && Sim.GetTacticalStatus(Trial.Shooter, 1, Right)
						&& Left.TargetUnit == 2 && Right.TargetUnit == 3;
					// 前三步仅左翼有权射击。新主敌必须重新连续确认六步，不能借用前一队的三步。
					if (Case == ECase::Switch && (!EnableShot(0, EChange::Disable) || !EnableShot(1, EChange::Enable)))
					{
						return false;
					}
				}
			}
			const bool bReleased = !Sim.GetSquadMarch(Trial.Shooter);
			const FString Result = FString::Printf(TEXT("同敌交令 | 组 %d | 左右独立目标 %d | 射击区内步数 %d | 已交令 %d"),
				int32(Case), int32(bDistinct), Inside, int32(bReleased));
			AddInfo(Result);
			// 第六步确认，下一步移除军令。换敌组要多走前三步，分兵组的两张票始终不能相加。
			TestTrue(Result, bDistinct && (Case == ECase::Divided ? !bReleased && Inside == 16
				: bReleased && Inside == (Case == ECase::Switch ? 10 : 7)));
			if (Case != ECase::Divided && bReleased)
			{
				if (!March()) { return false; }
				const float Before = Pos[0].X;
				for (int32 I = 0; I < 20; ++I) { Sim.StepFixedTick(Dt); }
				TestTrue(TEXT("射程内重新点地保持新军令并向前穿过原射击线"),
					Sim.GetSquadMarch(Trial.Shooter) && Pos[0].X > Before + 100);
			}
		}
		return true;
	}

	/** 一支前排和一支远射保持相同部署，只改变是否共用编组。正面诱饵始终更近，
	 *  前排左翼的威胁只有经过掩护分派才能改变射手的实际目标，不能替换射手军团的主敌。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupCover, "WarSim.M2.Battle.Tactics.Matrix.GroupCover", Flags)

	bool FGroupCover::RunTest(const FString&)
	{
		for (const bool bJoined : { false, true })
		{
			FTrial Trial;
			const FWSFSquadId Front(4);
			auto Shot = MakeRow({MakeShot()}, true);
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Shot.BehaviorProfile.Get());
			Profile->Discipline.FreeRadius = 150;
			Profile->Discipline.ReleaseRadius = 70;
			Profile->Discipline.Limit = 300;
			auto Line = MakeRow({FWSFAttackMode{}}, true);
			Line.FormationSlotSpacing = 300;
			Trial.Add(Trial.Shooter, TEXT("Rear"), Shot, {0, 0});
			Trial.Add(Trial.Target, TEXT("Decoy"), MakeRow({}), {500, 0});
			Trial.Add(Trial.Threat, TEXT("Raider"), MakeRow({FWSFAttackMode{}}), {1000, -450}, 1, 90);
			Trial.Add(Front, TEXT("Line"), Line, {1000, 0}, 3);
			Trial.Context.ParticipatingSquads.Last().FactionId = Trial.Context.LeftSideFactionId;
			auto& Sim = Trial.Sim;
			if (!TestTrue(TEXT("装配前排、射手和两支敌军"),
				Sim.InitializeBattle(Trial.Context, Trial.Field, Trial.Table, {}))) { return false; }
			Sim.SetOpponentAIDirector(nullptr);
			for (const auto Id : {Front, Trial.Shooter, Trial.Target, Trial.Threat})
			{
				if (bJoined && Id == Trial.Shooter) { continue; }
				auto* Group = NewObject<UWSFGroupDefinition>();
				auto* Layout = NewObject<UWSFFormationProfile>();
				Layout->Layout = EWSFSlotLayout::Line;
				Group->Squads.Add({Id.Value, FVector2D::ZeroVector, Layout});
				if (Id == Front)
				{
					// 领袖在前排中央，收紧警戒圈，排除保护领袖的独立选敌途径。
					Group->LeaderSquadNumber = Front.Value;
					Group->LeaderMember = 1;
					Group->GuardRadius = 100;
					Layout->Spacing = 300;
					if (bJoined)
					{
						Group->Squads.Add({Trial.Shooter.Value, FVector2D(-1000, 0), Layout});
					}
				}
				FString Error;
				if (!Sim.ConfigureGroup(*Group, Error)) { AddError(Error); return false; }
			}
			if (!TestTrue(TEXT("两侧驻守，排除追逐和路程变化"),
				Sim.StartCombat() && Sim.IssueMacroCommand(Trial.Context.LeftSideFactionId, EWSFMacroCommandType::HoldAndBrace, true)
				&& Sim.IssueMacroCommand(Trial.Context.RightSideFactionId, EWSFMacroCommandType::HoldAndBrace, true))) { return false; }

			const int32 Decoy = Sim.GetSquads()[1].MemberUnitIndices[0];
			const int32 Raider = Sim.GetSquads()[2].MemberUnitIndices[0];
			const auto Observe = [&](bool bPressure, bool bLed)
			{
				const bool bCover = bJoined && bPressure;
				const int32 Expected = bCover ? Raider : Decoy;
				const int64 Before = Sim.TestProbe.CoverAssignments;
				int32 Fired = 0;
				for (int32 Tick = 0; Tick < 42; ++Tick)
				{
					FWSFTacticalStatus Rear, Left;
					FWSFTacticStatus Fire, LineState;
					if (!Trial.Sample(*this, Rear) || !Sim.GetTacticalStatus(Front, 0, Left)
						|| !Sim.GetSquadTactic(Trial.Shooter, Fire) || !Sim.GetSquadTactic(Front, LineState))
					{
						AddError(TEXT("混编前后排快照不可读"));
						return false;
					}
					// 一个采样周期发现压力，下一个周期消费。掩护只改变单兵的任务。
					if (Tick < 6) { continue; }
					const auto& Sight = Fire.Facts.Situation;
					if (Fire.Facts.bLeaderActive != bLed || Sight.ObservedUnit != Decoy || Sight.EnemySquad != Sim.GetUnits().SquadIndex[Decoy]
						|| Sight.Coverage != 1 || Rear.bUnderMeleePressure || Left.bUnderMeleePressure != bPressure
						|| (bPressure && (LineState.Facts.LeftContacts != 1 || LineState.Facts.Situation.ObservedUnit != Raider))
						|| Rear.TargetUnit != Expected || (Rear.ExecutedAttack == EAttack::Ranged && Rear.ExecutedTarget != Expected))
					{
						AddError(FString::Printf(TEXT("同组 %d 受压 %d 步 %d，前排左接触 %d 主敌 %d，后排主敌 %d 选敌 %d 出手 %d"),
							int32(bJoined), int32(bPressure), Tick, LineState.Facts.LeftContacts, LineState.Facts.Situation.ObservedUnit,
							Sight.ObservedUnit, Rear.TargetUnit, Rear.ExecutedTarget));
						return false;
					}
					Fired += Rear.ExecutedAttack == EAttack::Ranged;
				}
				const int64 Assignments = Sim.TestProbe.CoverAssignments - Before;
				const FString Result = FString::Printf(TEXT("混编掩护 | 同组 %d | 射手有领袖 %d | 左翼受压 %d | 掩护指派 %lld | 实射 %d | 目标 %d"),
					int32(bJoined), int32(bLed), int32(bPressure), Assignments, Fired, Expected);
				AddInfo(Result);
				return TestTrue(Result, Fired > 0 && (Assignments > 0) == bCover);
			};
			// 只撤销来袭者的近战能力，保留敌人、距离和视线。射手必须解除掩护并恢复对正面的火力。
			if (!Observe(true, bJoined)
				|| !TestTrue(TEXT("解除左翼威胁"), Sim.ChangeCapability(Trial.Threat, 0, WSFTags::Capability::Melee, EChange::Disable))
				|| !Observe(false, bJoined)) { return false; }
			if (bJoined && (!TestTrue(TEXT("领袖卸任"), Sim.SetGroupLeader(Front, INDEX_NONE))
				|| !Observe(false, false))) { return false; }
		}
		return true;
	}

	/** 目标主动跑出理想射程。先确认驻射，再比较有界跟进、越界重整及切回手动行军。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChaseBudget, "WarSim.M2.Battle.Tactics.Matrix.ChaseBudget", Flags)

	bool FChaseBudget::RunTest(const FString&)
	{
		for (const bool bLed : { false, true })
		for (const bool bAdvance : { true, false })
		{
			FTrial Trial;
			auto Row = MakeNarrowBand();
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->PursuitDistance = 180;
			Profile->DetectionDistance = 2600;
			Profile->EngagementDistance = 2400;
			Trial.Add(Trial.Shooter, TEXT("Line"), Row, {-950, 0});
			Trial.Add(Trial.Target, TEXT("Scout"), MakeRow({}), {950, 0});
			auto& Sim = Trial.Sim;
			const auto Command = bAdvance ? EWSFMacroCommandType::AdvanceAndEngage : EWSFMacroCommandType::HoldAndBrace;
			if (!Trial.Start(*this) || (bLed && !Sim.SetGroupLeader(Trial.Shooter, 0))
				|| !Sim.IssueMacroCommand(Trial.Context.LeftSideFactionId, Command, true))
			{
				AddError(TEXT("装配追击试验失败"));
				return false;
			}
			FWSFTacticalStatus Unit;
			FWSFTacticStatus Team;
			for (int32 I = 0; I < 15; ++I)
			{
				if (!Trial.Sample(*this, Unit)) { return false; }
			}
			if (!TestTrue(TEXT("在原地形成射击线"), Sim.GetSquadTactic(Trial.Shooter, Team)
				&& Team.Facts.Situation.Action == EWSFSquadAction::Engage)) { return false; }
			const double Origin = Unit.CombatAnchor.X;
			if (!TestTrue(TEXT("靶子向远处撤离"), Sim.RequestSquadMarch(Trial.Target, {2050, 0}))) { return false; }
			bool bPursued = false, bRegrouped = false, bLost = false;
			double Peak = 0;
			for (int32 I = 0; I < 155; ++I)
			{
				if (!Trial.Sample(*this, Unit) || !Sim.GetSquadTactic(Trial.Shooter, Team)) { return false; }
				const auto& Sight = Team.Facts.Situation;
				bPursued |= Sight.Action == EWSFSquadAction::Pursue;
				bRegrouped |= Sight.Action == EWSFSquadAction::Regroup;
				bLost |= Sight.ObservedUnit == INDEX_NONE;
				Peak = FMath::Max(Peak, Unit.CombatAnchor.X - Origin);
			}
			const FString Detail = FString::Printf(TEXT("跟进预算 | 领袖 %d | 推进 %d | 追击 %d | 重整 %d | 丢失视野 %d | 阵心 %.1f"),
				int32(bLed), int32(bAdvance), int32(bPursued), int32(bRegrouped), int32(bLost), Peak);
			AddInfo(Detail);
			TestTrue(Detail, bRegrouped && bLost && (bAdvance ? bPursued && Peak > 60 && Peak <= 180.1 : !bPursued && Peak < 1));
			TestTrue(TEXT("失去目标后阵心不暗追，原队员回到纪律圈内"),
				FMath::Abs(Sim.GetUnits().Pos2D[0].X - Unit.CombatAnchor.X) <= Profile->Discipline.FreeRadius);
			if (!TestTrue(TEXT("手动调动可打断重整"), Sim.RequestSquadMarch(Trial.Shooter, {-1650, 0}))) { return false; }
			for (int32 I = 0; I < 40; ++I)
			{
				if (!Trial.Sample(*this, Unit)) { return false; }
			}
			TestTrue(TEXT("奉令离开原阵心"), Sim.GetUnits().Pos2D[0].X < Origin - 160);
		}
		return true;
	}


	/** 以原地待命为唯一规则。距敌三十米时先驻守再推进，跨越未发现、观察、接近、交战四段。
	 *  领袖和随员均要走出原纪律圈。对照组关闭移动纪律，仍应守住原地。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMacroMarch, "WarSim.M2.Battle.Tactics.MacroMarch", Flags)

	bool FMacroMarch::RunTest(const FString&)
	{
		for (const int32 Seed : {109, 239})
		for (const bool bLed : {false, true})
		for (const bool bMobile : {false, true})
		{
			FTrial Trial;
			Trial.Context.RandomSeed = Seed;
			FWSFAttackMode Strike;
			Strike.Range = 100;
			Strike.ArcDegrees = 360;
			auto Row = MakeRow({Strike}, true);
			Row.FormationSlotSpacing = 210;
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->DetectionDistance = 950;
			Profile->EngagementDistance = 650;
			// 通用武器测试的守点规则还要求面向目标。此处须在没有目标时也命中守位规则，
			// 否则规则会被跳过，空意图回退到默认移动，无法证明军令覆盖了待命。
			Profile->Tactics[0]->Stages[0].Rules[0].bFaceTarget = false;
			if (bMobile)
			{
				Profile->Discipline.FreeRadius = 150;
				Profile->Discipline.ReleaseRadius = 70;
				Profile->Discipline.Limit = 300;
			}
			Trial.Add(Trial.Shooter, TEXT("Line"), Row, {-1500, 0}, 3);
			Trial.Add(Trial.Target, TEXT("Post"), MakeRow({}), {1500, 0});
			auto& Sim = Trial.Sim;
			const auto Side = Trial.Context.LeftSideFactionId;
			if (!Trial.Start(*this)) { return false; }
			const auto& Units = Sim.GetUnits();
			for (int32 I = 0; I < 30; ++I) { Sim.StepFixedTick(Dt); }
			// 按规则意图检查默认待命。归槽、推挤及减速惯性并非主动推进。
			for (int32 I = 0; I < 3; ++I)
			{
				FWSFTacticalStatus Status;
				if (!TestTrue(TEXT("尚未发令时遵守待命规则"), !Sim.GetIssuedCommandMask()
					&& Sim.GetTacticalStatus(Trial.Shooter, I, Status) && Status.Move == EWSFBehaviorMove::Hold
					&& Units.Pos2D[I].X < -1200)) { return false; }
			}
			if (!TestTrue(TEXT("远距离布防"), Sim.IssueMacroCommand(Side, EWSFMacroCommandType::HoldAndBrace)
				&& (!bLed || Sim.SetGroupLeader(Trial.Shooter, 1)))) { return false; }
			for (int32 I = 0; I < 30; ++I) { Sim.StepFixedTick(Dt); }
			const auto Start = Units.Pos2D;
			FWSFTacticStatus State;
			FWSFTacticalStatus Center;
			if (!TestTrue(TEXT("未发现敌人时遵从驻守"), Sim.GetSquadTactic(Trial.Shooter, State)
				&& State.bStationary && State.Facts.bLeaderActive == bLed && State.Facts.Situation.ObservedUnit == INDEX_NONE
				&& Sim.GetTacticalStatus(Trial.Shooter, 1, Center) && Center.ExecutedMove == EWSFBehaviorMove::Hold
				&& Sim.IssueMacroCommand(Side, EWSFMacroCommandType::AdvanceAndEngage, true)))
			{
				return false;
			}
			const float Health = Units.Health[3];
			int32 Advanced = 0;
			bool bWatch = false, bClose = false, bHit = false;
			for (int32 Tick = 0; Tick < 360; ++Tick)
			{
				Sim.StepFixedTick(Dt);
				if (!Sim.GetSquadTactic(Trial.Shooter, State)) { AddError(TEXT("未取得军团状态")); return false; }
				const auto& Sight = State.Facts.Situation;
				if (Sight.Action == EWSFSquadAction::March && Sight.ObservedUnit == INDEX_NONE)
				{
					for (int32 Member = 0; Member < 3; ++Member)
					{
						if (Units.Pos2D[Member].X - Start[Member].X > 600) { Advanced |= 1 << Member; }
					}
				}
				bWatch |= Sight.Action == EWSFSquadAction::Watch && !State.Facts.Targets;
				bClose |= Sight.Action == EWSFSquadAction::Close;
				bHit |= Units.Health[3] < Health;
			}
			const FString Result = FString::Printf(TEXT("远距离编组 | 种子 %d 领队 %d 移动纪律 %d 推进掩码 %d 观察 %d 接近 %d 命中 %d"),
				Seed, int32(bLed), int32(bMobile), Advanced, int32(bWatch), int32(bClose), int32(bHit));
			AddInfo(Result);
			TestTrue(Result, bMobile ? Advanced == 7 && bWatch && bClose && bHit : Start == Units.Pos2D && !bHit);
			TestTrue(TEXT("军令冷却结束后仅左军受令，重开清空"), Sim.GetIssuedCommandMask() == 1
				&& Sim.InitializeBattle(Trial.Context, Trial.Field, Trial.Table, {}) && !Sim.GetIssuedCommandMask());
		}
		return true;
	}

	/** 队首距靶九米，离阵上限三米。个人规则只有守点，既不追敌也不跟随。
	 *  同一条宏观军令应使领袖带动阵心、两名随员跟随新槽位；另一组保持驻守。
	 *  混合武器组起步就在投射下限以内，交换两种手段的配置顺序，最终均须使用近战。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLedContact, "WarSim.M2.Battle.Tactics.Matrix.LedContact", Flags)

	bool FLedContact::RunTest(const FString&)
	{
		enum class ELoadout { Melee, MeleeFirst, RangedFirst };
		for (const auto Loadout : {ELoadout::Melee, ELoadout::MeleeFirst, ELoadout::RangedFirst})
		for (const bool bHold : {true, false})
		{
			FTrial Trial;
			FWSFAttackMode Strike;
			Strike.Range = 100;
			Strike.ArcDegrees = 360;
			auto Row = MakeRow({Strike}, true);
			Row.FormationSlotSpacing = 210;
			if (Loadout != ELoadout::Melee)
			{
				auto Shot = MakeShot();
				Shot.MinimumRange = 1800;
				Row.AttackModes.Insert(Shot, Loadout == ELoadout::RangedFirst ? 0 : 1);
			}
			auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
			Profile->Discipline.FreeRadius = 150;
			Profile->Discipline.ReleaseRadius = 70;
			Profile->Discipline.Limit = 300;
			Trial.Add(Trial.Shooter, TEXT("Led"), Row, {-450, 0}, 3);
			Trial.Add(Trial.Target, TEXT("Marker"), MakeRow({}), {450, 0});
			auto& Sim = Trial.Sim;
			const auto Side = Trial.Context.LeftSideFactionId;
			if (!Trial.Start(*this) || !TestTrue(TEXT("先驻守，指定横队中央成员带队"),
				Sim.IssueMacroCommand(Side, EWSFMacroCommandType::HoldAndBrace, true)
				&& Sim.SetGroupLeader(Trial.Shooter, 1))) { return false; }
			const auto& Units = Sim.GetUnits();
			const auto Start = Units.Pos2D;
			const float Health = Units.Health[3];
			// 先在驻守时完成可能的换装。随后只改阵营军令，不点地、不改变任何个人规则。
			for (int32 I = 0; I < 12; ++I) { Sim.StepFixedTick(Dt); }
			FWSFTacticStatus State;
			FWSFTacticalStatus Leader;
			if (!TestTrue(TEXT("首次接战前已有共同目标，领袖处于攻击与离阵范围外"),
				Sim.GetSquadTactic(Trial.Shooter, State) && State.bStationary && State.Facts.bLeaderActive
				&& State.Facts.Situation.ObservedUnit == 3 && State.Facts.Situation.Observers == 3
				&& Sim.GetTacticalStatus(Trial.Shooter, 1, Leader) && Leader.bLeaderSelf
				&& Leader.TargetDistance > Leader.Discipline.Limit + Leader.AttackRange
				&& Leader.AttackMode == int32(Loadout == ELoadout::RangedFirst) && !Leader.SwitchRemaining
				&& Units.Pos2D[1].Equals(Start[1], 1.0f))) { return false; }
			const auto Command = bHold ? EWSFMacroCommandType::HoldAndBrace : EWSFMacroCommandType::AdvanceAndEngage;
			if (!TestTrue(TEXT("确认收到指定阵营军令"), Sim.IssueMacroCommand(Side, Command, true)
				&& Sim.GetFactionMacroCommand(Side) == Command)) { return false; }

			bool bLed = false, bHit = false;
			int32 Followers = 0;
			float Peak = 0;
			for (int32 Tick = 0; Tick < 150; ++Tick)
			{
				Sim.StepFixedTick(Dt);
				if (!Sim.GetSquadTactic(Trial.Shooter, State)) { AddError(TEXT("未取得军团状态")); return false; }
				for (int32 I = 0; I < 3; ++I)
				{
					FWSFTacticalStatus Unit;
					if (!Sim.GetTacticalStatus(Trial.Shooter, I, Unit) || Unit.bMarchOrdered || Unit.Rule != TEXT("守点")
						|| Unit.Discipline.Limit != 300 || Unit.ExecutedAttack == EAttack::Ranged)
					{
						AddError(FString::Printf(TEXT("第 %d 步成员 %d 的规则、军令、纪律或武器不符"), Tick, I));
						return false;
					}
					Peak = FMath::Max(Peak, FVector2f::Distance(Start[I], Units.Pos2D[I]));
					const bool bBeyond = Units.Pos2D[I].X - Start[I].X > Unit.Discipline.Limit
						&& Unit.CombatAnchor.X - Start[1].X > Unit.Discipline.Limit;
					if (bBeyond && Unit.bMoving && State.Facts.Situation.Action == EWSFSquadAction::Close)
					{
						bLed |= Unit.bLeaderSelf && Unit.ExecutedMove == EWSFBehaviorMove::Approach;
						if (!Unit.bLeaderSelf && Unit.ExecutedMove == EWSFBehaviorMove::Slot
							&& Unit.Slot.X - Start[I].X > Unit.Discipline.Limit)
						{
							Followers |= 1 << I;
						}
					}
					bHit |= Unit.bLeaderSelf && Unit.ExecutedAttack == EAttack::Melee && Unit.ExecutedTarget == 3;
				}
			}
			const FString Result = FString::Printf(TEXT("带队首次接战 | 武器组 %d | 驻守 %d | 峰值位移 %.1f | 领袖带队 %d | 随员掩码 %d | 近战命中 %d"),
				int32(Loadout), int32(bHold), Peak, int32(bLed), Followers, int32(bHit));
			AddInfo(Result);
			TestTrue(Result, bHold ? Peak <= 1.0f && !bHit && Units.Health[3] == Health
				: bLed && Followers == 5 && bHit && Units.Health[3] < Health);
		}
		return true;
	}

	/** 配表边界在装配前就能确定，运行中不尝试悄悄纠正无效距离。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEngagementConfig, "WarSim.M2.Battle.Tactics.Matrix.EngagementConfig", Flags)

	bool FEngagementConfig::RunTest(const FString&)
	{
		auto Row = MakeNarrowBand();
		auto* Profile = CastChecked<UWSFBehaviorProfile>(Row.BehaviorProfile.Get());
		FString Error;
		TestTrue(TEXT("零距离配置采用默认推导"), Profile->Validate(Error));
		Profile->DetectionDistance = 1700;
		Profile->EngagementDistance = 1701;
		TestFalse(TEXT("主动接战不能越过显式感知范围"), Profile->Validate(Error));
		Profile->EngagementDistance = 1700;
		Profile->PursuitDistance = -1;
		TestFalse(TEXT("拒绝负的跟进距离"), Profile->Validate(Error));
		Profile->PursuitDistance = 250;
		Profile->NearRatio = Profile->FarRatio;
		TestFalse(TEXT("拒绝没有宽度的理想射击带"), Profile->Validate(Error));
		Profile->NearRatio = 0;
		Profile->FarRatio = 1;
		Profile->FormedFireRatio = 0;
		TestFalse(TEXT("不能在无人覆盖时宣布整队驻射"), Profile->Validate(Error));
		Profile->FormedFireRatio = 1;
		return TestTrue(TEXT("允许覆盖整个区间并要求全体到位"), Profile->Validate(Error));
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

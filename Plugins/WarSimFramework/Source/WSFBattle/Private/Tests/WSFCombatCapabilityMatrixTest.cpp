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

	/** 原接触对象被消灭后，另一支可见敌军在个人索敌范围外。只允许独立推进军团重新行军。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FNextContact, "WarSim.M2.Battle.Tactics.Matrix.NextContact", Flags)

	bool FNextContact::RunTest(const FString&)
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
			Trial.Add(Trial.Threat, TEXT("Rear"), MakeRow({}), {1900, 0});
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
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

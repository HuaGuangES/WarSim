// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTacticalTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	constexpr float Dt = 1.0f / 30.0f;

	/** 用同一片平地分别观察下令、护卫、接敌和伤亡。测试不借助表现坐标，也不写入仿真只读快照。 */
	struct FScene
	{
		FWSFBattleSimulation Sim;
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		FWSFTroopTableRow Troop;
		FWSFTroopTableRow Enemy;
		FWSFSquadId Id{1};
		UWSFGroupDefinition* Group = NewObject<UWSFGroupDefinition>();
		UWSFBehaviorProfile* Behavior = NewObject<UWSFBehaviorProfile>();
		UWSFFormationProfile* Layout = NewObject<UWSFFormationProfile>();

		FScene()
		{
			Field.Initialize(65, 35, 100, FVector2f(-3250, -1750));
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingSquads.Add({Id, FWSFFactionId(1), TEXT("Friend"), 6, FVector2f(-1400, 0), 0});
			Context.ParticipatingSquads.Add({FWSFSquadId(2), FWSFFactionId(2), TEXT("Opponent"), 1, FVector2f(2900, 0), 180});
			Troop.FormationSlotSpacing = 180.0f;
			Behavior->SetupEscort();
			Group->LeaderSquadNumber = Id.Value;
			Troop.BehaviorProfile = Behavior;
			Group->Squads.Add({Id.Value, FVector2D::ZeroVector, Layout});
		}

		bool Start()
		{
			return Sim.InitializeBattle(Context, Field, {{TEXT("Friend"), Troop}, {TEXT("Opponent"), Enemy}}, {});
		}

		bool Configure()
		{
			FString Error;
			return Sim.ConfigureGroup(*Group, Error);
		}

		void Step(int32 Count)
		{
			for (int32 I = 0; I < Count; ++I)
			{
				Sim.StepFixedTick(Dt);
			}
		}
	};

	/** 两面临时墙只遮住一部分槽位。检查补位净空、占位稳定性以及撤墙后正式阵型的恢复。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupCornerSlots, "WarSim.M2.Battle.Tactics.CornerSlots", Flags)

	bool FGroupCornerSlots::RunTest(const FString& Parameters)
	{
		FScene Scene;
		if (!TestTrue(TEXT("建立有领袖的六人环阵"), Scene.Start() && Scene.Configure()))
		{
			return false;
		}
		auto& Sim = Scene.Sim;
		const auto& Field = Sim.GetBattleField();
		const auto& Units = Sim.GetUnits();
		const auto Center = Units.Pos2D[0];
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Sim.GetSquadMovementBody(Scene.Id, Costs);
		const auto Original = Units.SlotIndexInSquad;
		const auto AddWall = [&](FVector2f Offset, FVector2f HalfSize)
		{
			return Sim.GetObstacleFieldMutable().AddObstacle(Field,
				FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Center + Offset, HalfSize, 0, -100, 300));
		};
		const auto East = AddWall(FVector2f(320, 0), FVector2f(200, 600));
		const auto North = AddWall(FVector2f(0, 320), FVector2f(600, 200));
		TArray<FVector2D> First;
		int32 Replaced = 0;
		for (int32 Step = 0; Step < 3; ++Step)
		{
			Scene.Step(1);
			for (int32 I = 0; I < 6; ++I)
			{
				FWSFTacticalStatus Status;
				if (!Sim.GetTacticalStatus(Scene.Id, I, Status))
				{
					return false;
				}
				TestTrue(TEXT("墙角补位保持身体净空"), Sim.GetObstacleField().IsFree(Field, FVector2f(Status.Slot), Body));
				if (Step == 0)
				{
					Replaced += Status.bCompressed ? 1 : 0;
					for (const auto& Point : First)
					{
						TestTrue(TEXT("每个成员独占可站立的位置"), (Point - Status.Slot).Size() >= Body.Radius * 2.0f);
					}
					First.Add(Status.Slot);
				}
				else
				{
					TestTrue(TEXT("墙体未变化时不交换补位"), Status.Slot.Equals(First[I], 0.1));
				}
			}
		}
		TestTrue(TEXT("多名受阻成员补位，原有空位仍保留"), Replaced >= 2 && Replaced < 5);
		Sim.GetObstacleFieldMutable().RemoveObstacle(Field, East);
		Sim.GetObstacleFieldMutable().RemoveObstacle(Field, North);
		Scene.Step(1);
		for (int32 I = 0; I < 6; ++I)
		{
			FWSFTacticalStatus Status;
			TestTrue(TEXT("撤墙恢复原槽号"), Sim.GetTacticalStatus(Scene.Id, I, Status)
				&& !Status.bCompressed && Units.SlotIndexInSquad[I] == Original[I]);
		}
		return true;
	}

	/** 两个外观无关的表行使用同一自动攻防规则，距离、攻击准备与临时授权决定实际出手。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeaponModes, "WarSim.M2.Battle.Tactics.WeaponModes", Flags)

	bool FWeaponModes::RunTest(const FString&)
	{
		for (const int32 Range : {150, 900})
		{
			FScene Scene;
			auto& Sim = Scene.Sim;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-1400.0f + Range, 0);
			Scene.Enemy.MoveSpeed = 0;
			Scene.Enemy.MaxHealth = 10000;
			Scene.Enemy.bUseAttackModes = true;
			Scene.Troop.MoveSpeed = 0;
			Scene.Troop.bUseAttackModes = true;
			auto& Throw = Scene.Troop.AttackModes.AddDefaulted_GetRef();
			Throw.Trajectory = EWSFProjectileTrajectory::ParabolicArc;
			Throw.Range = 1200;
			Throw.MinimumRange = 300;
			Throw.PrepareFrames = 5;
			Throw.Damage = 55;
			auto& Strike = Scene.Troop.AttackModes.AddDefaulted_GetRef();
			Strike.SwitchFrames = 4;
			Strike.PrepareFrames = 3;
			Strike.Range = 130;
			Scene.Behavior->RequiredCapabilities.Reset();
			Scene.Behavior->Rules.Reset();
			auto& Rule = Scene.Behavior->Rules.AddDefaulted_GetRef();
			Rule.Name = TEXT("守点");
			Rule.Move = EWSFBehaviorMove::Hold;
			Rule.Attack = EWSFBehaviorAttack::Auto;
			Rule.bFaceTarget = true;
			if (!TestTrue(TEXT("双方式对无普通攻击者"), Scene.Start() && Scene.Configure() && Sim.StartCombat()))
			{
				return false;
			}
			FWSFTacticalStatus Status;
			const bool bClose = Range < 300;
			const FGameplayTag Tag = bClose ? WSFTags::Capability::Melee : WSFTags::Capability::Ranged;
			bool bInterrupted = false;
			int32 First = INDEX_NONE;
			int32 Resume = 0;
			for (int32 Frame = 1; Frame <= 40; ++Frame)
			{
				Scene.Step(1);
				if (!Sim.GetTacticalStatus(Scene.Id, 0, Status))
				{
					return false;
				}
				if (!bInterrupted && Status.PreparingFrames > 0)
				{
					TestTrue(TEXT("准备中失去授权"), Sim.ChangeCapability(Scene.Id, 0, Tag, EWSFCapabilityChange::Disable));
					bInterrupted = true;
					Resume = Frame + 3;
				}
				if (Frame == Resume)
				{
					TestTrue(TEXT("恢复授权"), Sim.ChangeCapability(Scene.Id, 0, Tag, EWSFCapabilityChange::Enable));
				}
				if (Status.ExecutedAttack != EWSFBehaviorAttack::None)
				{
					First = Frame;
					break;
				}
			}
			TestTrue(TEXT("打断后从头准备，切换结束才能出手"), bInterrupted && First > Resume + (bClose ? 3 : 5)
				&& Status.SwitchRemaining == 0 && Status.AttackMode == (bClose ? 1 : 0));
			TestTrue(TEXT("按实际距离使用接触或投射方式"), Status.ExecutedAttack ==
				(bClose ? EWSFBehaviorAttack::Melee : EWSFBehaviorAttack::Ranged));
			TestEqual(TEXT("无普通攻击的目标不会造成虚假伤害"), Sim.GetUnits().Health[0], Scene.Troop.MaxHealth);
			if (!bClose)
			{
				TestTrue(TEXT("高伤单发不自动获得溅射或破冰"), !Sim.GetProjectiles().IsEmpty()
					&& Sim.GetProjectiles()[0].SplashRadius == 0 && !Sim.GetProjectiles()[0].bBreaksFrozenIce);
			}
		}
		return true;
	}

	/** 守点成员不能靠移动填补索敌范围。用同一把主武器对照近身压制与内圈盲区。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWeaponReach, "WarSim.M2.Battle.Tactics.WeaponReach", Flags)

	bool FWeaponReach::RunTest(const FString&)
	{
		for (const int32 Range : {1500, 150, 125})
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-1400.0f + Range, 0);
			Scene.Enemy.MoveSpeed = Scene.Troop.MoveSpeed = 0;
			Scene.Enemy.MaxHealth = Scene.Troop.MaxHealth = 10000;
			Scene.Enemy.bUseAttackModes = Scene.Troop.bUseAttackModes = true;
			auto& Pole = Scene.Enemy.AttackModes.AddDefaulted_GetRef();
			Pole.Range = 130;
			Pole.MinimumRange = Range == 125 ? 110 : 0;
			FWSFAttackMode Shot;
			Shot.Range = 1800;
			Shot.Trajectory = EWSFProjectileTrajectory::ParabolicArc;
			FWSFAttackMode Strike;
			Strike.Range = 130;
			Scene.Troop.AttackModes.Add(Range == 1500 ? Strike : Shot);
			Scene.Troop.AttackModes.Add(Range == 1500 ? Shot : Strike);
			Scene.Behavior->RequiredCapabilities.Reset();
			Scene.Behavior->Rules.Reset();
			auto& Rule = Scene.Behavior->Rules.AddDefaulted_GetRef();
			Rule.Name = TEXT("守点");
			Rule.Move = EWSFBehaviorMove::Hold;
			Rule.Attack = EWSFBehaviorAttack::Auto;
			Rule.bFaceTarget = true;
			if (!TestTrue(TEXT("静止双方开战"), Scene.Start() && Scene.Configure() && Scene.Sim.StartCombat()))
			{
				return false;
			}
			FWSFTacticalStatus Status;
			for (int32 Step = 0; Step < 35; ++Step)
			{
				Scene.Step(1);
				if (!Scene.Sim.GetTacticalStatus(Scene.Id, 0, Status))
				{
					return false;
				}
				if (Status.ExecutedAttack != EWSFBehaviorAttack::None)
				{
					break;
				}
			}
			TestTrue(FString::Printf(TEXT("距离 %d 时按有效触及选择武器并出手"), Range),
				Status.ExecutedAttack == (Range == 150 ? EWSFBehaviorAttack::Melee : EWSFBehaviorAttack::Ranged));
		}
		return true;
	}

	/** 正后方与一侧永久封闭，另一侧分别从开局开放、受困后开放。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEscapeOpening, "WarSim.M2.Battle.Tactics.EscapeOpening", Flags)

	bool FEscapeOpening::RunTest(const FString&)
	{
		for (const bool bClosed : {false, true})
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-1250, 0);
			Scene.Enemy.MoveSpeed = Scene.Enemy.AttackDamage = 0;
			Scene.Behavior->SetupRanged();
			Scene.Behavior->AvoidDistance = 300;
			Scene.Behavior->SafeDistance = 700;
			auto* Plan = NewObject<UWSFTactic>();
			Plan->Name = TEXT("自保");
			auto& Stage = Plan->Stages.AddDefaulted_GetRef();
			Stage.Name = TEXT("脱离");
			Stage.Rules = Scene.Behavior->Rules;
			Scene.Behavior->Tactics.Add(Plan);
			Scene.Troop.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
			Scene.Troop.AttackRange = 1800;
			auto& Sim = Scene.Sim;
			if (!Scene.Start() || !Scene.Configure() || !Sim.StartCombat())
			{
				AddError(TEXT("受困对照开战失败"));
				return false;
			}
			const FVector2f Origin = Sim.GetUnits().Pos2D[0];
			const auto Wall = [&](FVector2f Offset, FVector2f Extent)
			{
				return Sim.GetObstacleFieldMutable().AddObstacle(Scene.Field,
					FWSFObstacleShape25D::MakeGroundRelativeBox(Scene.Field, Origin + Offset, Extent, 0, -100, 300));
			};
			Wall({-70, 0}, {10, 350});
			Wall({0, -70}, {100, 10});
			if (bClosed)
			{
				const auto Gate = Wall({0, 70}, {100, 10});
				Scene.Step(36);
				TestTrue(TEXT("封路期间没有越墙或受压发射"), (Sim.GetUnits().Pos2D[0] - Origin).Size() < 35
					&& Sim.GetProjectiles().IsEmpty());
				Sim.GetObstacleFieldMutable().RemoveObstacle(Scene.Field, Gate);
			}
			Scene.Step(27);
			TestTrue(bClosed ? TEXT("原地受困后恢复侧向脱离") : TEXT("从唯一侧向出口脱离"),
				Sim.GetUnits().Pos2D[0].Y > Origin.Y + 50);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupAssembly, "WarSim.M2.Battle.Tactics.Assembly", Flags)

	bool FGroupAssembly::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		const auto Id = Scene.Id;
		Scene.Context.ParticipatingSquads.Add({FWSFSquadId(3), FWSFFactionId(1), TEXT("Friend"), 2, FVector2f(-2200, 0), 0});
		if (!TestTrue(TEXT("建立两支友军和一支敌军"), Scene.Start()))
		{
			return false;
		}
		Scene.Group->Squads.Add({2, FVector2D(-700, 0), Scene.Layout});
		TestFalse(TEXT("不可编入敌军"), Scene.Configure());
		TestNull(TEXT("失败时没有部分绑定"), Sim.GetSquadBehavior(Id));
		Scene.Group->Squads[1].SquadNumber = 3;
		Scene.Group->Squads[1].Offset = FVector2D::ZeroVector;
		TestFalse(TEXT("同心槽位发生重叠时拒绝"), Scene.Configure());
		Scene.Group->Squads[1].Offset = FVector2D(-700, 0);
		const auto Before = Sim.GetUnits().Pos2D;
		if (!TestTrue(TEXT("编组支持两个军团"), Scene.Configure()))
		{
			return false;
		}
		TestTrue(TEXT("装配不移动或复制单位"), Before == Sim.GetUnits().Pos2D);
		TestFalse(TEXT("同一军团不能重复入组"), Scene.Configure());
		TestFalse(TEXT("无效成员不能接任"), Sim.SetGroupLeader(Id, 60));
		auto Stale = Id;
		++Stale.Generation;
		TestFalse(TEXT("同号旧句柄不能接任"), Sim.SetGroupLeader(Stale, 0));

		const auto& Units = Sim.GetUnits();
		FWSFTacticalStatus Status;
		TestTrue(TEXT("外层军团锚点叠加内层环阵"), Sim.GetTacticalStatus(FWSFSquadId(3), 0, Status)
			&& Status.Slot.Equals(FVector2D(Units.Pos2D[0]) + FVector2D(-490, 0), 0.1));
		TestTrue(TEXT("跨军团换帅后原领袖退回普通槽位"), Sim.SetGroupLeader(FWSFSquadId(3), 1)
			&& Sim.GetTacticalStatus(Id, 0, Status) && !Status.bLeaderSelf
			&& Sim.GetTacticalStatus(FWSFSquadId(3), 1, Status) && Status.bLeaderSelf);
		const auto* Old = Sim.GetSquadLayout(Id);
		auto* Bad = NewObject<UWSFFormationProfile>();
		Bad->Spacing = 12.0f;
		TestTrue(TEXT("过密阵型整体拒绝，旧配置继续生效"), !Sim.SetSquadLayout(Id, Bad) && Old == Sim.GetSquadLayout(Id));
		TestTrue(TEXT("重开清空旧局关系"), Scene.Start() && !Sim.GetTacticalStatus(Id, 0, Status));
		return true;
	}

	/** 行为由兵种表决定。预检拒绝不兼容武器，动态增援也不能用同一行名替换原来绑定的模式。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTroopBehaviorBinding, "WarSim.M2.Battle.Tactics.TroopBinding", Flags)

	bool FTroopBehaviorBinding::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		if (!Scene.Start() || !Scene.Configure())
		{
			return false;
		}
		TestTrue(TEXT("读取本局兵种绑定"), Sim.GetSquadBehavior(Scene.Id) == Scene.Behavior);
		auto* Ranged = NewObject<UWSFBehaviorProfile>();
		Ranged->SetupRanged();
		Scene.Troop.BehaviorProfile = Ranged;
		TestFalse(TEXT("普通近战不能装配远程模式"), Scene.Start());
		TestTrue(TEXT("无效重开不破坏原行为"), Sim.GetSquadBehavior(Scene.Id) == Scene.Behavior);

		FWSFSquadSpawnSnapshot Reinforcement{ FWSFSquadId(3), FWSFFactionId(1), TEXT("Friend"), 1, FVector2f(0, 500), 0 };
		const int32 Count = Sim.GetUnits().NumUnits;
		TestFalse(TEXT("增援不能使用与弹道不符的行为"), Sim.SpawnSquad(Reinforcement, Scene.Troop).IsValid());
		auto* Other = NewObject<UWSFBehaviorProfile>();
		Other->SetupEscort();
		Scene.Troop.BehaviorProfile = Other;
		TestFalse(TEXT("即使能力兼容，同名兵种也不能在局内另行绑定"), Sim.SpawnSquad(Reinforcement, Scene.Troop).IsValid());
		TestEqual(TEXT("拒绝后没有部分增援"), Sim.GetUnits().NumUnits, Count);
		Scene.Troop.BehaviorProfile = Scene.Behavior;
		TestTrue(TEXT("沿用原绑定的增援可入场"), Sim.SpawnSquad(Reinforcement, Scene.Troop).IsValid());

		Scene.Troop.BehaviorProfile = nullptr;
		TestTrue(TEXT("未绑定的旧兵种仍可参与传统战局"), Scene.Start());
		TestFalse(TEXT("缺少行为时拒绝编组"), Scene.Configure());
		return true;
	}

	/** 以五名随员的全部 120 种排法作为独立对照，核对转身和切阵时的全队最短总距离。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlotAssignment, "WarSim.M2.Battle.Tactics.SlotAssignment", Flags)

	bool FSlotAssignment::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		Scene.Layout->TurnRate = 30.0f;
		if (!Scene.Start() || !Scene.Configure() || !Sim.RequestSquadMarch(Scene.Id, FVector2f(-2500, 0)))
		{
			return false;
		}
		const auto& Units = Sim.GetUnits();
		const auto Check = [&](const TArray<FVector2f>& Before)
		{
			FVector2D Goals[5];
			double Actual = 0.0;
			for (int32 I = 0; I < 5; ++I)
			{
				FWSFTacticalStatus Status;
				if (!Sim.GetTacticalStatus(Scene.Id, I + 1, Status) || Status.bCompressed)
				{
					return false;
				}
				Goals[I] = Status.Slot;
				Actual += FVector2D::Distance(FVector2D(Before[I + 1]), Goals[I]);
			}
			double Best = TNumericLimits<double>::Max();
			auto Visit = [&](auto&& Self, int32 Depth, uint32 Used, double Cost) -> void
			{
				if (Depth == 5)
				{
					Best = FMath::Min(Best, Cost);
					return;
				}
				for (uint32 I = 0; I < 5; ++I)
				{
					if ((Used & (1u << I)) == 0)
					{
						Self(Self, Depth + 1, Used | (1u << I), Cost + FVector2D::Distance(FVector2D(Before[Depth + 1]), Goals[I]));
					}
				}
			};
			Visit(Visit, 0, 0, 0.0);
			return FMath::Abs(Actual - Best) < 0.01 && Units.SlotIndexInSquad[0] == 0;
		};

		bool bTurned = false;
		for (int32 Tick = 0; Tick < 60; ++Tick)
		{
			const auto Before = Units.Pos2D;
			const auto Slots = Units.SlotIndexInSquad;
			Scene.Step(1);
			if (Slots != Units.SlotIndexInSquad)
			{
				bTurned = true;
				TestTrue(TEXT("转向重分配与穷举最优解一致"), Check(Before));
				break;
			}
		}
		TestTrue(TEXT("反向行军时不强迫随员绕回原编号"), bTurned);
		const auto Before = Units.Pos2D;
		auto* Wedge = NewObject<UWSFFormationProfile>();
		Wedge->Layout = EWSFSlotLayout::Wedge;
		TestTrue(TEXT("变阵按总距离分配，不瞬移领袖和成员"), Sim.SetSquadLayout(Scene.Id, Wedge)
			&& Units.Pos2D == Before && Check(Before));
		const auto* Order = Sim.GetSquadMarch(Scene.Id);
		if (!Order)
		{
			return false;
		}
		for (const auto& Member : Order->GetMembers())
		{
			const int32 Slot = Units.SlotIndexInSquad[Member.UnitIndex];
			const auto Local = Sim.GetSquads()[0].LocalSlotOffsets[Slot];
			float Sin, Cos;
			WSFFloatMath::SinCosRad(Order->GetArrivalHeading(), Sin, Cos);
			const FVector2f World(Local.X * Cos - Local.Y * Sin, Local.X * Sin + Local.Y * Cos);
			TestTrue(TEXT("行军路线终点与旋转后的新槽号相符"), Member.Offset.Equals(World, 0.01f)
				&& Member.Route.Goal2D.Equals(Order->GetGoal() + Member.Offset, 0.01f));
		}
		return true;
	}

	/** 人数跨排、跨圈和领袖离任时，检查体径、占地与槽位数量。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDenseRanks, "WarSim.M2.Battle.Tactics.DenseRanks", Flags)

	bool FDenseRanks::RunTest(const FString&)
	{
		auto* Profile = NewObject<UWSFFormationProfile>();
		Profile->Spacing = Profile->RowSpacing = 126.0f;
		Profile->bFitUnitRadius = true;
		TArray<FVector2f> Slots;
		for (auto Layout : {EWSFSlotLayout::Column, EWSFSlotLayout::Ring, EWSFSlotLayout::Wedge})
		{
			Profile->Layout = Layout;
			for (int32 Count : {1, 2, 6, 7, 8, 18, 19, 20, 35, 64, 128})
			{
				for (int32 Leader : {int32(INDEX_NONE), Count - 1})
				{
					if (!Profile->BuildSlots(Count, Leader, Slots, 88.0f) || Slots.Num() != Count
						|| (Leader >= 0 && !Slots[Leader].IsZero()))
					{
						return false;
					}
					for (int32 I = 0; I < Count; ++I)
					{
						if (Count >= 35 && Slots[I].Size() > 2.0f * FMath::Sqrt(float(Count)) * 184.0f)
						{
							AddError(TEXT("阵型跨度随人数线性膨胀"));
							return false;
						}
						for (int32 J = 0; J < I; ++J)
						{
							if ((Slots[I] - Slots[J]).Size() < 183.9f)
							{
								AddError(TEXT("相邻排或相邻环未留足圆盘直径和余隙"));
								return false;
							}
						}
					}
				}
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupMarch, "WarSim.M2.Battle.Tactics.MarchReplay", Flags)

	bool FGroupMarch::RunTest(const FString&)
	{
		auto Run = [this](TArray<FVector2f>& Trace)
		{
			FScene Scene;
			auto& Sim = Scene.Sim;
			const auto Id = Scene.Id;
			const FVector2f Goal(1300, 200);
			if (!Scene.Start() || !Scene.Configure() || !Sim.RequestSquadMarch(Id, Goal))
			{
				return false;
			}
			auto* Column = NewObject<UWSFFormationProfile>();
			Column->Layout = EWSFSlotLayout::Column;
			for (int32 Tick = 0; Tick < 600; ++Tick)
			{
				if (Tick == 30)
				{
					const auto Before = Sim.GetUnits().Pos2D;
					TestTrue(TEXT("行军途中变阵换帅，未改动实际位置"), Sim.SetSquadLayout(Id, Column)
						&& Sim.SetGroupLeader(Id, 1) && Before == Sim.GetUnits().Pos2D);
				}
				Scene.Step(1);
				Trace.Append(Sim.GetUnits().Pos2D);
				if (Tick == 70)
				{
					FWSFTacticalStatus Status;
					TestTrue(TEXT("领袖移动时纵队第一人仍占据其后一个排距的目标"),
						Sim.GetTacticalStatus(Id, 0, Status) && Status.Move == EWSFBehaviorMove::Slot
						&& FMath::Abs((Status.Slot - Status.LeaderPosition).Size() - Column->RowSpacing) < 20.0);
				}
			}
			const auto* Order = Sim.GetSquadMarch(Id);
			return Order && Order->GetGoal() == Goal && Order->GetMembers().Num() == 6
				&& !Order->GetMembers().ContainsByPredicate([](const auto& Member) { return !Member.IsArrived(); });
		};
		TArray<FVector2f> First, Second;
		TestTrue(TEXT("首轮全员实际入槽"), Run(First));
		TestTrue(TEXT("重放全员实际入槽"), Run(Second));
		TestTrue(TEXT("逐帧位置完全相同"), !First.IsEmpty() && First == Second);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupHero, "WarSim.M2.Battle.Tactics.HeroAnchor", Flags)

	bool FGroupHero::RunTest(const FString&)
	{
		FScene Scene;
		auto& Hero = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.FactionId = FWSFFactionId(1);
		Hero.HeroId = FWSFHeroId(9);
		auto& Sim = Scene.Sim;
		Scene.Group->LeaderSquadNumber = 0;
		Scene.Group->LeaderHero = Hero.HeroId;
		Scene.Group->SeparationDistance = 350.0f;
		Scene.Group->RegroupDistance = 130.0f;
		if (!TestTrue(TEXT("独立武将作为环阵的参考点"), Scene.Start() && Scene.Configure()))
		{
			return false;
		}
		const int32 Unit = Sim.GetHeroes()[0].UnitSoAIndex;
		TestTrue(TEXT("武将未重复计入士兵，仍可用原身份查询"), Sim.GetUnits().SquadIndex[Unit] == INDEX_NONE
			&& Sim.GetSquads()[0].MemberUnitIndices.Num() == 6 && Sim.GetUnits().NumUnits == 8);
		FWSFTacticalStatus Status;
		bool bSeparated = false;
		for (int32 I = 0; I < 6; ++I)
		{
			Sim.GetTacticalStatus(Scene.Id, I, Status);
			bSeparated |= Status.Leader == EWSFLeaderState::Separated;
		}
		TestTrue(TEXT("远离武将槽位的成员触发归队"), bSeparated);
		Scene.Step(300);
		TestTrue(TEXT("没有单独的行军令也能汇合"), Sim.GetTacticalStatus(Scene.Id, 0, Status)
			&& Status.Leader == EWSFLeaderState::Active && (FVector2D(Sim.GetUnits().Pos2D[0]) - Status.Slot).Size() < 20.0);
		const FVector2f Goal(850, 200);
		TestTrue(TEXT("经下属军团下令，武将和护卫共同前进"), Sim.RequestSquadMarch(Scene.Id, Goal));
		Scene.Step(500);
		TestTrue(TEXT("武将抵达集结点，未单独留在旧位置"), Sim.GetUnits().Pos2D[Unit].Equals(Goal, 0.1f));
		TestTrue(TEXT("卸任、重新指定武将和失效句柄检查"), Sim.SetGroupLeader(Scene.Id, INDEX_NONE)
			&& !Sim.SetGroupHero(Scene.Id, FWSFHeroId(18)) && Sim.SetGroupHero(Scene.Id, Hero.HeroId));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupCombat, "WarSim.M2.Battle.Tactics.CombatAuthorization", Flags)

	bool FGroupCombat::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		const auto Id = Scene.Id;
		Scene.Behavior->SetupRanged();
		Scene.Troop.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
		Scene.Troop.AttackRange = 1900;
		Scene.Troop.AttackInterval = 0.3f;
		Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-300, 0);
		Scene.Enemy.MoveSpeed = 0.0f;
		if (!TestTrue(TEXT("远程战斗开局"), Scene.Start() && Scene.Configure() && Sim.StartCombat()))
		{
			return false;
		}
		const FGameplayTag Ranged = WSFTags::Capability::Ranged;
		TestTrue(TEXT("单人禁射"), Sim.ChangeCapability(Id, 0, Ranged, EWSFCapabilityChange::Disable));
		TestTrue(TEXT("全队解禁不能先行改动半支军团"),
			!Sim.ChangeCapability(Id, INDEX_NONE, Ranged, EWSFCapabilityChange::Enable) && !Sim.IsCapabilityEnabled(Id, 0, Ranged));
		TestTrue(TEXT("配对恢复后全队禁射"), Sim.ChangeCapability(Id, 0, Ranged, EWSFCapabilityChange::Enable)
			&& Sim.ChangeCapability(Id, INDEX_NONE, Ranged, EWSFCapabilityChange::Disable));
		Scene.Step(30);
		TestTrue(TEXT("未授权时普通索敌也不能发射"), Sim.GetProjectiles().IsEmpty() && Sim.GetUnits().Health[6] == Scene.Enemy.MaxHealth);
		TestTrue(TEXT("全队恢复射击"), Sim.ChangeCapability(Id, INDEX_NONE, Ranged, EWSFCapabilityChange::Enable));
		bool bFired = false;
		bool bReportedShot = false;
		bool bReportedCooldown = false;
		for (int32 Tick = 0; Tick < 30; ++Tick)
		{
			Scene.Step(1);
			bFired |= !Sim.GetProjectiles().IsEmpty();
			for (int32 Member = 0; Member < 6; ++Member)
			{
				FWSFTacticalStatus Status;
				if (!Sim.GetTacticalStatus(Id, Member, Status) || !Status.bAlive)
				{
					continue;
				}
				bReportedShot |= Status.ExecutedAttack == EWSFBehaviorAttack::Ranged && Status.ExecutedTarget == 6
					&& Status.AttackCooldown > 0.0f && !Sim.GetProjectiles().IsEmpty();
				bReportedCooldown |= Status.Attack == EWSFBehaviorAttack::Ranged && Status.AttackCooldown > 0.0f
					&& Status.ExecutedAttack == EWSFBehaviorAttack::None && Status.ExecutedTarget == INDEX_NONE;
			}
		}
		TestTrue(TEXT("行为意图最终产生真实的投射物"), bFired);
		TestTrue(TEXT("调试快照在实际发射的逻辑步记录射击与目标"), bReportedShot);
		TestTrue(TEXT("冷却中保留射击意图，不能复报上一步的射击"), bReportedCooldown);
		return true;
	}

	/** 单骑追击固定目标。目标体型较小，允许它站在骑兵圆盘无法完全进入的位置。 */
	static bool StartCharge(FScene& Scene, float TargetX = -400.0f, int32 Count = 1)
	{
		Scene.Context.ParticipatingSquads[0].InitialSoldierCount = Count;
		Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(TargetX, 0);
		Scene.Behavior->SetupAssault();
		Scene.Troop.bIsMountedCavalry = true;
		Scene.Troop.CollisionRadius = 72.0f;
		Scene.Troop.MoveSpeed = 580.0f;
		Scene.Troop.UnitMass = 390.0f;
		Scene.Enemy.MoveSpeed = 0.0f;
		Scene.Enemy.AttackDamage = 0.0f;
		Scene.Enemy.MaxHealth = 3000.0f;
		return Scene.Start() && Scene.Configure() && Scene.Sim.StartCombat();
	}

	/** 军令不能扣减其他作用域的能力来源，也不能绕过移动门禁。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCommandPermissions, "WarSim.M2.Battle.Tactics.CommandPermissions", Flags)

	bool FCommandPermissions::RunTest(const FString&)
	{
		FScene Scene;
		Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
		auto& Sim = Scene.Sim;
		if (!Scene.Start() || !Scene.Configure() || !Sim.StartCombat())
		{
			return false;
		}
		const auto Id = Scene.Id;
		const FGameplayTag Move = WSFTags::Capability::Move;
		const FGameplayTag Charge = WSFTags::Capability::Charge;
		using EChange = EWSFCapabilityChange;
		TestTrue(TEXT("个人不能撤销整队授予"), Sim.ChangeCapability(Id, INDEX_NONE, Charge, EChange::Grant)
			&& !Sim.ChangeCapability(Id, 0, Charge, EChange::Revoke)
			&& Sim.ChangeCapability(Id, INDEX_NONE, Charge, EChange::Revoke));
		TestTrue(TEXT("个人不能提前解除整队禁行"), Sim.ChangeCapability(Id, INDEX_NONE, Move, EChange::Disable)
			&& !Sim.ChangeCapability(Id, 0, Move, EChange::Enable)
			&& Sim.ChangeCapability(Id, 0, Move, EChange::Disable)
			&& Sim.ChangeCapability(Id, INDEX_NONE, Move, EChange::Enable) && !Sim.IsCapabilityEnabled(Id, 0, Move));
		const float Start = Sim.GetUnits().Pos2D[0].X;
		TestTrue(TEXT("鸣金命令生效"), Sim.IssueMacroCommand(FWSFFactionId(1), EWSFMacroCommandType::SoundRetreat, true));
		Scene.Step(24);
		TestEqual(TEXT("禁行期间不主动撤退"), Sim.GetUnits().Pos2D[0].X, Start);
		TestTrue(TEXT("个人来源配对解除"), Sim.ChangeCapability(Id, 0, Move, EChange::Enable));
		Scene.Step(24);
		TestTrue(TEXT("恢复后继续撤离"), Sim.GetUnits().Pos2D[0].X < Start - 50);
		return true;
	}

	/** 同一单骑从负 X 方向来袭，防守者来不及转身。反制必须按实际朝向判断。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBraceDirection, "WarSim.M2.Battle.Tactics.BraceDirection", Flags)

	bool FBraceDirection::RunTest(const FString&)
	{
		for (const int32 Yaw : { 0, 180 })
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-400, 0);
			Scene.Context.ParticipatingSquads[1].InitialFacingYaw = Yaw;
			Scene.Behavior->SetupAssault();
			Scene.Troop.bIsMountedCavalry = true;
			Scene.Troop.CollisionRadius = 72;
			Scene.Troop.MoveSpeed = 580;
			Scene.Troop.UnitMass = 390;
			Scene.Troop.MaxHealth = Scene.Enemy.MaxHealth = 3000;
			Scene.Enemy.MaxAngularSpeed = 1;
			Scene.Enemy.BracingMassMultiplier = 5;
			Scene.Enemy.UnitMass = 190;
			Scene.Enemy.MoveSpeed = 0;
			Scene.Enemy.TroopCategoryTag = WSFTags::Troop::Spear;
			auto* Guard = NewObject<UWSFBehaviorProfile>();
			Guard->SetupEscort();
			auto* Counter = NewObject<UWSFTactic>();
			Counter->Name = TEXT("迎击");
			Counter->RequiredCapabilities.AddTag(WSFTags::Capability::Brace);
			Counter->Enter.All.AddDefaulted_GetRef().Fact = EWSFTacticFact::Incoming;
			Counter->MinimumFrames = 18;
			auto& Stage = Counter->Stages.AddDefaulted_GetRef();
			Stage.Name = TEXT("防守");
			auto& Rule = Stage.Rules.AddDefaulted_GetRef();
			Rule.Name = TEXT("架枪");
			Rule.Move = EWSFBehaviorMove::Hold;
			Rule.Attack = EWSFBehaviorAttack::Brace;
			Rule.bFaceTarget = true;
			Rule.Enter.All.AddDefaulted_GetRef().Test = EWSFBehaviorTest::Target;
			Guard->Tactics.Add(Counter);
			Scene.Enemy.BehaviorProfile = Guard;
			auto* Other = NewObject<UWSFGroupDefinition>();
			Other->LeaderSquadNumber = 2;
			Other->Squads.Add({ 2, FVector2D::ZeroVector, Scene.Layout });
			FString Error;
			if (!Scene.Start() || !Scene.Configure() || !Scene.Sim.ConfigureGroup(*Other, Error) || !Scene.Sim.StartCombat())
			{
				return false;
			}
			const auto& Units = Scene.Sim.GetUnits();
			bool bBraced = false;
			bool bCountered = false;
			for (int32 Tick = 0; Tick < 80; ++Tick)
			{
				Scene.Step(1);
				FWSFTacticalStatus Status;
				Scene.Sim.GetTacticalStatus(FWSFSquadId(2), 0, Status);
				bBraced |= Status.ExecutedAttack == EWSFBehaviorAttack::Brace;
				bCountered |= Units.StaggerTimer[0] > 0;
			}
			TestTrue(TEXT("两个方向确实都架枪"), bBraced);
			TestEqual(TEXT("只有正面能够反制"), bCountered, Yaw == 180);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeContact, "WarSim.M2.Battle.Tactics.ChargeContact", Flags)

	bool FChargeContact::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("建立近战冲锋场景"), StartCharge(Scene)))
		{
			return false;
		}

		// 敌人背后只余 50 厘米。骑兵不能以敌人中心为落点，但能沿正面冲到两圆盘的接触面。
		auto& Sim = Scene.Sim;
		const auto& Units = Sim.GetUnits();
		const auto& Field = Sim.GetBattleField();
		const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Units.Pos2D[1] + FVector2f(70, 0),
			FVector2f(20, 300), 0, -100, 300);
		Sim.GetObstacleFieldMutable().AddObstacle(Field, Wall);
		bool bImpact = false;
		for (int32 Step = 0; Step < 90; ++Step)
		{
			Scene.Step(1);
			bImpact |= Units.StaggerTimer[1] > 0.0f && Units.Vel2D[0].X > 85.0f;
		}
		TestTrue(TEXT("保留冲锋速度并触发实际冲击"), bImpact && Units.Health[1] < Scene.Enemy.MaxHealth);
		TestTrue(TEXT("抵住墙面后不再向敌人体内持续加速"), Units.Vel2D[0].SizeSquared() < 1.0f);
		return true;
	}

	/** 用同一名骑兵连续完成接战、撤出和重新冲锋，分辨一次冲击与近战普攻造成的短硬直。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeCycle, "WarSim.M2.Battle.Tactics.ChargeCycle", Flags)

	bool FChargeCycle::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("建立可反复接战的平地场景"), StartCharge(Scene)))
		{
			return false;
		}

		const auto& Units = Scene.Sim.GetUnits();
		int32 Impacts = 0;
		const auto Advance = [&]()
		{
			// 冲击产生 0.55 秒硬直，普通近战只有 0.22 秒。每次只计跨过阈值的第一步。
			const float Before = Units.StaggerTimer[1];
			Scene.Step(1);
			if (Before <= 0.5f && Units.StaggerTimer[1] > 0.5f)
			{
				++Impacts;
			}
		};
		for (int32 Step = 0; Step < 180; ++Step)
		{
			Advance();
		}
		TestEqual(TEXT("持续交战只结算第一次撞击"), Impacts, 1);
		const float Health = Units.Health[1];
		for (int32 Step = 0; Step < 90; ++Step)
		{
			Advance();
		}
		TestTrue(TEXT("近战继续造成伤害，不刷新冲击"), Units.Health[1] < Health && Impacts == 1);

		const FVector2f Goal = Units.Pos2D[1] - FVector2f(850, 0);
		if (!TestTrue(TEXT("接战后允许下令拉开距离"), Scene.Sim.RequestSquadMarch(Scene.Id, Goal)))
		{
			return false;
		}
		bool bSeparated = false;
		for (int32 Step = 0; Step < 240; ++Step)
		{
			Advance();
			bSeparated |= Units.Pos2D[0].Equals(Goal, 25.0f);
		}
		TestTrue(TEXT("确实撤出了近战范围"), bSeparated);
		TestEqual(TEXT("重新助跑后允许第二次冲击"), Impacts, 2);
		return true;
	}

	/** 相距不足一个身位时仍可接敌，紧贴敌人起步不能凭瞬时速度补出一次践踏。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeRunUp, "WarSim.M2.Battle.Tactics.ChargeRunUp", Flags)

	bool FChargeRunUp::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("初始圆盘间距只有 108 厘米，小于骑兵直径"), StartCharge(Scene, -1180.0f)))
		{
			return false;
		}
		const auto& Units = Scene.Sim.GetUnits();
		float Longest = 0.0f;
		for (int32 Step = 0; Step < 120; ++Step)
		{
			Scene.Step(1);
			Longest = FMath::Max(Longest, Units.StaggerTimer[1]);
		}
		TestTrue(TEXT("助跑不足只能近战"), Longest < 0.5f && Units.Health[1] < Scene.Enemy.MaxHealth);
		return true;
	}

	/** 两名骑兵从同一侧接近小目标。尚未发生推挤时，第二名就应主动选择空出的侧翼。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeleeApproach, "WarSim.M2.Battle.Tactics.MeleeApproach", Flags)

	bool FMeleeApproach::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("两骑迎击同一目标"), StartCharge(Scene, -400.0f, 2)))
		{
			return false;
		}

		Scene.Step(1);
		const auto& Units = Scene.Sim.GetUnits();
		const auto Offset = [&](int32 Index)
		{
			const FVector2f ToTarget = Units.PrevPos2D[2] - Units.PrevPos2D[Index];
			return FMath::Abs(FVector2f::CrossProduct(ToTarget, Units.Vel2D[Index].GetSafeNormal()));
		};
		TestTrue(TEXT("先到者径直接近，后到者错开接触点"), !Units.Vel2D[0].IsNearlyZero()
			&& Offset(0) < 1.0f && Offset(1) > Units.Radius[1]);
		return true;
	}

	/** 隔墙时即使平面距离已在武器范围内，也要沿可达一侧绕到接触面。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeleeBehindWall, "WarSim.M2.Battle.Tactics.MeleeBehindWall", Flags)

	bool FMeleeBehindWall::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("双方从近战距离起步"), StartCharge(Scene, -1240.0f)))
		{
			return false;
		}

		auto& Sim = Scene.Sim;
		const auto& Field = Sim.GetBattleField();
		const auto& Units = Sim.GetUnits();
		const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f(-1310, 0),
			FVector2f(10, 125), 0, -100, 300);
		Sim.GetObstacleFieldMutable().AddObstacle(Field, Wall);
		bool bDetour = false;
		for (int32 Step = 0; Step < 150; ++Step)
		{
			Scene.Step(1);
			bDetour |= FMath::Abs(Units.Pos2D[0].Y) > 125.0f;
			if (Units.Health[1] < Scene.Enemy.MaxHealth)
			{
				break;
			}
		}
		TestTrue(TEXT("先绕过短墙再出手"), bDetour && Units.Health[1] < Scene.Enemy.MaxHealth);
		return true;
	}

	/** 沿墙接敌时，敌人的中心和正面接触点都可能不满足骑兵净空，靠场内的一侧仍可接战。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeAlongWall, "WarSim.M2.Battle.Tactics.ChargeAlongWall", Flags)

	bool FChargeAlongWall::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("建立沿墙冲锋场景"), StartCharge(Scene)))
		{
			return false;
		}

		auto& Sim = Scene.Sim;
		const auto& Field = Sim.GetBattleField();
		const auto& Units = Sim.GetUnits();
		const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Units.Pos2D[1] + FVector2f(0, 70),
			FVector2f(350, 20), 0, -100, 300);
		Sim.GetObstacleFieldMutable().AddObstacle(Field, Wall);
		bool bFlanked = false;
		for (int32 Step = 0; Step < 90; ++Step)
		{
			Scene.Step(1);
			bFlanked |= Units.Pos2D[0].Y < -22.0f;
		}
		TestTrue(TEXT("骑兵从有净空的一侧接敌并造成伤害"), bFlanked && Units.Health[1] < Scene.Enemy.MaxHealth);
		return true;
	}

	/** 冲锋规则持续命中时，已经贴近的骑兵仍能近战，不能仅凭几厘米的空隙反复起冲。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeAtRest, "WarSim.M2.Battle.Tactics.ChargeAtRest", Flags)

	bool FChargeAtRest::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("双方从近战距离起步"), StartCharge(Scene, -1270.0f)))
		{
			return false;
		}

		const auto& Units = Scene.Sim.GetUnits();
		const FVector2f Start = Units.Pos2D[0];
		bool bAttacked = false;
		for (int32 Step = 0; Step < 60; ++Step)
		{
			Scene.Step(1);
			FWSFTacticalStatus Status;
			if (!Scene.Sim.GetTacticalStatus(Scene.Id, 0, Status) || !Start.Equals(Units.Pos2D[0], 0.1f))
			{
				AddError(FString::Printf(TEXT("第 %d 步，已在近战范围内的骑兵未能驻留"), Step + 1));
				return false;
			}
			bAttacked |= Status.Move == EWSFBehaviorMove::Charge && Status.ExecutedMove == EWSFBehaviorMove::Hold
				&& Status.ExecutedAttack == EWSFBehaviorAttack::Melee && Status.ExecutedTarget == 1;
		}
		TestTrue(TEXT("原地近战并造成伤害"), bAttacked && Units.Health[1] < Scene.Enemy.MaxHealth);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeBlocked, "WarSim.M2.Battle.Tactics.ChargeBlocked", Flags)

	bool FChargeBlocked::RunTest(const FString&)
	{
		FScene Scene;
		if (!TestTrue(TEXT("建立途中断路场景"), StartCharge(Scene)))
		{
			return false;
		}

		auto& Sim = Scene.Sim;
		const auto& Field = Sim.GetBattleField();
		const auto& Units = Sim.GetUnits();
		Scene.Step(8);
		TestTrue(TEXT("封路前已加速"), Units.Vel2D[0].X > 300.0f);

		// 只封移动通道，保留视野和冲锋意图。刹车时允许惯性向前，不能回追封路瞬间的自身位置。
		const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f(-800, 0),
			FVector2f(20, 1800), 0, -100, 300, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement));
		const auto Handle = Sim.GetObstacleFieldMutable().AddObstacle(Field, Wall);
		bool bReversed = false;
		for (int32 Step = 0; Step < 48; ++Step)
		{
			const float Before = Units.Pos2D[0].X;
			Scene.Step(1);
			bReversed |= Units.Pos2D[0].X < Before - 0.01f;
		}
		FWSFTacticalStatus Status;
		TestTrue(TEXT("受阻时保留目标并稳定停下"), Sim.GetTacticalStatus(Scene.Id, 0, Status)
			&& Status.TargetUnit == 1 && Status.Move == EWSFBehaviorMove::Charge
			&& Status.ExecutedMove == EWSFBehaviorMove::Hold && Units.Vel2D[0].SizeSquared() < 1.0f);
		TestTrue(TEXT("无路时不反向冲锋，也不穿墙攻击"), !bReversed && Units.Pos2D[0].X < -892.0f
			&& Units.Health[1] == Scene.Enemy.MaxHealth);

		Sim.GetObstacleFieldMutable().SetObstacleEnabled(Field, Handle, false);
		Scene.Step(1);
		TestTrue(TEXT("直达恢复后无须等待重算"), Units.Vel2D[0].X > 0.0f);
		Scene.Step(50);
		TestTrue(TEXT("恢复冲锋并造成伤害"), Units.Health[1] < Scene.Enemy.MaxHealth);
		return true;
	}

	/** 原军团补员必须沿用共享授权。阵亡后保留原编制号，个人修饰及未到期的攻击冷却不传给新兵。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupStrength, "WarSim.M2.Battle.Tactics.Strength", Flags)

	bool FGroupStrength::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		const auto Id = Scene.Id;
		Scene.Troop.MaxHealth = 175.0f;
		Scene.Troop.CollisionRadius = 48.0f;
		if (!TestTrue(TEXT("以最后一名成员领队"), Scene.Start() && Scene.Configure() && Sim.SetGroupLeader(Id, 5)))
		{
			return false;
		}

		const auto& Squad = Sim.GetSquads()[0];
		const auto& Units = Sim.GetUnits();
		const auto Before = Units.Pos2D;
		const auto Leader = Squad.MemberUnitIndices.Last();
		const int32 FirstNew = Units.NumUnits;
		const FGameplayTag Move = WSFTags::Capability::Move;
		const FGameplayTag Melee = WSFTags::Capability::Melee;
		FString Error;
		auto Stale = Id;
		++Stale.Generation;
		TestTrue(TEXT("过期句柄和整队移除都不改动战局"), !Sim.ChangeSquadStrength(Stale, 1, Error)
			&& !Sim.ChangeSquadStrength(Id, -6, Error) && !Sim.ChangeSquadStrength(Id, MAX_int32, Error)
			&& Units.NumUnits == FirstNew && Squad.AliveCount == 6);

		if (!TestTrue(TEXT("首名成员禁行，全队禁用近战，随后补入五人"),
			Sim.ChangeCapability(Id, 0, Move, EWSFCapabilityChange::Disable)
			&& Sim.ChangeCapability(Id, INDEX_NONE, Melee, EWSFCapabilityChange::Disable)
			&& Sim.ChangeSquadStrength(Id, 5, Error)))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("没有创建新军团或改写初始成员"), Sim.GetSquads().Num() == 2 && Units.NumUnits == FirstNew + 5
			&& Squad.AliveCount == 11 && Squad.InitialCount == 11 && Squad.MemberUnitIndices.Num() == 11);
		for (int32 I = 0; I < FirstNew; ++I)
		{
			TestTrue(TEXT("场上旧成员不瞬移"), Units.Pos2D[I] == Before[I]);
		}
		for (int32 I = FirstNew; I < Units.NumUnits; ++I)
		{
			const int32 Member = I - FirstNew + 6;
			TestTrue(TEXT("增援使用同兵种的初始数值与独立的个人状态"), Units.Health[I] == Scene.Troop.MaxHealth
				&& Units.Radius[I] == Scene.Troop.CollisionRadius && Units.Pos2D[I] == Units.PrevPos2D[I]
				&& Sim.IsCapabilityEnabled(Id, Member, Move) && !Sim.IsCapabilityEnabled(Id, Member, Melee));
			for (int32 J = 0; J < I; ++J)
			{
				TestTrue(TEXT("同批援军和原有单位之间没有重叠"),
					FVector2f::DistSquared(Units.Pos2D[I], Units.Pos2D[J]) >= FMath::Square(Units.Radius[I] + Units.Radius[J]));
			}
		}
		TestTrue(TEXT("解除全队禁用仍保留个人禁行"), Sim.ChangeCapability(Id, INDEX_NONE, Melee, EWSFCapabilityChange::Enable)
			&& Sim.IsCapabilityEnabled(Id, 10, Melee) && !Sim.IsCapabilityEnabled(Id, 0, Move));

		const float Morale = Squad.CurrentMorale;
		FWSFTacticalStatus Status;
		TestTrue(TEXT("从编制末端减员，跳过领袖并压紧槽位"), Sim.ChangeSquadStrength(Id, -6, Error)
			&& Squad.AliveCount == 5 && Squad.InitialCount == 11 && Units.SlotIndexInSquad[Leader] == 4
			&& Sim.GetTacticalStatus(Id, 5, Status) && Status.bLeaderSelf);
		TestTrue(TEXT("减员走阵亡结算，士气下降且不送出击杀"), !Units.bAlive[4] && !Units.bWithdrawn[4]
			&& Units.Health[4] == 0.0f && Units.AnimState[4] == EWSFUnitAnimState::Dead
			&& Squad.CurrentMorale < Morale && Sim.GetSquads()[1].KillCount == 0);
		TestTrue(TEXT("再次增援追加新编号，旧成员保持阵亡"), Sim.ChangeSquadStrength(Id, 1, Error)
			&& Squad.AliveCount == 6 && Squad.MemberUnitIndices.Last() == FirstNew + 5
			&& !Units.bAlive[4] && !Units.bAlive[FirstNew]);
		return true;
	}

	/** 空间预检拒绝整批增援，不能留下半批单位、破坏军令或提前消耗随机流。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupStrengthBlocked, "WarSim.M2.Battle.Tactics.StrengthBlocked", Flags)

	bool FGroupStrengthBlocked::RunTest(const FString&)
	{
		FScene Scene;
		FScene Control;
		if (!Scene.Start() || !Scene.Configure() || !Control.Start() || !Control.Configure())
		{
			return false;
		}
		auto& Sim = Scene.Sim;
		const auto& Field = Sim.GetBattleField();
		const auto& Units = Sim.GetUnits();
		const int32 Count = Units.NumUnits;
		const auto Box = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, FVector2f(-1400, 0),
			FVector2f(900, 900), 0, -100, 300);
		const auto Wall = Sim.GetObstacleFieldMutable().AddObstacle(Field, Box);
		FString Error;
		TestTrue(TEXT("被封住时拒绝且不留下单位"), !Sim.ChangeSquadStrength(Scene.Id, 5, Error)
			&& !Error.IsEmpty() && Units.NumUnits == Count && Sim.GetSquads()[0].AliveCount == 6);
		Sim.GetObstacleFieldMutable().SetObstacleEnabled(Field, Wall, false);
		TestTrue(TEXT("解除阻挡后落点和初始冷却与对照组一致"), Sim.ChangeSquadStrength(Scene.Id, 5, Error)
			&& Control.Sim.ChangeSquadStrength(Control.Id, 5, Error) && Units.Pos2D == Control.Sim.GetUnits().Pos2D
			&& Units.AttackCooldown == Control.Sim.GetUnits().AttackCooldown);
		return true;
	}

	/** 给领袖军团下令后，侧翼补员也要按整队最终站位检查净空。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupStrengthGoal, "WarSim.M2.Battle.Tactics.StrengthGoal", Flags)

	bool FGroupStrengthGoal::RunTest(const FString&)
	{
		FScene Scene;
		const FWSFSquadId Wing(3);
		Scene.Context.ParticipatingSquads.Add({Wing, FWSFFactionId(1), TEXT("Friend"), 1, FVector2f(-2400, 0), 0});
		Scene.Group->Squads.Add({Wing.Value, FVector2D(-900, 0), Scene.Layout});
		auto& Sim = Scene.Sim;
		if (!Scene.Start() || !Scene.Configure() || !Sim.RequestSquadMarch(Scene.Id, FVector2f::ZeroVector))
		{
			return false;
		}

		const auto& Field = Sim.GetBattleField();
		// 侧翼中心和新增环阵槽位都位于领袖身后，按实际进场方向放置障碍。
		const auto Back = Sim.GetUnits().Pos2D[0].GetSafeNormal();
		const auto Box = FWSFObstacleShape25D::MakeGroundRelativeBox(Field, Back * (900 + Scene.Layout->Spacing),
			FVector2f(20, 20), 0, -100, 300);
		const auto Wall = Sim.GetObstacleFieldMutable().AddObstacle(Field, Box);
		FString Error;
		TestTrue(TEXT("仅新增的侧翼槽位受阻，整批拒绝且主队军令保留"), !Sim.ChangeSquadStrength(Wing, 1, Error)
			&& Sim.GetSquads()[2].AliveCount == 1 && Sim.GetSquadMarch(Scene.Id));
		Sim.GetObstacleFieldMutable().SetObstacleEnabled(Field, Wall, false);
		TestTrue(TEXT("终点留出空间后侧翼可增援"), Sim.ChangeSquadStrength(Wing, 1, Error)
			&& Sim.GetSquads()[2].AliveCount == 2 && Sim.GetSquadMarch(Scene.Id));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroupLeaderLoss, "WarSim.M2.Battle.Tactics.LeaderLoss", Flags)

	bool FGroupLeaderLoss::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		Scene.Troop.MoveSpeed = 0.0f;
		Scene.Troop.AttackDamage = 0.0f;
		Scene.Enemy.AttackDamage = 10000.0f;
		Scene.Enemy.AttackInterval = 8.0f;
		Scene.Enemy.MoveSpeed = 0.0f;
		Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-1190, -270);
		if (!TestTrue(TEXT("敌方近战贴近原编制首位"), Scene.Start() && Scene.Configure() && Sim.StartCombat()))
		{
			return false;
		}
		Scene.Step(75);
		FWSFTacticalStatus Status;
		TestTrue(TEXT("领袖阵亡与主动卸任分开查询"), Sim.GetTacticalStatus(Scene.Id, 0, Status)
			&& !Status.bAlive && Status.Leader == EWSFLeaderState::Fallen && !Status.bLeaderSelf);
		TestTrue(TEXT("阵亡后保留原编制编号并压紧槽位"), Sim.GetTacticalStatus(Scene.Id, 1, Status)
			&& Status.Leader == EWSFLeaderState::Fallen && Sim.GetUnits().SlotIndexInSquad[1] == 0);
		auto* Column = NewObject<UWSFFormationProfile>();
		Column->Layout = EWSFSlotLayout::Column;
		TestTrue(TEXT("未推选继任者也能继续换阵"), Sim.SetSquadLayout(Scene.Id, Column)
			&& Sim.GetTacticalStatus(Scene.Id, 1, Status) && Status.Leader == EWSFLeaderState::Fallen);
		TestTrue(TEXT("拒绝死者接任，允许存活成员接管"), !Sim.SetGroupLeader(Scene.Id, 0)
			&& Sim.SetGroupLeader(Scene.Id, 1) && Sim.GetTacticalStatus(Scene.Id, 1, Status) && Status.bLeaderSelf);
		return true;
	}

	/** 从初始横向部署改为向北行进。观察每个逻辑步的真实朝向，归队后的站姿不能由最后一小步决定。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSlotFacingTest, "WarSim.M2.Battle.Tactics.SlotFacing", Flags)

	bool FSlotFacingTest::RunTest(const FString&)
	{
		FScene Scene;
		Scene.Layout->Layout = EWSFSlotLayout::Line;
		Scene.Troop.MaxAngularSpeed = 90.0f;
		Scene.Troop.AngularAcceleration = 270.0f;
		auto& Sim = Scene.Sim;
		if (!TestTrue(TEXT("启动横阵"), Scene.Start() && Scene.Configure()))
		{
			return false;
		}
		const auto& Units = Sim.GetUnits();
		const FVector2f Goal = Units.Pos2D[0] + FVector2f(0, 1100);
		if (!TestTrue(TEXT("向正 Y 轴行军"), Sim.RequestSquadMarch(Scene.Id, Goal)))
		{
			return false;
		}
		bool bLimited = true;
		bool bAtLimit = false;
		for (int32 Tick = 0; Tick < 360; ++Tick)
		{
			const auto Angles = Units.FacingRad;
			const auto Speeds = Units.AngularVelocity;
			Scene.Step(1);
			for (int32 I = 0; I < 6; ++I)
			{
				const float Speed = Units.AngularVelocity[I];
				const float Turn = WSFFloatMath::WrapAnglePi(Units.FacingRad[I] - Angles[I]);
				bLimited &= FMath::Abs(Speed) <= UE_HALF_PI + 0.0001f
					&& FMath::Abs(Speed - Speeds[I]) <= 1.5f * UE_PI * Dt + 0.0001f
					&& FMath::Abs(Turn - Speed * Dt) < 0.0001f
					&& FMath::Abs(WSFFloatMath::WrapAnglePi(Units.GetInterpolatedFacingRad(I, 0.5f) - Angles[I]) - Turn * 0.5f) < 0.0001f;
				bAtLimit |= FMath::Abs(Speed) >= UE_HALF_PI - 0.0001f;
			}
		}
		TestTrue(TEXT("确实达到转速上限，转身、刹停和中途换向均满足角速度及角加速度约束"), bLimited && bAtLimit);
		for (int32 I = 0; I < 6; ++I)
		{
			FWSFTacticalStatus Status;
			TestTrue(TEXT("抵达后领袖与全排成员共同面朝进场方向，静止无摆动"), Sim.GetTacticalStatus(Scene.Id, I, Status)
				&& FMath::Abs(Status.SlotFacingDegrees - 90.0f) < 0.1f
				&& FMath::Abs(Status.FacingDegrees - 90.0f) < 0.1f && FMath::Abs(Status.AngularSpeedDegrees) < 0.01f);
		}
		return true;
	}

	/** 环阵按实际槽位向外，自定义槽位跳过队内领袖。禁用转身只锁定该单位，不修改槽位规范。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCustomFacingTest, "WarSim.M2.Battle.Tactics.CustomFacing", Flags)

	bool FCustomFacingTest::RunTest(const FString&)
	{
		FScene Scene;
		auto& Sim = Scene.Sim;
		if (!Scene.Start() || !Scene.Configure())
		{
			return false;
		}
		Scene.Step(180);
		const auto& Units = Sim.GetUnits();
		for (int32 I = 1; I < 6; ++I)
		{
			FWSFTacticalStatus Status;
			if (!Sim.GetTacticalStatus(Scene.Id, I, Status))
			{
				return false;
			}
			const auto Radius = FVector2f(Status.Slot - Status.LeaderPosition);
			TestTrue(TEXT("环阵成员背向圆心警戒"), FMath::Abs(WSFFloatMath::WrapAnglePi(
				Units.FacingRad[I] - WSFFloatMath::Atan2Rad(Radius.Y, Radius.X))) < 0.01f);
		}

		auto* Custom = NewObject<UWSFFormationProfile>();
		Custom->Layout = EWSFSlotLayout::Custom;
		Custom->CustomSlots = {{0, -400}, {0, -200}, {0, 200}, {0, 400}, {-200, 0}};
		Custom->CustomFacingDegrees = {90.0f};
		FString Error;
		TestFalse(TEXT("拒绝缺少部分槽位朝向的配置"), Custom->Validate(Error));
		Custom->CustomFacingDegrees = {-90, -45, 45, 90, 180};
		const float Original = Units.FacingRad[1];
		if (!TestTrue(TEXT("禁用第一名随员转身并切换为自定义阵型"),
			Sim.ChangeCapability(Scene.Id, 1, WSFTags::Capability::Turn, EWSFCapabilityChange::Disable)
			&& Sim.SetSquadLayout(Scene.Id, Custom)))
		{
			return false;
		}
		Scene.Step(180);
		FWSFTacticalStatus First, Second;
		TestTrue(TEXT("禁用时保留身体朝向，其他成员正常归槽"), Sim.GetTacticalStatus(Scene.Id, 1, First)
			&& Sim.GetTacticalStatus(Scene.Id, 2, Second) && Units.FacingRad[1] == Original
			&& FMath::Abs(First.SlotFacingDegrees + 90.0f) < 0.01f && FMath::Abs(Second.FacingDegrees + 45.0f) < 0.1f);
		return true;
	}

	/** 使用静止双方排除移动、追击和冲锋。扇区外只允许转身，转到扇区内才准扣血或生成弹丸。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FAttackArcTest, "WarSim.M2.Battle.Tactics.AttackArc", Flags)

	bool FAttackArcTest::RunTest(const FString&)
	{
		for (const bool bRanged : {false, true})
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(bRanged ? -2200 : -1550, 0);
			Scene.Troop.MoveSpeed = Scene.Enemy.MoveSpeed = 0;
			Scene.Troop.BehaviorProfile = nullptr;
			Scene.Troop.AttackArcDegrees = 60;
			Scene.Troop.MaxAngularSpeed = 90;
			Scene.Troop.AngularAcceleration = 180;
			Scene.Enemy.AttackDamage = 0;
			if (bRanged)
			{
				Scene.Troop.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
				Scene.Troop.AttackRange = 1000;
			}
			auto& Sim = Scene.Sim;
			if (!Scene.Start() || !Sim.StartCombat())
			{
				return false;
			}
			const auto& Units = Sim.GetUnits();
			Scene.Step(20);
			TestTrue(TEXT("背后目标在距离内，尚未进入扇区时无伤害、弹丸或攻击冷却"),
				Units.AttackCooldown[0] == 0 && Units.Health[1] == Scene.Enemy.MaxHealth && Sim.GetProjectiles().IsEmpty()
				&& FMath::Abs(Units.FacingRad[0]) > 0.01f);
			for (int32 I = 0; I < 100 && Units.AttackCooldown[0] == 0; ++I)
			{
				Scene.Step(1);
			}
			TestTrue(TEXT("转入半角 30 度内才能出手"), Units.AttackCooldown[0] > 0
				&& FMath::Abs(Units.FacingRad[0]) >= FMath::DegreesToRadians(149.99f)
				&& (bRanged ? !Sim.GetProjectiles().IsEmpty() : Units.Health[1] < Scene.Enemy.MaxHealth));
		}
		return true;
	}

	/** 同一把武器从三个方向命中。受击者每步最多旋转很小的角度，军团锚点的朝向不应代替身体。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectionalHitTest, "WarSim.M2.Battle.Tactics.DirectionalHit", Flags)

	bool FDirectionalHitTest::RunTest(const FString&)
	{
		float PreviousMorale = MAX_FLT;
		for (const int32 Facing : {180, 90, 0})
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			Scene.Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(-1250, 0);
			Scene.Context.ParticipatingSquads[1].InitialFacingYaw = Facing;
			Scene.Troop.MoveSpeed = Scene.Enemy.MoveSpeed = 0;
			Scene.Enemy.MaxAngularSpeed = 1;
			Scene.Enemy.Armor = 0;
			Scene.Troop.AttackDamage = 20;
			Scene.Troop.AttackInterval = 0.1f;
			auto& Sim = Scene.Sim;
			if (!Scene.Start() || !Sim.StartCombat())
			{
				return false;
			}
			// 开局随机冷却最多为攻击间隔的 35%，两帧内必定首次出手且不可能第二次出手。
			Scene.Step(2);
			const float Damage = Scene.Enemy.MaxHealth - Sim.GetUnits().Health[1];
			TestTrue(TEXT("正面、正侧方与正背后按规则倍率扣血"), FMath::Abs(Damage - (Facing == 180 ? 20.0f : Facing == 90 ? 22.4f : 25.0f)) < 0.01f);
			const float Morale = Sim.GetSquads()[1].CurrentMorale;
			TestTrue(TEXT("同等条件下侧击和背击的士气损失逐级增加"), Morale < PreviousMorale);
			PreviousMorale = Morale;
		}
		return true;
	}
	/** 固定受击者身体朝向，观察同一武器的首次命中。分别核对防区边线、受击方覆盖和逐项继承。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDefenseOverrideTest, "WarSim.M2.Battle.Tactics.DirectionalDefense", Flags)

	bool FDefenseOverrideTest::RunTest(const FString&)
	{
		const auto Check = [this](float Facing, bool bLight, float ExpectedScale, float ExpectedShock, bool bFatal = false)
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			auto& Victim = Scene.Context.ParticipatingSquads[1];
			Victim.DeployOffset2D = FVector2f(-1250, 0);
			Victim.InitialFacingYaw = Facing;
			Scene.Troop.MoveSpeed = Scene.Enemy.MoveSpeed = 0;
			Scene.Troop.AttackDamage = 20;
			Scene.Troop.AttackInterval = 0.1f;
			Scene.Troop.FlankDamageMultiplier = Scene.Troop.RearDamageMultiplier = 3.0f;
			Scene.Enemy.Armor = 0;
			Scene.Enemy.MaxHealth = bFatal ? 10.0f : 100.0f;
			Scene.Enemy.BehaviorProfile = Scene.Behavior;
			Scene.Group->LeaderSquadNumber = 2;
			Scene.Group->Squads[0].SquadNumber = 2;
			auto* Rules = NewObject<UWSFBattleRuleConfig>();
			Rules->FlankDamageMultiplier = 1.3f;
			Rules->RearMoraleShockMultiplier = 2.5f;
			Scene.Context.RuleConfigOverride = Rules;
			if (bLight)
			{
				// 侧面伤害与背面士气留空。其余两项只取受击者兵种，攻击方配置不参与。
				Scene.Enemy.RearDamageMultiplier = 1.6f;
				Scene.Enemy.FlankMoraleShockMultiplier = 1.7f;
			}
			else
			{
				Scene.Enemy.FlankDamageMultiplier = 1.0f;
				Scene.Enemy.RearDamageMultiplier = 1.1f;
				Scene.Enemy.FlankMoraleShockMultiplier = 0.0f;
				Scene.Enemy.RearMoraleShockMultiplier = 0.5f;
			}
			auto& Sim = Scene.Sim;
			if (!TestTrue(TEXT("锁定受击者转身且不干预攻击者"), Scene.Start() && Scene.Configure()
				&& Sim.ChangeCapability(FWSFSquadId(2), 0, WSFTags::Capability::Turn, EWSFCapabilityChange::Disable)
				&& Sim.StartCombat()))
			{
				return;
			}
			for (int32 I = 0; I < 2 && Sim.GetUnits().Health[1] == Scene.Enemy.MaxHealth; ++I)
			{
				Scene.Step(1);
			}
			const float Damage = Scene.Enemy.MaxHealth - Sim.GetUnits().Health[1];
			const float Shock = Scene.Enemy.BaseMorale - Sim.GetSquads()[1].CurrentMorale;
			TestTrue(FString::Printf(TEXT("朝向 %.0f 度，伤害 %.3f，额外士气损失 %.3f"), Facing, Damage, Shock),
				FMath::IsNearlyEqual(Damage, FMath::Min(20.0f * ExpectedScale, Scene.Enemy.MaxHealth), 0.001f)
				&& FMath::IsNearlyEqual(Shock, 0.55f * ExpectedShock + (bFatal ? 5.8f * FMath::Max(1.0f, ExpectedShock) : 0.0f), 0.001f));
		};

		// 来源位于受击者的世界 -X 方向。受击者左右转向时，两条边线都应闭合且对称。
		for (float Sign : {-1.0f, 1.0f})
		{
			Check(Sign * 120.0f, true, 1.0f, 0.0f);
			Check(Sign * 119.0f, true, 1.3f, 1.7f);
			Check(Sign * 61.0f, true, 1.3f, 1.7f);
			Check(Sign * 60.0f, true, 1.6f, 2.5f);
		}
		Check(90.0f, false, 1.0f, 0.0f);
		Check(0.0f, false, 1.1f, 0.5f);
		// 正面和免侧击冲击的兵种都不能免除基础阵亡损失，背面阵亡仍按对应冲击倍率结算。
		Check(180.0f, false, 1.0f, 0.0f, true);
		Check(90.0f, false, 1.0f, 0.0f, true);
		Check(0.0f, true, 1.6f, 2.5f, true);
		return true;
	}

	/** 用实际近战命中验证前后开角、举盾和侧面余角。同一受击条件下只改变受击方配表和身体朝向。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDefenseArcTest, "WarSim.M2.Battle.Tactics.DefenseArcs", Flags)

	bool FDefenseArcTest::RunTest(const FString&)
	{
		const auto Check = [this](float Front, float Rear, float Bearing, float ExpectedDamage, float ExpectedShock)
		{
			FScene Scene;
			Scene.Context.ParticipatingSquads[0].InitialSoldierCount = 1;
			auto& Victim = Scene.Context.ParticipatingSquads[1];
			Victim.DeployOffset2D = FVector2f(-1250, 0);
			// 攻击来源在世界 -X。将指定来向转换为受击者的部署偏航，左右两侧均覆盖。
			Victim.InitialFacingYaw = 180.0f - Bearing;
			Scene.Troop.MoveSpeed = Scene.Enemy.MoveSpeed = 0.0f;
			Scene.Troop.AttackDamage = 20.0f;
			Scene.Troop.AttackInterval = 0.1f;
			Scene.Enemy.Armor = 0.0f;
			Scene.Enemy.FrontDefenseArcDegrees = Front;
			Scene.Enemy.RearDefenseArcDegrees = Rear;
			Scene.Enemy.FlankDamageMultiplier = 1.2f;
			Scene.Enemy.RearDamageMultiplier = 1.5f;
			Scene.Enemy.FlankMoraleShockMultiplier = 2.0f;
			Scene.Enemy.RearMoraleShockMultiplier = 3.0f;
			Scene.Enemy.Capabilities.AddTag(WSFTags::Capability::Shield);
			auto* Shield = NewObject<UWSFBehaviorProfile>();
			auto& Hold = Shield->Rules.AddDefaulted_GetRef();
			Hold.Name = TEXT("Defend");
			Hold.Move = EWSFBehaviorMove::Hold;
			Hold.Attack = EWSFBehaviorAttack::Shield;
			Scene.Enemy.BehaviorProfile = Shield;
			Scene.Group->LeaderSquadNumber = 2;
			Scene.Group->Squads[0].SquadNumber = 2;
			auto& Sim = Scene.Sim;
			if (!TestTrue(TEXT("受击者原地举盾"), Scene.Start() && Scene.Configure()
				&& Sim.ChangeCapability(FWSFSquadId(2), 0, WSFTags::Capability::Turn, EWSFCapabilityChange::Disable)
				&& Sim.StartCombat()))
			{
				return;
			}
			for (int32 I = 0; I < 2 && Sim.GetUnits().Health[1] == Scene.Enemy.MaxHealth; ++I)
			{
				Scene.Step(1);
			}
			const float Damage = Scene.Enemy.MaxHealth - Sim.GetUnits().Health[1];
			const float Shock = Scene.Enemy.BaseMorale - Sim.GetSquads()[1].CurrentMorale;
			TestTrue(FString::Printf(TEXT("前 %.0f° 后 %.0f°，来向 %.0f°，伤害 %.3f，士气损失 %.3f"),
				Front, Rear, Bearing, Damage, Shock), FMath::IsNearlyEqual(Damage, ExpectedDamage, 0.001f)
				&& FMath::IsNearlyEqual(Shock, ExpectedShock, 0.001f));
		};

		// 160 度正面、80 度背面，剩余左右各 60 度。正面举盾减伤，其余方向仍有方向惩罚。
		for (float Sign : {-1.0f, 1.0f})
		{
			Check(160, 80, Sign * 80, 12, 0);
			Check(160, 80, Sign * 81, 24, 1.1f);
			Check(160, 80, Sign * 139, 24, 1.1f);
			Check(160, 80, Sign * 140, 30, 1.65f);
			Check(90, 140, Sign * 80, 24, 1.1f);
			Check(90, 140, Sign * 110, 30, 1.65f);
		}
		Check(180, 180, 90, 12, 0);
		Check(0, 0, 0, 24, 1.1f);
		Check(0, 0, 180, 24, 1.1f);
		Check(360, 0, 180, 12, 0);
		Check(0, 360, 0, 30, 1.65f);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

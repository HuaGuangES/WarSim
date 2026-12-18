// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFMarchTestScene.h"
#include "Misc/AutomationTest.h"

/**
 * @file WSFMarchTacticsTest.cpp
 * @brief 从插件内的行军对照场读取编组。测试不直接修改仿真状态，确保调试面板不参与规则计算。
 */
namespace WSFMarchTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchTacticsTest, "WarSim.M3.Navigation.TacticalOverlay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchTacticsTest::RunTest(const FString& Parameters)
	{
		using WSFMarchSandbox::FTacticalView;
		FTestScene Lab;
		if (!TestTrue(TEXT("行军默认装配领袖与调试读数"), Lab.Initialize() && FTacticalView(*Lab.Scene).Focus()
			&& Lab.Sim().GetSquads().Num() == 2))
		{
			return false;
		}

		FWSFScenarioOptions Setup;
		auto ReadTrace = [&](bool bObserve, TArray<FVector2f>& Trace)
		{
			if (!Lab.Scene->RestartScenario(Setup))
			{
				return false;
			}
			const auto Id = Lab.Scene->GetPrimarySquad();
			for (int32 Step = 0; Step < 60; ++Step)
			{
				if ((Step == 20 && !Lab.Scene->SetLeader(Id, 1)) || (Step == 40 && !Lab.Scene->SetLeader(Id, INDEX_NONE))
					|| !Lab.Scene->StepOnce())
				{
					return false;
				}
				if (bObserve)
				{
					const FTacticalView View(*Lab.Scene);
					const int32 Expected = Step < 20 ? 0 : Step < 40 ? 1 : INDEX_NONE;
					if (!View.Focus() || View.Members.Num() != 6 || View.Leader != Expected
						|| View.NextLeader() != Expected + 1 || View.Focus()->bLeaderSelf
						|| View.IntentLabel().IsEmpty() || View.LeaderLabel().IsEmpty()
						|| View.ConditionLabel().IsEmpty() || View.ExecutionLabel().IsEmpty()
						|| View.Focus()->RuleIndex == INDEX_NONE || View.Focus()->DecisionFrame < View.Focus()->SinceFrame)
					{
						return false;
					}
				}
				Trace.Append(Lab.Sim().GetUnits().Pos2D);
			}
			return true;
		};
		TArray<FVector2f> Plain, Observed;
		TestTrue(TEXT("行军途中支持换帅和卸任"), ReadTrace(false, Plain));
		TestTrue(TEXT("面板随主军团的领袖和观察对象切换"), ReadTrace(true, Observed));
		TestTrue(TEXT("连续读取面板不改变任何单位的轨迹"), !Plain.IsEmpty() && Plain == Observed);
		TestTrue(TEXT("重开后恢复原有编队"), Lab.Scene->RestartScenario({}) && FTacticalView(*Lab.Scene).Leader == 0);
		return true;
	}
	/** 按实图指定远端集结点。检测成员过门后的真实入槽和能力差异，避免只检查规则名或标记颜色。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchTacticsFieldTest, "WarSim.M3.Navigation.TacticalField",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchTacticsFieldTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}
		// 本例只比较通行性，用运行时副本关闭自动接敌，避免行军被另一项实验的交战阶段打断。
		Lab.Scene->Preset = DuplicateObject(Lab.Scene->Preset.Get(), Lab.Scene);
		Lab.Scene->Preset->TacticalContactDistance = 0.0f;
		const FVector2D Far = Lab.Scene->GetMarchProgress(Lab.Scene->GetPrimarySquad()).Goal;
		FWSFScenarioOptions Setup;
		for (const auto& Troop : Lab.Troops)
		{
			Setup.TroopRow = Troop;
			if (!TestTrue(TEXT("四种兵种均可使用同一份编组"), Lab.Scene->RestartScenario(Setup)))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			const auto Squad = Lab.Scene->GetPrimarySquad();
			if (!TestTrue(TEXT("原远端目标仍可指定"), Lab.Scene->RequestMarch(Squad, Far)))
			{
				return false;
			}
			for (int32 I = 0; I < 2400 && Lab.Scene->GetMarchProgress(Squad).Status != EWSFMarchStatus::Arrived; ++I)
			{
				if (!Lab.Scene->StepOnce())
				{
					return false;
				}
			}
			const auto Progress = Lab.Scene->GetMarchProgress(Squad);
			if (!TestTrue(*FString::Printf(TEXT("%s 通过门后按环阵全员入槽，实际 %d/%d"), *Troop.ToString(),
				Progress.Arrived, Progress.Total), Progress.Arrived == 6))
			{
				const auto* March = Lab.Sim().GetSquadMarch(Squad);
				for (const auto& Member : March->GetMembers())
				{
					AddInfo(FString::Printf(TEXT("单位 %d 在 %s，目标 %s，路点 %d/%d"), Member.UnitIndex,
						*Member.Position.ToString(), *(March->GetGoal() + Member.Offset).ToString(), Member.Next, Member.Route.Waypoints.Num()));
				}
			}
		}
		return true;
	}
	/** 兵种行固定行为。全部通过正式场景入口开战，避免只验证资产存在。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchTacticsCombatTest, "WarSim.M3.Navigation.TacticalCombat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchTacticsCombatTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}
		FWSFScenarioOptions Setup;
		for (int32 Type = 0; Type < 4; ++Type)
		{
			Setup.TroopRow = Lab.Troops[Type];
			if (!Lab.Scene->RestartScenario(Setup))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			const auto Squad = Lab.Scene->GetPrimarySquad();
			const auto* Row = Lab.Scene->GetActivePreset()->TroopTable->FindRow<FWSFTroopTableRow>(Setup.TroopRow, TEXT("TacticalCombat"));
			TestTrue(TEXT("行为来自当前兵种，队伍不可覆盖"), Row && Row->BehaviorProfile
				&& Lab.Scene->GetBehaviorProfile(Squad) == Row->BehaviorProfile.Get());
			if (!TestTrue(TEXT("编组自动行军，尚未接敌"), !Lab.Scene->GetBattle()->IsBattlePaused()
				&& Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment))
			{
				return false;
			}
			for (int32 I = 0; I < 2400 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
			{
				if (!Lab.Scene->StepOnce())
				{
					return false;
				}
			}
			if (!TestTrue(TEXT("单步接敌自动开战并保持手动暂停"), Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive
				&& Lab.Scene->GetBattle()->IsBattlePaused() && !Lab.March()))
			{
				return false;
			}
			const int64 ContactFrame = Lab.Frame();
			bool bUsed = false;
			for (int32 I = 0; I < 90 && !bUsed; ++I)
			{
				for (int32 Member = 1; Member < 6; ++Member)
				{
					FWSFTacticalStatus Status;
					if (!Lab.Scene->GetTacticalStatus(Squad, Member, Status) || Status.TargetUnit == INDEX_NONE)
					{
						continue;
					}
					switch (Type)
					{
					case 0: bUsed |= Status.Attack == EWSFBehaviorAttack::Shield; break;
					case 1: bUsed |= Status.Move == EWSFBehaviorMove::Charge; break;
					case 2: bUsed |= Status.Attack == EWSFBehaviorAttack::Brace; break;
					case 3: bUsed |= Status.Attack == EWSFBehaviorAttack::Ranged && !Lab.Sim().GetProjectiles().IsEmpty(); break;
					}
				}
				if (!bUsed && !Lab.Scene->StepOnce())
				{
					break;
				}
			}
			TestTrue(*FString::Printf(TEXT("%s 的固有行为触发对应特有能力"), *Setup.TroopRow.ToString()), bUsed);

			// 不操作、正常倍率下留出看规则与下第二道军令的时间。既检查双方还在交战，
			// 也检查实际伤害，避免用暂停、无敌或不接战来满足观察时长。
			auto* Battle = Lab.Scene->GetBattle();
			Battle->SetBattlePaused(false);
			const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
			const auto& Units = Lab.Sim().GetUnits();
			const auto& Squads = Lab.Sim().GetSquads();
			if (!TestTrue(TEXT("对手为独立的高体力、低攻击测试兵种"), Squads.Num() == 2
				&& Squads[1].TroopRowName == TEXT("WoodenDummy") && !Squads[1].MemberUnitIndices.IsEmpty()
				&& Units.MaxHealth[Squads[1].MemberUnitIndices[0]] >= 1000.0f
				&& Units.AttackDamage[Squads[1].MemberUnitIndices[0]] <= 1.0f))
			{
				return false;
			}
			int32 CombatFrames = 0;
			const int32 ObservationFrames = FMath::RoundToInt(15.0f / Dt);
			while (CombatFrames < ObservationFrames && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive)
			{
				Battle->Tick(Dt);
				++CombatFrames;
			}
			TestTrue(*FString::Printf(TEXT("%s 接敌后可连续观察至少 15 秒"), *Setup.TroopRow.ToString()),
				Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive && !Battle->IsBattlePaused()
				&& Squads.Num() == 2 && Squads[0].AliveCount >= 5 && Units.bAlive[Squads[0].MemberUnitIndices[0]]
				&& !Squads[0].bIsRouting && Squads[1].AliveCount > 0 && !Squads[1].bIsRouting);
			bool bDamaged = false;
			for (int32 Unit = 0; Unit < Units.NumUnits; ++Unit)
			{
				bDamaged |= Units.Health[Unit] < Units.MaxHealth[Unit];
			}
			TestTrue(TEXT("观察期间发生真实交手"), bDamaged);
			// 只记录整段交战的持续时间，不将某一帧的胜负固化为兵种平衡约定。
			const int32 Limit = FMath::CeilToInt(Lab.Sim().GetRuleConfig()->MaxBattleDurationSeconds / Dt);
			while (CombatFrames < Limit && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive)
			{
				Battle->Tick(Dt);
				++CombatFrames;
			}
			AddInfo(FString::Printf(TEXT("%s 接敌后交战 %.1f 秒，双方在场 %d / %d"), *Setup.TroopRow.ToString(),
				(Lab.Frame() - ContactFrame) * Dt, Squads[0].AliveCount, Squads[1].AliveCount));
		}
		return true;
	}

	/** 在同一局里反复增减人数。军令、地图交互和已发生的伤亡均应保留，暂停时也能立即查看新编制。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFLiveRosterTest, "WarSim.M3.Navigation.LiveRoster",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFLiveRosterTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize() || !Lab.March() || !Lab.ToggleGate(0))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		auto* Battle = Scene.GetBattle();
		const auto Session = Battle->GetSessionRevision();
		const auto Id = Scene.GetPrimarySquad();
		const auto Goal = Lab.March()->GetGoal();
		const auto& Units = Lab.Sim().GetUnits();
		const auto& Squad = Lab.Sim().GetSquads()[0];
		const int32 FirstNew = Units.NumUnits;
		const int32 Initial = Squad.AliveCount;
		for (int32 I = 0; I < 60; ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		Battle->SetBattlePaused(true);
		const auto Frame = Lab.Frame();
		const auto Position = Units.Pos2D[0];
		if (!TestTrue(TEXT("行军途中补入五名同兵种成员"), Scene.SetPrimarySquadSize(Initial + 5)))
		{
			AddError(Scene.LastMessage);
			return false;
		}
		TestTrue(TEXT("原军令不丢失，暂停期间路径已包含新兵"), Lab.March() && Lab.March()->GetGoal() == Goal
			&& Lab.Members().Num() == Initial + 5 && Lab.Members().Last().UnitIndex == FirstNew + 4);
		TestTrue(TEXT("不重开、不推进时钟、不改变门和原成员位置"), Battle->GetSessionRevision() == Session
			&& Scene.GetPrimarySquad() == Id && Battle->IsBattlePaused() && Lab.Frame() == Frame
			&& Scene.GetGates()[0].bClosed && Units.Pos2D[0] == Position);
		TestTrue(TEXT("恢复摆放人数按原军团减员，保留阵亡记录"), Scene.SetPrimarySquadSize(INDEX_NONE)
			&& Scene.Options.PrimarySquadSize == INDEX_NONE && Lab.Members().Num() == Initial && !Units.bAlive[FirstNew]);
		TestTrue(TEXT("继续单步后仍在同一条路线上"), Scene.StepOnce() && Lab.Frame() == Frame + 1
			&& Lab.March() && Lab.March()->GetGoal() == Goal && Units.Pos2D[0] != Position);

		for (int32 I = 0; I < 2000 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		const int64 CombatFrame = Lab.Frame();
		if (!TestTrue(TEXT("接敌后下达后撤令"), Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive
			&& Scene.RequestMarch(Id, FVector2D(1800, 0))))
		{
			return false;
		}
		Battle->SetBattlePaused(false);
		const auto Health = Units.Health;
		const int32 NewIndex = Units.NumUnits;
		if (!TestTrue(TEXT("战中减员并补回"), Scene.SetPrimarySquadSize(Initial - 1) && Scene.SetPrimarySquadSize(Initial)))
		{
			AddError(Scene.LastMessage);
			return false;
		}
		TestTrue(TEXT("战中原位替补不复活死者，也不治疗其他队员或木傀儡"), !Units.bAlive[Initial - 1]
			&& Units.Health[0] == Health[0] && Units.Health[Initial] == Health[Initial]
			&& Squad.MemberUnitIndices.Last() == NewIndex && Units.bAlive[NewIndex]);
		TestTrue(TEXT("交战、运行状态和战中军令均保留"), Battle->GetSessionRevision() == Session && Lab.Frame() == CombatFrame
			&& !Battle->IsBattlePaused() && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive
			&& Lab.March() && Lab.March()->GetGoal() == FVector2f(1800, 0)
			&& Lab.Members().Num() == Initial && Lab.Members().Last().UnitIndex == NewIndex);
		Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		FWSFTacticalStatus Status;
		TestTrue(TEXT("新兵在下一步立即执行原军令"), Lab.Frame() > CombatFrame
			&& Scene.GetTacticalStatus(Id, Squad.MemberUnitIndices.Num() - 1, Status) && Status.bAlive && Status.bMarchOrdered);
		return true;
	}

	/** 通过正式重开入口改变主军团的编制。验证成员、动态槽位和调试列表都读取同一份编制。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMarchRosterTest, "WarSim.M3.Navigation.Roster",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFMarchRosterTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize() || Lab.Sim().GetSquads().Num() != 2)
		{
			return false;
		}
		const int32 DefaultCount = Lab.Sim().GetSquads()[0].InitialCount;
		const int32 Opponents = Lab.Sim().GetSquads()[1].InitialCount;
		const auto* Profile = Lab.Scene->GetBehaviorProfile(Lab.Scene->GetPrimarySquad());
		FWSFScenarioOptions Setup;
		for (const int32 Count : { 1, 3, 7, 12, 18 })
		{
			Setup.PrimarySquadSize = Count;
			if (!TestTrue(*FString::Printf(TEXT("部署 %d 人队伍"), Count), Lab.Scene->RestartScenario(Setup)))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			const auto Id = Lab.Scene->GetPrimarySquad();
			const auto& Squads = Lab.Sim().GetSquads();
			const WSFMarchSandbox::FTacticalView View(*Lab.Scene, Count - 1);
			TestTrue(TEXT("领袖包含在人数内，末名成员可观察"), View.Leader == 0 && View.Members.Num() == Count
				&& View.Focus() && View.Focus()->Member == Count - 1 && View.Profile == Profile);
			TestTrue(TEXT("人数只影响主军团，不改变对手或兵种"), Squads.Num() == 2 && Squads[0].InitialCount == Count
				&& Squads[1].InitialCount == Opponents && Lab.Members().Num() == Count);
			auto* Battle = Lab.Scene->GetBattle();
			const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
			for (int32 I = 0; I < 2400 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
			{
				Battle->Tick(Dt);
			}
			TestTrue(*FString::Printf(TEXT("%d 人编制可穿门接敌"), Count), Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive);
			TestTrue(TEXT("末名成员可以接任领袖"), Lab.Scene->SetLeader(Id, Count - 1)
				&& WSFMarchSandbox::FTacticalView(*Lab.Scene).Leader == Count - 1);
		}

		const uint64 Session = Lab.Scene->GetBattle()->GetSessionRevision();
		for (int32 Invalid : { 0, -2, MAX_int32 })
		{
			Setup.PrimarySquadSize = Invalid;
			TestTrue(TEXT("无效或放不下的编制保留原战局"), !Lab.Scene->RestartScenario(Setup) && Lab.Scene->IsReady()
				&& Session == Lab.Scene->GetBattle()->GetSessionRevision() && Lab.Scene->Options.PrimarySquadSize == 18);
		}
		TestTrue(TEXT("清空覆盖恢复原始摆放人数"), Lab.Scene->RestartScenario({})
			&& WSFMarchSandbox::ActiveMemberCount(*Lab.Scene) == DefaultCount);
		return true;
	}

	/** 重放 35 人纵队因阵型纵深过大而无法切换的目标。暂停时路线也必须和界面同帧更新。 */
	/** 复现大编制从门侧集结后穿门。按门轴投影测量实际位移，允许推挤产生少量回摆。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchPassageTest, "WarSim.M3.Navigation.LargeSquadPassage",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FMarchPassageTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Archer");
		Setup.PrimarySquadSize = 50;
		if (!TestTrue(TEXT("建立五十人弓兵队伍"), Lab.Initialize(true) && Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}

		auto& Scene = *Lab.Scene;
		const auto Squad = Scene.GetPrimarySquad();
		const auto Gate = Scene.GetGates()[0];
		const FVector2D Axis = Gate.Axis;
		FVector2D Forward(Axis.Y, -Axis.X);
		const FVector2D Start(Lab.Members()[0].Position);
		if (FVector2D::DotProduct(Start - Gate.Center, Forward) > 0.0)
		{
			Forward *= -1.0;
		}
		const auto Goal = Gate.Center + Forward * 2400.0;
		if (!TestTrue(TEXT("先在入口侧方集结"), Scene.RequestNearbyMarch(Squad,
			Gate.Center - Forward * 500.0 + Axis * 400.0)))
		{
			return false;
		}
		for (int32 I = 0; I < 1200 && !Lab.Arrived(); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
		}
		if (!TestTrue(TEXT("集结完成并指定门后目标"), Lab.Arrived() && Scene.RequestNearbyMarch(Squad, Goal)))
		{
			return false;
		}

		// 记录每人到达过的最前位置。离开出口后允许为恢复正式槽位转向，但不应再次穿回入口。
		TArray<double> Peak;
		Peak.Init(-TNumericLimits<double>::Max(), Lab.Sim().GetUnits().NumUnits);
		double Retreat = 0.0;
		int32 Parallel = 0;
		for (int32 I = 0; I < 1800 && !Lab.Arrived(); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
			int32 Inside = 0;
			for (const auto& Row : Lab.Members())
			{
				const auto Delta = FVector2D(Row.Position) - Gate.Center;
				const double Progress = FVector2D::DotProduct(Delta, Forward);
				double& Best = Peak[Row.UnitIndex];
				Best = FMath::Max(Best, Progress);
				if (Best <= 90.0 || Progress < -90.0)
				{
					Retreat = FMath::Max(Retreat, Best - Progress);
				}
				if (FMath::Abs(Progress) < 35.0 && FMath::Abs(FVector2D::DotProduct(Delta, Axis)) < Gate.Width * 0.5)
				{
					++Inside;
				}
			}
			Parallel = FMath::Max(Parallel, Inside);
		}
		TestTrue(*FString::Printf(TEXT("入口最大回摆 %.1f 厘米，不向队尾折返"), Retreat), Retreat < 100.0);
		TestTrue(TEXT("门宽足够时有多名成员并排通过"), Parallel >= 2);
		TestTrue(TEXT("穿门后全员恢复正式槽位"), Lab.Arrived() && Lab.Progress().Arrived == 50);

		// 队首进入门内、队尾尚未通过时反向改令。新军令可以主动折返，不能继承上一方向的等待状态。
		if (!Scene.RequestNearbyMarch(Squad, Gate.Center - Forward * 1800.0))
		{
			return false;
		}
		bool bReversed = false;
		for (int32 I = 0; I < 1800 && !Lab.Arrived(); ++I)
		{
			if (!Scene.StepOnce())
			{
				return false;
			}
			if (!bReversed && Lab.Members().ContainsByPredicate([&](const auto& Row)
			{
				return FVector2D::DotProduct(FVector2D(Row.Position) - Gate.Center, Forward) < -90.0;
			}))
			{
				bReversed = Scene.RequestNearbyMarch(Squad, Goal);
			}
		}
		TestTrue(TEXT("穿门途中可以反向改令并重新集结"), bReversed && Lab.Arrived() && Lab.Progress().Arrived == 50);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFFormationChangeTest, "WarSim.M3.Navigation.FormationChange",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFFormationChangeTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}
		for (const FName Troop : Lab.Troops)
		{
			FWSFScenarioOptions Setup;
			Setup.PrimarySquadSize = 35;
			Setup.TroopRow = Troop;
			if (!Lab.Scene->RestartScenario(Setup))
			{
				AddError(Lab.Scene->LastMessage);
				return false;
			}
			auto* Battle = Lab.Scene->GetBattle();
			const auto Squad = Lab.Scene->GetPrimarySquad();
			const auto& Choices = Lab.Scene->GetActivePreset()->FormationChoices;
			if (Choices.Num() != 3)
			{
				return false;
			}
			Battle->SetBattlePaused(true);
			for (int32 Stage = 0; Stage < 2; ++Stage)
			{
				if (Stage == 1 && (!Lab.Scene->BeginCombat() || !Lab.Scene->RequestNearbyMarch(Squad, FVector2D(-2700, 0))))
				{
					AddError(Lab.Scene->LastMessage);
					return false;
				}
				Battle->SetBattlePaused(true);
				const auto Positions = Lab.Sim().GetUnits().Pos2D;
				// 原记录中步兵在地图西侧切纵队被拒绝。这里保留同一点击点，检查后排不会伸出场外。
				if (Stage == 0 && Troop == TEXT("Infantry")
					&& !Lab.Scene->RequestNearbyMarch(Squad, FVector2D(-4400, -1600)))
				{
					AddError(Lab.Scene->LastMessage);
					return false;
				}
				const auto Frame = Lab.Frame();
				for (int32 I : {1, 2, 0})
				{
					const int32 Revision = Lab.Scene->Revision;
					if (!Lab.Scene->SetFormationProfile(Squad, Choices[I]) || Lab.Scene->Revision != Revision + 1
						|| Lab.Scene->GetFormationProfile(Squad) != Choices[I] || !Lab.March()
						|| Lab.Members().Num() != 35 || Lab.Sim().GetUnits().Pos2D != Positions || Lab.Frame() != Frame)
					{
						AddError(FString::Printf(TEXT("%s 阶段 %d 阵型 %d 切换失败，%s"), *Troop.ToString(), Stage, I, *Lab.Scene->LastMessage));
						return false;
					}
					for (const auto& Member : Lab.Members())
					{
						if (Member.Offset.Size() > 1500.0f || !Member.Route.Goal2D.Equals(Lab.March()->GetGoal() + Member.Offset, 0.01f))
						{
							AddError(TEXT("切阵后仍在沿用旧路线或队伍过长"));
							return false;
						}
					}
				}
			}
		}
		return true;
	}

	/** 按实际输入帧复演步兵增援、连续改令和原战斗时限之后的操作。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFRapidOrdersTest, "WarSim.M3.Navigation.RapidOrders",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFRapidOrdersTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("打开行军场景"), Lab.Initialize()))
		{
			return false;
		}

		// 复演连续补员至二十四人后快速更换目标的记录，包含被拒绝的落点。
		const int32 AddFrames[] = {382, 417, 444, 469, 504, 516, 530, 543, 557, 572, 611, 644, 660, 671, 684, 696, 708, 721};
		struct FOrder
		{
			int32 Frame;
			FVector2D Goal;
			bool bAccepted;
		};
		const FOrder Orders[] = {
			{908, {-600, 0}, false}, {978, {2200, -1500}, true}, {993, {2200, -1500}, true},
			{1027, {-1100, -600}, false}, {1046, {-1900, -700}, false}, {1077, {-2100, -500}, true},
			{1149, {-1100, -200}, false}, {1171, {-1400, 700}, false}, {1198, {-2200, 500}, true},
			{1229, {-3800, 0}, true}, {1252, {-3800, -1700}, false}, {1277, {-3000, -1000}, true},
			{1293, {-2800, -1600}, false}, {1308, {-3000, -2100}, false}, {1329, {-3600, -1400}, true},
			{1345, {-3700, -1400}, true}, {1361, {-3000, -1000}, true}, {1380, {-2800, 0}, true},
			{1395, {-2000, 100}, true}, {1408, {-1900, -700}, false}, {1422, {-2800, -2100}, false},
			{1433, {-2800, -2100}, false}, {1448, {-3200, -1900}, false}, {1459, {-3500, -1500}, true},
			{1474, {-2900, -800}, true}, {1487, {-2100, -700}, true}, {1501, {-2000, -300}, true},
			{1513, {-3400, -300}, true}, {1529, {-3900, -1200}, true}, {1555, {-2200, -2300}, false},
			{1570, {-1900, -700}, false}, {1583, {-2000, -300}, true}, {1597, {-2300, -100}, true},
			{1609, {-3100, -100}, true}, {1623, {-3600, -500}, true}, {1637, {-3600, -600}, true},
			{1652, {-2200, -700}, true}, {1665, {-2100, -500}, true}, {1679, {-2300, 100}, true},
			{1693, {-2600, 300}, true}, {1706, {-3200, 300}, true}, {1720, {-3700, 0}, true},
			{1734, {-4000, -1500}, false}, {1748, {-3300, -1800}, false}, {1760, {-2500, -1800}, false},
			{1776, {-2200, -1600}, false}, {1789, {-2000, -1600}, false}, {1803, {-2700, -2000}, false},
			{1817, {-3100, -2000}, false}, {1831, {-3400, -1800}, false}, {1845, {-3800, -2000}, false},
			{1858, {-4100, -2100}, false}, {1875, {-4100, -1800}, false}, {1889, {-4200, -1400}, false},
			{1902, {-4200, -1300}, false}, {1917, {-4000, -1200}, false}, {1934, {-3900, -800}, true},
			{1979, {-3900, 200}, true}, {2025, {3200, 100}, true}, {2041, {1000, 800}, false},
			{2054, {1000, 900}, false}, {2068, {800, 1100}, false}, {2082, {800, 1300}, false},
			{2095, {0, 1400}, false}, {2109, {-1600, 1300}, false}, {2122, {-1800, 1200}, true},
			{2136, {-2800, 1400}, true}, {2148, {-2800, 1400}, true}, {2163, {-3500, 1100}, true},
			{2175, {-4000, 200}, false}, {2190, {-3900, -400}, true}, {2204, {-3700, -800}, true},
			{2217, {-3500, -800}, true}, {2230, {-3200, 0}, true}, {2245, {-3000, 500}, true},
			{2284, {-3200, -200}, true}, {2311, {-4000, 0}, false}, {2337, {-2900, 600}, true},
			{2374, {-1900, 1000}, true}, {2433, {2700, -2200}, false}, {2455, {3400, -1300}, true},
			{2469, {3000, -700}, true}, {2483, {2000, -300}, true}, {2500, {1600, -300}, true},
			{2539, {3300, -2100}, false}, {2553, {3200, -2000}, false}, {2569, {3200, -2000}, false},
			{2581, {3200, -2000}, false}, {2597, {3200, -2000}, false}, {2611, {3200, -1700}, false},
			{2625, {3200, -1400}, true}, {2639, {3200, -1200}, true}, {2652, {3200, -1000}, true},
			{2666, {3300, -600}, true}, {2679, {3200, -300}, true}, {2692, {3100, 200}, true},
			{2704, {3000, 500}, true}, {2719, {2900, 800}, true}, {2733, {2900, 1100}, true},
			{2748, {2800, 1300}, true}, {2760, {2800, 1400}, true}, {2776, {2400, 1600}, false},
			{2791, {2100, 1200}, true}, {2802, {2000, 1000}, false}, {2817, {1700, 600}, false},
			{2831, {1700, 100}, true}, {2845, {1800, -300}, true}, {2861, {2000, -600}, false},
			{2875, {2400, -900}, true}, {2888, {2900, -800}, true}, {2901, {3100, -600}, true},
			{2914, {2700, 0}, true}, {2929, {2100, 400}, true}, {2942, {1100, 500}, false},
			{2955, {400, 700}, false}, {2971, {-1500, 200}, true}, {2985, {-2000, 200}, true},
			{2998, {-2100, 100}, true}
		};
		auto* Battle = Lab.Scene->GetBattle();
		const auto Squad = Lab.Scene->GetPrimarySquad();
		int32 Next = 0;
		int32 Added = 0;
		int32 Accepted = 0;
		int32 Snapped = 0;
		int32 Compact = 0;
		TArray<double> Durations;
		FWSFTacticalPathfinder25D Reference;
		FWSFTacticalRoute25D Single;
		// 记录中的布尔值是精确落点旧结果。交互入口可挽回原本无空间的军令，不能牺牲合法落点。
		for (int32 Frame = 0; Frame < 4000; ++Frame)
		{
			if (Added < UE_ARRAY_COUNT(AddFrames) && Frame == AddFrames[Added])
			{
				if (!Lab.Scene->SetPrimarySquadSize(7 + Added))
				{
					AddError(TEXT("补员失败"));
					return false;
				}
				++Added;
			}
			while (Next < UE_ARRAY_COUNT(Orders) && Orders[Next].Frame == Frame)
			{
				const FOrder& Order = Orders[Next++];
				const int32 Revision = Lab.Scene->Revision;
				const auto OldGoal = Lab.Progress().Goal;
				if (Next == 1 && (Lab.Scene->RequestMarch(Squad, Lab.Scene->GetGates()[0].Center
					+ Lab.Scene->GetGates()[0].Axis * Lab.Scene->GetGates()[0].Width) || Lab.Scene->Revision != Revision))
				{
					AddError(TEXT("精确军令不允许自动移位或缩阵"));
					return false;
				}
				const double Start = FPlatformTime::Seconds();
				if (!Lab.Scene->RequestNearbyMarch(Squad, Order.Goal))
				{
					if (Order.bAccepted || Lab.Scene->Revision != Revision || Lab.Progress().Goal != OldGoal)
					{
						AddError(FString::Printf(TEXT("第 %d 帧丢失原有军令"), Frame));
						return false;
					}
					continue;
				}
				Durations.Add((FPlatformTime::Seconds() - Start) * 1000.0);
				const auto* March = Lab.March();
				if (!March || Lab.Scene->Revision != Revision + 1
					|| FVector2D::Distance(Order.Goal, FVector2D(March->GetGoal())) > 2 * Lab.Field().CellSize)
				{
					AddError(TEXT("改令应只生效一次，落点不得超过两格"));
					return false;
				}
				const WSFMarchSandbox::FReadout View(*Lab.Scene);
				for (const auto& Member : March->GetMembers())
				{
					if (!Lab.Sim().GetObstacleField().IsFree(Lab.Field(), March->GetGoal() + Member.Offset, View.Navigation.Body))
					{
						AddError(TEXT("实际槽位不得进入障碍"));
						return false;
					}
					// 定期逐兵独立重算，确认批次缓存没有改变最短路径、代价和失败类型。
					if (Accepted % 10 == 0)
					{
						FWSFTacticalPathParams Params;
						Params.BodySpec = Lab.Sim().GetSquadMovementBody(Squad, Params.TerrainCosts);
						Reference.PlanRoute(Lab.Field(), Lab.Sim().GetObstacleField(), Member.Position,
							March->GetGoal() + Member.Offset, Params, Single);
						if (Single.Outcome != Member.Route.Outcome || Single.TotalCost != Member.Route.TotalCost
							|| Single.Waypoints != Member.Route.Waypoints)
						{
							AddError(FString::Printf(TEXT("第 %d 帧批量与独立寻路不一致"), Frame));
							return false;
						}
					}
				}
				++Accepted;
				Snapped += FVector2D(March->GetGoal()) != Order.Goal;
				Compact += March->IsCompact();
			}
			Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		}
		// 墙钟采样只用于定位慢指令，不给不同机器设置统一的毫秒门槛。
		if (!Durations.IsEmpty())
		{
			Durations.Sort();
			AddInfo(FString::Printf(TEXT("受理耗时中位 %.2f ms，最长 %.2f ms"), Durations[Durations.Num() / 2], Durations.Last()));
		}
		AddInfo(FString::Printf(TEXT("连续改令 %d 次，受理 %d 次，就近集结 %d 次，收紧阵型 %d 次"), Next, Accepted, Snapped, Compact));
		TestTrue(TEXT("补员和改令全部复演，收紧或吸附改善受理结果"), Added == 18 && Next == 118 && Accepted > 69 && Snapped > 0 && Compact > 0);
		TestTrue(TEXT("交战超过原时限仍能改令"), Lab.Frame() == 4000 && Lab.Sim().GetElapsedCombatSeconds() > 90
			&& Lab.Sim().GetRemainingCombatSeconds() < 0 && Lab.Scene->RequestNearbyMarch(Squad, FVector2D(-2100, 100)));
		return true;
	}

	/** 复演一次穿门、接敌、撤回后重新冲锋的操作。输入帧取自行军日志，测试本身不读取本地文件。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFChargeReplayTest, "WarSim.M3.Navigation.ChargeReplay",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFChargeReplayTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Cavalry");
		Setup.PrimarySquadSize = 11;
		if (!TestTrue(TEXT("建立十一人骑兵对照场"), Lab.Initialize() && Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}

		struct FOrder
		{
			int32 Frame;
			FVector2D Goal;
			bool bAccepted;
		};
		const FOrder Orders[] = {
			{63, {1500, -100}, false}, {70, {1500, -100}, false}, {139, {1200, 100}, false},
			{169, {1600, -100}, false}, {371, {2100, -1100}, true}, {546, {2100, -1100}, true},
			{615, {2400, 0}, true}, {712, {2900, -100}, true}, {735, {2300, 300}, true},
			{855, {3400, 0}, true}, {876, {3600, 200}, true}, {940, {4200, -100}, true},
			{1079, {2900, -300}, true}, {1114, {2400, -100}, true}, {1158, {2200, -600}, true},
			{1178, {1700, -200}, true}, {1196, {1800, 0}, true}, {1221, {1600, 700}, false}
		};

		// 分别跟踪同一军令内的转移和对同一目标的冲锋。换敌、接令或被击退时允许改变方向。
		struct FTrack
		{
			int32 Target = INDEX_NONE;
			FVector2f Delta = FVector2f::ZeroVector;
			int32 Reversals = 0;
		};
		const auto Squad = Lab.Scene->GetPrimarySquad();
		const auto& Units = Lab.Sim().GetUnits();
		const auto* Primary = Lab.Sim().GetSquads().FindByPredicate([Squad](const auto& Item) { return Item.SquadId == Squad; });
		if (!TestTrue(TEXT("主军团编制完整"), Primary && Primary->MemberUnitIndices.Num() == Setup.PrimarySquadSize))
		{
			return false;
		}
		const auto& Members = Primary->MemberUnitIndices;
		TArray<FTrack> Tracks;
		Tracks.SetNum(Members.Num());
		auto* Battle = Lab.Scene->GetBattle();
		const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
		int32 Next = 0;
		bool bReturned = false;
		bool bCharged = false;
		bool bAttacked = false;
		for (int32 Frame = 0; Frame < 2041; ++Frame)
		{
			if (Next < UE_ARRAY_COUNT(Orders) && Frame == Orders[Next].Frame)
			{
				const FOrder& Order = Orders[Next++];
				if (Lab.Frame() != Frame || Lab.Scene->RequestMarch(Squad, Order.Goal) != Order.bAccepted)
				{
					AddError(FString::Printf(TEXT("第 %d 帧的时钟或军令受理结果与记录不符"), Frame));
					return false;
				}
				if (Order.bAccepted)
				{
					Tracks.Init(FTrack{}, Members.Num());
				}
			}
			Battle->Tick(Dt);
			for (int32 Member = 0; Member < Members.Num(); ++Member)
			{
				FWSFTacticalStatus Status;
				if (!Lab.Scene->GetTacticalStatus(Squad, Member, Status))
				{
					return false;
				}
				FTrack& Track = Tracks[Member];
				const int32 Unit = Members[Member];
				bReturned |= Next == UE_ARRAY_COUNT(Orders) && Status.bLeaderSelf
					&& Units.Pos2D[Unit].Equals(FVector2f(1800, 0), 0.1f);
				bAttacked |= bCharged && Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
				const bool bCharge = Status.ExecutedMove == EWSFBehaviorMove::Charge && Status.TargetUnit != INDEX_NONE;
				if (Lab.Sim().GetPhase() != EWSFBattlePhase::CombatActive || Status.bStaggered
					|| (!Status.bMarchOrdered && !bCharge))
				{
					Track = {};
					continue;
				}

				const int32 Target = Status.bMarchOrdered ? INDEX_NONE : Status.TargetUnit;
				const FVector2f Delta = Units.Pos2D[Unit] - Units.PrevPos2D[Unit];
				bCharged |= bReturned && bCharge && Delta.SizeSquared() > 100.0f;
				// 忽略厘米以内的挤压修正和正常转弯。连续四步近乎原路折返才判为振荡。
				const bool bReverse = Track.Target == Target && Track.Delta.SizeSquared() > 1.0f
					&& Delta.SizeSquared() > 1.0f && FVector2f::DotProduct(Track.Delta.GetSafeNormal(), Delta.GetSafeNormal()) < -0.8f;
				Track.Reversals = bReverse ? Track.Reversals + 1 : 0;
				if (Track.Reversals >= 4)
				{
					AddError(FString::Printf(TEXT("第 %lld 帧，%d 号%s时连续四步反向"),
						Lab.Frame(), Member + 1, Status.bMarchOrdered ? TEXT("行军") : TEXT("冲锋")));
					return false;
				}
				Track.Target = Target;
				Track.Delta = Delta;
			}
		}
		TestTrue(TEXT("全部军令按时复演"), Next == UE_ARRAY_COUNT(Orders) && Lab.Frame() == 2041);
		TestTrue(TEXT("领袖抵达最后一次受理的撤回点"), bReturned);
		TestTrue(TEXT("归还自主行动权后重新冲锋并实际近战"), bCharged && bAttacked);
		return true;
	}

	/** 按真实关卡从行军推进到接战。选取独行、常规编制和大队，检查个人动作及整队的参与情况。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBehaviorContinuityTest, "WarSim.M3.Navigation.BehaviorContinuity",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFBehaviorContinuityTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		if (!Lab.Initialize())
		{
			return false;
		}

		struct FMemberTrace
		{
			FVector2f Delta = FVector2f::ZeroVector;
			int32 Target = INDEX_NONE;
			int32 Switches = 0;
			int32 Reversals = 0;
			bool bAttacked = false;
		};

		for (const FName Troop : Lab.Troops)
		{
			for (const int32 Count : { 1, 3, 6, 11, 18 })
			{
				FWSFScenarioOptions Setup;
				Setup.TroopRow = Troop;
				Setup.PrimarySquadSize = Count;
				const FString Case = FString::Printf(TEXT("%s %d 人"), *Troop.ToString(), Count);
				if (!TestTrue(Case + TEXT("部署"), Lab.Scene->RestartScenario(Setup)))
				{
					return false;
				}

				const auto& Allies = Lab.Sim().GetSquads()[0];
				const auto& Units = Lab.Sim().GetUnits();
				auto* Battle = Lab.Scene->GetBattle();
				const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
				TArray<FMemberTrace> Members;
				Members.SetNum(Count);
				if (!TestEqual(Case + TEXT("编制完整"), Allies.MemberUnitIndices.Num(), Count))
				{
					return false;
				}
				int32 CombatFrames = 0;
				int32 MaxSwitches = 0;
				int32 MaxReversals = 0;
				for (int32 Step = 0; Step < 3000 && CombatFrames < 900; ++Step)
				{
					Battle->Tick(Dt);
					if (Lab.Sim().GetPhase() != EWSFBattlePhase::CombatActive)
					{
						continue;
					}
					++CombatFrames;
					for (int32 I = 0; I < Count; ++I)
					{
						FWSFTacticalStatus Status;
						if (!Lab.Scene->GetTacticalStatus(Allies.SquadId, I, Status))
						{
							return false;
						}

						// 只观察战斗持续一段时间后的实际出手。第一次冲锋或第一轮齐射不能掩盖随后的停摆。
						auto& Member = Members[I];
						Member.bAttacked |= CombatFrames > 240 && (Status.ExecutedAttack == EWSFBehaviorAttack::Melee
							|| Status.ExecutedAttack == EWSFBehaviorAttack::Ranged);
						if (Member.Target != INDEX_NONE && Status.TargetUnit != INDEX_NONE && Member.Target != Status.TargetUnit)
						{
							MaxSwitches = FMath::Max(MaxSwitches, ++Member.Switches);
						}
						Member.Target = Status.TargetUnit;

						// 包含换敌和归队时的反向动作。允许避让和一次转身，忽略厘米以内的推挤修正。
						const int32 Unit = Allies.MemberUnitIndices[I];
						const FVector2f Delta = Units.Pos2D[Unit] - Units.PrevPos2D[Unit];
						const bool bReverse = Member.Delta.SizeSquared() > 1.0f && Delta.SizeSquared() > 1.0f
							&& FVector2f::DotProduct(Delta.GetSafeNormal(), Member.Delta.GetSafeNormal()) < -0.8f;
						Member.Reversals = bReverse ? Member.Reversals + 1 : 0;
						MaxReversals = FMath::Max(MaxReversals, Member.Reversals);
						Member.Delta = Delta;
					}
				}

				int32 Attacking = 0;
				for (const auto& Member : Members)
				{
					Attacking += Member.bAttacked ? 1 : 0;
				}
				TestTrue(Case + TEXT("持续接战"), CombatFrames >= 450);
				TestTrue(Case + TEXT("没有持续往返急转"), MaxReversals < 4);
				TestTrue(Case + TEXT("不会每次决策都切换目标"), MaxSwitches < 30);
				TestTrue(FString::Printf(TEXT("%s 持续参与战斗（%d/%d）"), *Case, Attacking, Count),
					Attacking * 4 >= Count * 3);
			}
		}
		return true;
	}

	/** 复演四十骑贴边接敌。军令结束后仍持续观察，防止首轮冲锋掩盖随后向场外槽位折返的问题。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChargeBoundaryTest, "WarSim.M3.Navigation.ChargeBoundary",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FChargeBoundaryTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Cavalry");
		Setup.PrimarySquadSize = 40;
		if (!TestTrue(TEXT("建立四十骑边界对照场"), Lab.Initialize() && Lab.Scene->RestartScenario(Setup)))
		{
			return false;
		}

		auto& Scene = *Lab.Scene;
		const auto Squad = Scene.GetPrimarySquad();
		auto* Battle = Scene.GetBattle();
		const auto& Units = Lab.Sim().GetUnits();
		const auto& Members = Lab.Sim().GetSquads()[0].MemberUnitIndices;
		FWSFNavTerrainCostProfile Costs;
		const auto Body = Lab.Sim().GetSquadMovementBody(Squad, Costs);
		bool bCharged = false;
		bool bContact = false;
		int32 MaxCompressed = 0;
		int32 Stranded = 0;
		// 原记录的第 38 名成员首次接敌后曾被拉回近三十米。只统计首次冲锋以后的纵向回退，
		// 允许推挤、让位和追击移动中的目标，不允许退回远离接触面的临时队尾。
		constexpr int32 Witness = 37;
		TOptional<double> Front;
		double Retreat = 0.0;
		for (int32 Frame = 0; Frame <= 1543; ++Frame)
		{
			// 保留日志中第一次被拒绝的点击，验证无效目标没有改变后续编组或路线。
			if ((Frame == 164 && Scene.RequestNearbyMarch(Squad, FVector2D(1800, -700)))
				|| (Frame == 195 && !Scene.RequestNearbyMarch(Squad, FVector2D(2400, 600)))
				|| (Frame == 319 && !Scene.RequestNearbyMarch(Squad, FVector2D(4000, 0)))
				|| (Frame == 347 && !Scene.RequestNearbyMarch(Squad, FVector2D(3300, 0))))
			{
				AddError(FString::Printf(TEXT("第 %d 帧军令受理结果与记录不符"), Frame));
				return false;
			}
			if (Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive)
			{
				int32 Compressed = 0;
				for (int32 I = 1; I < Members.Num(); ++I)
				{
					FWSFTacticalStatus Status;
					if (!Scene.GetTacticalStatus(Squad, I, Status))
					{
						return false;
					}
					bCharged |= Status.ExecutedMove == EWSFBehaviorMove::Charge;
					const auto Position = FVector2D(Units.Pos2D[Members[I]]);
					if (I == Witness && (Status.ExecutedMove == EWSFBehaviorMove::Charge || Front.IsSet()))
					{
						Front = FMath::Max(Front.Get(Position.X), Position.X);
						Retreat = FMath::Max(Retreat, Front.GetValue() - Position.X);
					}
					if (Frame == 1543 && Status.TargetUnit == INDEX_NONE
						&& (Position - Status.LeaderPosition).Size() > 1500.0)
					{
						++Stranded;
					}
					if (!Status.bCompressed || Status.bMarchOrdered)
					{
						continue;
					}
					++Compressed;
					bContact |= Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
					if ((Status.Slot - Status.LeaderPosition).Size() > 1500.0 + Body.Radius
						|| !Lab.Sim().GetObstacleField().IsFree(Lab.Field(), FVector2f(Status.Slot), Body))
					{
						AddError(FString::Printf(TEXT("第 %d 帧成员 %d 补位越界或离队过远"), Frame, I + 1));
						return false;
					}
				}
				MaxCompressed = FMath::Max(MaxCompressed, Compressed);
			}
			if (Frame < 1543)
			{
				Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
			}
		}
		TestTrue(TEXT("原操作推进到暂停帧，曾出现大批贴边补位"), Lab.Frame() == 1543 && MaxCompressed >= 10);
		TestTrue(TEXT("骑兵发起冲锋，临时补位期间仍可近战"), bCharged && bContact);
		TestTrue(*FString::Printf(TEXT("第 38 名骑兵冲锋后最大回退 %.1f 厘米"), Retreat),
			Front.IsSet() && Retreat < 1100.0);
		TestEqual(TEXT("无人滞留在远离领袖的临时队尾"), Stranded, 0);

		// 保留原暂停帧的断言，再让战斗自然结束。结算后收起调试面板仍会读取场景消息，
		// 不应显示开战时的旧反馈。重试时新场景也不能沿用上一局的结算提示。
		for (int32 I = 0; I < 3600 && Lab.Sim().GetPhase() != EWSFBattlePhase::Settlement; ++I)
		{
			Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
		}
		TestTrue(TEXT("结算覆盖接敌反馈"), Lab.Sim().GetPhase() == EWSFBattlePhase::Settlement
			&& Scene.LastMessage == TEXT("战斗结束"));
		TestTrue(TEXT("重试清除结算反馈"), Scene.RestartScenario(Setup) && Scene.LastMessage != TEXT("战斗结束"));
		return true;
	}

	/** 六骑自动接敌。连续追击同一目标时，检查两骑的连线能否一直绕转，以及对手能否脱离硬直。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFChargeSurroundTest, "WarSim.M3.Navigation.ChargeSurround",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFChargeSurroundTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		Setup.TroopRow = TEXT("Cavalry");
		constexpr int32 Count = 6;
		Setup.PrimarySquadSize = Count;
		if (!TestTrue(TEXT("启动六人骑兵自动行军"), Lab.Initialize() && Lab.Scene->RestartScenario(Setup)
			&& Lab.Sim().GetSquads().Num() == 2))
		{
			return false;
		}

		const auto& Allies = Lab.Sim().GetSquads()[0];
		const auto& Opponents = Lab.Sim().GetSquads()[1];
		const auto& Units = Lab.Sim().GetUnits();
		if (Allies.MemberUnitIndices.Num() != Count || Opponents.MemberUnitIndices.IsEmpty())
		{
			return false;
		}

		auto* Battle = Lab.Scene->GetBattle();
		const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
		TArray<int32> StaggerFrames;
		StaggerFrames.Init(0, Units.NumUnits);
		int32 LongestStagger = 0;
		float Rotation[Count][Count] = {};
		float MaxRotation = 0.0f;
		int32 Previous[Count];
		bool bSurrounded = false;
		bool bMelee = false;
		for (int32& Target : Previous)
		{
			Target = INDEX_NONE;
		}
		for (int32 Frame = 0; Frame < 1500; ++Frame)
		{
			Battle->Tick(Dt);
			if (Lab.Sim().GetPhase() != EWSFBattlePhase::CombatActive)
			{
				continue;
			}
			for (int32 Enemy : Opponents.MemberUnitIndices)
			{
				int32& Duration = StaggerFrames[Enemy];
				Duration = Units.StaggerTimer[Enemy] > 0.0f ? Duration + 1 : 0;
				LongestStagger = FMath::Max(LongestStagger, Duration);
			}

			// 只累计同一对骑兵贴近同一敌人的有向转角。左右避让互相抵消，换敌或分开时重新计数。
			int32 Targets[Count];
			for (int32 I = 0; I < Count; ++I)
			{
				FWSFTacticalStatus Status;
				if (!Lab.Scene->GetTacticalStatus(Allies.SquadId, I, Status))
				{
					return false;
				}
				bMelee |= Status.ExecutedAttack == EWSFBehaviorAttack::Melee;
				Targets[I] = Status.bAlive && Status.TargetDistance <= Status.AttackRange ? Status.TargetUnit : INDEX_NONE;
				for (int32 J = 0; J < I; ++J)
				{
					float& Angle = Rotation[I][J];
					if (Targets[I] == INDEX_NONE || Targets[I] != Targets[J]
						|| Targets[I] != Previous[I] || Targets[J] != Previous[J])
					{
						Angle = 0.0f;
						continue;
					}
					bSurrounded = true;
					const int32 A = Allies.MemberUnitIndices[I];
					const int32 B = Allies.MemberUnitIndices[J];
					const FVector2f Before = Units.PrevPos2D[A] - Units.PrevPos2D[B];
					const FVector2f After = Units.Pos2D[A] - Units.Pos2D[B];
					Angle += FMath::Atan2(FVector2f::CrossProduct(Before, After), FVector2f::DotProduct(Before, After));
					MaxRotation = FMath::Max(MaxRotation, FMath::Abs(Angle));
				}
			}
			FMemory::Memcpy(Previous, Targets, sizeof(Previous));
		}
		TestTrue(TEXT("多名骑兵实际进入同一目标的近战范围并出手"), bSurrounded && bMelee);
		TestTrue(TEXT("围攻同一目标时不持续绕转一整圈"), MaxRotation < 2.0f * UE_PI);
		TestTrue(TEXT("同一目标不能被反复冲击而连续硬直三秒"), LongestStagger * Dt < 3.0f);
		return true;
	}

	/** 交战时对整队连续改令，验证真正的位移、其他军团的自主行动与到位后的控制权交还。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatMoveTest, "WarSim.M3.Navigation.CombatMove",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FWSFCombatMoveTest::RunTest(const FString& Parameters)
	{
		FTestScene Lab;
		FWSFScenarioOptions Setup;
		if (!Lab.Initialize() || !Lab.Scene->RestartScenario(Setup))
		{
			return false;
		}
		auto* Battle = Lab.Scene->GetBattle();
		const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
		const auto Squad = Lab.Scene->GetPrimarySquad();
		for (int32 I = 0; I < 2400 && Lab.Sim().GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
		{
			Battle->Tick(Dt);
		}
		if (!TestTrue(TEXT("接敌无需按键且未自动暂停"), !Battle->IsBattlePaused()
			&& Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive && Lab.Sim().GetSquads().Num() > 1))
		{
			return false;
		}
		const auto& Units = Lab.Sim().GetUnits();
		const auto& Allies = Lab.Sim().GetSquads()[0].MemberUnitIndices;
		const int32 Enemy = Lab.Sim().GetSquads()[1].MemberUnitIndices[0];
		const auto Start = Units.Pos2D;
		const FVector2D First = FVector2D(Start[Allies[0]]) + FVector2D(0, 900);
		const FVector2D Second = FVector2D(Start[Allies[0]]) - FVector2D(1100, 0);
		TestTrue(TEXT("交战时整队移动"), Lab.Scene->RequestMarch(Squad, First));
		Battle->Tick(Dt);
		TestTrue(TEXT("中途后撤取代旧令"), Lab.Scene->RequestMarch(Squad, Second));
		TestTrue(TEXT("无效目标不替换既有路线"), !Lab.Scene->RequestMarch(Squad, FVector2D(Lab.Field().Origin2D))
			&& Lab.Progress().Goal.Equals(Second, 0.01));
		for (int32 I = 0; I < 30; ++I)
		{
			Battle->Tick(Dt);
		}
		FWSFTacticalStatus Leader, Follower;
		TestTrue(TEXT("执行快照区分领袖按令移动和下属入槽"), Lab.Scene->GetTacticalStatus(Squad, 0, Leader)
			&& Lab.Scene->GetTacticalStatus(Squad, 1, Follower) && Leader.bMarchOrdered && Follower.bMarchOrdered
			&& Leader.ExecutedMove == EWSFBehaviorMove::Default && Follower.ExecutedMove == EWSFBehaviorMove::Slot
			&& Leader.bMoving && Follower.bMoving);
		TestTrue(TEXT("领袖和下属一起后撤"), !Allies.ContainsByPredicate([&](int32 Index)
		{
			return Units.Pos2D[Index].X >= Start[Index].X - 30;
		}));
		TestTrue(TEXT("未受令敌军仍在行动"), !Units.Pos2D[Enemy].Equals(Start[Enemy], 20)
			&& Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive);

		// 将对手引向另一处，隔离持续碰撞对精确入槽的干扰，验证两个军团同时持有独立军令。
		TestTrue(TEXT("对手独立机动"), Lab.Scene->RequestMarch(Lab.Sim().GetSquads()[1].SquadId, FVector2D(3600, -1600)));
		for (int32 I = 0; I < 600 && Lab.March() && !Lab.Arrived(); ++I)
		{
			Battle->Tick(Dt);
		}
		TestTrue(TEXT("战中实际到位并继续计时"), Lab.Arrived() && !Battle->IsBattlePaused()
			&& Lab.Members().Num() == Allies.Num() && !Lab.Members().ContainsByPredicate([&](const FWSFMarchMember& Member)
			{
				return !Units.Pos2D[Member.UnitIndex].Equals(FVector2f(Second) + Member.Offset, 0.1f);
			}));
		Battle->Tick(Dt);
		TestTrue(TEXT("到位后交回自主行为"), !Lab.March() && Lab.Sim().GetPhase() == EWSFBattlePhase::CombatActive);
		TestTrue(TEXT("无领袖也可下达整队军令"), Lab.Scene->SetLeader(Squad, INDEX_NONE)
			&& Lab.Scene->RequestMarch(Squad, First));
		Battle->Tick(Dt);
		TestTrue(TEXT("交战中可取消新令"), Lab.Scene->CancelMarch(Squad) && !Lab.March());
		return true;
	}
}

#endif

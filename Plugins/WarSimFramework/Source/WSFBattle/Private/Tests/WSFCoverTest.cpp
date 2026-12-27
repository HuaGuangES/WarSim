// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCoverTests
{
	/** 两个相距九米的接触点同时受压。射手全部偏在同一侧，个人最近敌人一致，
	 *  只有收到编组内的火力请求才需要向另一侧转火。另设一队独立射手作为对照。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCover, "WarSim.M2.Battle.Tactics.Cover",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCover::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(64, 48, 100.0f, FVector2f(-3200, -2400));
		FWSFBattleInitContext Context;
		Context.RandomSeed = 319;
		const FWSFFactionId Friends(1), Enemies(2);
		Context.LeftSideFactionId = Friends;
		Context.RightSideFactionId = Enemies;
		const FWSFSquadId Line(1), Fire(2), Separate(3);
		Context.ParticipatingSquads.Add({ Line, Friends, TEXT("Line"), 8, FVector2f::ZeroVector, 0 });
		Context.ParticipatingSquads.Add({ Fire, Friends, TEXT("Fire"), 4, FVector2f(-800, -350), 0 });
		Context.ParticipatingSquads.Add({ Separate, Friends, TEXT("Fire"), 4, FVector2f(-1300, -350), 0 });
		for (int32 I = 0; I < 2; ++I)
		{
			Context.ParticipatingSquads.Add({ FWSFSquadId(4 + I), Enemies, TEXT("Enemy"), 1,
				FVector2f(300, I == 0 ? -450.0f : 450.0f), 180 });
		}

		// 初始密阵为两排四列，前排最外两人各距一名敌人 150 厘米。其余人只允许按支援名额出列。
		FWSFTroopTableRow Front, Ranged, Enemy;
		auto* Guard = NewObject<UWSFBehaviorProfile>();
		Guard->SetupEscort();
		auto* Aid = NewObject<UWSFTactic>();
		Aid->Name = TEXT("互援");
		auto& Stage = Aid->Stages.AddDefaulted_GetRef();
		Stage.Name = TEXT("补位");
		Stage.SupportLimit = 2;
		auto& Help = Stage.Rules.AddDefaulted_GetRef();
		Help.Name = TEXT("支援接触点");
		Help.Priority = 10;
		Help.Enter.All.AddDefaulted_GetRef().Test = EWSFBehaviorTest::Supporting;
		Help.Move = EWSFBehaviorMove::Approach;
		Help.Attack = EWSFBehaviorAttack::Melee;
		auto& Hold = Stage.Rules.AddDefaulted_GetRef();
		Hold.Name = TEXT("留守");
		Hold.Move = EWSFBehaviorMove::Hold;
		Guard->Tactics.Add(Aid);
		Front.BehaviorProfile = Guard;
		Front.FormationSlotSpacing = 300.0f;

		auto* Shooters = NewObject<UWSFBehaviorProfile>();
		Shooters->SetupRanged();
		Shooters->AvoidDistance = 300.0f;
		Shooters->SafeDistance = 700.0f;
		auto* Cover = NewObject<UWSFTactic>();
		Cover->Name = TEXT("掩护");
		auto& Shoot = Cover->Stages.AddDefaulted_GetRef();
		Shoot.Name = TEXT("射击");
		Shoot.Rules = Shooters->Rules;
		Shooters->Tactics.Add(Cover);
		Ranged.BehaviorProfile = Shooters;
		Ranged.FormationSlotSpacing = 100.0f;
		Ranged.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Ranged.AttackRange = 2200.0f;
		Ranged.AttackInterval = 0.1f;
		Ranged.AttackArcDegrees = 360.0f;
		Enemy.MaxHealth = 10000.0f;
		Enemy.MoveSpeed = 0.0f;
		Enemy.AttackDamage = 0.0f;

		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("建立两翼接敌场景"), Sim.InitializeBattle(Context, Field,
			{{ TEXT("Line"), Front }, { TEXT("Fire"), Ranged }, { TEXT("Enemy"), Enemy }}, {})))
		{
			return false;
		}
		Sim.SetOpponentAIDirector(nullptr);
		const auto Layout = [](int32 Columns, float Spacing)
		{
			auto* Profile = NewObject<UWSFFormationProfile>();
			Profile->Layout = EWSFSlotLayout::Line;
			Profile->Columns = Columns;
			Profile->Spacing = Profile->RowSpacing = Spacing;
			return Profile;
		};
		auto* Group = NewObject<UWSFGroupDefinition>();
		auto* Control = NewObject<UWSFGroupDefinition>();
		auto* RearLayout = Layout(3, 100.0f);
		Group->Squads.Add({ Line.Value, FVector2D::ZeroVector, Layout(4, 300.0f) });
		Group->Squads.Add({ Fire.Value, FVector2D(-800, -350), RearLayout });
		Control->Squads.Add({ Separate.Value, FVector2D::ZeroVector, RearLayout });
		FString Error;
		if (!Sim.ConfigureGroup(*Group, Error) || !Sim.ConfigureGroup(*Control, Error))
		{
			AddError(Error);
			return false;
		}
		if (!TestTrue(TEXT("无领袖编组开战"), Sim.StartCombat()))
		{
			return false;
		}

		const int32 Near = Sim.GetSquads()[3].MemberUnitIndices[0];
		const int32 Far = Sim.GetSquads()[4].MemberUnitIndices[0];
		constexpr float Dt = 1.0f / 30.0f;
		// 火力请求来自上一轮接触事实。等第二次采样完成后，同时查验任务、选敌及实际发射目标。
		for (int32 I = 0; I < 4; ++I)
		{
			Sim.StepFixedTick(Dt);
		}
		FWSFTacticStatus State;
		TestTrue(TEXT("两处接触共享两个名额"), Sim.GetSquadTactic(Line, State)
			&& State.Facts.Contacts == 2 && State.SupportCount == 2);
		int32 Pressed = 0;
		TArray<int32> Helpers;
		for (int32 I = 0; I < 8; ++I)
		{
			FWSFTacticalStatus Unit;
			if (!Sim.GetTacticalStatus(Line, I, Unit))
			{
				AddError(TEXT("未找到前排成员"));
				return false;
			}
			Pressed += Unit.bUnderMeleePressure;
			if (Unit.bSupporting)
			{
				TestTrue(TEXT("已受压成员不再被派往别处"), !Unit.bUnderMeleePressure);
				Helpers.Add(Unit.TargetUnit);
			}
		}
		TestTrue(TEXT("两翼各有一名援军"), Pressed == 2 && Helpers.Num() == 2
			&& Helpers.Contains(Near) && Helpers.Contains(Far));
		TSet<int32> Shots;
		for (int32 Step = 0; Step < 5; ++Step)
		{
			Sim.StepFixedTick(Dt);
			for (int32 I = 0; I < 4; ++I)
			{
				FWSFTacticalStatus Unit;
				if (!Sim.GetTacticalStatus(Fire, I, Unit))
				{
					AddError(TEXT("未找到掩护成员"));
					return false;
				}
				if (Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged)
				{
					Shots.Add(Unit.ExecutedTarget);
				}
				TestTrue(TEXT("独立编组仍只选择最近目标"), Sim.GetTacticalStatus(Separate, I, Unit)
					&& Unit.TargetUnit == Near);
			}
		}
		TestTrue(TEXT("掩护射手实际向两侧发射"), Shots.Contains(Near) && Shots.Contains(Far));

		// 只给前军下令。后军仍自主行动，应在旧采样失效后恢复个人选敌。
		if (!TestTrue(TEXT("前军接受新的行军令"), Sim.RequestSquadMarch(Line, FVector2f(-1800, 900))))
		{
			return false;
		}
		for (int32 I = 0; I < 7; ++I)
		{
			Sim.StepFixedTick(Dt);
		}
		TestTrue(TEXT("改令清除前军的支援任务"), Sim.GetSquadTactic(Line, State)
			&& State.StrategyIndex == INDEX_NONE && State.SupportCount == 0);
		for (int32 I = 0; I < 8; ++I)
		{
			FWSFTacticalStatus Unit;
			TestTrue(TEXT("原支援者已释放"), Sim.GetTacticalStatus(Line, I, Unit) && !Unit.bSupporting);
		}
		for (int32 I = 0; I < 4; ++I)
		{
			FWSFTacticalStatus Unit;
			TestTrue(TEXT("无旧掩护请求时继续攻击近处可见敌人"), Sim.GetTacticalStatus(Fire, I, Unit)
				&& !Unit.bMarchOrdered && Unit.TargetUnit == Near);
		}
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

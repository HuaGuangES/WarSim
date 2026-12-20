// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCombatScaleTests
{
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

	static bool Measure(FAutomationTestBase& Test, bool bPassages, bool bLongRange)
	{
		constexpr int32 Lanes = 8;
		constexpr int32 Members = 100;
		FWSFBattleField25D Field;
		Field.Initialize(64, 144, 100.0f, FVector2f(-3200, -7200));
		FWSFBattleInitContext Context;
		Context.RandomSeed = 2718;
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

		FWSFBattleSimulation Sim;
		auto Ranged = MakeTroop(true);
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
			{{ TEXT("Melee"), MakeTroop(false) }, { TEXT("Ranged"), Ranged }}, {})))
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
		if (!Test.TestTrue(TEXT("1600 人全部入场并开战"), Sim.GetUnits().NumUnits == 1600 && Sim.StartCombat()))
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
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

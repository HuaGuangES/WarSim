// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFBattleWorldSubsystem.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatObservationTest, "WarSim.M2.Battle.Combat.ObservationSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCombatObservationTest::RunTest(const FString&)
{
	// 同一个世界子系统直接换局，射手始终占用单位下标 0。用真实在途弹区分观测残留和正常的再次选中。
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestNotNull(TEXT("战局子系统"), Battle))
	{
		return false;
	}

	FWSFBattleField25D Field;
	Field.Initialize(40, 16, 100, FVector2f(-2000, -800));
	FWSFBattleInitContext Context;
	Context.RandomSeed = 319;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Source"), 1, {-600, 0}, 0});
	Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Target"), 1, {1200, 0}, 180});
	FWSFTroopTableRow Source;
	Source.MoveSpeed = 0;
	Source.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
	Source.AttackRange = 2400;
	Source.AttackInterval = 5;
	Source.ProjectileSpeed = 1800;
	FWSFTroopTableRow Target;
	Target.MoveSpeed = 0;
	Target.bUseAttackModes = true;
	const TMap<FName, FWSFTroopTableRow> Rows{{TEXT("Source"), Source}, {TEXT("Target"), Target}};

	auto& Sim = Battle->GetSimulation();
	const auto ObserveFirstShot = [&]()
	{
		Sim.SetOpponentOrdersEnabled(false);
		Sim.ObserveCombat(0);
		if (!Battle->BeginCombatPhase())
		{
			return false;
		}
		Battle->SetBattlePaused(true);
		const auto& Trace = Sim.GetCombatTrace();
		for (int32 Step = 0; Step < 90 && Trace.Serial == 0; ++Step)
		{
			if (!Battle->StepPausedBattle())
			{
				return false;
			}
		}
		return Trace.Source == 0 && Trace.Target == 1 && Trace.Serial == 1
			&& Trace.Launch > 0 && Trace.End < 0 && Trace.Path.Num() >= 2;
	};
	const auto IsObservationEmpty = [&]()
	{
		const auto& Trace = Sim.GetCombatTrace();
		return Trace.Source == INDEX_NONE && Trace.Target == INDEX_NONE && Trace.Serial == 0
			&& Trace.Launch == -1 && Trace.End == -1 && Trace.Path.IsEmpty() && Sim.GetProjectiles().IsEmpty();
	};

	if (!TestTrue(TEXT("首局记录第一枚在途弹"), Battle->StartNewBattleSession(Context, Field, Rows, {}) && ObserveFirstShot()))
	{
		return false;
	}
	const uint64 FirstSession = Battle->GetSessionRevision();
	const FWSFCombatTrace FirstShot = Sim.GetCombatTrace();
	FWSFBattleInitContext Invalid = Context;
	Invalid.RightSideFactionId = Invalid.LeftSideFactionId;
	TestFalse(TEXT("双方同阵营时拒绝替换"), Battle->StartNewBattleSession(Invalid, Field, Rows, {}));
	TestEqual(TEXT("失败保留原会话"), Battle->GetSessionRevision(), FirstSession);
	TestTrue(TEXT("失败保留原样本及路径"), Sim.GetCombatTrace().Serial == FirstShot.Serial
		&& Sim.GetCombatTrace().Source == FirstShot.Source && Sim.GetCombatTrace().Path == FirstShot.Path);
	TestTrue(TEXT("旧弹仍可在下一步续记路径"), Battle->StepPausedBattle()
		&& Sim.GetCombatTrace().Path.Num() == FirstShot.Path.Num() + 1);

	// 仅更换射手的军团句柄，仍复用单位下标和随机种子。新局观测须由宿主重新发起。
	Context.ParticipatingSquads[0].SquadId = FWSFSquadId(3);
	if (!TestTrue(TEXT("直接替换正在交战的会话"), Battle->StartNewBattleSession(Context, Field, Rows, {})))
	{
		return false;
	}
	TestTrue(TEXT("新局清除旧观察对象、路径和弹丸"), IsObservationEmpty());
	TestTrue(TEXT("重新选择同一下标后，样本序号和发射帧从本局起算"),
		ObserveFirstShot() && Sim.GetCombatTrace().Launch == FirstShot.Launch);
	Battle->EndBattleSession();
	TestTrue(TEXT("主动释放也清空观测和弹丸"), !Battle->IsBattleActive() && IsObservationEmpty());
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

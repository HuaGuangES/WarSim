// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "WSFBattleWorldSubsystem.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSettlementDispatchTest, "WarSim.M2.Battle.SettlementDispatch",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSettlementDispatchTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestNotNull(TEXT("战局子系统"), Battle)) { return false; }

	// 仅一侧有兵，开战第一步自然全灭结算，避免测试依赖士气、武器或时限参数。
	constexpr float Dt = 1.f / 30.f;
	FWSFBattleField25D Field;
	Field.Initialize(24, 16, 100.f, FVector2f(-1200, -800));
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(3);
	Context.RightSideFactionId = FWSFFactionId(7);
	const FWSFSquadId Squad(13);
	const FName Row(TEXT("SettlementUnit"));
	Context.ParticipatingSquads.Add({Squad, Context.LeftSideFactionId, Row, 1, FVector2f(-400, 0), 0});
	auto Start = [&]()
	{
		return Battle->StartNewBattleSession(Context, Field, {{Row, FWSFTroopTableRow()}}, {});
	};

	int32 EarlyReports = 0;
	Battle->OnBattleFinished.AddLambda([&](const FWSFBattleResult&) { ++EarlyReports; });
	if (!TestTrue(TEXT("开局后主动退出"), Start() && Battle->BeginCombatPhase())) { return false; }
	Battle->EndBattleSession();
	Battle->Tick(Dt);
	TestEqual(TEXT("提前取消不生成战报"), EarlyReports, 0);
	Battle->OnBattleFinished.Clear();

	for (bool bPaused : {false, true})
	for (bool bInPhase : {false, true})
	for (bool bRestart : {false, true})
	{
		AddInfo(FString::Printf(TEXT("结算通知 | %s | %s请求结束 | 完成时重开 %d"),
			bPaused ? TEXT("暂停单步") : TEXT("合帧"), bInPhase ? TEXT("阶段") : TEXT("末步"), bRestart));
		if (!TestTrue(TEXT("建立交战会话"), Start() && Battle->BeginCombatPhase())) { return false; }
		Battle->SetBattlePaused(bPaused);
		const uint64 Original = Battle->GetSessionRevision();
		int32 Phases = 0, Steps = 0, First = 0, Second = 0;
		auto Stop = [&]()
		{
			TestFalse(TEXT("末步通知中拒绝同步替换"), Start());
			TestTrue(TEXT("接受当前局的延迟退出"), Battle->RequestEndBattleSession(Original));
			TestTrue(TEXT("完成通知前保留原局"), Battle->IsBattleActive() && Battle->GetSessionRevision() == Original);
		};
		Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::Settlement)
			{
				++Phases;
				TestEqual(TEXT("先派发阶段"), Steps, 0);
				if (bInPhase) { Stop(); }
			}
		});
		Battle->OnBattleStep.AddLambda([&]()
		{
			++Steps;
			TestEqual(TEXT("末步可见原局结算"), Phases, 1);
			if (!bInPhase) { Stop(); }
		});
		auto VerifyReport = [&](const FWSFBattleResult& Report)
		{
			TestTrue(TEXT("完成在阶段和末步之后"), Phases == 1 && Steps == 1);
			TestTrue(TEXT("原局胜方与人员明细完整"), Report.EndReason == EWSFBattleEndReason::Elimination
				&& Report.WinnerFactionId == Context.LeftSideFactionId && Report.SquadOutcomes.Num() == 1
				&& Report.SquadOutcomes[0].SquadId == Squad && Report.SquadOutcomes[0].SurvivingCount == 1);
		};
		Battle->OnBattleFinished.AddLambda([&](const FWSFBattleResult& Report)
		{
			++First;
			VerifyReport(Report);
		});
		Battle->OnBattleFinished.AddLambda([&](const FWSFBattleResult& Report)
		{
			++Second;
			if (bRestart) { TestTrue(TEXT("完成回调可直接重开"), Start()); }
			// 即便当前监听者先重开，也仍能读取原战报，不依赖多播监听者的执行顺序。
			VerifyReport(Report);
		});
		if (bPaused) { TestTrue(TEXT("成功提交暂停单步"), Battle->StepPausedBattle()); }
		else { Battle->Tick(4.f * Dt); }
		TestTrue(TEXT("阶段、末步和两个完成监听者各一次"), Phases == 1 && Steps == 1 && First == 1 && Second == 1);
		TestEqual(TEXT("旧局结束请求不影响新局"), Battle->IsBattleActive(), bRestart);
		TestFalse(TEXT("旧局迟到请求被拒绝"), Battle->RequestEndBattleSession(Original));
		if (bRestart)
		{
			TestEqual(TEXT("合帧余量不推进新局"), Battle->GetStepAccumulator().CurrentTickIndex, int64(0));
		}
		Battle->OnBattleStep.Clear();
		Battle->OnBattlePhaseChanged.Clear();
		Battle->Tick(Dt);
		TestTrue(TEXT("下一帧不重复派发完成通知"), First == 1 && Second == 1);
		Battle->OnBattleFinished.Clear();
		Battle->EndBattleSession();
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

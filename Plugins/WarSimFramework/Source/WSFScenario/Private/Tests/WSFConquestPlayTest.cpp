// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Campaign/WSFCampaignScenario.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFConquestTests
{
	/** 通过正式地图触发真实遭遇。只加速固定步，不替换战报或更改任一方的兵力。 */
	class FTrip final : public IAutomationLatentCommand
	{
	public:
		explicit FTrip(FAutomationTestBase& InTest) : Test(InTest) {}

		bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			auto* Map = PC ? Cast<AWSFCampaignScenario>(PC->GetPawn()) : nullptr;
			auto* Battle = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
			if (FPlatformTime::Seconds() - Start > 90) { Test.AddError(FString::Printf(TEXT("战略战术往返超时 %d"), Stage)); return true; }
			if (!Map || !Battle || World->GetTimeSeconds() < 1.f) { return false; }
			const auto& Sim = Map->GetSimulation();
			const auto& State = Sim.GetState();
			const auto Key = [&](FKey K)
			{
				for (EInputEvent Event : {IE_Pressed, IE_Released})
				{
					PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), K, Event, FPlatformTime::Cycles64()));
				}
			};
			const auto Capture = [](const TCHAR* File)
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFTripCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / File, true, false);
				}
			};
			if (Stage == 0)
			{
				if (!Test.TestTrue(TEXT("在城内开工并产粮"), State.Armies.Num() == 2 && Map->PreviewBuilding({3,2}, 0) &&
					Map->PlaceBuilding() && Map->StepCampaign() && Map->StepCampaign() && State.Cities[0].Grain == 4)) { return true; }
				Map->LeaveCity();
				Key(EKeys::F6);
				Stage = 20;
				return false;
			}
			if (Stage == 20)
			{
				if (!Test.TestTrue(TEXT("出征"), Map->SelectArmy(FWSFArmyId(1)) && Map->OrderMarch(FWSFSettlementId(3)))) { return true; }
				for (int32 I = 0; I < 24 && !Sim.HasEncounter(); ++I) { Map->StepCampaign(); }
				if (!Test.TestTrue(TEXT("相遇冻结"), Sim.HasEncounter() && Sim.Save(Frozen))) { return true; }
				Serial = State.Encounter.Serial;
				Previous = World;
				Instance = World->GetGameInstance();
				// 临时指向只有战略入口的关卡，验证错误装配自动退回且不会递归切图。
				Map->Settings.EncounterMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(
					TEXT("/WarSimFramework/Examples/Maps/L_07_Campaign.L_07_Campaign")));
				Key(EKeys::Enter);
				Stage = 30;
				return false;
			}
			if (Previous.Get() == World)
			{
				if (++Wait < 240) { return false; }
				Test.AddError(FString::Printf(TEXT("等待切图失败，步骤 %d，地图 %s，目标 %s，接敌 %d"),
					Stage, *World->GetMapName(), *Map->Settings.EncounterMap.ToString(), Sim.HasEncounter()));
				return true;
			}
			Wait = 0;
			if (!Test.TestTrue(TEXT("世界变化但游戏实例一致"), Instance.Get() == World->GetGameInstance())) { return true; }
			if (Stage == 30 || Stage == 31)
			{
				if (!World->GetMapName().EndsWith(TEXT("L_10_Conquest"))) { return false; }
				TArray<uint8> Restored;
				if (!Test.TestTrue(TEXT("装配失败无损回原地图"), Sim.Save(Restored) && Restored == Frozen)) { return true; }
				Previous = World;
				if (Stage == 30)
				{
					// 目标地图有效但没有战略接收者，交接服务应在世界启动后主动恢复。
					Map->Settings.EncounterMap = TSoftObjectPtr<UWorld>(FSoftObjectPath(
						TEXT("/WarSimFramework/Examples/Maps/L_01_Navigation.L_01_Navigation")));
					Stage = 31;
				}
				else { Stage = 21; }
				Key(EKeys::Enter);
				return false;
			}
			if (Stage == 21)
			{
				if (!Test.TestTrue(TEXT("首次进场处于战术世界"), Map->Settings.bEncounterStage && Battle->IsBattleActive())) { return true; }
				Previous = World;
				OldTrip = Map->GetJourneyId();
				OldBattle = Battle->GetSessionRevision();
				for (const auto& Team : Battle->GetSimulation().GetSquads())
				{
					auto& Outcome = Late.SquadOutcomes.AddDefaulted_GetRef();
					Outcome.SquadId = Team.SquadId;
					Outcome.SurvivingCount = Team.InitialCount;
				}
				Late.EndReason = EWSFBattleEndReason::Timeout;
				Key(EKeys::End);
				Stage = 22;
				return false;
			}
			if (Stage == 22)
			{
				TArray<uint8> Current;
				if (!Test.TestTrue(TEXT("取消原路退回，未写战报也未扣粮"), !Map->Settings.bEncounterStage &&
					!Battle->IsBattleActive() && Sim.Save(Current) && Current == Frozen)) { return true; }
				Previous = World;
				Key(EKeys::Enter);
				Stage = 1;
				return false;
			}
			if (Stage == 1)
			{
				TArray<uint8> Snapshot;
				Map->DeliverOldResult(Late, OldTrip, OldBattle);
				if (!Test.TestTrue(TEXT("同遭遇序号的旧世界战报不能结束新战局"),
					Map->GetJourneyId() != OldTrip && Battle->IsBattleActive() && Sim.Save(Snapshot) && Snapshot == Frozen)) { return true; }
				const auto& Tactical = Battle->GetSimulation();
				if (!Test.TestTrue(TEXT("切入本局布阵，交接兵力和时辰"), Battle->IsBattleActive() && PC->GetViewTarget() != Map &&
					Tactical.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Tactical.GetSquads().Num() == 4 &&
					Tactical.GetHeroes().Num() == 2 && Tactical.GetBattleField().GridWidth == 39 &&
					Tactical.GetSquads()[0].InitialCount + Tactical.GetSquads()[1].InitialCount == 60 &&
					Tactical.GetSquads()[2].InitialCount + Tactical.GetSquads()[3].InitialCount == 48 &&
					Tactical.GetEnvironment().FixedTimeOfDayNormalized == State.Clock.GetNormalizedTimeOfDay())) { return true; }
				for (const auto& Team : Tactical.GetSquads())
				{
					SideBySquad.Add(Team.SquadId, Team.FactionId == State.Armies[0].Faction ? 0 : 1);
				}
				InitialY = Tactical.GetSquads()[0].AnchorPos2D.Y;
				Key(EKeys::Up);
				// 控制器在下一次输入处理时才分派绑定，视口也需要完成首帧投影。
				++Stage;
				return false;
			}
			if (Stage == 2)
			{
				if (++Frames < 12) { return false; }
				const float CurrentY = Battle->GetSimulation().GetSquads()[0].AnchorPos2D.Y;
				Test.TestTrue(*FString::Printf(TEXT("布阵上移 %.1f -> %.1f"), InitialY, CurrentY), CurrentY < InitialY);
				Capture(TEXT("ConquestDeploy.png"));
				Stage = 10;
				return false;
			}
			if (Stage == 10)
			{
				// 渲染帧可能包含零至多个逻辑步。首步回调暂停后再输入军令，使不同宿主的下令时点一致。
				FirstStep = Battle->OnBattleStep.AddWeakLambda(Battle, [Battle]() { Battle->SetBattlePaused(true); });
				Key(EKeys::Enter);
				Stage = 11;
				return false;
			}
			if (Stage == 11)
			{
				if (!Battle->IsBattlePaused()) { return false; }
				Battle->OnBattleStep.Remove(FirstStep);
				if (!Test.TestTrue(TEXT("按键开战"), Battle->IsBattleActive() &&
					Battle->GetSimulation().GetPhase() != EWSFBattlePhase::PreBattleDeployment)) { return true; }
				Key(EKeys::One);
				Stage = 12;
				return false;
			}
			if (Stage == 12)
			{
				Battle->SetBattlePaused(true);
				Handle = Battle->OnBattleFinished.AddLambda([Copy = Report](const FWSFBattleResult& Result) { *Copy = Result; });
				Stage = 3;
			}
			if (Stage == 3)
			{
				for (int32 I = 0; I < 30 && Battle->IsBattleActive(); ++I)
				{
					if (!Battle->StepPausedBattle() || ++Steps > 5400)
					{
						Battle->OnBattleFinished.Remove(Handle);
						Test.AddError(TEXT("未能自然结算"));
						return true;
					}
				}
				if (Battle->IsBattleActive())
				{
					TArray<uint8> Current;
					Test.TestTrue(TEXT("战时战略快照逐字节冻结"), !Map->StepCampaign() && Sim.Save(Current) && Current == Frozen);
					return false;
				}
				Battle->OnBattleFinished.Remove(Handle);
				Previous = World;
				Stage = 23;
				return false;
			}
			if (Stage == 23)
			{
				if (!Test.TestTrue(TEXT("战后释放镜头并回写"), !Map->Settings.bEncounterStage && !Battle->IsBattleActive() && !Sim.HasEncounter() && PC->GetViewTarget() == Map &&
					!Map->IsHidden() && Report->SquadOutcomes.Num() == 4)) { return true; }
				// 按实际入场阵营独立累计幸存者，不依赖战术分队的临时编号。
				int32 Survivors[2] = {};
				for (const auto& Outcome : Report->SquadOutcomes)
				{
					Survivors[SideBySquad.FindChecked(Outcome.SquadId)] += Outcome.SurvivingCount;
				}
				for (int32 Side = 0; Side < 2; ++Side)
				{
					const auto& Army = State.Armies[Side];
					Test.TestTrue(TEXT("分队幸存者合并且武将只成长一次"), Army.Soldiers == Survivors[Side] &&
						Army.Heroes.Num() == 1 && Army.Heroes[0].Experience == 20);
					if (Army.Faction != Report->WinnerFactionId)
					{
						Test.TestTrue(TEXT("败军结束原行军"), !Army.Destination.IsValid() && Army.EdgeId == INDEX_NONE);
					}
					else { Test.TestTrue(TEXT("胜方继续行军"), Army.Destination.IsValid()); }
				}
				TArray<uint8> Before, After;
				Test.TestTrue(TEXT("拒绝重复战报且无副作用"), Sim.Save(Before) && !Map->SubmitBattle(Serial, *Report) && Sim.Save(After) && Before == After);
				Test.AddInfo(FString::Printf(TEXT("战略往返 | 遭遇 %lld 战略段 %lld 战斗步 %d 幸存 %d / %d"),
					Serial, State.Clock.TotalElapsedPhases, Steps, State.Armies[0].Soldiers, State.Armies[1].Soldiers));
				Capture(TEXT("ConquestReturn.png"));
				++Stage;
				return false;
			}
			if (Stage == 24)
			{
				Test.TestTrue(TEXT("恢复内政与时钟"), Map->StepCampaign() && Map->EnterCity(FWSFSettlementId(1)) &&
					State.Cities[0].Buildings.Num() == 1);
				Key(EKeys::F7);
				++Stage;
				return false;
			}
			Test.TestTrue(TEXT("跨地图试验槽恢复出征前的进度"), State.Clock.TotalElapsedPhases == 2 &&
				State.Armies[0].Soldiers == 60 && !Sim.HasEncounter() && !Map->GetOpenCity().IsValid());
			if (!Test.TestTrue(TEXT("复演改走北岭"), Map->SelectArmy(FWSFArmyId(1)) && Map->OrderMarch(FWSFSettlementId(5)))) { return true; }
			for (int32 I = 0; I < 4; ++I) { Map->StepCampaign(); }
			Test.TestTrue(TEXT("北路绕行不复用首次遭遇"), !Sim.HasEncounter() && State.Armies[0].Next == FWSFSettlementId(5));
			return true;
		}
	private:
		FAutomationTestBase& Test;
		double Start = FPlatformTime::Seconds();
		TWeakObjectPtr<UWorld> Previous;
		TWeakObjectPtr<UGameInstance> Instance;
		int32 Stage = 0;
		int32 Steps = 1;
		TMap<FWSFSquadId, int32> SideBySquad;
		FDelegateHandle FirstStep;
		int32 Frames = 0;
		int32 Wait = 0;
		float InitialY = 0;
		int64 Serial = 0;
		uint64 OldTrip = 0, OldBattle = 0;
		FWSFBattleResult Late;
		TArray<uint8> Frozen;
		FDelegateHandle Handle;
		TSharedRef<FWSFBattleResult> Report = MakeShared<FWSFBattleResult>();
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FConquest, "WarSim.Interactive.Conquest",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FConquest::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_10_Conquest"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTrip>(*this));
		return true;
	}
}
#endif

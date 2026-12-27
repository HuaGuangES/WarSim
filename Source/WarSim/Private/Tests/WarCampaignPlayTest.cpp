// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "EngineUtils.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "UnrealClient.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFCampaignPawn.h"
#include "../WarCampaignBriefing.h"

namespace WarCampaignPlay
{
	/** 通过正式输入跨越四次世界切换。只持有值、弱引用及战报副本，避免测试意外阻止旧地图回收。 */
	enum class EPath { Normal, Supply, Defeat, Reject };

	class FTrip final : public IAutomationLatentCommand
	{
	public:
		explicit FTrip(FAutomationTestBase& InTest, EPath InPath = EPath::Normal) : Test(InTest), Path(InPath) {}

		bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			auto* Map = PC ? Cast<AWSFCampaignPawn>(PC->GetPawn()) : nullptr;
			auto* Battle = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
			if (FPlatformTime::Seconds() - Start > 90)
			{
				Test.AddError(FString::Printf(TEXT("连续战役超时，步骤 %d 战次 %d 地图 %s"), Stage, Round, *GetNameSafe(World)));
				return true;
			}
			if (!Map || !Battle || World == Previous.Get() || World->GetTimeSeconds() < 0.6f) { return false; }
			const auto& Sim = Map->GetSimulation();
			const auto& State = Sim.GetState();
			const auto* Army = Sim.FindArmy(Force);
			if (Stage == 14 && !State.ExperiencePerLevel) { return false; }
			if (!Test.TestTrue(TEXT("保持同一战役进度"), Army && Army->Heroes.Num() == 1 && State.ExperiencePerLevel == 100)) { return true; }
			const auto Key = [PC](FKey K)
			{
				for (EInputEvent Event : {IE_Pressed, IE_Released})
				{
					PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), K, Event, FPlatformTime::Cycles64()));
				}
			};
			auto Brief = [&]() -> AWarCampaignBriefing*
			{
				for (TActorIterator<AWarCampaignBriefing> It(World); It; ++It) { return *It; }
				return nullptr;
			};
			if (Stage == 0)
			{
				if (Path == EPath::Defeat || Path == EPath::Reject)
				{
					// 仅在测试开局换边。进攻方改用守卫与骑兵，守方改用步兵与弓兵，战果由战场决定。
					auto Alternate = State;
					auto& A = Alternate.Armies[0];
					auto& B = Alternate.Armies[1];
					Swap(A.TroopRow, B.TroopRow);
					Swap(A.Faction, B.Faction);
					for (auto& Group : Alternate.Armies)
					{
						for (auto& H : Group.Heroes) { H.FactionId = Group.Faction; }
						Alternate.Graph.SetNodeOwner(Group.Station.ToGraphNodeId(), Group.Faction.Value);
					}
					A.Soldiers = 4;
					B.Soldiers = Path == EPath::Reject ? 132 : 60;
					const auto Player = A.Faction;
					if (!Test.TestTrue(TEXT("换边开局"), Map->InitializeCampaign(MoveTemp(Alternate), Player)
						&& Map->EnterCity(Home))) { return true; }
					Stage = 10;
					return false;
				}
				Stage = 10;
			}
			if (Stage == 10)
			{
				if (!Test.TestTrue(TEXT("开局建田并收粮"), Map->GetOpenCity() == Home && Map->PreviewBuilding({3,2}, 0)
					&& Map->PlaceBuilding() && Map->StepCampaign() && Map->StepCampaign()
					&& Sim.GetCityReceipt().BaseGrain == 4)) { return true; }
				Map->LeaveCity();
				Stage = 1;
			}
			if (Stage == 1)
			{
				if (!Test.TestTrue(TEXT("选择驻军并保存对照"), Map->SelectArmy(Force) && Sim.Save(BeforeOrder))) { return true; }
				Key(EKeys::F6);
				Stage = 11;
				return false;
			}
			if (Stage == 11)
			{
				bCaptured = false;
				bBlocked = Path == EPath::Supply && Round == 2 && !bRestored;
				if (bBlocked && !Test.TestTrue(TEXT("只封锁后方道路"), Map->SetRoadCost(1, 0))) { return true; }
				Before = Army->Soldiers;
				Level = Army->Heroes[0].Level;
				if (!Test.TestTrue(TEXT("出征前存档并下令"), Map->OrderMarch(FWSFSettlementId(Round + 1)) && Sim.Save(Ordered))) { return true; }
				Stage = 2;
				return false;
			}
			if (Stage == 2)
			{
				auto* Panel = Brief();
				if (!Panel || Panel->ContactPhase <= State.Clock.TotalElapsedPhases || !Panel->DrawCount) { return false; }
				TArray<uint8> Check;
				if (!Test.TestTrue(TEXT("预估不影响正式状态，界面兵力、等级、粮源吻合"),
					Sim.Save(Check) && Check == Ordered && (bBlocked ? !Panel->Source.IsValid() && Panel->ForecastText.Contains(TEXT("断粮")) : Panel->Source == Home)
					&& Panel->StrengthText.Contains(FString::Printf(TEXT("兵力 %d"), Before))
					&& Panel->StrengthText.Contains(FString::Printf(TEXT("主将 %d 级"), Level)))) { return true; }
				if (!bCaptured) { Test.AddInfo(Panel->StrengthText + TEXT(" | ") + Panel->ForecastText); }
				Predicted = Panel->ContactTime;
				if (bBlocked) { Delayed = Panel->ContactPhase; }
				if (bRestored) { Test.TestTrue(TEXT("复通后接敌提前"), Panel->ContactPhase < Delayed); }
				if (!bCaptured && FParse::Param(FCommandLine::Get(), TEXT("WarCampaignCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("P2") /
						FString::Printf(TEXT("Map-%d-%d-%d.png"), int32(Path), Round, int32(bRestored)), false, false);
					bCaptured = true;
					return false;
				}
				for (int32 I = 0; I < 12 && !Sim.HasEncounter(); ++I) { Map->StepCampaign(); }
				if (!Test.TestTrue(TEXT("接敌与预测一致"), Sim.HasEncounter() && Sim.Save(Frozen)
					&& State.Clock.TotalElapsedPhases == Panel->ContactPhase && State.Clock.GetNormalizedTimeOfDay() == Predicted)) { return true; }
				Serial = State.Encounter.Serial;
				Previous = World;
				LoadStart = FPlatformTime::Seconds();
				Key(EKeys::Enter);
				Stage = 3;
				return false;
			}
			if (Stage == 12)
			{
				TArray<uint8> Current;
				if (!Test.TestTrue(TEXT("取消进场原样退回接敌现场"), Sim.Save(Current) && Current == Frozen
					&& !Battle->IsBattleActive() && Sim.HasEncounter())) { return true; }
				bCancelled = true;
				Previous = World;
				LoadStart = FPlatformTime::Seconds();
				Key(EKeys::Enter);
				Stage = 3;
				return false;
			}
			if (Stage == 3)
			{
				if (Brief() && !Battle->IsBattleActive())
				{
					TArray<uint8> Unchanged;
					if (!Test.TestTrue(TEXT("仅超出场地容量的编制允许装配失败，原遭遇无损"),
						Path == EPath::Reject && Sim.Save(Unchanged) && Unchanged == Frozen && Sim.HasEncounter())) { return true; }
					Test.AddInfo(TEXT("超出场地布阵容量，接敌快照逐字节不变，读档重试"));
					Key(EKeys::F7);
					Stage = 13;
					return false;
				}
				if (bBlocked && !bCancelled && Battle->IsBattleActive())
				{
					Previous = World;
					Key(EKeys::End);
					Stage = 12;
					return false;
				}
				if (!Battle->IsBattleActive()) { return false; }
				if (!Test.TestTrue(TEXT("容量反例应被拒绝"), Path != EPath::Reject)) { return true; }
				const auto& Tactical = Battle->GetSimulation();
				int32 Count = 0;
				Squads.Reset();
				for (const auto& Team : Tactical.GetSquads())
				{
					if (Team.FactionId == Army->Faction) { Count += Team.InitialCount; Squads.Add(Team.SquadId); }
				}
				const auto* Hero = Tactical.GetHeroes().FindByPredicate([Army](const auto& H) { return H.HeroId == Army->Heroes[0].HeroId; });
				if (!Test.TestTrue(TEXT("战术地图实际布阵、武将、兵力及时辰"), !Brief() && Count == Before && Hero
					&& Tactical.GetPhase() == EWSFBattlePhase::PreBattleDeployment
					&& Tactical.GetEnvironment().FixedTimeOfDayNormalized == Predicted
					&& Tactical.GetUnits().MaxHealth.IsValidIndex(Hero->UnitSoAIndex))) { return true; }
				const float Health = Tactical.GetUnits().MaxHealth[Hero->UnitSoAIndex];
				Test.TestTrue(TEXT("成长进入实际战场"), bRestored ? Health == PreviousHealth : Health > PreviousHealth);
				PreviousHealth = Health;
				Travel(TEXT("进场"));
				Key(EKeys::Up);
				Stage = 4;
				return false;
			}
			if (Stage == 4)
			{
				FirstStep = Battle->OnBattleStep.AddWeakLambda(Battle, [Battle]() { Battle->SetBattlePaused(true); });
				Key(EKeys::Enter);
				Stage = 5;
				return false;
			}
			if (Stage == 5)
			{
				if (!Battle->IsBattlePaused()) { return false; }
				Battle->OnBattleStep.Remove(FirstStep);
				Key(EKeys::One);
				Stage = 6;
				Report = MakeShared<FWSFBattleResult>();
				Handle = Battle->OnBattleFinished.AddLambda([Copy = Report](const FWSFBattleResult& R) { *Copy = R; });
				return false;
			}
			if (Stage == 6)
			{
				for (int32 I = 0; I < 30 && Battle->IsBattleActive(); ++I)
				{
					if (!Battle->StepPausedBattle() || ++Steps > 5400) { Test.AddError(TEXT("未能自然结算")); return true; }
				}
				if (Battle->IsBattleActive()) { return false; }
				Battle->OnBattleFinished.Remove(Handle);
				Previous = World;
				LoadStart = FPlatformTime::Seconds();
				Stage = 7;
				return false;
			}
			if (Stage == 13)
			{
				TArray<uint8> Current;
				if (!Sim.Save(Current) || Current != BeforeOrder) { return false; }
				Test.TestTrue(TEXT("F7 恢复存档和选军"), Map->GetSelectedArmy() == Force);
				if (Path == EPath::Defeat || Path == EPath::Reject)
				{
					Test.TestTrue(TEXT("战败后可重新下令"), Map->OrderMarch(FWSFSettlementId(2)));
					return true;
				}
				// 复通分支在同一时刻重新关闭再打开，验证道路命令本身。旧战报不能改变非遭遇状态。
				if (!Test.TestTrue(TEXT("读档后拒绝旧战报并重开粮道"), !Map->SubmitBattle(Serial, *Report)
					&& Map->SetRoadCost(1, 0) && Map->SetRoadCost(1, 1.f))) { return true; }
				bRestored = true;
				Steps = 0;
				Stage = 11;
				return false;
			}
			if (Stage == 7)
			{
				auto* Panel = Brief();
				if (!Panel || !Panel->DrawCount) { return false; }
				Travel(TEXT("回图"));
				int32 Alive = 0;
				for (const auto& Outcome : Report->SquadOutcomes)
				{
					if (Squads.Contains(Outcome.SquadId)) { Alive += Outcome.SurvivingCount; }
				}
				Test.AddInfo(FString::Printf(TEXT("第 %d 战 | %d 步 | 实际 %d → %d | %s"), Round, Steps, Before, Alive, *Panel->StrengthText));
				if (Path == EPath::Defeat)
				{
					if (!Test.TestTrue(TEXT("换边后首战失利，原军令解除，零兵军团不可再选"),
						Report->WinnerFactionId != Army->Faction && Army->Soldiers == Alive && !Army->Destination.IsValid()
						&& !Sim.HasEncounter() && Army->Heroes[0].Level == 2 && !Army->Heroes[0].Experience
						&& (Alive ? Army->Station == Home : !Map->SelectArmy(Force)))) { return true; }
					Key(EKeys::F7);
					Stage = 13;
					return false;
				}
				if (!Test.TestTrue(TEXT("两次战报分别守恒，回图可继续操作"), !Sim.HasEncounter() && Army->Soldiers == Alive && Alive > 0
					&& Report->WinnerFactionId == Army->Faction && Army->Station == FWSFSettlementId(Round + 1)
					&& Army->Heroes[0].Level == 2 && Army->Heroes[0].Experience == (Round-1)*20
					&& Panel->StrengthText.Contains(FString::Printf(TEXT("兵力 %d"), Alive))
					&& !Map->SubmitBattle(Serial, *Report))) { return true; }
				const auto* Defeated = Sim.FindArmy(FWSFArmyId(Round + 1));
				Test.TestTrue(TEXT("失去最后据点的守军解散"), Defeated && !Defeated->Soldiers && !Defeated->Destination.IsValid());
				if (bBlocked)
				{
					Key(EKeys::F7);
					Stage = 13;
					return false;
				}
				if (++Round == 2)
				{
					// 第一战回图后强制回收，第二战仍走正式军令与跨图入口。
					GEngine->ForceGarbageCollection(true);
					Steps = 0;
					Stage = 1;
					return false;
				}
				if (!Test.TestTrue(TEXT("回到首城继续经营"), Map->EnterCity(Home) && Map->PreviewBuilding({7,2}, 0)
					&& Map->PlaceBuilding() && Map->StepCampaign() && Map->StepCampaign()
					&& Sim.GetCityReceipt().BaseGrain == 8)) { return true; }
				Test.AddInfo(TEXT("两次遭遇完成，战后基础产粮 8"));
				Key(EKeys::Home);
				Stage = 14;
				return false;
			}
			if (Stage == 14)
			{
				if (State.Clock.TotalElapsedPhases) { return false; }
				Test.TestTrue(TEXT("重开恢复开局编制、等级和施工状态"), Army->Soldiers == 84
					&& Army->Heroes[0].Level == 1 && Army->Heroes[0].Experience == 80
					&& Sim.FindCity(Home)->Buildings.IsEmpty() && Map->GetOpenCity() == Home);
				return true;
			}
			return false;
		}

	private:
		void Travel(const TCHAR* Direction)
		{
			Test.AddInfo(FString::Printf(TEXT("战役切换 %s 至世界运行 0.6 秒后实测 %.3f 秒"), Direction, FPlatformTime::Seconds()-LoadStart));
		}
		FAutomationTestBase& Test;
		const EPath Path;
		bool bCaptured = false, bBlocked = false, bRestored = false, bCancelled = false;
		int64 Delayed = INDEX_NONE;
		const double Start = FPlatformTime::Seconds();
		const FWSFArmyId Force{1};
		const FWSFSettlementId Home{1};
		double LoadStart = 0;
		int32 Stage = 0, Round = 1, Before = 0, Steps = 0, Level = 0;
		int64 Serial = 0;
		float PreviousHealth = 0, Predicted = 0;
		TSet<FWSFSquadId> Squads;
		TArray<uint8> BeforeOrder, Ordered, Frozen;
		TWeakObjectPtr<UWorld> Previous;
		FDelegateHandle FirstStep, Handle;
		TSharedPtr<FWSFBattleResult> Report;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSupply, "WarSim.Interactive.ContinuousCampaignSupply",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FSupply::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/Game/Campaign/L_TwoPasses"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTrip>(*this, EPath::Supply));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDefeat, "WarSim.Interactive.ContinuousCampaignDefeat",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FDefeat::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/Game/Campaign/L_TwoPasses"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTrip>(*this, EPath::Defeat));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReject, "WarSim.Interactive.ContinuousCampaignReject",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FReject::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/Game/Campaign/L_TwoPasses"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTrip>(*this, EPath::Reject));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlay, "WarSim.Interactive.ContinuousCampaign",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FPlay::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/Game/Campaign/L_TwoPasses"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTrip>(*this));
		return true;
	}
}
#endif

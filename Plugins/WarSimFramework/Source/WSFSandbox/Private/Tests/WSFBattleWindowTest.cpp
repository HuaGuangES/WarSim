// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Camera/CameraActor.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFBattleContracts.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFBattleWindow
{
	/** 固定输入只描述负载。视口由引擎空图提供，场地、表和阵列均在内存中创建。 */
	static bool Start(UWSFBattleWorldSubsystem& Session, bool bNight)
	{
		FWSFBattleField25D Field;
		Field.Initialize(64, 144, 100, FVector2f(-3200,-7200));
		FWSFBattleInitContext Init;
		Init.RandomSeed = 6106;
		Init.LeftSideFactionId = FWSFFactionId(1);
		Init.RightSideFactionId = FWSFFactionId(2);
		Init.Environment.FixedTimeOfDayNormalized = bNight ? 0.f : .5f;
		TMap<FName,FWSFTroopTableRow> Rows;
		const FName Front(TEXT("Front")), Back(TEXT("Back")), Leader(TEXT("Leader"));
		for (int32 Side = 0; Side < 2; ++Side)
		{
			for (int32 I = 0; I < 8; ++I)
			{
				Init.ParticipatingSquads.Add({FWSFSquadId(1 + Side * 8 + I), FWSFFactionId(Side + 1),
					I % 4 == Side ? Back : Front, 100, FVector2f(Side ? 640.f : -640.f, (I - 3.5f) * 1600.f),
					Side ? 180.f : 0.f});
			}
			auto& Hero = Init.ParticipatingHeroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(Side+1);
			Hero.FactionId = FWSFFactionId(Side+1);
			Hero.HeroRowName = Leader;
		}
		FWSFTroopTableRow Base;
		Base.MaxHealth = 10000;
		Base.bCarriesTorchAtNight = true;
		Rows.Add(Front, Base);
		Base.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
		Base.AttackRange = 1800;
		Rows.Add(Back, Base);
		if (!Session.StartNewBattleSession(Init, Field, Rows, {{Leader, FWSFHeroTableRow()}}) || !Session.BeginCombatPhase())
		{
			return false;
		}
		Session.SetBattlePaused(true);
		auto& Sim = Session.GetSimulation();
		return Sim.GetUnits().NumUnits == 1602 && Sim.GetEnvironment().IsNightBattle() == bNight
			&& Sim.IssueMacroCommand(Init.LeftSideFactionId, EWSFMacroCommandType::AdvanceAndEngage)
			&& Sim.IssueMacroCommand(Init.RightSideFactionId, EWSFMacroCommandType::AdvanceAndEngage);
	}

	/** 采样与仿真解耦。每次通过世界子系统正式重开，手动预热后交还真实时钟。 */
	class FWindow final : public IAutomationLatentCommand
	{
	public:
		explicit FWindow(FAutomationTestBase& InTest) : Test(InTest) {}
		~FWindow()
		{
			if (auto* Session = Owner.Get())
			{
				Session->OnBattleStep.Remove(Handle);
				if (Revision) { Session->RequestEndBattleSession(Revision); }
			}
			if (auto* PC = Player.Get(); PC && PC->GetViewTarget() == Camera.Get() && Original.IsValid())
			{
				PC->SetViewTarget(Original.Get());
			}
			if (Camera.IsValid()) { Camera->Destroy(); }
			if (Crowd.IsValid()) { Crowd->Destroy(); }
		}

		bool Update() override
		{
			if (GFrameCounter == LastFrame) { return false; }
			LastFrame = GFrameCounter;
			const double Now = FPlatformTime::Seconds();
			if (Now - Begin > 90) { Test.AddError(TEXT("独立战斗窗口超时")); return true; }
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Session = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (!Session || !PC) { return false; }
			if (!Revision)
			{
				if (Session->IsBattleActive()) { Test.AddError(TEXT("空白场景已有活动战局")); return true; }
				Player = PC;
				Original = PC->GetViewTarget();
				Owner = Session;
				Crowd = World->SpawnActor<AWSFBattleCrowdRendererActor>();
				Camera = World->SpawnActor<ACameraActor>(FVector(0,7000,9500), FRotator(-53.6,-90,0));
				if (!Camera.IsValid() || !Crowd.IsValid()) { Test.AddError(TEXT("无法创建视口对象")); return true; }
				PC->SetViewTarget(Camera.Get());
			}
			else if (Owner.Get() != Session || Revision != Session->GetSessionRevision() || !Crowd.IsValid())
			{
				Test.AddError(TEXT("采样期间世界或战局发生替换"));
				return true;
			}
			const int32 Speed = 1 << (Run % 3);
			if (!Warm)
			{
				Begin = Now;
				const bool bStarted = Start(*Session, Run >= 3);
				Revision = Session->GetSessionRevision();
				if (!Test.TestTrue(TEXT("重开并确认昼夜、军令和 1602 单位"), bStarted)) { return true; }
			}
			if (Warm < 120)
			{
				for (int32 I = 0; I < 10; ++I)
				{
					if (!Session->StepPausedBattle()) { Test.AddError(TEXT("预热失败")); return true; }
					++Warm;
				}
				return false;
			}
			if (!Handle.IsValid())
			{
				Steps.Reserve(300);
				Frames.Reserve(1500);
				Sync.Reserve(1500);
				Previous = Now;
				Handle = Session->OnBattleStep.AddLambda([this,Session]()
				{
					Steps.Add(Session->GetSimulation().TestProbe.LastWorldStepMs);
					if (Steps.Num() == 300) { Session->SetBattlePaused(true); }
				});
				Session->SetBattleTimeScale(float(Speed));
				Session->SetBattlePaused(false);
				return false;
			}
			Frames.Add(1000. * (Now-Previous));
			Previous = Now;
			Sync.Add(Crowd->GetLastSyncMs());
			if (Steps.Num() < 300) { return false; }
			Session->OnBattleStep.Remove(Handle);
			Handle.Reset();
			Test.TestTrue(TEXT("固定采样 121～420 步并完成群体同步"), Steps.Num() == 300
				&& Session->GetStepAccumulator().CurrentTickIndex == 420 && Sync.Last() > 0 && Steps.Last() > 0);
			Test.AddInfo(FString::Printf(TEXT("固定窗口 | %s %dx | 121-420 | 帧 %d | 步 %s 帧 %s CPU NA GPU NA 同步 %s"),
				Run < 3 ? TEXT("昼") : TEXT("夜"), Speed, Frames.Num(), *Describe(Steps), *Describe(Frames), *Describe(Sync)));
			Steps.Reset();
			Frames.Reset();
			Sync.Reset();
			Warm = 0;
			return ++Run == 6;
		}

	private:
		static FString Describe(TArray<double>& Values)
		{
			Values.Sort();
			int32 Slow = 0;
			for (double Value : Values) { Slow += Value > 1000. / 30; }
			return FString::Printf(TEXT("%.3f/%.3f/%d"), Values[(Values.Num()*99-1)/100], Values.Last(), Slow);
		}
		FAutomationTestBase& Test;
		TWeakObjectPtr<UWSFBattleWorldSubsystem> Owner;
		TWeakObjectPtr<APlayerController> Player;
		TWeakObjectPtr<AActor> Original;
		TWeakObjectPtr<ACameraActor> Camera;
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> Crowd;
		FDelegateHandle Handle;
		uint64 LastFrame = MAX_uint64, Revision = 0;
		double Begin = FPlatformTime::Seconds(), Previous = 0;
		int32 Run = 0, Warm = 0;
		TArray<double> Steps, Frames, Sync;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMeasure, "WarSim.Performance.BattleWindows",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FMeasure::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/Engine/Maps/Entry"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FWindow>(*this));
		return true;
	}
}
#endif

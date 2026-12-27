// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && !WITH_EDITOR && !UE_BUILD_SHIPPING
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "Battle/WSFBattleScenario.h"
#include "WSFBattleWorldSubsystem.h"

namespace WarPackaged
{
	/** 与编辑器 P0 窗口对齐。独立游戏不加载编辑器地图查找器，仅依赖已入包场景与世界时钟。 */
	class FWindows final : public IAutomationLatentCommand
	{
	public:
		explicit FWindows(FAutomationTestBase& InTest) : Test(InTest) {}
		~FWindows()
		{
			if (Owner.IsValid()) { Owner->OnBattleStep.Remove(StepHandle); }
		}

		bool Update() override
		{
			if (GFrameCounter == PreviousFrame) { return false; }
			PreviousFrame = GFrameCounter;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			auto* Battle = Scene ? Scene->GetBattle() : nullptr;
			if (!Battle || !Scene->IsReady() || !Scene->GetCrowd() || !Scene->Preset)
			{
				Test.AddError(TEXT("会战或群体渲染未就绪"));
				return true;
			}
			const int32 Speed = 1 << (Index % 3);
			const bool bNight = Index >= 3;
			if (!Warm)
			{
				Scene->Preset = DuplicateObject(Scene->Preset.Get(), Scene);
				Scene->Preset->Environment.FixedTimeOfDayNormalized = bNight ? 0.f : .5f;
				if (!Test.TestTrue(TEXT("重开千人战并核对天时和兵力"), Scene->RestartScenario({}) && Battle->BeginCombatPhase()
					&& Battle->GetSimulation().GetEnvironment().IsNightBattle() == bNight
					&& Battle->GetSimulation().GetUnits().NumUnits == 1602)) { return true; }
				Battle->SetBattlePaused(true);
			}
			if (Warm < 120)
			{
				for (int32 I = 0; I < 10; ++I)
				{
					if (!Battle->StepPausedBattle()) { Test.AddError(TEXT("会战预热失败")); return true; }
					++Warm;
				}
				return false;
			}
			const double Now = FPlatformTime::Seconds();
			if (!StepHandle.IsValid())
			{
				// 每个逻辑步单独记时。实时切换倍率，同一帧可能没有逻辑步，也可能执行多步。
				Owner = Battle;
				Begin = Previous = Now;
				Steps.Reserve(300);
				Frames.Reserve(1200);
				StepHandle = Battle->OnBattleStep.AddLambda([this, Battle]()
				{
					Steps.Add(Battle->GetSimulation().TestProbe.LastWorldStepMs);
					if (Steps.Num() == 300) { Battle->SetBattlePaused(true); }
				});
				Battle->SetBattleTimeScale(float(Speed));
				Battle->SetBattlePaused(false);
				return false;
			}
			if (Now - Begin > 60 || Battle != Owner.Get()) { Test.AddError(TEXT("采样超时或会话过期")); return true; }
			Frames.Add((Now - Previous) * 1000.);
			Previous = Now;
			if (Steps.Num() < 300) { return false; }
			Battle->OnBattleStep.Remove(StepHandle);
			StepHandle.Reset();
			Test.TestTrue(TEXT("仅测量 121～420 步"), Steps.Num() == 300 && Battle->GetStepAccumulator().CurrentTickIndex == 420);
			Test.AddInfo(FString::Printf(TEXT("固定窗口 | %s %dx | 121-420 | 帧 %d | 步 %s 帧 %s"),
				bNight ? TEXT("夜") : TEXT("昼"), Speed, Frames.Num(), *Describe(Steps), *Describe(Frames)));
			Steps.Reset();
			Frames.Reset();
			Warm = 0;
			return ++Index == 6;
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
		FDelegateHandle StepHandle;
		uint64 PreviousFrame = MAX_uint64;
		double Begin = 0, Previous = 0;
		int32 Index = 0, Warm = 0;
		TArray<double> Steps, Frames;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPackagedWindows, "WarSim.Packaged.GrandBattleWindows",
		EAutomationTestFlags::ClientContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FPackagedWindows::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_09_GrandBattle"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FWindows>(*this));
		return true;
	}
}
#endif

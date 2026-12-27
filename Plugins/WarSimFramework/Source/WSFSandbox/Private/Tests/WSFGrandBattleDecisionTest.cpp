// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Tests/AutomationCommon.h"
#include "UI/WSFBattleSandboxMode.h"
#include "UnrealClient.h"

namespace WSFGrandDecisionTests
{
	/** 同一地图依次只改天时、部署、引燃和风向。采样从暂停重开的第零步起算。 */
	class FDecision final : public IAutomationLatentCommand
	{
	public:
		explicit FDecision(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			auto* Scene = AWSFBattleScenario::Find(AutomationCommon::GetAnyGameWorld());
			if (!Scene || !Scene->IsReady()) { Test.AddError(TEXT("会战未装配")); return true; }
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			if (!Steps)
			{
				Scene->Preset = DuplicateObject(Scene->Preset.Get(), Scene);
				Scene->Preset->Environment.FixedTimeOfDayNormalized = Mode == 1 ? 0.f : .5f;
				if (!Test.TestTrue(TEXT("按天时重开"), Scene->RestartScenario({}))) { return true; }
				Battle.SetBattlePaused(true);
				const auto& Squad = Sim.GetSquads()[0];
				if (Mode == 2 && !Test.TestTrue(TEXT("战前将一团前移两米"),
					Sim.SetSquadDeploymentPosition(Squad.SquadId, Squad.AnchorPos2D + FVector2f(200, 0)))) { return true; }
				const auto Id = Sim.GetHeroes()[0].HeroId;
				if (Mode == 4 && !Test.TestTrue(TEXT("军师技改变风场"), Sim.TryCastHeroSkill(Id, 2, Target)
					&& Sim.GetEnvironment().GetWindVector().Equals(FVector2f(.8f, 0)))) { return true; }
				if (!Test.TestTrue(TEXT("按部署开战"), Battle.BeginCombatPhase())) { return true; }
				if (Mode >= 3 && !Test.TestTrue(TEXT("武将技引燃"), Sim.TryCastHeroSkill(Id, 1, Target))) { return true; }
			}
			for (int32 I = 0; I < 10; ++I)
			{
				if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("决策对照步进失败")); return true; }
				++Steps;
				for (const auto& Squad : Sim.GetSquads()) { Visible += Squad.bVisibleToEnemy; }
			}
			if (Steps < 120) { return false; }
			int32 Fires = 0;
			float Offset = 0;
			const auto& Field = Sim.GetBattleField();
			for (int32 Y = 0; Y < Field.GridHeight; ++Y)
			{
				for (int32 X = 0; X < Field.GridWidth; ++X)
				{
					if (Sim.GetCellElement(X, Y).ElementIndex == uint8(EWSFBuiltinElementType::Fire))
					{
						++Fires;
						Offset += Field.CellToWorldCenter(X, Y).X - Target.X;
					}
				}
			}
			Offset /= FMath::Max(1, Fires);
			const float Front = Sim.GetSquads()[0].AnchorPos2D.X;
			Test.AddInfo(FString::Printf(TEXT("会战决策 | %d | 可见团步 %d 首团 X %.1f 火格 %d 火心偏移 %.1f cm"),
				Mode, Visible, Front, Fires, Offset));
			switch (Mode)
			{
			case 0:
				Day = Visible;
				DayFront = Front;
				Test.TestEqual(TEXT("白昼无火"), Fires, 0);
				break;
			case 1:
				Test.TestTrue(TEXT("子夜可见军团时间降低"), Sim.GetEnvironment().IsNightBattle() && Visible < Day);
				break;
			case 2:
				Test.TestTrue(TEXT("改变部署影响接敌位置"), Front > DayFront + 10);
				break;
			case 3:
				Test.TestTrue(TEXT("静风点火生效"), Fires > 0 && Sim.GetEnvironment().GetWindVector().IsNearlyZero());
				Still = Offset;
				break;
			case 4:
				Test.TestTrue(TEXT("起风后火心更偏下风"), Fires > 0 && Offset > Still);
				break;
			}
			Steps = Visible = 0;
			return ++Mode == 5;
		}
	private:
		FAutomationTestBase& Test;
		const FVector2f Target = FVector2f(-1300, 1200);
		int32 Mode = 0, Steps = 0, Day = 0, Visible = 0;
		float DayFront = 0, Still = 0;
	};

	/** 按真实视口时钟采样。倍率只控制世界子系统，不调用手动步进，也不从墙钟向仿真注入步长。 */
	class FClock final : public IAutomationLatentCommand
	{
	public:
		explicit FClock(FAutomationTestBase& InTest) : Test(InTest) {}
		~FClock()
		{
			if (StatsOwner.IsValid() && StatsOwner->GetWorld() && StatsOwner->GetWorld()->GetGameViewport()
				&& StatsOwner->GetWorld()->GetGameViewport()->IsStatEnabled(TEXT("Unit")))
			{
				StatsOwner->ConsoleCommand(TEXT("stat unit"));
			}
		}
		virtual bool Update() override
		{
			if (GFrameCounter == LastFrame) { return false; }
			LastFrame = GFrameCounter;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? Cast<AWSFBattlePlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = PC ? AWSFBattleScenario::Find(World) : nullptr;
			auto* View = World ? World->GetGameViewport() : nullptr;
			if (!Scene || !Scene->IsReady() || !Scene->GetCrowd() || !View) { Test.AddError(TEXT("会战视口未就绪")); return true; }
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			const double Now = FPlatformTime::Seconds();
			if (Frames == 0)
			{
				if (!Mode && FParse::Param(FCommandLine::Get(), TEXT("WSFMeasureUnit")) && !View->IsStatEnabled(TEXT("Unit")))
				{
					StatsOwner = PC;
					PC->ConsoleCommand(TEXT("stat unit"));
				}
				if (!Scene->RestartScenario({}) || !Battle.BeginCombatPhase()) { Test.AddError(TEXT("实速开战失败")); return true; }
				Battle.SetBattleTimeScale(Mode == 4 ? 4.f : Mode == 1 ? 2.f : 1.f);
				if (Mode == 2 || Mode == 3)
				{
					Battle.SetBattlePaused(Mode == 2);
					if (!Test.TestTrue(TEXT("进入瞄准"), PC->ArmSkillAiming(Sim.GetHeroes()[0].HeroId, 0))) { return true; }
				}
				const float Scales[] = {1.f, 2.f, 0.f, .1f, 4.f};
				Test.TestTrue(TEXT("战场有效流速"), FMath::IsNearlyEqual(Battle.GetEffectiveBattleTimeScale(), Scales[Mode]));
			}
			if (Frames == 20)
			{
				First = Battle.GetStepAccumulator().CurrentTickIndex;
				LastStep = First;
				Start = Now;
			}
			if (Frames > 20)
			{
				Intervals.Add((Now - Previous) * 1000);
				Sync.Add(Scene->GetCrowd()->GetLastSyncMs());
				const int64 Current = Battle.GetStepAccumulator().CurrentTickIndex;
				Batch.Add(double(Current - LastStep));
				LastStep = Current;
				if (const auto* Unit = View->GetStatUnitData())
				{
					if (Unit->RawGameThreadTime > 0) { CPU.Add(Unit->RawGameThreadTime); }
					if (Unit->RawGPUFrameTime[0] > 0) { GPU.Add(Unit->RawGPUFrameTime[0]); }
				}
			}
			Previous = Now;
			if (++Frames <= 260) { return false; }
			const int64 Delta = Battle.GetStepAccumulator().CurrentTickIndex - First;
			const auto P99 = [](TArray<double>& Samples)
			{
				Samples.Sort();
				const double Result = Samples.IsEmpty() ? -1. : Samples[(Samples.Num() * 99 - 1) / 100];
				Samples.Reset();
				return Result;
			};
			Test.AddInfo(FString::Printf(TEXT("会战实速 | %d | 240 帧 %.3f 秒 %lld 步 P99 帧间隔 %.3f 游戏线程 %.3f GPU %.3f 群体同步 %.3f ms 每帧步数 %.0f"),
				Mode, Now - Start, Delta, P99(Intervals), P99(CPU), P99(GPU), P99(Sync), P99(Batch)));
			Test.TestTrue(TEXT("暂停瞄准不推进，运行时逻辑时钟前进"), Mode == 2 ? Delta == 0 : Delta > 0);
			if (Mode == 2 || Mode == 3)
			{
				Test.TestTrue(TEXT("重开后仍可持续瞄准"), PC->IsSkillAiming());
				PC->CancelSkillAiming();
			}
			Frames = 0;
			return ++Mode == 5;
		}
	private:
		FAutomationTestBase& Test;
		TWeakObjectPtr<AWSFBattlePlayerController> StatsOwner;
		uint64 LastFrame = MAX_uint64;
		int32 Frames = 0, Mode = 0;
		int64 First = 0, LastStep = 0;
		double Start = 0, Previous = 0;
		TArray<double> Intervals, CPU, GPU, Sync, Batch;
	};

	/** 通过 -WSFStepWindow 让实速对照覆盖完全相同的战斗区间。预热期间只走固定步，
	 *  在末步回调立即暂停，避免四倍速的尾批越过右边界。墙钟值只写入测试报告。 */
	class FWindow final : public IAutomationLatentCommand
	{
	public:
		explicit FWindow(FAutomationTestBase& InTest) : Test(InTest) {}
		~FWindow()
		{
			if (Owner.IsValid()) { Owner->OnBattleStep.Remove(Handle); }
			if (Stats.IsValid() && Stats->GetWorld() && Stats->GetWorld()->GetGameViewport()
				&& Stats->GetWorld()->GetGameViewport()->IsStatEnabled(TEXT("Unit"))) { Stats->ConsoleCommand(TEXT("stat unit")); }
		}

		bool Update() override
		{
			if (Last == GFrameCounter) { return false; }
			Last = GFrameCounter;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			auto* View = World ? World->GetGameViewport() : nullptr;
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (!Scene || !Scene->IsReady() || !View || !PC || !Scene->GetCrowd()) { Test.AddError(TEXT("固定窗口缺少战场")); return true; }
			auto& Battle = *Scene->GetBattle();
			const int32 Speed = 1 << (Run % 3);
			if (Warm == 0)
			{
				if (!Run && !View->IsStatEnabled(TEXT("Unit")))
				{
					Stats = PC;
					PC->ConsoleCommand(TEXT("stat unit"));
				}
				Scene->Preset = DuplicateObject(Scene->Preset.Get(), Scene);
				Scene->Preset->Environment.FixedTimeOfDayNormalized = Run < 3 ? .5f : 0.f;
				if (!Scene->RestartScenario({}) || !Battle.BeginCombatPhase()) { Test.AddError(TEXT("固定窗口开战失败")); return true; }
				Battle.SetBattlePaused(true);
			}
			if (Warm < 120)
			{
				for (int32 I = 0; I < 10; ++I)
				{
					if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("预热失败")); return true; }
					++Warm;
				}
				return false;
			}
			const double Now = FPlatformTime::Seconds();
			if (!Handle.IsValid())
			{
				Owner = &Battle;
				Start = Previous = Now;
				Steps.Reserve(300);
				Handle = Battle.OnBattleStep.AddLambda([this, &Battle]()
				{
					Steps.Add(Battle.GetSimulation().TestProbe.LastWorldStepMs);
					if (Steps.Num() == 300) { Battle.SetBattlePaused(true); }
				});
				Battle.SetBattleTimeScale(float(Speed));
				Battle.SetBattlePaused(false);
				return false;
			}
			if (Now - Start > 60 || Owner.Get() != &Battle) { Test.AddError(TEXT("窗口超时或战场被替换")); return true; }
			Frames.Add(1000 * (Now - Previous));
			Previous = Now;
			Sync.Add(Scene->GetCrowd()->GetLastSyncMs());
			Batch.Add(Steps.Num() - Recorded);
			Recorded = Steps.Num();
			if (const auto* Unit = View->GetStatUnitData())
			{
				if (Unit->RawGameThreadTime > 0) { CPU.Add(Unit->RawGameThreadTime); }
				if (Unit->RawGPUFrameTime[0] > 0) { GPU.Add(Unit->RawGPUFrameTime[0]); }
			}
			if (Recorded < 300) { return false; }
			Battle.OnBattleStep.Remove(Handle);
			Handle.Reset();
			Test.TestTrue(TEXT("严格覆盖第 121～420 步"), Recorded == 300 && Battle.GetStepAccumulator().CurrentTickIndex == 420);
			auto Describe = [](TArray<double>& Data)
			{
				if (Data.IsEmpty()) { return FString(TEXT("NA")); }
				Data.Sort();
				int32 Slow = 0;
				for (double Value : Data) { Slow += Value > 1000.0 / 30; }
				const auto Result = FString::Printf(TEXT("%.3f/%.3f/%d"), Data[(99 * Data.Num() - 1) / 100], Data.Last(), Slow);
				Data.Reset();
				return Result;
			};
			const int32 Count = Frames.Num();
			Batch.Sort();
			Test.AddInfo(FString::Printf(TEXT("固定窗口 | %s %dx | 121-420 | 帧 %d | 步 %s 帧 %s CPU %s GPU %s 同步 %s 批次峰值 %.0f"),
				Run < 3 ? TEXT("昼") : TEXT("夜"), Speed, Count, *Describe(Steps), *Describe(Frames),
				*Describe(CPU), *Describe(GPU), *Describe(Sync), Batch.Last()));
			Batch.Reset();
			Recorded = Warm = 0;
			return ++Run == 6;
		}
	private:
		FAutomationTestBase& Test;
		TWeakObjectPtr<UWSFBattleWorldSubsystem> Owner;
		TWeakObjectPtr<APlayerController> Stats;
		FDelegateHandle Handle;
		uint64 Last = MAX_uint64;
		int32 Run = 0, Warm = 0, Recorded = 0;
		double Start = 0, Previous = 0;
		TArray<double> Steps, Frames, CPU, GPU, Sync, Batch;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDecisionTest, "WarSim.Interactive.GrandBattleDecision",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FDecisionTest::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.GrandBattle"), AWSFBattleSandboxMode::StaticClass());
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		auto& Framework = FAutomationTestFramework::Get();
		Framework.EnqueueLatentCommand(MakeShared<FDecision>(*this));
		if (FParse::Param(FCommandLine::Get(), TEXT("WSFStepWindow")))
		{
			Framework.EnqueueLatentCommand(MakeShared<FWindow>(*this));
		}
		else { Framework.EnqueueLatentCommand(MakeShared<FClock>(*this)); }
		return true;
	}
}

#endif

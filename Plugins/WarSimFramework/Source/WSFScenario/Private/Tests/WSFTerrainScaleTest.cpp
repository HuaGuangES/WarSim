// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleView.h"
#include "Engine/Engine.h"
#include "GameFramework/PlayerController.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"

/**
 * @file WSFTerrainScaleTest.cpp
 * @brief 在独立 Entry 世界切换远景、近景、同镜头植被和千人战，实测分块地面与仿真成本。
 *        常规回归只验 256。大图分开测静态视口及千人仿真，不把预览容量当作战时碰撞与水面容量。
 */
namespace WSFTerrainScale
{
	enum class EPhase : uint8 { Setup, Flow, Water, Plants, Terrain, Far, Near, Foliage, Release, Combat };

	class FScaleRun final : public IAutomationLatentCommand
	{
	public:
		FScaleRun(FAutomationTestBase& InTest, int32 InSide) : Test(InTest), Side(InSide),
			bSoak(InSide == 256 && FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleSoak"))) {}

		~FScaleRun()
		{
			Samples.Stop();
			if (auto* PC = Player.Get(); PC && PC->GetViewTarget() == Camera.Get() && Original.IsValid())
			{
				PC->SetViewTarget(Original.Get());
			}
			if (Camera.IsValid()) { Camera->Destroy(); }
			if (Crowd.IsValid()) { Crowd->Destroy(); }
			if (Ground.IsValid()) { Ground->Destroy(); }
			if (auto* Session = Owner.Get(); Session && Revision) { Session->RequestEndBattleSession(Revision); }
			if (GEngine && Side < 1024 && FApp::IsUnattended()) { GEngine->ForceGarbageCollection(true); }
		}

		bool Update() override
		{
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			if (Begin == 0.) { Begin = FPlatformTime::Seconds(); }
			if (ElapsedMs(Begin) > (bSoak ? 420000. : 180000.))
			{
				Test.AddError(FString::Printf(TEXT("%d 格大图专项超时，阶段 %d"), Side, int32(Phase)));
				return true;
			}

			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Session = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (Phase == EPhase::Setup)
			{
				if (!World || !Session || !PC || !World->GetGameViewport()) { return false; }
				if (!Test.TestFalse(TEXT("测试世界无其他战局"), Session->IsBattleActive()) || !CheckMemory(true)) { return true; }
				Owner = Session;
				Player = PC;
				Original = PC->GetViewTarget();
				Asset.Reset(NewObject<UWSFBattleFieldAsset>());
				Phase = EPhase::Flow;
				return !MeasureField(Test, Side, *Asset);
			}
			if (!World || !Session || Session != Owner.Get() || !PC || PC != Player.Get()
				|| (Revision && (Session->GetSessionRevision() != Revision || !Session->IsBattleActive())))
			{
				Test.AddError(TEXT("实测期间世界、视口控制器或战局发生替换"));
				return true;
			}

			// 重操作分帧提交，保证自动化工作线程在大图整图操作之间可以处理消息。
			switch (Phase)
			{
			case EPhase::Flow:
				Phase = EPhase::Water;
				return !MeasureFlow(Test, Asset->Field);
			case EPhase::Water:
				Phase = EPhase::Plants;
				return !MeasureWater(Test, Asset->Field);
			case EPhase::Plants:
				Phase = EPhase::Terrain;
				return !MeasureVegetation(Test, *Asset);
			case EPhase::Terrain:
				if (!CheckMemory(false)) { return true; }
				Camera = World->SpawnActor<ACameraActor>();
				Ground = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
				if (!Test.TestTrue(TEXT("摄像机和地形创建成功"), Ground.IsValid() && Camera.IsValid())) { return true; }
				PC->SetViewTarget(Camera.Get());
				Phase = EPhase::Far;
				return !PrepareFar(Test, *Asset, *Ground.Get(), *Camera.Get());
			case EPhase::Release:
				// 大图已测完分块视口，给渲染线程和垃圾回收留出空间，再启动千人逻辑场。
				if (++Warm < 4) { return false; }
				return !BeginCombat(*World, *Session);
			case EPhase::Combat:
				return AdvanceCombat(*World, *Session);
			default:
				return AdvanceView(*World, *Session);
			}
		}

	private:
		bool CheckMemory(bool bReport)
		{
			// 实测前检查物理内存与系统提交余量。这里只给测试设置保守的停止线，不能作为产品容量承诺。
			const auto Stats = FPlatformMemory::GetStats();
			const uint64 MinBytes = uint64(Side == 1024 ? 4096 : Side == 512 ? 2560 : 1536) * 1024 * 1024;
			if (bReport)
			{
				Test.AddInfo(FString::Printf(TEXT("T10|%d|Run|rhi=%s rss=%llu available=%llu commitFree=%llu minFree=%llu"), Side,
					GDynamicRHI ? GDynamicRHI->GetName() : TEXT("None"), uint64(Stats.UsedPhysical),
					uint64(Stats.AvailablePhysical), uint64(Stats.AvailableVirtual), MinBytes));
			}
			if ((Stats.AvailablePhysical && Stats.AvailablePhysical < MinBytes)
				|| (Stats.AvailableVirtual && Stats.AvailableVirtual < MinBytes))
			{
				Test.AddError(FString::Printf(TEXT("%d 格测试可用内存不足，跳过后续分配"), Side));
				return false;
			}
			return true;
		}

		bool AdvanceView(UWorld& World, UWSFBattleWorldSubsystem& Session)
		{
			if (!Camera.IsValid() || !Ground.IsValid() || Player->GetViewTarget() != Camera.Get())
			{
				Test.AddError(TEXT("大图视口没有使用预期相机和地面"));
				return true;
			}
			if (++Warm == WarmFrames) { Samples.Start(World); }
			if (Warm <= WarmFrames || !Samples.Enough(36)) { return false; }
			const TCHAR* Name = Phase == EPhase::Far ? TEXT("Far") : Phase == EPhase::Near ? TEXT("Near") : TEXT("Foliage");
			if (!Samples.Report(Test, World, Side, Name, *Ground.Get())) { return true; }
			Warm = 0;
			if (Phase == EPhase::Far)
			{
				Phase = EPhase::Near;
				return !PrepareNear(Test, *Asset, *Ground.Get(), *Camera.Get());
			}
			if (Phase == EPhase::Near)
			{
				Phase = EPhase::Foliage;
				return !ShowPlants(Test, *Asset, *Ground.Get());
			}

			if (Side == 256) { return !BeginCombat(World, Session); }
			Ground->Destroy();
			Ground.Reset();
			Phase = EPhase::Release;
			if (GEngine && FApp::IsUnattended()) { GEngine->ForceGarbageCollection(true); }
			return false;
		}

		bool BeginCombat(UWorld& World, UWSFBattleWorldSubsystem& Session)
		{
			if (!CheckMemory(false)) { return false; }
			const double Start = FPlatformTime::Seconds();
			TMap<uint64, FWSFObstacleId> Handles;
			if (!Test.TestTrue(TEXT("两军各五百人、实体阻挡和交战军令"), StartSession(Test, Session, *Asset, Revision, Handles)))
			{
				return false;
			}
			SessionMs = ElapsedMs(Start);
			if (Side == 256)
			{
				// 同一地面由静态预览切为实际战斗网格，检查可拾取碰撞、植被和兵群都已激活。
				const double RenderStart = FPlatformTime::Seconds();
				Camera->SetActorLocationAndRotation(FVector(0., 5700., 8000.), FRotator(-54.5, -90., 0.));
				Ground->ForceRebuildTerrain();
				const int32 Plants = WSFVegetationView::Refresh(*Ground.Get(), *Asset, nullptr, true, false, &Handles);
				Crowd = World.SpawnActor<AWSFBattleCrowdRendererActor>();
				if (!Test.TestTrue(TEXT("真实战斗地形、兵群与植被就绪"), Crowd.IsValid() && Plants > 0
					&& Ground->GetGroundMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::QueryOnly)) { return false; }
				BattleViewMs = ElapsedMs(RenderStart);
			}
			Warm = 0;
			Phase = EPhase::Combat;
			return true;
		}

		bool AdvanceCombat(UWorld& World, UWSFBattleWorldSubsystem& Session)
		{
			const bool bDynamic = Side == 256;
			if (bDynamic && (!Ground.IsValid() || !Crowd.IsValid() || !Camera.IsValid() || Player->GetViewTarget() != Camera.Get()))
			{
				Test.AddError(TEXT("千人场景表现被撤换"));
				return true;
			}
			const auto& Probe = Session.GetSimulation().TestProbe;
			// 常规专项覆盖多次流场重建。长测用同一套双方千人输入连续推进 90 个仿真秒，
			// 保留原有 12 步预热，避免混淆模拟时间、GPU 帧间隔和平台墙钟。
			const int32 Count = bSoak ? 90 * 30 - WarmFrames : (bDynamic ? 90 : 30);
			if (Steps.Num() < Count)
			{
				if (!Test.TestTrue(TEXT("执行一个完整战斗逻辑步"), Session.StepPausedBattle())) { return true; }
				if (Warm < WarmFrames)
				{
					if (Warm == 0) { FirstStepMs = Probe.LastWorldStepMs; }
					if (++Warm == WarmFrames)
					{
						FlowSeconds = Probe.FlowSeconds;
						FlowDirections = Probe.FlowDirections;
						if (bDynamic) { Samples.Start(World); }
					}
				}
				else
				{
					Steps.Add(Probe.LastWorldStepMs);
					if (bDynamic) { Sync.Add(Crowd->GetLastSyncMs()); }
				}
				return false;
			}
			if (bDynamic && !Samples.Report(Test, World, Side, TEXT("Battle"), *Ground.Get(), Steps.Num())) { return true; }
			Steps.Sort();
			Sync.Sort();
			int32 Slow = 0;
			for (double Ms : Steps) { Slow += int32(Ms > 1000. / 30.); }
			const auto Memory = FPlatformMemory::GetStats();
			Test.AddInfo(FString::Printf(TEXT("T10|%d|Sim|units=%d trunks=16 dynamic=%d initMs=%.5f viewMs=%.5f firstMs=%.5f ")
				TEXT("warm=%d steps=%d step50=%.5f step95=%.5f stepMax=%.5f slow=%d flowUpdates=%lld flowMs=%.5f sync50=%.5f rss=%llu"),
				Side, Session.GetSimulation().GetUnits().NumUnits, int32(bDynamic), SessionMs, BattleViewMs, FirstStepMs,
				WarmFrames, Steps.Num(), Percentile(Steps, 50), Percentile(Steps, 95), Steps.Last(), Slow,
				int64(Probe.FlowDirections - FlowDirections), 1000. * (Probe.FlowSeconds - FlowSeconds),
				Percentile(Sync, 50), uint64(Memory.UsedPhysical)));
			Test.TestTrue(TEXT("千人场景采样完整且同步有效"), Session.GetStepAccumulator().CurrentTickIndex == WarmFrames + Count
				&& Steps.Last() > 0. && (!bDynamic || Percentile(Sync, 50) > 0.));
			Test.TestTrue(TEXT("千人场景预热后的采样区间包含流场更新"), Probe.FlowDirections > FlowDirections);
			return true;
		}

		static constexpr int32 WarmFrames = 12;
		FAutomationTestBase& Test;
		const int32 Side;
		const bool bSoak;
		EPhase Phase = EPhase::Setup;
		FViewportSamples Samples;
		TStrongObjectPtr<UWSFBattleFieldAsset> Asset;
		TWeakObjectPtr<UWSFBattleWorldSubsystem> Owner;
		TWeakObjectPtr<APlayerController> Player;
		TWeakObjectPtr<AActor> Original;
		TWeakObjectPtr<ACameraActor> Camera;
		TWeakObjectPtr<AWSFDynamicBattleTerrainActor> Ground;
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> Crowd;
		uint64 LastFrame = MAX_uint64, Revision = 0;
		double Begin = 0., SessionMs = 0., BattleViewMs = -1., FirstStepMs = 0., FlowSeconds = 0.;
		int64 FlowDirections = 0;
		int32 Warm = 0;
		TArray<double> Steps, Sync;
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainScaleTest, "WarSim.Performance.TerrainScale",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
	| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainScaleTest::RunTest(const FString& Parameters)
{
	int32 Only = 0;
	if (FParse::Value(FCommandLine::Get(), TEXT("WSFTerrainScaleOnly="), Only)
		&& Only != 256 && Only != 512 && Only != 1024)
	{
		AddError(TEXT("WSFTerrainScaleOnly 仅支持 256、512、1024"));
		return false;
	}
	const bool bFull = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleFull"));
	if (!AutomationOpenMap(TEXT("/Engine/Maps/Entry"), true)) { return false; }
	for (int32 Side : {256, 512, 1024})
	{
		if (Only ? Side == Only : (bFull || Side == 256))
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<WSFTerrainScale::FScaleRun>(*this, Side));
		}
	}
	return true;
}

#endif

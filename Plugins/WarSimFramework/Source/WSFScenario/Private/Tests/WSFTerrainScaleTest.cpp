// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleGPU.h"
#include "Tests/WSFTerrainScaleMix.h"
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
	enum class EPhase : uint8 { Setup, Flow, Water, Plants, Terrain, Far, Sweep, Near, NearHidden,
		NearRestored, Probe, GPU, Foliage, Release, Combat };

	class FScaleRun final : public IAutomationLatentCommand
	{
	public:
		FScaleRun(FAutomationTestBase& InTest, int32 InSide, EMixCase InMix) : Test(InTest), Side(InSide), Mix(InMix),
			bSoak(InSide == 256 && FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleSoak"))) {}

		~FScaleRun()
		{
			Samples.Stop();
			RestoreView();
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
			// 扩展视口多 1,080 个测量帧和 60 帧预热。按每秒 6 帧额外预留 190 秒。
			if (ElapsedMs(Begin) > (bSoak ? 420000. : 180000.) + (bMeasureGPU ? 190000. : 0.))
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

		/** 控制组只屏蔽主视口的地面。不注销代理，不触碰光追开关，随后原样恢复。 */
		void RestoreView()
		{
			if (bMasked && Player.IsValid() && Ground.IsValid())
			{
				Player->HiddenActors.RemoveSingle(Ground.Get());
			}
			bMasked = false;
		}

		/** 核验三次实际投影、相机、布局和主视口遮蔽集合。窗口间重做预热，抵消异步计时的延迟。 */
		bool CheckNearView()
		{
			auto* Local = Player->GetLocalPlayer();
			FViewport* Viewport = Local && Local->ViewportClient ? Local->ViewportClient->Viewport : nullptr;
			FSceneViewProjectionData Projection;
			if (!Test.TestTrue(TEXT("近景控制组有有效投影"), Viewport && Local->GetProjectionData(Viewport, Projection)
				&& Projection.IsValidViewRectangle())) { return false; }
			const FMatrix Matrix = Projection.ComputeViewProjectionMatrix();
			const auto Levels = Ground->GetDisplayLODLevels();
			if (Phase == EPhase::Near && NearLevels.IsEmpty())
			{
				if (!Test.TestFalse(TEXT("主视口未预先隐藏测试地面"), Player->HiddenActors.Contains(Ground.Get()))) { return false; }
				NearProjection = Matrix;
				NearLevels.Append(Levels.GetData(), Levels.Num());
			}
			TSet<FPrimitiveComponentId> Hidden;
			Player->BuildHiddenComponentList(Projection.ViewOrigin, Hidden);
			if (!Test.TestTrue(TEXT("近景显示、隐藏、恢复时视角与布局一致"),
				NearProjection.Equals(Matrix) && !Levels.IsEmpty() && Levels.Num() == NearLevels.Num()
				&& bMasked == (Phase == EPhase::NearHidden))) { return false; }
			for (int32 I = 0; I < Levels.Num(); ++I)
			{
				const UMeshComponent* Chunk = Ground->GetDisplayChunk(I);
				if (!Chunk || !Chunk->IsRegistered() || NearLevels[I] != Levels[I]
					|| Hidden.Contains(Chunk->GetPrimitiveSceneId()) != bMasked)
				{
					Test.AddError(TEXT("近景控制组的分块、精度或视口遮蔽不符"));
					return false;
				}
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
			if (Phase == EPhase::GPU && GPU.IsMoving() && Warm == WarmFrames / 2
				&& !GPU.ReadProjection(Test, *Asset, *Ground.Get(), *Camera.Get())) { return true; }
			const bool bControl = Phase == EPhase::NearHidden || Phase == EPhase::NearRestored;
			if (++Warm == WarmFrames)
			{
				if (bMeasureGPU && (Phase == EPhase::Near || bControl) && !CheckNearView()) { return true; }
				Samples.Start(World, bMeasureGPU ? Ground.Get() : nullptr);
			}
			if (Warm <= WarmFrames) { return false; }
			if (Phase == EPhase::GPU) { return AdvanceGPU(World); }
			const bool bTrackCamera = Phase == EPhase::Sweep || Phase == EPhase::Probe;
			if (bTrackCamera && Sweep.Times.Num() < FScaleLOD::Frames)
			{
				Sweep.Advance(*Asset, *Ground.Get(), *Camera.Get());
				return false;
			}
			if (!Samples.Enough(bMeasureLOD ? FScaleLOD::Frames : 36)) { return false; }
			const TCHAR* Name = bTrackCamera ? Sweep.Name() : Phase == EPhase::Far ? TEXT("Far")
				: Phase == EPhase::Near ? TEXT("Near") : Phase == EPhase::NearHidden ? TEXT("NearHidden")
				: Phase == EPhase::NearRestored ? TEXT("NearRestored") : TEXT("Foliage");
			const TCHAR* Tag = bControl ? TEXT("T17") : Phase == EPhase::Probe ? TEXT("T15") : TEXT("T10");
			if (!Samples.Report(Test, World, Side, Name, *Ground.Get(), INDEX_NONE, Tag)
				|| (bTrackCamera && !Sweep.Report(Test, Side))) { return true; }
			Warm = 0;
			if (bMeasureGPU && (Phase == EPhase::Near || bControl))
			{
				if (!CheckNearView()) { return true; }
				if (Phase == EPhase::Near)
				{
					Player->HiddenActors.Add(Ground.Get());
					bMasked = true;
					Phase = EPhase::NearHidden;
					return false;
				}
				if (Phase == EPhase::NearHidden)
				{
					RestoreView();
					Phase = EPhase::NearRestored;
					return false;
				}
				Phase = EPhase::Near;
			}
			if (Phase == EPhase::Far && bMeasureLOD)
			{
				Phase = EPhase::Sweep;
				return false;
			}
			if (Phase == EPhase::Far || Phase == EPhase::Sweep)
			{
				Phase = EPhase::Near;
				return !PrepareNear(Test, *Asset, *Ground.Get(), *Camera.Get());
			}
			if (Phase == EPhase::Near || Phase == EPhase::Probe)
			{
				if (bMeasureLOD && Side == 256 && Sweep.Path != EPath::Teleport)
				{
					Phase = EPhase::Probe;
					return !Sweep.Prepare(Test, EPath(uint8(Sweep.Path) + 1), *Asset, *Ground.Get(), *Camera.Get());
				}
				if (bMeasureGPU)
				{
					Phase = EPhase::GPU;
					GPU.Begin(*Asset, *Ground.Get(), *Camera.Get());
					return false;
				}
				return !BeginFoliage();
			}

			if (Side == 256) { return !BeginCombat(World, Session); }
			Ground->Destroy();
			Ground.Reset();
			Phase = EPhase::Release;
			if (GEngine && FApp::IsUnattended()) { GEngine->ForceGarbageCollection(true); }
			return false;
		}

		bool AdvanceGPU(UWorld& World)
		{
			const int32 Count = GPU.FrameCount();
			if (GPU.Times.Num() < Count)
			{
				GPU.Advance(*Asset, *Ground.Get(), *Camera.Get());
				return false;
			}
			if (!Samples.Enough(Count)) { return false; }
			if (!Samples.Report(Test, World, Side, GPU.Name(), *Ground.Get(), INDEX_NONE, TEXT("T16"))
				|| !GPU.Report(Test, Side)) { return true; }
			Warm = 0;
			if (GPU.Next(*Asset, *Ground.Get(), *Camera.Get())) { return false; }
			return !BeginFoliage();
		}

		bool BeginFoliage()
		{
			if (Phase != EPhase::Near)
			{
				// 按旧近景的进场顺序复现远景、左移和右移，避免实测轨迹留下的迟滞状态影响植被对照。
				Ground->UpdatePreviewView(Asset->Field, Asset->Palette, FVector(0., Side * 38., Side * 115.));
				Ground->UpdatePreviewView(Asset->Field, Asset->Palette, FVector(-3200., -1800., 2700.));
				const FVector Eye(3200., -1800., 2700.);
				Camera->SetActorLocationAndRotation(Eye, FRotator(-63., -90., 0.));
				Ground->UpdatePreviewView(Asset->Field, Asset->Palette, Eye);
			}
			Phase = EPhase::Foliage;
			return ShowPlants(Test, *Asset, *Ground.Get());
		}

		bool BeginCombat(UWorld& World, UWSFBattleWorldSubsystem& Session)
		{
			if (!CheckMemory(false)) { return false; }
			if (Mix.Enabled() && !Mix.Prepare(Test, *Asset)) { return false; }
			FWSFBattleField25D Runtime;
			const double Start = FPlatformTime::Seconds();
			if (Mix.Enabled() && !Mix.Compile(Test, *Asset, Runtime)) { return false; }
			TMap<uint64, FWSFObstacleId> Handles;
			if (!Test.TestTrue(TEXT("两军各五百人、实体阻挡和交战军令"),
				StartSession(Test, Session, *Asset, Mix.Enabled() ? Runtime : Asset->Field, Revision, Handles)))
			{
				return false;
			}
			SessionMs = ElapsedMs(Start);
			if (Side == 256)
			{
				// 同一地面由静态预览切为实际战斗网格，检查可拾取碰撞、植被和兵群都已激活。
				const double RenderStart = FPlatformTime::Seconds();
				Camera->SetActorLocationAndRotation(FVector(0., 5700., 8000.), FRotator(-54.5, -90., 0.));
				if (Mix.Enabled()) { Ground->SetTerrainLayers(Asset->Layers); }
				Ground->ForceRebuildTerrain();
				const int32 Plants = WSFVegetationView::Refresh(*Ground.Get(), *Asset, nullptr, true, false, &Handles);
				Crowd = World.SpawnActor<AWSFBattleCrowdRendererActor>();
				if (!Test.TestTrue(TEXT("真实战斗地形、兵群与植被就绪"), Crowd.IsValid() && Plants > 0
					&& Ground->GetGroundMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::QueryOnly)) { return false; }
				Crowd->BindDisplayGround(Ground.Get());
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
				if (Mix.Enabled()) { Mix.Observe(Session.GetSimulation()); }
				if (Warm < WarmFrames)
				{
					if (Warm == 0) { FirstStepMs = Probe.LastWorldStepMs; }
					if (++Warm == WarmFrames)
					{
						FlowSeconds = Probe.FlowSeconds;
						FlowDirections = Probe.FlowDirections;
						if (bDynamic) { Samples.Start(World, bMeasureGPU ? Ground.Get() : nullptr); }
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
			if (Mix.Enabled() && !Mix.Report(Test, *Asset, Session.GetSimulation())) { return true; }
			Steps.Sort();
			Sync.Sort();
			int32 Slow = 0;
			for (double Ms : Steps) { Slow += int32(Ms > 1000. / 30.); }
			const auto Memory = FPlatformMemory::GetStats();
			Test.AddInfo(FString::Printf(TEXT("T10|%d|Sim|units=%d trunks=16 dynamic=%d initMs=%.5f viewMs=%.5f firstMs=%.5f ")
				TEXT("warm=%d steps=%d step50=%.5f step95=%.5f stepMax=%.5f slow=%d flowUpdates=%lld flowMs=%.5f sync50=%.5f rss=%llu step99=%.5f"),
				Side, Session.GetSimulation().GetUnits().NumUnits, int32(bDynamic), SessionMs, BattleViewMs, FirstStepMs,
				WarmFrames, Steps.Num(), Percentile(Steps, 50), Percentile(Steps, 95), Steps.Last(), Slow,
				int64(Probe.FlowDirections - FlowDirections), 1000. * (Probe.FlowSeconds - FlowSeconds),
				Percentile(Sync, 50), uint64(Memory.UsedPhysical), Percentile(Steps, 99)));
			Test.TestTrue(TEXT("千人场景采样完整且同步有效"), Session.GetStepAccumulator().CurrentTickIndex == WarmFrames + Count
				&& Steps.Last() > 0. && (!bDynamic || Percentile(Sync, 50) > 0.));
			Test.TestTrue(TEXT("千人场景预热后的采样区间包含流场更新"), Probe.FlowDirections > FlowDirections);
			if (bDynamic && bMeasureLOD) { MeasureDynamic(Test, *Ground.Get(), Session.GetSimulation()); }
			return true;
		}

		static constexpr int32 WarmFrames = 12;
		FAutomationTestBase& Test;
		const int32 Side;
		FMixTrial Mix;
		const bool bSoak;
		const bool bMeasureGPU = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleGPU"));
		const bool bMeasureLOD = bMeasureGPU || FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleLOD"));
		FScaleLOD Sweep;
		FScaleGPU GPU;
		TArray<uint8> NearLevels;
		FMatrix NearProjection = FMatrix::Identity;
		bool bMasked = false;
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
	using WSFTerrainScale::EMixCase;
	const bool bMix = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleMix"));
	const bool bControl = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleMix=Control"));
	FString Variant;
	if ((bMix && bControl) || (!bControl && FParse::Value(FCommandLine::Get(), TEXT("WSFTerrainScaleMix="), Variant)))
	{
		AddError(TEXT("请选择 -WSFTerrainScaleMix 或 -WSFTerrainScaleMix=Control，不能同时指定"));
		return false;
	}
	const EMixCase Mode = bMix ? EMixCase::Mixed : bControl ? EMixCase::Control : EMixCase::Off;
	if (!AutomationOpenMap(TEXT("/Engine/Maps/Entry"), true)) { return false; }
	for (int32 Side : {256, 512, 1024})
	{
		if (Only ? Side == Only : (bFull || Side == 256))
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<WSFTerrainScale::FScaleRun>(*this, Side, Mode));
		}
	}
	return true;
}

#endif

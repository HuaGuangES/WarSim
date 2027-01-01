// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleWorkloads.h"
#include "Components/MeshComponent.h"
#include "ConvexVolume.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "GameFramework/PlayerController.h"
#include "HAL/IConsoleManager.h"
#include "Misc/App.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeLock.h"
#include "ProfilingDebugging/ABTesting.h"
#include "SceneView.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainMetrics.h"

namespace WSFTerrainScale
{
	/**
	 * UE 在 GPU 帧尾完成后回传 Basepass 的实际忙碌时间。观察器只有一个全局名额，
	 * 仅在无人值守专项、没有引擎 AB 测试时短时占用，在窗口结束和异常退出时解除。
	 * 工作线程只持有当前窗口的收集器，不能捕获自动化命令或任何关卡对象。
	 */
	class FBasePassMonitor final
	{
		struct FBuffer
		{
			FCriticalSection Lock;
			TArray<double> Values;
		};

		TSharedPtr<FBuffer, ESPMode::ThreadSafe> Buffer;

		/** 有些引擎分支没有单项 GPU 计数委托，此时保留 RHI 整帧读数并明确报告该项缺测。 */
		template<class T>
		static bool Observe(FName Name, TFunction<void(double)> Sink)
		{
			if constexpr (requires { T::SetGPUCounter.IsBound(); T::StaticIsActive(); })
			{
				if (!T::StaticIsActive() && T::SetGPUCounter.IsBound())
				{
					T::SetGPUCounter.ExecuteIfBound(Name, MoveTemp(Sink));
					return true;
				}
			}
			return false;
		}

	public:
		~FBasePassMonitor() { Stop(); }

		void Start()
		{
#if ENABLE_ABTEST
			// 通道观测和整帧基准分开运行，避免将 GPU 事件采集开销误算成两种渲染实现的差值。
			if (!FApp::IsUnattended() || !FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleBasePass"))) { return; }
			auto Target = MakeShared<FBuffer, ESPMode::ThreadSafe>();
			if (Observe<FABTest>(FName(TEXT("Basepass")), [Target](double BusyMs)
				{
					FScopeLock Guard(&Target->Lock);
					Target->Values.Add(BusyMs);
				}))
			{
				Buffer = Target;
			}
#endif
		}

		TArray<double> Stop()
		{
#if ENABLE_ABTEST
			if (Buffer)
			{
				Observe<FABTest>(NAME_None, {});
				auto Done = MoveTemp(Buffer);
				FScopeLock Guard(&Done->Lock);
				return MoveTemp(Done->Values);
			}
#endif
			return {};
		}
	};

	/**
	 * 显式扩展测试才启用。保留 T16 的分块和字节请求量，另用帧末标记采集 T17 渲染工作。
	 * 只在结束采样后等待渲染线程，不在计时区间逐帧同步。
	 * 视锥用实际主视图的包围盒交集重算，与着色器绘制数量或遮挡后的可见数量区分开。
	 */
	struct FScaleRenderStats
	{
		explicit FScaleRenderStats(AWSFDynamicBattleTerrainActor& Ground)
			: Actor(&Ground), Initial(Ground.GetTerrainRenderStats()), Last(Initial)
		{
		}

		void Capture(bool bDiscard)
		{
			RenderWork.MarkFrame();
			if (bDiscard) { BasePass.Start(); return; }
			const auto* Ground = Actor.Get();
			const auto* World = Ground ? Ground->GetWorld() : nullptr;
			const auto* Player = World ? World->GetFirstPlayerController() : nullptr;
			const auto* Local = Player ? Player->GetLocalPlayer() : nullptr;
			FViewport* Viewport = Local && Local->ViewportClient ? Local->ViewportClient->Viewport : nullptr;
			FSceneViewProjectionData Projection;
			if (!Viewport || !Local->GetProjectionData(Viewport, Projection) || !Projection.IsValidViewRectangle())
			{
				bValid = false;
				return;
			}

			FConvexVolume Frustum;
			GetViewFrustumBounds(Frustum, Projection.ComputeViewProjectionMatrix(), true);
			int32 Candidates = 0;
			for (int32 I = 0; I < Ground->GetDisplayLODLevels().Num(); ++I)
			{
				const auto* Item = Ground->GetDisplayChunk(I);
				if (!Item || !Item->IsVisible()) { bValid = false; continue; }
				const FBoxSphereBounds& Bounds = Item->GetBounds();
				Candidates += int32(Frustum.IntersectBox(Bounds.Origin, Bounds.BoxExtent));
			}
			InView.Add(Candidates);

			const auto& Now = Ground->GetTerrainRenderStats();
			bValid &= Now.bGPU == Initial.bGPU && Now.Chunks == Initial.Chunks
				&& Now.Outside >= 0 && Now.Outside <= Now.Chunks
				&& Now.TopologyChanges >= Last.TopologyChanges && Now.SeamChanges >= Last.SeamChanges
				&& Now.MorphChanges >= Last.MorphChanges && Now.ProxyRebuilds >= Last.ProxyRebuilds
				&& Now.HeightBytes >= Last.HeightBytes && Now.AttributeBytes >= Last.AttributeBytes;
			PeakOutside = FMath::Max(PeakOutside, Now.Outside);
			PeakPredicted = FMath::Max(PeakPredicted, Now.Predicted);
			PeakDeferred = FMath::Max(PeakDeferred, Now.Deferred);
			const uint64 Delta = Now.TopologyChanges - Last.TopologyChanges;
			ChangedFrames += int32(Delta > 0);
			PeakTopology = FMath::Max(PeakTopology, Delta);
			PeakProxy = FMath::Max(PeakProxy, Now.ProxyRebuilds - Last.ProxyRebuilds);
			PeakHeight = FMath::Max(PeakHeight, Now.HeightBytes - Last.HeightBytes);
			PeakAttributes = FMath::Max(PeakAttributes, Now.AttributeBytes - Last.AttributeBytes);
			Last = Now;
		}

		bool Report(FAutomationTestBase& Test, int32 Side, const TCHAR* Phase, int32 Frames, int32 Screen)
		{
			InView.Sort();
			// UE 5.9 的动态光追几何也能写屏幕时间戳。A/B 可将这个距离设为 0 排除光追更新，仍保留真实光追。
			const auto* Distance = IConsoleManager::Get().FindConsoleVariable(TEXT("r.RayTracing.DynamicGeometryLastRenderTimeUpdateDistance"));
			const uint64 Heights = Last.HeightBytes - Initial.HeightBytes;
			const bool bControl = FCString::Strcmp(Phase, TEXT("NearHidden")) == 0 || FCString::Strcmp(Phase, TEXT("NearRestored")) == 0;
			Test.AddInfo(FString::Printf(TEXT("%s|%d|%sStats|frames=%d gpu=%d chunks=%d screen=%d rtStampCm=%.3f ")
				TEXT("frustum95=%.0f frustumMax=%.0f peakOutside=%d peakDeferred=%d peakPredicted=%d ")
				TEXT("topology=%llu changedFrames=%d peakTopology=%llu seams=%llu morph=%llu proxies=%llu peakProxies=%llu ")
				TEXT("heightBytes=%llu peakHeightBytes=%llu attributeBytes=%llu peakAttributeBytes=%llu"),
				bControl ? TEXT("T17") : TEXT("T16"), Side, Phase, Frames, int32(Last.bGPU), Last.Chunks, Screen, Distance ? Distance->GetFloat() : 0.f,
				Percentile(InView, 95), Percentile(InView, 100), PeakOutside, PeakDeferred, PeakPredicted,
				Last.TopologyChanges - Initial.TopologyChanges, ChangedFrames, PeakTopology, Last.SeamChanges - Initial.SeamChanges,
				Last.MorphChanges - Initial.MorphChanges, Last.ProxyRebuilds - Initial.ProxyRebuilds, PeakProxy,
				Heights, PeakHeight, Last.AttributeBytes - Initial.AttributeBytes, PeakAttributes));

			if (!Test.TestTrue(TEXT("窗口内地形计数连续、视锥测量完整，组件总数与尺寸一致"),
				bValid && Last.bGPU && InView.Num() == Frames && Frames > 0 && InView.Last() > 0 && InView.Last() <= Last.Chunks
				&& Last.Chunks == FMath::Square(Side / 64))) { return false; }
			if (!ReportRenderWork(Test, Side, Phase, Frames)) { return false; }
			if (FCString::Strcmp(Phase, TEXT("Patch")) == 0)
			{
				return Test.TestTrue(TEXT("局部形变确实提交高度更新，单帧未重传全图"),
					Heights > 0 && PeakHeight < uint64(Side) * Side * sizeof(float));
			}
			return Test.TestTrue(TEXT("纯视图更新不重传高度场"), FCString::Strcmp(Phase, TEXT("Battle")) == 0 || Heights == 0);
		}

	private:
		/** 输出每项累计工作时间、单帧 P95 及次数。Apply 内部可能更新光追，不能与 Ray 重复累加。 */
		bool ReportRenderWork(FAutomationTestBase& Test, int32 Side, const TCHAR* Phase, int32 Frames)
		{
			using namespace WSFTerrainMetrics;
			auto Pass = BasePass.Stop();
			Pass.Sort();
			const TArray<FSample> Samples = RenderWork.Resolve();
			if (!Test.TestTrue(TEXT("渲染帧末标记与采样窗口帧数一致"), Samples.Num() == Frames && Frames > 0)) { return false; }

			const TCHAR* WorkNames[] = { TEXT("apply"), TEXT("upload"), TEXT("ray"), TEXT("gather") };
			static_assert(UE_ARRAY_COUNT(WorkNames) == int32(EWork::Count));
			FString Line = FString::Printf(TEXT("T17|%d|%sRT|frames=%d"), Side, Phase, Frames);
			Line += FString::Printf(TEXT(" basePassFrames=%d basePass50=%.6f basePass95=%.6f"),
				Pass.Num(), Percentile(Pass, 50), Percentile(Pass, 95));
			TArray<double> Times;
			Times.Reserve(Frames);
			for (int32 I = 0; I < int32(EWork::Count); ++I)
			{
				Times.Reset();
				double TotalMs = 0.;
				uint64 Calls = 0;
				for (const auto& Frame : Samples)
				{
					Times.Add(Frame.TimeMs[I]);
					TotalMs += Frame.TimeMs[I];
					Calls += Frame.Calls[I];
				}
				Times.Sort();
				Line += FString::Printf(TEXT(" %sCalls=%llu %sMs=%.6f %s95=%.6f"),
					WorkNames[I], Calls, WorkNames[I], TotalMs, WorkNames[I], Percentile(Times, 95));
			}

			uint64 PeakBytes = 0;
			for (const auto& Frame : Samples)
			{
				uint64 Sum = 0;
				for (uint64 Bytes : Frame.Bytes) { Sum += Bytes; }
				PeakBytes = FMath::Max(PeakBytes, Sum);
			}
			const auto& End = Samples.Last().Bytes;
			Line += FString::Printf(TEXT(" vertexBytes=%llu indexBytes=%llu heightBytes=%llu colorBytes=%llu rayBytes=%llu peakBytes=%llu"),
				End[int32(EPool::Vertices)], End[int32(EPool::Indices)], End[int32(EPool::Height)],
				End[int32(EPool::Color)], End[int32(EPool::Ray)], PeakBytes);
			Test.AddInfo(Line);
			return Test.TestTrue(TEXT("窗口末有共享顶点、索引、格心高度和地表颜色资源"),
				End[int32(EPool::Vertices)] > 0 && End[int32(EPool::Indices)] > 0
				&& End[int32(EPool::Height)] >= uint64(Side) * Side * sizeof(float) && End[int32(EPool::Color)] > 0);
		}

		WSFTerrainMetrics::FWindow RenderWork;
		FBasePassMonitor BasePass;
		TWeakObjectPtr<AWSFDynamicBattleTerrainActor> Actor;
		FWSFTerrainRenderStats Initial, Last;
		TArray<double> InView;
		uint64 PeakHeight = 0, PeakAttributes = 0, PeakTopology = 0, PeakProxy = 0;
		int32 PeakOutside = 0, PeakDeferred = 0, PeakPredicted = 0, ChangedFrames = 0;
		bool bValid = true;
	};
}

#endif

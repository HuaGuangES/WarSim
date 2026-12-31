// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleWorkloads.h"
#include "Camera/CameraActor.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicRHI.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GPUProfiler.h"
#include "HAL/PlatformMemory.h"
#include "Misc/CoreDelegates.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFVegetationView.h"

namespace WSFTerrainScale
{
	/**
	 * 整帧统计。OnEndFrame 的间距是引擎墙钟，GPU 使用 RHI 给出的独立历史游标。
	 * GPU 采样存在流水线延迟，不能与同序号游戏帧相减，也不能归因到某一个 Actor。
	 * 后端未提供 GPU 计时时仍记录实测样本数并判定该窗口不合格。
	 */
	class FViewportSamples
	{
	public:
		~FViewportSamples() { Stop(); }

		void Start(UWorld& World)
		{
			Stop();
			RenderStart = float(World.GetTimeSeconds());
			Wall.Reset();
			GPU.Reset();
			Previous = 0.;
			Disjoint = 0;
			Handle = FCoreDelegates::OnEndFrame.AddRaw(this, &FViewportSamples::Capture);
		}

		bool Enough(int32 Count) const { return Wall.Num() >= Count; }

		bool Report(FAutomationTestBase& Test, UWorld& World, int32 Side, const TCHAR* Phase,
			const AWSFDynamicBattleTerrainActor& Ground, int32 BattleSteps = INDEX_NONE)
		{
			Stop();
			FVector2D ViewportSize = FVector2D::ZeroVector;
			if (const auto* Client = World.GetGameViewport()) { Client->GetViewportSize(ViewportSize); }
			TArray<UDynamicMeshComponent*> Meshes;
			Ground.GetComponents(Meshes);
			int32 Visible = 0;
			for (const auto* Item : Meshes)
			{
				if (Item != Ground.GetGroundMeshComponent() && Item != Ground.GetWaterMeshComponent()
					&& Item->IsVisible() && Item->GetLastRenderTime() > RenderStart) { ++Visible; }
			}
			TArray<UInstancedStaticMeshComponent*> Parts;
			Ground.GetComponents(Parts);
			int32 PlantParts = 0;
			for (const auto* Part : Parts)
			{
				if (Part->IsVisible() && Part->GetInstanceCount() && Part->GetLastRenderTime() > RenderStart) { ++PlantParts; }
			}
			Wall.Sort();
			GPU.Sort();
			const auto Memory = FPlatformMemory::GetStats();
			Test.AddInfo(FString::Printf(TEXT("T10|%d|%s|width=%d height=%d visible=%d plantParts=%d frames=%d wall50=%.5f wall95=%.5f ")
				TEXT("gpuFrames=%d gpu50=%.5f gpu95=%.5f disjoint=%d rss=%llu"), Side, Phase, int32(ViewportSize.X),
				int32(ViewportSize.Y), Visible, PlantParts, Wall.Num(), Percentile(Wall, 50), Percentile(Wall, 95),
				GPU.Num(), Percentile(GPU, 50), Percentile(GPU, 95), Disjoint, uint64(Memory.UsedPhysical)));
			const bool bBattle = FCString::Strcmp(Phase, TEXT("Battle")) == 0;
			const bool bPlants = bBattle || FCString::Strcmp(Phase, TEXT("Foliage")) == 0;
			return Test.TestTrue(TEXT("视口存在且本窗口确有分块被渲染"),
				ViewportSize.X > 0 && ViewportSize.Y > 0 && Visible > 0 && Wall.Num() >= 36)
				&& Test.TestTrue(TEXT("植被和战斗窗口均有植被组件实际渲染"), !bPlants || PlantParts > 0)
				&& Test.TestTrue(TEXT("战斗窗口的引擎帧数与预热后逻辑步数一致"), !bBattle || Wall.Num() == BattleSteps)
				&& Test.TestTrue(TEXT("窗口有有效的 GPU 整帧计时"), !GPU.IsEmpty()
					&& Percentile(GPU, 50) > 0. && Percentile(GPU, 95) >= Percentile(GPU, 50));
		}

		void Stop()
		{
			if (Handle.IsValid())
			{
				FCoreDelegates::OnEndFrame.Remove(Handle);
				Handle.Reset();
			}
		}

	private:
		/** 各分块写入的是世界时间，不能与平台墙钟混用。 */
		float RenderStart = 0.f;

		void Capture()
		{
			const double Now = FPlatformTime::Seconds();
			const bool bDiscard = Previous == 0.;
			if (!bDiscard) { Wall.Add(1000. * (Now - Previous)); }
			Previous = Now;

			// 首帧清掉预热期间积累的历史。同一条 GPU 记录只消费一次。
			using EResult = FRHIGPUFrameTimeHistory::EResult;
			uint64 Cycles = 0;
			for (;;)
			{
				const EResult Result = History.PopFrameCycles(Cycles);
				if (Result == EResult::Empty) { break; }
				if (!bDiscard)
				{
					Disjoint += int32(Result == EResult::Disjoint);
					if (Cycles > 0) { GPU.Add(FPlatformTime::ToMilliseconds64(Cycles)); }
				}
			}
		}

		FDelegateHandle Handle;
		FRHIGPUFrameTimeHistory::FState History;
		TArray<double> Wall, GPU;
		double Previous = 0.;
		int32 Disjoint = 0;
	};

	struct FTopology
	{
		int32 Chunks = 0, Vertices = 0, Triangles = 0;
		bool bRaised = false;

		explicit FTopology(const AWSFDynamicBattleTerrainActor& Ground, bool bCheckPatch = false)
		{
			TArray<UDynamicMeshComponent*> Meshes;
			Ground.GetComponents(Meshes);
			for (auto* Component : Meshes)
			{
				if (Component == Ground.GetGroundMeshComponent() || Component == Ground.GetWaterMeshComponent()
					|| !Component->IsVisible()) { continue; }
				const auto& Mesh = *Component->GetMesh();
				++Chunks;
				Vertices += Mesh.VertexCount();
				Triangles += Mesh.TriangleCount();
				if (bCheckPatch && !bRaised)
				{
					for (int32 Id : Mesh.VertexIndicesItr())
					{
						if (Mesh.GetVertex(Id).Z >= 200.) { bRaised = true; break; }
					}
				}
			}
		}
	};

	inline bool PrepareFar(FAutomationTestBase& Test, const UWSFBattleFieldAsset& Asset,
		AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
	{
		const int32 N = Asset.Field.GridWidth;
		const FVector Eye(0., N * 38., N * 115.);
		Camera.SetActorLocationAndRotation(Eye, FRotator(-72., -90., 0.));
		FWSFTerrainLayers Settings;
		Settings.bChunked = true;
		Settings.RenderScale = 2;
		Settings.LodDistanceCm = 3300.f;
		Ground.SetTerrainLayers(Settings);
		Ground.UpdatePreviewView(Asset.Field, Asset.Palette, Eye);
		const double Start = FPlatformTime::Seconds();
		Ground.PreviewField(Asset.Field, Asset.Palette);
		const double Build = ElapsedMs(Start);
		const FTopology Far(Ground);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Base|buildMs=%.5f chunks=%d vertices=%d triangles=%d"),
			N, Build, Far.Chunks, Far.Vertices, Far.Triangles));
		return Test.TestTrue(TEXT("远景保留格心和半格边，分块数正确"),
			Far.Chunks == (N / 64) * (N / 64) && Far.Triangles == 2 * (N + 1) * (N + 1));
	}

	/** 近景笔刷位于一个完整分块内部。固定 9×9 格，和百万格场地的全图成本分开计量。 */
	inline FIntRect Brush(int32 Side)
	{
		return FIntRect(Side / 2 + 28, Side / 2 - 36, Side / 2 + 37, Side / 2 - 27);
	}

	inline bool PrepareNear(FAutomationTestBase& Test, UWSFBattleFieldAsset& Asset,
		AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
	{
		auto& Field = Asset.Field;
		const int32 N = Field.GridWidth;
		auto Move = [&](double X)
		{
			const FVector Eye(X, -1800., 2700.);
			Camera.SetActorLocationAndRotation(Eye, FRotator(-63., -90., 0.));
			const double Start = FPlatformTime::Seconds();
			Ground.UpdatePreviewView(Field, Asset.Palette, Eye);
			return ElapsedMs(Start);
		};
		const double Zoom = Move(-3200.);
		const double Pan = Move(3200.);
		const FIntRect Area = Brush(N);
		auto Elevate = [&](float Value)
		{
			for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
			{
				for (int32 X = Area.Min.X; X < Area.Max.X; ++X)
				{
					Field.GetCellMutable(X, Y).BaseHeight = Value > 0.f ? Value : Height(X, Y);
				}
			}
		};
		TArray<double> Times;
		for (int32 I = 0; I < 7; ++I)
		{
			Elevate(200.f + I);
			const double Start = FPlatformTime::Seconds();
			Ground.PreviewField(Field, Asset.Palette, &Area);
			Times.Add(ElapsedMs(Start));
		}
		Times.Sort();
		const FTopology Near(Ground, true);
		Elevate(0.f);
		Ground.PreviewField(Field, Asset.Palette, &Area);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Detail|zoomMs=%.5f panMs=%.5f patch50=%.5f patchMax=%.5f vertices=%d triangles=%d"),
			N, Zoom, Pan, Percentile(Times, 50), Times.Last(), Near.Vertices, Near.Triangles));
		return Test.TestTrue(TEXT("近景细分、生效的局部高程与三角形预算"),
			Near.bRaised && Near.Triangles > 2 * (N + 1) * (N + 1) && Near.Triangles <= 3000000);
	}

	inline bool ShowPlants(FAutomationTestBase& Test, UWSFBattleFieldAsset& Asset, AWSFDynamicBattleTerrainActor& Ground)
	{
		const int32 N = Asset.Field.GridWidth;
		const double Start = FPlatformTime::Seconds();
		const int32 Before = WSFVegetationView::Refresh(Ground, Asset);
		const double Build = ElapsedMs(Start);
		const FIntRect Area = Brush(N);
		auto* Grass = Asset.Vegetation.FindLayer(TEXT("Grass"));
		if (!Test.TestNotNull(TEXT("密度图可供局部喷刷"), Grass)) { return false; }
		for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
		{
			for (int32 X = Area.Min.X; X < Area.Max.X; ++X) { Grass->Density[Y * N + X] = 255; }
		}
		const double Local = FPlatformTime::Seconds();
		const int32 After = WSFVegetationView::Refresh(Ground, Asset, &Area);
		const double Patch = ElapsedMs(Local);
		TArray<UInstancedStaticMeshComponent*> Components;
		Ground.GetComponents(Components);
		int32 Instances = 0;
		for (auto* Component : Components) { Instances += Component->GetInstanceCount(); }
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Instances|buildMs=%.5f patchMs=%.5f before=%d after=%d components=%d meshes=%d"),
			N, Build, Patch, Before, After, Components.Num(), Instances));
		return Test.TestTrue(TEXT("植被实例组件存在且喷刷未删减原有分布"), Before > 0 && After >= Before && Instances > 0);
	}
}

#endif

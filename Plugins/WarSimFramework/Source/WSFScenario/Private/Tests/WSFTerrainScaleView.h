// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleWorkloads.h"
#include "Tests/WSFTerrainScaleStats.h"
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

		void Start(UWorld& World, AWSFDynamicBattleTerrainActor* TrackRender = nullptr)
		{
			Stop();
			RenderStats.Reset();
			if (TrackRender) { RenderStats.Emplace(*TrackRender); }
			RenderStart = float(World.GetTimeSeconds());
			Wall.Reset();
			GPU.Reset();
			Previous = 0.;
			Disjoint = 0;
			Handle = FCoreDelegates::OnEndFrame.AddRaw(this, &FViewportSamples::Capture);
		}

		bool Enough(int32 Count) const { return Wall.Num() >= Count; }

		bool Report(FAutomationTestBase& Test, UWorld& World, int32 Side, const TCHAR* Phase,
			const AWSFDynamicBattleTerrainActor& Ground, int32 BattleSteps = INDEX_NONE, const TCHAR* Tag = TEXT("T10"))
		{
			Stop();
			FVector2D ViewportSize = FVector2D::ZeroVector;
			if (const auto* Client = World.GetGameViewport()) { Client->GetViewportSize(ViewportSize); }
			int32 Visible = 0, Screen = 0, ShownTriangles = 0, AllTriangles = 0;
			for (int32 I = 0; I < Ground.GetDisplayLODLevels().Num(); ++I)
			{
				const auto* Item = Ground.GetDisplayChunk(I);
				if (!Item || !Item->IsVisible()) { continue; }
				const int32 Triangles = Ground.GetDisplayChunkCounts(I).Y;
				AllTriangles += Triangles;
				if (RenderStats && Item->GetLastRenderTimeOnScreen() > RenderStart) { ++Screen; }
				if (Item->GetLastRenderTime() > RenderStart)
				{
					++Visible;
					ShownTriangles += Triangles;
				}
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
			Test.AddInfo(FString::Printf(TEXT("%s|%d|%s|width=%d height=%d visible=%d plantParts=%d frames=%d wall50=%.5f wall95=%.5f ")
				TEXT("gpuFrames=%d gpu50=%.5f gpu95=%.5f disjoint=%d rss=%llu wall99=%.5f wallMax=%.5f gpu99=%.5f gpuMax=%.5f ")
				TEXT("triangles=%d seenTriangles=%d baseTriangles=%d waterTriangles=%d"), Tag, Side, Phase, int32(ViewportSize.X),
				int32(ViewportSize.Y), Visible, PlantParts, Wall.Num(), Percentile(Wall, 50), Percentile(Wall, 95),
				GPU.Num(), Percentile(GPU, 50), Percentile(GPU, 95), Disjoint, uint64(Memory.UsedPhysical),
				Percentile(Wall, 99), Percentile(Wall, 100), Percentile(GPU, 99), Percentile(GPU, 100),
				AllTriangles, ShownTriangles, Ground.GetGroundMeshComponent()->GetMesh()->TriangleCount(),
				Ground.GetWaterMeshComponent()->GetMesh()->TriangleCount()));
			if (RenderStats)
			{
				const bool bValid = RenderStats->Report(Test, Side, Phase, Wall.Num(), Screen);
				RenderStats.Reset();
				if (!bValid) { return false; }
			}
			const bool bMasked = FCString::Strcmp(Phase, TEXT("NearHidden")) == 0;
			const bool bBattle = FCString::Strcmp(Phase, TEXT("Battle")) == 0;
			const bool bPlants = bBattle || FCString::Strcmp(Phase, TEXT("Foliage")) == 0;
			return Test.TestTrue(TEXT("视口存在，非遮蔽窗口确有分块被渲染"),
				ViewportSize.X > 0 && ViewportSize.Y > 0 && (bMasked || Visible > 0) && Wall.Num() >= 36)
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
			if (RenderStats) { RenderStats->Capture(bDiscard); }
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
		TOptional<FScaleRenderStats> RenderStats;
		FRHIGPUFrameTimeHistory::FState History;
		TArray<double> Wall, GPU;
		double Previous = 0.;
		int32 Disjoint = 0;
	};

	struct FTopology
	{
		int32 Chunks = 0, Vertices = 0, Triangles = 0, LargestChunk = 0;

		explicit FTopology(const AWSFDynamicBattleTerrainActor& Ground)
		{
			for (int32 I = 0; I < Ground.GetDisplayLODLevels().Num(); ++I)
			{
				const auto* Component = Ground.GetDisplayChunk(I);
				if (!Component || !Component->IsVisible()) { continue; }
				const FIntPoint Counts = Ground.GetDisplayChunkCounts(I);
				++Chunks;
				Vertices += Counts.X;
				Triangles += Counts.Y;
				LargestChunk = FMath::Max(LargestChunk, Counts.Y);
			}
		}
	};

	/** 千人战采样结束后单独测量干地整图重建、显式碰撞刷新和首次带水重建。
	 * 两次整图重建均含地面及碰撞提交，不能把差值直接当作水网耗时。 */
	inline bool MeasureDynamic(FAutomationTestBase& Test, AWSFDynamicBattleTerrainActor& Ground, FWSFBattleSimulation& Sim)
	{
		const auto& Field = Sim.GetBattleField();
		const double DryStart = FPlatformTime::Seconds();
		Ground.ForceRebuildTerrain();
		const double Dry = ElapsedMs(DryStart);
		auto* Base = Ground.GetGroundMeshComponent();
		auto* Water = Ground.GetWaterMeshComponent();
		const int32 DryWater = Water->GetMesh()->TriangleCount();
		const double CollisionStart = FPlatformTime::Seconds();
		Base->UpdateCollision(false);
		const double Collision = ElapsedMs(CollisionStart);
		Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(Field.GridWidth / 2, Field.GridHeight / 2), 40.f);
		const double WetStart = FPlatformTime::Seconds();
		Ground.ForceRebuildTerrain();
		const double Wet = ElapsedMs(WetStart);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Dynamic|dryMs=%.5f collisionMs=%.5f wetMs=%.5f baseTriangles=%d ")
			TEXT("dryWater=%d wetWater=%d rss=%llu"), Field.GridWidth, Dry, Collision, Wet,
			Base->GetMesh()->TriangleCount(), DryWater, Water->GetMesh()->TriangleCount(),
			uint64(FPlatformMemory::GetStats().UsedPhysical)));
		return Test.TestTrue(TEXT("干地无水网，首次注水构造独立水网并保留可拾取基础网格"),
			DryWater == 0 && Water->GetMesh()->TriangleCount() > 0 && Water->IsVisible()
			&& Base->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && Base->GetMesh()->TriangleCount() > 0);
	}

	inline bool PrepareFar(FAutomationTestBase& Test, const UWSFBattleFieldAsset& Asset,
		AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
	{
		const int32 N = Asset.Field.GridWidth;
		const FVector Eye(0., N * 38., N * 115.);
		Camera.SetActorLocationAndRotation(Eye, FRotator(-72., -90., 0.));
		Ground.SetTerrainLayers({});
		Ground.UpdatePreviewView(Asset.Field, Asset.Palette, Eye);
		const double Start = FPlatformTime::Seconds();
		Ground.PreviewField(Asset.Field, Asset.Palette);
		const double Build = ElapsedMs(Start);
		const FTopology Far(Ground);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Base|buildMs=%.5f chunks=%d vertices=%d triangles=%d"),
			N, Build, Far.Chunks, Far.Vertices, Far.Triangles));
		return Test.TestTrue(TEXT("远景分块数正确且不超过全图每格一段的面数"),
			Far.Chunks == (N / 64) * (N / 64) && Far.Triangles > 0 && Far.Triangles <= 2 * (N + 1) * (N + 1));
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
		const FTopology Near(Ground);
		// CPU 贴地从发布过的曲面按需采样。核对本笔内部及边沿，不依赖已移除的整块动态网格镜像。
		const bool bRaised = Ground.SampleDisplayGround(Field, Field.CellToWorldCenter(Area.Min.X + 4, Area.Min.Y + 4)) >= 200.f
			&& Ground.SampleDisplayGround(Field, Field.CellToWorldCenter(Area.Min.X + 1, Area.Min.Y + 1)) >= 200.f;
		Elevate(0.f);
		Ground.PreviewField(Field, Asset.Palette, &Area);
		Test.AddInfo(FString::Printf(TEXT("T10|%d|Detail|zoomMs=%.5f panMs=%.5f patch50=%.5f patchMax=%.5f vertices=%d triangles=%d tileMax=%d"),
			N, Zoom, Pan, Percentile(Times, 50), Times.Last(), Near.Vertices, Near.Triangles, Near.LargestChunk));
		return Test.TestTrue(TEXT("近景细分、生效的局部高程与三角形预算"),
			bRaised && Near.LargestChunk >= 2 * 128 * 128 && Near.Triangles <= 3000000);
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

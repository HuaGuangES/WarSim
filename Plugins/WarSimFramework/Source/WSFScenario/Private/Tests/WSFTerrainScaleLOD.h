// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleView.h"
#include "Terrain/WSFTerrainView.h"

namespace WSFTerrainScale
{
	/** 保留 T13 的混合镜头供三种规模对照。四个独立窗口只在 256² 上运行。 */
	enum class EPath : uint8 { Sweep, Fixed, Threshold, Pullback, Teleport };

	struct FScaleLOD
	{
		static constexpr int32 Frames = 120;
		EPath Path = EPath::Sweep;
		FWSFTerrainView View;
		TArray<double> Times, Builds, Submits;
		TArray<int32> PreviousFaces;
		TArray<uint8> PreviousLevels;
		int32 MinFaces = MAX_int32, MaxFaces = 0, Changed = 0, PeakChanged = 0, Changes = 0;
		int32 Switches = 0, SwitchFrames = 0, PeakSwitch = 0, MaxDelta = 0, FocusSwitches = 0, Chatter = 0;
		int32 Budget = 0, OverBudget = 0, MaxOverTarget = 0;
		uint64 Rebuilds = 0, PeakRebuilds = 0, Rejects = 0;
		bool bValidLayout = true;

		// 同一批 XY 横跨谷底、接缝两侧和四块交点。只给出这几个落脚点的帧间高度变化上界。
		inline static const FVector2f Points[] = {
			{3250.f, -3150.f}, {-75.f, -3150.f}, {-25.f, -3150.f}, {-50.f, -50.f}, {-3150.f, 3250.f}
		};
		float PreviousZ[UE_ARRAY_COUNT(Points)] = {}, JumpCm = 0.f;

		const TCHAR* Name() const
		{
			switch (Path)
			{
			case EPath::Fixed: return TEXT("Fixed");
			case EPath::Threshold: return TEXT("Threshold");
			case EPath::Pullback: return TEXT("Pullback");
			case EPath::Teleport: return TEXT("Teleport");
			default: return TEXT("Sweep");
			}
		}

		/** 复用上一窗口的同一台相机和视口实测投影。这里只改变姿态，玩家相机缓存的方向会慢一帧。 */
		bool Prepare(FAutomationTestBase& Test, EPath Next, const UWSFBattleFieldAsset& Asset,
			AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
		{
			*this = FScaleLOD{};
			Path = Next;
			FVector PreviousEye;
			if (!Test.TestTrue(TEXT("独立窗口使用实际透视焦距与视口半对角线"),
				FWSFTerrainView::ReadWorld(Camera.GetWorld(), PreviousEye, View)
				&& View.FocalPixels > 0.f && View.HalfDiagonalPixels > 0.f && View.OrthoPixelsPerCm == 0.f))
			{
				return false;
			}
			View.Forward = FVector(0., 0., -1.);
			const FVector Eye(3200., -3200., 2700.);
			Camera.SetActorLocationAndRotation(Eye, FRotator(-90., -90., 0.));
			Ground.UpdatePreviewView(Asset.Field, Asset.Palette, Eye, View);
			return true;
		}

		FVector Pose(int32 N, int32 I, FRotator& Rotation) const
		{
			if (Path == EPath::Sweep)
			{
				// 原轨迹按帧号向近处多分配样本。变焦、横移、回拉各 40 帧，不受帧率影响。
				const double Alpha = (I % 40 + 1) / 40.;
				const double Far = I < 40 ? FMath::Square(1. - Alpha) : I < 80 ? 0. : FMath::Square(Alpha);
				const double Pan = I < 40 ? -1. : I < 80 ? 2. * Alpha - 1. : 1.;
				Rotation = FRotator(-63. - 9. * Far, -90., 0.);
				return FMath::Lerp(FVector(Pan * N * 30., -1800., 2700.), FVector(0., N * 38., N * 115.), Far);
			}

			Rotation = FRotator(-90., -90., 0.);
			const FVector Close(3200., -3200., 2700.);
			if (Path == EPath::Threshold)
			{
				// 焦点块最高 96 cm，按实测焦距求 12 像素/格的临界深度。三段 ±4% 抖动中间
				// 各插入一次 30% 深度往返，第一次应离开 L0，第二次应回到 L0。
				double Scale = I % 2 == 0 ? .96 : 1.04;
				if (I >= 20 && I < 40) { Scale = 1. + .03 * (10 - FMath::Abs(I - 30)); }
				if (I >= 80 && I < 100) { Scale = 1. - .03 * (10 - FMath::Abs(I - 90)); }
				return FVector(Close.X, Close.Y, 96. + 100. * View.FocalPixels / 12. * Scale);
			}
			if (Path == EPath::Pullback)
			{
				return FMath::Lerp(Close, FVector(0., 0., N * 115.), FMath::Square((I + 1.) / Frames));
			}
			if (Path == EPath::Teleport)
			{
				// 每次在新位置驻留 15 帧，包含首帧跳转；横向移动和深度跳变同时发生。
				return (I / 15) % 2 == 0 ? FVector(-7680., 3200., N * 115.) : FVector(7680., -3200., 2700.);
			}
			return Close;
		}

		/** 统计本次使用的共享索引，不把缓存里其他档位的面数累加到当前显示。 */
		void Inspect(const FWSFBattleField25D& Field, const AWSFDynamicBattleTerrainActor& Ground, bool bInitial)
		{
			const int32 Columns = Field.GridWidth / 64;
			const auto Levels = Ground.GetDisplayLODLevels();
			if (Levels.Num() != Columns * Columns || (!bInitial && Levels.Num() != PreviousLevels.Num()))
			{
				bValidLayout = false;
				return;
			}
			if (bInitial) { PreviousFaces.SetNumZeroed(Levels.Num()); }
			int32 Faces = 0, Updates = 0;
			for (int32 I = 0; I < Levels.Num(); ++I)
			{
				const int32 Count = Ground.GetDisplayChunkCounts(I).Y;
				bValidLayout &= Count > 0;
				if (!bInitial && PreviousFaces[I] != Count) { ++Updates; }
				PreviousFaces[I] = Count;
				Faces += Count;
			}
			MinFaces = FMath::Min(MinFaces, Faces);
			MaxFaces = FMath::Max(MaxFaces, Faces);
			Changes += int32(Updates > 0);
			Changed += Updates;
			PeakChanged = FMath::Max(PeakChanged, Updates);
			Budget = Ground.GetDisplayTriangleBudget();
			OverBudget += int32(!bInitial && Faces > Budget);
			MaxOverTarget = FMath::Max(MaxOverTarget, Ground.GetDisplayOverTargetCount());

			int32 Num = 0;
			for (int32 I = 0; I < Levels.Num(); ++I)
			{
				bValidLayout &= Levels[I] <= 4 && (I % Columns == 0 || FMath::Abs(Levels[I] - Levels[I - 1]) <= 1)
					&& (I < Columns || FMath::Abs(Levels[I] - Levels[I - Columns]) <= 1);
				if (bInitial || Levels[I] == PreviousLevels[I]) { continue; }
				++Num;
				MaxDelta = FMath::Max(MaxDelta, FMath::Abs(Levels[I] - PreviousLevels[I]));
				if (Path == EPath::Threshold && I == 6) // 4×4 块中焦点位于第 2 列、第 1 行，编号从零开始。
				{
					const int32 Frame = Times.Num() - 1;
					++FocusSwitches;
					Chatter += int32(Frame < 20 || (Frame >= 40 && Frame < 80) || Frame >= 100);
				}
			}
			Switches += Num;
			SwitchFrames += int32(Num > 0);
			PeakSwitch = FMath::Max(PeakSwitch, Num);
			PreviousLevels.Reset();
			PreviousLevels.Append(Levels.GetData(), Levels.Num());
			for (int32 I = 0; I < int32(UE_ARRAY_COUNT(Points)); ++I)
			{
				const float Z = Ground.SampleDisplayGround(Field, Points[I]);
				if (!bInitial) { JumpCm = FMath::Max(JumpCm, FMath::Abs(Z - PreviousZ[I])); }
				PreviousZ[I] = Z;
			}
		}

		void Advance(const UWSFBattleFieldAsset& Asset, AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
		{
			if (Times.IsEmpty()) { Inspect(Asset.Field, Ground, true); }
			FRotator Rotation;
			const FVector Eye = Pose(Asset.Field.GridWidth, Times.Num(), Rotation);
			Camera.SetActorLocationAndRotation(Eye, Rotation);
			const uint64 Before = Ground.GetDisplayRebuildCount(), Rejected = Ground.GetDisplayBudgetRejects();
			const double Build = Ground.GetDisplayBuildMs(), Submit = Ground.GetDisplaySubmitMs();
			const double Start = FPlatformTime::Seconds();
			Ground.UpdatePreviewView(Asset.Field, Asset.Palette, Eye, View);
			Times.Add(ElapsedMs(Start));
			Builds.Add(Ground.GetDisplayBuildMs() - Build);
			Submits.Add(Ground.GetDisplaySubmitMs() - Submit);
			const uint64 Actual = Ground.GetDisplayRebuildCount() - Before;
			Rebuilds += Actual;
			PeakRebuilds = FMath::Max(PeakRebuilds, Actual);
			Rejects += Ground.GetDisplayBudgetRejects() - Rejected;
			Inspect(Asset.Field, Ground, false);
		}

		bool Report(FAutomationTestBase& Test, int32 N)
		{
			Times.Sort();
			Builds.Sort();
			Submits.Sort();
			if (Path == EPath::Sweep)
			{
				Test.AddInfo(FString::Printf(TEXT("T10|%d|Motion|frames=%d cpu50=%.5f cpu95=%.5f cpu99=%.5f cpuMax=%.5f ")
					TEXT("minFaces=%d maxFaces=%d changes=%d changed=%d peakChanged=%d"), N, Times.Num(),
					Percentile(Times, 50), Percentile(Times, 95), Percentile(Times, 99), Percentile(Times, 100),
					MinFaces, MaxFaces, Changes, Changed, PeakChanged));
			}
			Test.AddInfo(FString::Printf(TEXT("T15|%d|%sLOD|frames=%d cpu50=%.5f cpu95=%.5f cpu99=%.5f cpuMax=%.5f ")
				TEXT("build95=%.5f build99=%.5f buildMax=%.5f submit95=%.5f submit99=%.5f submitMax=%.5f ")
				TEXT("minFaces=%d maxFaces=%d budget=%d overBudget=%d rejects=%llu maxOverTarget=%d ")
				TEXT("rebuilds=%llu peakRebuilds=%llu switches=%d switchFrames=%d peakSwitch=%d maxDelta=%d ")
				TEXT("focusSwitches=%d chatter=%d jumpCm=%.5f focal=%.3f halfDiagonal=%.3f"), N, Name(), Times.Num(),
				Percentile(Times, 50), Percentile(Times, 95), Percentile(Times, 99), Percentile(Times, 100),
				Percentile(Builds, 95), Percentile(Builds, 99), Percentile(Builds, 100),
				Percentile(Submits, 95), Percentile(Submits, 99), Percentile(Submits, 100),
				MinFaces, MaxFaces, Budget, OverBudget, Rejects, MaxOverTarget, Rebuilds, PeakRebuilds, Switches,
				SwitchFrames, PeakSwitch, MaxDelta, FocusSwitches, Chatter, JumpCm, View.FocalPixels, View.HalfDiagonalPixels));
			if (!Test.TestTrue(TEXT("换档窗口采样完整，所有帧档位有效、相邻档差不超过一级且未突破面数预算"),
				Times.Num() == Frames && bValidLayout && MinFaces > 0 && MaxFaces <= Budget && OverBudget == 0)) { return false; }
			if (Path == EPath::Fixed)
			{
				return Test.TestTrue(TEXT("固定观察位置不改变拓扑、不换档、落脚点高度不漂移"),
					Rebuilds == 0 && Switches == 0 && JumpCm == 0.f);
			}
			return Test.TestTrue(TEXT("活动镜头确实换档并切换索引"), Changes > 0 && MaxFaces > MinFaces && Rebuilds > 0 && Switches > 0)
				&& Test.TestTrue(TEXT("焦点块在阈值外往返正好换档两次，阈值内小幅抖动不换档"),
					Path != EPath::Threshold || (FocusSwitches == 2 && Chatter == 0));
		}
	};
}

#endif

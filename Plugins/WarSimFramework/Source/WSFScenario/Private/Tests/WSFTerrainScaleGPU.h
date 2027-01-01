// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFTerrainScaleLOD.h"
#include "Camera/CameraComponent.h"

namespace WSFTerrainScale
{
	/**
	 * T16 在同一块测试地面上追加三条确定性路线，再还原高程与相机。
	 * 先以实际视口投影重测高速轨迹，再按战局默认参数平移，最后逐帧修改 9×9 个格心。
	 */
	struct FScaleGPU
	{
		enum class ERoute : uint8 { Projected, Pan, Patch };

		static constexpr int32 PanFrames = 600;
		static constexpr double ArmCm = 4800.;
		static constexpr double Zoom = (ArmCm - 1500.) / 8000.;
		static constexpr double StepCm = 3400. * (.55 + 1.30 * Zoom) / 60.;

		TArray<double> Times;
		FWSFTerrainView View;
		FScaleLOD Layout;
		ERoute Route = ERoute::Projected;
		float OriginalFov = 0.f;
		float PatchErrorCm = 0.f;

		const TCHAR* Name() const
		{
			if (Route == ERoute::Projected) { return TEXT("Projected"); }
			return Route == ERoute::Pan ? TEXT("Pan") : TEXT("Patch");
		}

		int32 FrameCount() const { return Route == ERoute::Pan ? PanFrames : FScaleLOD::Frames; }
		bool IsMoving() const { return Route != ERoute::Patch; }

		/** 固定每帧移动 1/60 秒的目标步距。256 图直线不足 369 米，用半程折返防止镜头移出地图。 */
		static FVector Position(const FWSFBattleField25D& Field, int32 Frame, FRotator& Rotation)
		{
			const bool bReturn = Field.GridWidth == 256;
			const int32 I = bReturn ? FMath::Min(Frame, PanFrames - 1 - Frame) : Frame;
			const double Mid = .5 * ((bReturn ? PanFrames / 2 : PanFrames) - 1);
			const FVector2f Focus(float((I - Mid) * StepCm), 0.f);
			Rotation = FRotator(-33. - 25. * Zoom, -90., 0.);
			return FVector(Focus.X, Focus.Y, Field.SampleGroundHeight(Focus)) - Rotation.Vector() * ArmCm;
		}

		void Begin(const UWSFBattleFieldAsset& Asset, AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
		{
			const int32 N = Asset.Field.GridWidth;
			OriginalFov = Camera.GetCameraComponent()->FieldOfView;
			Camera.SetActorLocationAndRotation(FVector(0., N * 38., N * 115.), FRotator(-72., -90., 0.));
			Ground.UpdatePreviewView(Asset.Field, Asset.Palette, FVector(0., 0., 1.e7));
		}

		/** 等待相机管理器接收新视场角后读取投影，剩下的预热帧消化首个近景布局。 */
		bool ReadProjection(FAutomationTestBase& Test, const UWSFBattleFieldAsset& Asset,
			AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
		{
			FVector Eye;
			if (!Test.TestTrue(TEXT("移动镜头读取真实主视口投影"), FWSFTerrainView::ReadWorld(Camera.GetWorld(), Eye, View)
				&& View.HalfDiagonalPixels > 0.f && View.FocalPixels > 0.f && View.OrthoPixelsPerCm == 0.f)) { return false; }
			View.Forward = Camera.GetActorForwardVector();
			Ground.UpdatePreviewView(Asset.Field, Asset.Palette, Camera.GetActorLocation(), View);
			return true;
		}

		/** 所有窗口之间都重新预热，清除前一路线的采样结果和换档历史。 */
		bool Next(UWSFBattleFieldAsset& Asset, AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
		{
			if (Route == ERoute::Patch)
			{
				UpdatePatch(Asset, Ground, -1.f);
				return false;
			}
			Times.Reset();
			Layout = FScaleLOD{};
			View = {};
			if (Route == ERoute::Projected)
			{
				Route = ERoute::Pan;
				Camera.GetCameraComponent()->SetFieldOfView(55.f);
				FRotator Rotation;
				const FVector Eye = Position(Asset.Field, 0, Rotation);
				Camera.SetActorLocationAndRotation(Eye, Rotation);
				Ground.UpdatePreviewView(Asset.Field, Asset.Palette, FVector(0., 0., 1.e7));
				return true;
			}
			Route = ERoute::Patch;
			Camera.GetCameraComponent()->SetFieldOfView(OriginalFov);
			const FVector Eye(3200., -1800., 2700.);
			Camera.SetActorLocationAndRotation(Eye, FRotator(-63., -90., 0.));
			Ground.UpdatePreviewView(Asset.Field, Asset.Palette, Eye);
			return true;
		}

		/** 负值表示还原基准缓坡。与旧版局部刷新测量一致，计时仅包含实际地形更新调用。 */
		static double UpdatePatch(UWSFBattleFieldAsset& Asset, AWSFDynamicBattleTerrainActor& Ground, float NewZ)
		{
			auto& Field = Asset.Field;
			const FIntRect Area = Brush(Field.GridWidth);
			for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
			{
				for (int32 X = Area.Min.X; X < Area.Max.X; ++X)
				{
					Field.GetCellMutable(X, Y).BaseHeight = NewZ < 0.f ? Height(X, Y) : NewZ;
				}
			}
			const double Start = FPlatformTime::Seconds();
			Ground.PreviewField(Field, Asset.Palette, &Area);
			return ElapsedMs(Start);
		}

		void Advance(UWSFBattleFieldAsset& Asset, AWSFDynamicBattleTerrainActor& Ground, ACameraActor& Camera)
		{
			const auto& Field = Asset.Field;
			if (Times.IsEmpty()) { Layout.Inspect(Field, Ground, true); }
			if (IsMoving())
			{
				FRotator Rotation;
				const FVector Eye = Route == ERoute::Pan ? Position(Field, Times.Num(), Rotation)
					: Layout.Pose(Field.GridWidth, Times.Num(), Rotation);
				Camera.SetActorLocationAndRotation(Eye, Rotation);
				// 摄像机管理器可能滞后一帧。投影沿用预热时读取的焦距，方向始终跟随本帧姿态。
				View.Forward = Rotation.Vector();
				const double Start = FPlatformTime::Seconds();
				Ground.UpdatePreviewView(Field, Asset.Palette, Eye, View);
				Times.Add(ElapsedMs(Start));
			}
			else
			{
				const float NewZ = 200.f + Times.Num() % 32;
				Times.Add(UpdatePatch(Asset, Ground, NewZ));
				const FIntPoint Cell = Brush(Field.GridWidth).Min + FIntPoint(4, 4);
				const FVector2f XY = Field.CellToWorldCenter(Cell.X, Cell.Y);
				PatchErrorCm = FMath::Max(PatchErrorCm, FMath::Abs(NewZ - Ground.SampleDisplayGround(Field, XY)));
			}
			Layout.Inspect(Field, Ground, false);
		}

		bool Report(FAutomationTestBase& Test, int32 Side)
		{
			Times.Sort();
			// Projected 只取中段 40 帧匀速横移的步距，首尾变焦段的速度随贴近程度变化。
			double HorizontalStep = 0.;
			if (Route == ERoute::Pan) { HorizontalStep = StepCm; }
			if (Route == ERoute::Projected) { HorizontalStep = 1.5 * Side; }
			Test.AddInfo(FString::Printf(TEXT("T16|%d|%sCPU|frames=%d cpu50=%.5f cpu95=%.5f cpu99=%.5f cpuMax=%.5f ")
				TEXT("minFaces=%d maxFaces=%d switches=%d focal=%.3f stepCm=%.5f patchErrorCm=%.5f"),
				Side, Name(), Times.Num(), Percentile(Times, 50), Percentile(Times, 95), Percentile(Times, 99),
				Percentile(Times, 100), Layout.MinFaces, Layout.MaxFaces, Layout.Switches,
				View.FocalPixels, HorizontalStep, PatchErrorCm));
			return Test.TestTrue(TEXT("扩展窗口帧数、邻接档差及整图面数符合约定"),
				Times.Num() == FrameCount() && Layout.bValidLayout
				&& Layout.MinFaces > 0 && Layout.MaxFaces <= Layout.Budget && Layout.OverBudget == 0)
				&& Test.TestTrue(TEXT("移动镜头发生换档，局部修改后中心落脚高度与格心一致"),
					IsMoving() ? Layout.Switches > 0 : PatchErrorCm < .1f);
		}
	};
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainView.h"

#include "Camera/PlayerCameraManager.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "SceneView.h"
#include "UnrealClient.h"

namespace WSFTerrainProjection
{
	static float HalfDiagonal(FIntPoint Size)
	{
		if (Size.X <= 0) { return 0.f; }
		if (Size.Y <= 0) { Size.Y = Size.X; }
		return 0.5f * FMath::Sqrt(FMath::Square(float(Size.X)) + FMath::Square(float(Size.Y)));
	}
}

FWSFTerrainView FWSFTerrainView::Perspective(FVector Direction, int32 Width, float HorizontalFovDegrees, FIntPoint ViewSize)
{
	if (Width <= 0 || !(HorizontalFovDegrees > 0.f && HorizontalFovDegrees < 180.f)) { return {}; }
	const float Focal = 0.5f * Width / FMath::Tan(FMath::DegreesToRadians(0.5f * HorizontalFovDegrees));
	if (!FMath::IsFinite(Focal) || Focal <= 0.f) { return {}; }
	if (ViewSize.X <= 0) { ViewSize.X = Width; }
	return {Direction, Focal, 0.f, WSFTerrainProjection::HalfDiagonal(ViewSize)};
}

FWSFTerrainView FWSFTerrainView::Orthographic(FVector Direction, float UnitsPerPixel, FIntPoint ViewSize)
{
	FWSFTerrainView View;
	if (FMath::IsFinite(UnitsPerPixel) && UnitsPerPixel > UE_SMALL_NUMBER)
	{
		View.Forward = Direction;
		View.OrthoPixelsPerCm = 1.f / UnitsPerPixel;
		View.HalfDiagonalPixels = WSFTerrainProjection::HalfDiagonal(ViewSize);
	}
	return View;
}

FWSFTerrainView FWSFTerrainView::FromProjection(FVector Direction, FIntPoint ViewSize, const FMatrix& Projection)
{
	if (ViewSize.X <= 0 || Projection.ContainsNaN()) { return {}; }
	if (ViewSize.Y <= 0) { ViewSize.Y = ViewSize.X; }
	// 从裁剪空间换算到实际受限的视口矩形。保留两轴中更大的比例，避免非等比投影低估误差。
	const float Pixels = float(0.5 * FMath::Max(ViewSize.X * FMath::Abs(Projection.M[0][0]),
		ViewSize.Y * FMath::Abs(Projection.M[1][1])));
	if (!FMath::IsFinite(Pixels) || Pixels <= 0.f) { return {}; }
	FWSFTerrainView View;
	View.Forward = Direction;
	View.HalfDiagonalPixels = WSFTerrainProjection::HalfDiagonal(ViewSize);
	if (Projection.M[3][3] < 1.0) { View.FocalPixels = Pixels; }
	else { View.OrthoPixelsPerCm = Pixels; }
	return View;
}

#if WITH_EDITOR
FWSFTerrainView::FEditorViewProvider& FWSFTerrainView::EditorViewProvider()
{
	static FEditorViewProvider Provider;
	return Provider;
}
#endif

bool FWSFTerrainView::ReadWorld(const UWorld* World, FVector& Eye, FWSFTerrainView& View)
{
	if (!World || World->bIsTearingDown) { return false; }
#if WITH_EDITOR
	if (World->WorldType == EWorldType::Editor && EditorViewProvider().IsBound())
	{
		return EditorViewProvider().Execute(*World, Eye, View);
	}
#endif
	const auto* Player = World->GetFirstPlayerController();
	if (Player && Player->PlayerCameraManager)
	{
		const auto* Local = Player->GetLocalPlayer();
		FViewport* Viewport = Local && Local->ViewportClient ? Local->ViewportClient->Viewport : nullptr;
		FSceneViewProjectionData Data;
		if (Viewport && Local->GetProjectionData(Viewport, Data) && Data.IsValidViewRectangle())
		{
			// UE 的视图空间沿 +Z 轴向前，旋转矩阵的第三列是世界空间的相机前向。
			Eye = Data.ViewOrigin;
			View = FromProjection(Data.ViewRotationMatrix.GetColumn(2), Data.GetConstrainedViewRect().Size(), Data.ProjectionMatrix);
			return true;
		}
		// 关卡刚开始时本地视口可能尚未建立。此时仍使用本帧玩家相机，避免按原点初始化。
		const auto& Camera = Player->PlayerCameraManager->GetCameraCacheView();
		Eye = Camera.Location;
		const FIntPoint Size = Viewport ? Viewport->GetSizeXY() : FIntPoint::ZeroValue;
		View = Camera.ProjectionMode == ECameraProjectionMode::Orthographic && Size.X > 0
			? Orthographic(Camera.Rotation.Vector(), Camera.OrthoWidth / Size.X, Size)
			: Perspective(Camera.Rotation.Vector(), Size.X, Camera.FOV, Size);
		return true;
	}
	if (World->ViewLocationsRenderedLastFrame.IsEmpty()) { return false; }
	Eye = World->ViewLocationsRenderedLastFrame[0];
	View = {};
	return true;
}

bool FWSFTerrainView::Update(FVector& CurrentEye, const FVector& Eye, const FWSFTerrainView& View)
{
	if (Eye.ContainsNaN() || View.Forward.ContainsNaN() || !FMath::IsFinite(View.FocalPixels)
		|| View.FocalPixels <= 0.f || !FMath::IsFinite(View.OrthoPixelsPerCm) || View.OrthoPixelsPerCm < 0.f
		|| !FMath::IsFinite(View.HalfDiagonalPixels) || View.HalfDiagonalPixels < 0.f)
	{
		return false;
	}
	const FVector Direction = View.Forward.GetSafeNormal();
	if (Eye.Equals(CurrentEye, 1.0) && Direction.Equals(Forward, 1.e-6)
		&& FMath::IsNearlyEqual(View.FocalPixels, FocalPixels, 0.001f) && View.OrthoPixelsPerCm == OrthoPixelsPerCm
		&& View.HalfDiagonalPixels == HalfDiagonalPixels)
	{
		return false;
	}
	CurrentEye = Eye;
	*this = View;
	Forward = Direction;
	return true;
}

// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/CameraTypes.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFTerrainView.h"
#include <limits>

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainProjectionTest, "WarSim.M2.BattleView.TerrainProjection",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainProjectionTest::RunTest(const FString& Parameters)
{
	// 对照引擎实际构造的透视和正交矩阵。视口采用 2:1，能够区分水平与垂直焦距换算错误。
	FMinimalViewInfo Camera;
	Camera.AspectRatio = 2.f;
	Camera.FOV = 90.f;
	const FIntPoint Size(1600, 800);
	const FVector Forward = FVector::DownVector;
	auto MatrixView = [&]() { return FWSFTerrainView::FromProjection(Forward, Size, Camera.CalculateProjectionMatrix()); };
	const auto Perspective = FWSFTerrainView::Perspective(Forward, Size.X, Camera.FOV, Size);
	TestTrue(TEXT("透视矩阵与视角均使用视口实际半对角线"), FMath::IsNearlyEqual(MatrixView().HalfDiagonalPixels, 894.4272f, .01f)
		&& MatrixView().HalfDiagonalPixels == Perspective.HalfDiagonalPixels);
	TestTrue(TEXT("透视矩阵和水平视角换算均为 800 像素焦距"), FMath::IsNearlyEqual(Perspective.FocalPixels, 800.f, 0.01f)
		&& FMath::IsNearlyEqual(MatrixView().FocalPixels, 800.f, 0.01f) && MatrixView().OrthoPixelsPerCm == 0.f);

	FVector Eye = FVector::ZeroVector;
	const FVector Position(400., 400., 9000.);
	FWSFTerrainView Cache;
	TestTrue(TEXT("首次定位并缓存投影"), Cache.Update(Eye, Position, Perspective));
	TestFalse(TEXT("相同投影和亚厘米位移跳过选档"), Cache.Update(Eye, Position + FVector(0.5, 0., 0.), Perspective));
	TestTrue(TEXT("仅改变视口高度也触发选档"), Cache.Update(Eye, Position,
		FWSFTerrainView::Perspective(Forward, Size.X, Camera.FOV, FIntPoint(1600, 1200))) && Cache.HalfDiagonalPixels == 1000.f);
	TestTrue(TEXT("原地缩窄水平视角触发选档"), Cache.Update(Eye, Position, FWSFTerrainView::Perspective(Forward, 1600, 60.f))
		&& Cache.FocalPixels > Perspective.FocalPixels);
	const float Wide = Cache.FocalPixels;
	TestTrue(TEXT("只改分辨率触发选档，焦距等比变化"), Cache.Update(Eye, Position, FWSFTerrainView::Perspective(Forward, 800, 60.f))
		&& FMath::IsNearlyEqual(Cache.FocalPixels, Wide * .5f));
	TestTrue(TEXT("原地转向触发选档"), Cache.Update(Eye, Position, FWSFTerrainView::Perspective(FVector::ForwardVector, 800, 60.f)));

	Camera.ProjectionMode = ECameraProjectionMode::Orthographic;
	Camera.OrthoWidth = 6400.f;
	TestTrue(TEXT("正交矩阵对应 4 厘米每像素"), Cache.Update(Eye, Position, MatrixView())
		&& FMath::IsNearlyEqual(Cache.OrthoPixelsPerCm, .25f));
	TestTrue(TEXT("原地正交缩放触发选档"), Cache.Update(Eye, Position, FWSFTerrainView::Orthographic(Forward, 2.f, Size))
		&& Cache.OrthoPixelsPerCm == .5f && Cache.HalfDiagonalPixels == Perspective.HalfDiagonalPixels);
	auto Invalid = Cache;
	Invalid.OrthoPixelsPerCm = std::numeric_limits<float>::infinity();
	TestTrue(TEXT("无效投影不能污染已缓存的镜头"), !Cache.Update(Eye, FVector::ZeroVector, Invalid)
		&& Eye == Position && Cache.OrthoPixelsPerCm == .5f);
	TestTrue(TEXT("零尺寸视口和非法缩放安全回退"), FWSFTerrainView::Perspective(Forward, 0, 90.f).Forward.IsZero()
		&& FWSFTerrainView::Orthographic(Forward, 0.f).OrthoPixelsPerCm == 0.f);

	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	TestFalse(TEXT("未渲染且无玩家时保留上次相机"), FWSFTerrainView::ReadWorld(World, Eye, Cache));
	World->ViewLocationsRenderedLastFrame.Add(FVector::UpVector);
	TestTrue(TEXT("无玩家控制器的场景回退至本世界上帧位置"), FWSFTerrainView::ReadWorld(World, Eye, Cache)
		&& Eye == FVector::UpVector && Cache.Forward.IsZero() && Cache.OrthoPixelsPerCm == 0.f);
	return true;
}

#endif

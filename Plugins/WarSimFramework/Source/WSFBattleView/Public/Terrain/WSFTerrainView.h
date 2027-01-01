// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWorld;

/** 地形选档只读取观察方向和像素比例。无视口的调用仍可只传位置，此时按距离估计深度。 */
struct WSFBATTLEVIEW_API FWSFTerrainView
{
	FVector Forward = FVector::ZeroVector;
	/** 透视下物体的投影尺寸为世界尺寸乘焦距再除以深度。缺省对应 1280 像素宽、水平视角 90 度。 */
	float FocalPixels = 640.f;
	/** 正交下直接乘此比例，零表示透视。 */
	float OrthoPixelsPerCm = 0.f;
	/** 用视口外接圆近似视锥，零表示没有可用的视口尺寸。 */
	float HalfDiagonalPixels = 0.f;

	/** Width 是水平视角对应的参考宽度，纵向锁定视角时可能与实际的 ViewSize.X 不同。 */
	static FWSFTerrainView Perspective(FVector Direction, int32 Width, float HorizontalFovDegrees,
		FIntPoint ViewSize = FIntPoint::ZeroValue);
	static FWSFTerrainView Orthographic(FVector Direction, float UnitsPerPixel, FIntPoint ViewSize = FIntPoint::ZeroValue);
	static FWSFTerrainView FromProjection(FVector Direction, FIntPoint ViewSize, const FMatrix& Projection);

	/** 读取当前世界的主视口。切换世界或视口临时不可用时，调用者可以保留上次有效输入。 */
	static bool ReadWorld(const UWorld* World, FVector& Eye, FWSFTerrainView& View);

	/** 同时比较位置与投影，仅对有效且有变化的输入更新缓存。 */
	bool Update(FVector& CurrentEye, const FVector& Eye, const FWSFTerrainView& View);

#if WITH_EDITOR
	/** 由编辑器模块提供当前关卡视口，运行时模块无需依赖 UnrealEd。 */
	using FEditorViewProvider = TDelegate<bool(const UWorld&, FVector&, FWSFTerrainView&)>;
	static FEditorViewProvider& EditorViewProvider();
#endif
};

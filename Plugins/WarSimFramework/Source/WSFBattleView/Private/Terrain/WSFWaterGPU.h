// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UMaterialInterface;
struct FWSFBattleField25D;

namespace WSFWaterSurface
{
	/** 地床和深度覆盖整图。仅可见面片及过渡旧岸的格心占用端点页，图形资源由渲染线程操作。 */
	struct FMap;
	struct FSource;
	using FMapRef = TSharedPtr<FMap, ESPMode::ThreadSafe>;
	constexpr int32 PageSide = 16;

	inline FIntPoint PageGrid(FIntPoint Size)
	{
		return FIntPoint(FMath::DivideAndRoundUp(Size.X, PageSide), FMath::DivideAndRoundUp(Size.Y, PageSide));
	}

	/** 不访问 RHI 的逻辑资源量，独立记录有效页和实际预留容量。 */
	struct FMapStats
	{
		int64 SharedBytes = 0;
		int32 Pages = 0;
		int32 Capacity = 0;
		int32 Endpoints = 0;
	};
	FMapStats GetMapStats(const FMapRef& Map);

	/** 冰层仅在首个有效色阶出现后分配。厚度更新与水面历史时钟互相独立。 */
	int64 UpdateIceMap(const FMapRef& Map, const FSource& Source, TConstArrayView<FIntRect> Rects, bool bHasIce);

	/** 仅显式启用历史通道的单层水材质可以走 GPU 分支。无头运行、调试开关或旧材质回到原代理。 */
	bool UseGPU(const UMaterialInterface* Material, FIntPoint Size = FIntPoint(1, 1));

	/** 首次上传整张输入图，之后只拷贝变化的格心矩形。返回不含稀疏拓扑的逻辑上传字节数。
	 * 输入采用左闭右开范围，水深与地床各自提交。Required 按页的行主序标记本次绘制所有采样点，
	 * 包含未变化块与正在退水的旧面片。无过渡的显示入口只需一个端点，过渡入口始终保留两个。
	 */
	int64 UpdateMap(FMapRef& Map, const FWSFBattleField25D& Field, TConstArrayView<float> Depth,
		TConstArrayView<FIntRect> Rects, TConstArrayView<FIntRect> BedRects, float StartSeconds, float BlendSeconds,
		const TBitArray<>& Required, bool bKeepHistory);
}

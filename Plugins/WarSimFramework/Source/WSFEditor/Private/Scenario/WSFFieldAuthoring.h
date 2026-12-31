// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFBattleFieldAsset;

/**
 * @file WSFFieldAuthoring.h
 * @brief 编辑器场地制作。编辑参数只存在于详情面板中，运行时始终读取烘焙后的连续高度场。
 */

namespace WSFFieldAuthoring
{
	enum class EEdit : uint8
	{
		Initialize,
		Terrain,
		SlopeX,
		SlopeY
	};

	/** 与重建操作共用的清除范围提示。保留场地时应使用地形模式里的尺寸调整。 */
	FText RebuildWarning(const UWSFBattleFieldAsset& Asset);

	/** 格坐标从零开始，矩形由最小格心和格数表示。坡面首尾高程均为厘米。 */
	struct FBrush
	{
		FIntPoint Dimensions = FIntPoint(64, 32);
		float CellSize = 100;
		FIntPoint First = FIntPoint::ZeroValue;
		FIntPoint Extent = FIntPoint(1, 1);
		int32 PaletteIndex = 0;
		float NearHeight = 0;
		float FarHeight = 0;

		/** 单击重选一格，按住 Shift 单击另一角可以反向框选。两个端点都包含在结果中。 */
		void Select(FIntPoint Cell, bool bExtend);

		/**
		 * 所有输入校验通过后才写入，失败时保留原场地。
		 * 初始化生成以世界原点为中心的平地，调整地表和坡面时彼此独立。
		 */
		bool Apply(UWSFBattleFieldAsset& Asset, EEdit Edit, FString& OutError) const;
	};

	/** 在模块加载与卸载时配对注册，命令行生产不依赖 Slate。 */
	void Register();
	void Unregister();
}

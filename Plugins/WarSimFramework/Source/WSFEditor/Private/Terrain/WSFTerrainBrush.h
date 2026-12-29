// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFBattleFieldAsset;

/** 关卡编辑模式的圆形笔刷。只读写场地资产的格子，预览、事务和鼠标轨迹由编辑模式管理。 */
namespace WSFTerrainBrush
{
	enum class ETool : uint8
	{
		Sculpt,
		Flatten,
		Smooth,
		Paint
	};

	/** 用格数限制单次盖章的临时内存。格长变化时，面板据此换算世界厘米上限。 */
	inline constexpr int32 MaxRadiusCells = 512;

	struct FSettings
	{
		ETool Tool = ETool::Sculpt;

		/** 世界半径，单位为厘米。以格心是否落在圆内决定覆盖范围。 */
		float Radius = 400.f;

		/** 取值 0～1。雕刻满强度每次抬升半格，平整和平滑按比例靠近目标。 */
		float Strength = 0.5f;

		/** 外圈衰减带宽度占半径的比例，0 为硬边，1 从圆心开始衰减。 */
		float Falloff = 0.5f;

		/** 涂绘写入的地表编号，须能在当前场地调色板中查到有效配置。 */
		int32 PaletteIndex = 0;
	};

	/**
	 * 在世界坐标 Center 盖章一次。bLower 只影响雕刻。平整目标由调用方在落笔时采样，
	 * 拖动期间沿用同一个绝对高程，单位为厘米。调用方在首章前开启事务并执行 Modify。
	 * 成功返回实际改变格子的最小左闭右开矩形。输入无效或没有变化时保留资产并清空 OutDirty。
	 */
	bool Apply(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		bool bLower, float FlattenHeight, FIntRect& OutDirty);
}

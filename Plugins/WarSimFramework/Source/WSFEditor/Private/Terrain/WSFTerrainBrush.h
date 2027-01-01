// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFBattleFieldAsset;
namespace WSFTerrainEditor { class FStrokeChange; }

/** 关卡编辑模式的圆形笔刷。地表涂绘同时提交权重和玩法格，预览、事务和鼠标轨迹由编辑模式管理。 */
namespace WSFTerrainBrush
{
	enum class ETool : uint8
	{
		Sculpt,
		Flatten,
		Smooth,
		Paint,
		Vegetation
	};

	/** 用格数限制单次盖章的临时内存。格长变化时，面板据此换算世界厘米上限。 */
	inline constexpr int32 MaxRadiusCells = 512;

	struct FSettings
	{
		ETool Tool = ETool::Sculpt;

		/** 世界半径，单位为厘米。以格心或权重像素中心是否落在圆内决定覆盖范围。 */
		float Radius = 400.f;

		/** 取值 0～1。雕刻满强度每次沿法线偏移半格，平整和平滑按比例靠近目标。 */
		float Strength = 0.5f;

		/** 外圈衰减带宽度占半径的比例，0 为硬边，1 从圆心开始衰减。 */
		float Falloff = 0.5f;

		/** 涂绘写入的地表编号，须能在当前场地调色板中查到有效配置。 */
		int32 PaletteIndex = 0;

		/** 以植被库的稳定标识定位密度层，库内重新排序不会把笔画写到别的类型上。 */
		FName VegetationId;

		/** 喷刷的目标密度。只限制本次增加，不会削弱已经画得更密的区域。 */
		float VegetationDensity = 1.f;

		/** 视觉权重和植被喷刷共用。平滑优先于擦除，两个开关都关闭时为正常添加。 */
		bool bErase = false;
		bool bSmooth = false;

		/** 起笔时复制当前目标的锁定集合，禁止跨层混色间接改变受保护地表。 */
		TSet<int32> LockedSurfaces;
	};

	/** 只查已有映射。未绑定时返回 INDEX_NONE，不会触碰图像或更改场地。 */
	int32 PaintChannel(const UWSFBattleFieldAsset& Asset, int32 PaletteIndex);

	/** 普通涂绘落笔前的容量检查。未映射地表可能需要扫描已有权重图，不能放在逐帧悬停或色板绘制中。 */
	bool CanPaintSurface(const UWSFBattleFieldAsset& Asset, int32 PaletteIndex,
		WSFTerrainEditor::FStrokeChange* Change = nullptr);

	/** Apply 完成通用校验后转入权重图空间。保留导入图片分辨率，首次实际写入时才绑定空闲通道。 */
	bool PaintWeights(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		FIntRect& OutDirty, FIntRect* OutDirtyPixels, WSFTerrainEditor::FStrokeChange* Change, bool* bOutDominantChanged);

	/** 密度按逻辑格存储。只改变选中层，生成实例和按坡度等规则筛选由场地负责。 */
	bool PaintVegetation(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		FIntRect& OutDirty, WSFTerrainEditor::FStrokeChange* Change);

	/**
	 * 在世界坐标 Center 盖章一次。bLower 只影响雕刻。平整目标由调用方在落笔时采样，
	 * 拖动期间沿用同一个绝对高程，单位为厘米。调用方负责整笔事务。
	 * 返回受影响的格范围，自动涂绘另返回原图中的像素范围，均为左闭右开。
	 * 可选的 bOutDominantChanged 只报告主地表编号变化，供植被筛选决定是否刷新。
	 * 视口传入本笔撤销记录，在首次写入前捕获原值。无变化时不写入并清空范围。
	 */
	bool Apply(UWSFBattleFieldAsset& Asset, const FSettings& Settings, FVector2f Center,
		bool bLower, float FlattenHeight, FIntRect& OutDirty, FIntRect* OutDirtyPixels = nullptr,
		WSFTerrainEditor::FStrokeChange* Change = nullptr, bool* bOutDominantChanged = nullptr);
}

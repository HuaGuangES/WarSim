// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FWSFBattleSimulation;

/**
 * 动态地面的输入快照。与显示分块同宽，每格只归属一个块，地图外圈重复顶点归边缘块。
 * 不保存仿真指针，不消费仿真脏标记。多个观察者可在不同帧独立刷新。
 */
struct FWSFBattleTerrainChanges
{
	/** 水深超过此值才显示液态水面，活动块判定与顶点生成共用同一分界。 */
	static constexpr float WetDepthThresholdCm = 1.f;
	static uint8 IceTenths(double Cm) { return uint8(FMath::RoundToInt(FMath::Clamp(Cm, 0.0, 12.7) * 10.0)); }

	struct FBlock
	{
		// 全零块用共享零行比较，干地无需常驻水深、元素和照明副本。
		TArray<uint8> Cells, Water, Elements, Ice;
		TArray<float> Light;
		bool bAnimated = false;
		bool bWet = false;
		bool bWaterDirty = false;
		bool bDirty = false;
		bool bGeometry = false;
		bool bPatchLevels = false;
		bool bRippleOnly = false;
		bool bFire = false;

		/** 以下范围均为包含外圈半格的基础顶点坐标，左闭右开。按块合并，远处的两个水洼互不拖累。 */
		FIntRect GroundMoves{0, 0, 0, 0};
		FIntRect WaterMoves{0, 0, 0, 0};
		FIntRect WaterTints{0, 0, 0, 0};
		int32 WaterTriangle = INDEX_NONE;
		static void Include(FIntRect& Area, int32 X, int32 Y)
		{
			const FIntRect Point(X, Y, X + 1, Y + 1);
			if (Area.IsEmpty()) { Area = Point; }
			else { Area.Union(Point); }
		}
	};

	TArray<FBlock> Blocks;
	FIntPoint Size = FIntPoint::ZeroValue;
	bool bHasWater = false;
	bool bFieldChanged = false;
	bool bReviewView = false;

	/** 返回是否需要处理地床或水面。即使没有脏块，镜头和部队的分块优先级仍可变化。 */
	bool Collect(const FWSFBattleSimulation& Sim, TConstArrayView<uint8> Styles, bool bRefreshAll, bool bMaterialWaves);

private:
	TArray<uint8> PreviousStyles;
	uint64 ObstacleRevision = 0;
	uint64 VisibilityRevision = 0;
	uint64 IlluminationRevision = 0;
	float Wetness = 0.f;
	float Coldness = 0.f;
	bool bNight = false;
	bool bDawn = false;
	bool bDusk = false;
	bool bLayersComplete = false;
};

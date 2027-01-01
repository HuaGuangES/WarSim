// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "BattleField/WSFBattleField25D.h"
#include "Terrain/WSFBattleGroundPatch.h"

/**
 * @file WSFTerrainChunkGrid.h
 * @brief 按格心之间的区间划分网格。首尾半格是单独区间，不跨地形边界外推。
 *        尺寸为 64 的整数倍时把最后半格并入末块，避免多出一排极窄组件。
 */
namespace WSFTerrainChunkGrid
{
	constexpr int32 Side = 64;

	inline FIntPoint Count(const FWSFBattleField25D& Field)
	{
		return FIntPoint(FMath::DivideAndRoundUp(Field.GridWidth, Side), FMath::DivideAndRoundUp(Field.GridHeight, Side));
	}

	inline FIntRect Bounds(const FWSFBattleField25D& Field, FIntPoint Size, int32 Index)
	{
		const int32 X = Index % Size.X;
		const int32 Y = Index / Size.X;
		return FIntRect(X * Side, Y * Side,
			X + 1 == Size.X ? Field.GridWidth + 1 : (X + 1) * Side,
			Y + 1 == Size.Y ? Field.GridHeight + 1 : (Y + 1) * Side);
	}

	/** 区间坐标 0、1、2、…、N、N+1 对应逻辑坐标 0、0.5、1.5、…、N-0.5、N。 */
	inline float GridCoord(float Interval, int32 Cells)
	{
		if (Interval < 1.f) { return .5f * Interval; }
		if (Interval > Cells) { return Cells - .5f * (Cells + 1 - Interval); }
		return Interval - .5f;
	}

	/** 从全图格坐标反解格心区间。首尾半格各占一个区间，含只有一格的窄图。 */
	inline float Interval(float Coordinate, int32 Cells)
	{
		if (Coordinate < .5f) { return 2.f * Coordinate; }
		return Coordinate > Cells - .5f ? Cells + 1.f - 2.f * (Cells - Coordinate) : Coordinate + .5f;
	}

	constexpr uint8 LastLevel = 4;

	/** 每个整数刻度是半个格心间隔。所有档位都含首尾两个端点。 */
	inline int32 Segments(int32 Length, int32 Step)
	{
		return FMath::DivideAndRoundUp(2 * Length, Step);
	}

	inline float Axis(int32 Start, int32 Length, int32 Tick, int32 Cells)
	{
		return GridCoord(Start + .5f * FMath::Min(Tick, 2 * Length), Cells);
	}

	/** 同一边最多相差一级。仅由较粗侧补点，尾段短于或等于半步时没有内部点。 */
	struct FEdges
	{
		bool West, East, South, North;

		FEdges(const TArray<uint8>& Levels, FIntPoint Size, int32 Index)
		{
			West = Index % Size.X > 0 && Levels[Index - 1] < Levels[Index];
			East = Index % Size.X + 1 < Size.X && Levels[Index + 1] < Levels[Index];
			South = Index >= Size.X && Levels[Index - Size.X] < Levels[Index];
			North = Index + Size.X < Levels.Num() && Levels[Index + Size.X] < Levels[Index];
		}
		bool IsPlain() const { return !West && !East && !South && !North; }
		uint8 Mask() const { return uint8(int32(West) | (East << 1) | (South << 2) | (North << 3)); }
		bool operator==(const FEdges&) const = default;
	};

	/** 全部尺寸和档位复用同一顶点缓冲。XY 是局部整数刻度，Z 标识扇心。 */
	TArray<FVector3f> MakeVertices();

	int64 CountTriangles(const FWSFBattleField25D& Field, const TArray<uint8>& Levels);

	/**
	 * 按优先级尝试整组细化。Coarsest 非空时逐块指定允许的最粗档，保护水网等必须保留的几何。
	 * 强制档位连同邻块过渡和接缝仍超预算时返回空，不能挪用这部分预算去提升其他块。
	 */
	TArray<uint8> FitLevels(const FWSFBattleField25D& Field, const TArray<uint8>& Desired,
		const TArray<float>& Priority, int64 Budget, const TArray<uint8>& Coarsest = {});
}

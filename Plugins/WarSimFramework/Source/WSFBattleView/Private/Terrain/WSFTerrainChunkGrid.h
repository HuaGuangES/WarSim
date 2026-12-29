// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "BattleField/WSFBattleField25D.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFTerrainLayers.h"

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

	/** 档位取决于相机到区块的距离。边界以区块中部地高估计，不依赖碰撞、世界原点或相机朝向。 */
	inline TArray<uint8> ChooseScales(const FWSFBattleField25D& Field, FIntPoint Size,
		const FWSFTerrainLayers& Settings, const FVector& Camera)
	{
		struct FRequest { double Distance; int32 Index; uint8 Scale; };
		TArray<FRequest> Requests;
		TArray<uint8> Scales;
		Scales.Init(1, Size.X * Size.Y);
		const double Limit = FMath::Max(1.f, Settings.LodDistanceCm);
		const FVector2D Eye((Camera.X - Field.Origin2D.X) / Field.CellSize, (Camera.Y - Field.Origin2D.Y) / Field.CellSize);
		for (int32 Index = 0; Index < Scales.Num() && Settings.RenderScale > 1; ++Index)
		{
			const FIntRect Tile = Bounds(Field, Size, Index);
			const double DX = (Eye.X - FMath::Clamp(Eye.X, double(GridCoord(Tile.Min.X, Field.GridWidth)),
				double(GridCoord(Tile.Max.X, Field.GridWidth)))) * Field.CellSize;
			const double DY = (Eye.Y - FMath::Clamp(Eye.Y, double(GridCoord(Tile.Min.Y, Field.GridHeight)),
				double(GridCoord(Tile.Max.Y, Field.GridHeight)))) * Field.CellSize;
			const double DZ = Camera.Z - Field.GetCell((Tile.Min.X + Tile.Max.X - 1) / 2, (Tile.Min.Y + Tile.Max.Y - 1) / 2).BaseHeight;
			const double Distance = DX * DX + DY * DY + DZ * DZ;
			const int32 Wanted = Distance <= Limit * Limit ? Settings.RenderScale
				: (Distance <= 4 * Limit * Limit ? Settings.RenderScale / 2 : 1);
			if (Wanted > 1) { Requests.Add({ Distance, Index, uint8(Wanted >= 4 ? 4 : 2) }); }
		}

		// 优先近处，平距以行优先块号固定次序。升档时同时给邻块接缝预留最坏开销。
		// 粗边每个小四边形拆为中心扇后，相对基础两面增加 1 + 细/粗 个面。
		Requests.Sort([](const FRequest& A, const FRequest& B)
		{
			return A.Distance == B.Distance ? A.Index < B.Index : A.Distance < B.Distance;
		});
		int64 Available = WSFBattleGroundPatch::PreviewTriangleBudget - 2LL * (Field.GridWidth + 1) * (Field.GridHeight + 1);
		for (const FRequest& Request : Requests)
		{
			const FIntRect Tile = Bounds(Field, Size, Request.Index);
			for (uint8 Scale = Request.Scale; Scale > 1; Scale /= 2)
			{
				const int32 Extra = 2 * Tile.Width() * Tile.Height() * (Scale * Scale - 1)
					+ 3 * (Tile.Width() + Tile.Height()) * Scale;
				if (Extra <= Available)
				{
					Scales[Request.Index] = Scale;
					Available -= Extra;
					break;
				}
			}
		}
		return Scales;
	}

	/** 四边各记录本侧每个区间需拆成几段。只有比邻块更粗的一侧会补点。 */
	struct FEdges
	{
		int32 West, East, South, North;

		FEdges(const TArray<uint8>& Scales, FIntPoint Size, int32 Index)
		{
			auto Ratio = [&](int32 Neighbor) { return FMath::Max(1, Scales[Neighbor] / Scales[Index]); };
			West = Index % Size.X > 0 ? Ratio(Index - 1) : 1;
			East = Index % Size.X + 1 < Size.X ? Ratio(Index + 1) : 1;
			South = Index >= Size.X ? Ratio(Index - Size.X) : 1;
			North = Index + Size.X < Scales.Num() ? Ratio(Index + Size.X) : 1;
		}
		bool operator==(const FEdges&) const = default;
	};
}

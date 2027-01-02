// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainRenderData.h"

struct FWSFTerrainBlend
{
	float Alpha = 0.f;
	FVector4f Edge = FVector4f(0, 0, 0, 0);
	bool operator==(const FWSFTerrainBlend&) const = default;

	float At(const FWSFTerrainGridPoint& P) const
	{
		if (P.FanMask == 0.f) { return P.Group == 0.f ? Alpha : Edge[int32(P.Group) - 1]; }
		float Factor = 1.f;
		for (int32 I = 0; I < 4; ++I)
		{
			if (int32(P.FanMask) & (1 << I)) { Factor = FMath::Min(Factor, Edge[I]); }
		}
		return Factor;
	}
};

struct FWSFTerrainRenderCache
{
	struct FTile
	{
		/** 同规格、同档位和同补边组合直接共用绘制区间。 */
		TSharedPtr<const FWSFTerrainGrid, ESPMode::ThreadSafe> Grid;
		FWSFTerrainBlend Blend;
		/** 只在变色或中途追步的块更新。换档时继续沿用原来的世界时刻，避免过渡重启。 */
		FVector2f SoilBlend = FVector2f::ZeroVector;
	};
	TArray<FTile> Tiles;
	/** 最近一次湿色上传的起始游戏秒和持续秒。零时长表示不持有 GPU 历史。 */
	FVector2f SoilBlend = FVector2f::ZeroVector;
	/** 战斗环境变色与几何形变可独立发生。仅登记变化的格心，按 64 格区域合并。 */
	TMap<FIntPoint, FIntRect> ColorRects;
	/** 同帧远隔两端的战场形变分别累计，避免矩形合并后意外上传全图。 */
	TMap<FIntPoint, FIntRect> HeightRects;
	void MarkCell(int32 X, int32 Y);
	TArray<FIntRect> TakeHeightRects();
	/** 首次遇到一种尺寸，预生成全部档位和四边组合。后续换档和邻块切换只需查找现有区间。 */
	TMap<uint32, TSharedPtr<const FWSFTerrainGrid, ESPMode::ThreadSafe>> Grids;
	TSharedPtr<FWSFTerrainHeightResource, ESPMode::ThreadSafe> Height;
	FVector PreviousEye = FVector::ZeroVector;
	bool bLastEye = false;
	bool bFineColors = false;
	TSharedPtr<const FWSFTerrainGrid, ESPMode::ThreadSafe> FindGrid(const FWSFBattleField25D& Field,
		FIntRect Rect, uint8 Level, WSFTerrainChunkGrid::FEdges Edges);

	/** 共边双方共用同一个细侧过渡系数。细侧向粗边收拢时，粗侧补点也移动到完全相同的高度。 */
	static FWSFTerrainBlend BlendFor(FIntPoint Size, int32 I, const TArray<uint8>& Levels, const TArray<float>& Alphas);

	/** 依据绝对区间起点和全图逻辑尺寸，把一个共享编号映射到实际地面，保持与顶点着色器一致。 */
	static FWSFTerrainGridPoint Decode(const FWSFTerrainGrid& Grid, FIntPoint Start, FIntPoint Cells, uint16 Id);

	/** 原始高度和父级三角面目标高度。传入的采样器决定使用可行走地床还是可见地表。 */
	static FVector2f SamplePair(const FWSFTerrainGridPoint& Point, TFunctionRef<float(float, float)> Read);

	/** XY 以格为单位，相对全图原点。仅定位当前格内的命中三角形，无跨块扫描或临时数组分配。 */
	static float Sample(const FTile& Tile, FIntPoint Start, FIntPoint Cells, FVector2f XY, TFunctionRef<float(float, float)> Read);
};

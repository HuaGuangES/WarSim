// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FWSFTerrainHeightResource;

/** 由共享顶点编号按需解码。XY、父级两角均是以全图原点为基准的格坐标，已换算首尾半格的实际跨度。 */
struct FWSFTerrainGridPoint
{
	FVector2f XY;
	FVector2f MinXY;
	FVector2f MaxXY;
	float Group; // 0 为内部，1 至 4 分别为西、东、南、北边。
	float FanMask = 0.f; // 扇心所连的细侧边掩码，最后一条细边消失前收拢到当前格三角面。
};

/** 同规格分块合用一份索引。不同档位和接缝通过切换绘制区间选择，尺寸不包含位置或高度信息。 */
struct FWSFTerrainGridFamily
{
	TArray<uint16> Indices;
};

/** 最大末块有 65 个格心区间，共 131 个半区间刻度。第二层的扇心以所处格左下方刻度标识。 */
struct FWSFTerrainGrid
{
	static constexpr int32 MasterStride = 131;
	static constexpr int32 MasterPlane = MasterStride * MasterStride;
	static constexpr int32 MasterCount = MasterPlane * 2;
	static_assert(MasterCount <= MAX_uint16);

	TSharedPtr<const FWSFTerrainGridFamily, ESPMode::ThreadSafe> Family;
	FIntPoint Size = FIntPoint::ZeroValue;
	int32 FirstIndex = 0;
	int32 NumIndices = 0;
	int32 VertexCount = 0; // 本段真正引用的唯一顶点数，编号范围由 MasterCount 决定。
	uint8 Level = 0;
	uint8 Mask = 0; // 四边补点位依次为西、东、南、北。

#if WITH_DEV_AUTOMATION_TESTS
	/** 验证时把稀疏编号连续化。规则点按行排在前面，扇心和补点按首次引用顺序追加。 */
	void Compact(TArray<uint16>& OutIds, TArray<uint16>& OutIndices) const;
#endif
};

/** 仅供光追的固定间距网格。相机换档不会替换这组顶点。 */
struct FWSFTerrainRayGrid
{
	TArray<FVector3f> Positions;
	TArray<FColor> Colors;
	TArray<FVector2f> UVs;
	TArray<FVector3f> Normals;
	FIntPoint Size; // 两轴顶点数，行主序，左下到右上对角线。
};

/** 游戏线程完成快照，再交给场景代理。所有跨线程引用保持不可变，禁止在渲染线程回读场地、组件或仿真。 */
struct FWSFTerrainRenderPacket
{
	TSharedPtr<const FWSFTerrainGrid, ESPMode::ThreadSafe> Grid;
	TSharedPtr<FWSFTerrainHeightResource, ESPMode::ThreadSafe> Height;
	TSharedPtr<const FWSFTerrainRayGrid, ESPMode::ThreadSafe> RayGrid;
	TSharedPtr<const TArray<FColor>, ESPMode::ThreadSafe> RayColors;
	FIntPoint Cells = FIntPoint::ZeroValue;
	FIntPoint Start = FIntPoint::ZeroValue; // 全局区间起点，着色器按实际地图边界还原半格。
	FVector2f Origin = FVector2f::ZeroVector;
	FVector2f HeightRange = {1.f, 0.f}; // 格心保守包围范围，含光栅和光追。
	float CellSize = 0.f;
	float Morph = 0.f;
	FVector4f EdgeMorph = FVector4f(0, 0, 0, 0);
	FVector2f SoilBlend = FVector2f::ZeroVector;
	bool bPreviewLight = false;
};

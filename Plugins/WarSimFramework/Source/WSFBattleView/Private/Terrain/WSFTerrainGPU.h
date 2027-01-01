// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "RHIResources.h"
#include "Terrain/WSFTerrainMetrics.h"

struct FWSFTerrainRenderPacket;
class FWSFTerrainVFParameters;

/**
 * 每个场地只有一套派生纹理。不可变尺寸和比例允许游戏线程计算上传矩形，
 * RHI 句柄只在渲染线程读写。高度残差和湿度仅为旧关卡兼容，不产生新编辑层。
 */
class FWSFTerrainHeightResource
{
public:
	FWSFTerrainHeightResource(FIntPoint InSize, int32 Scale, FIntPoint InDetail, float Limit)
		: Size(InSize), ColorScale(Scale), ColorSize(Scale == 2 ? InSize * 2 + FIntPoint(1, 1) : InSize),
		  DetailSize(InDetail), DetailLimit(Limit) {}

	const FIntPoint Size;
	const int32 ColorScale;
	const FIntPoint ColorSize;
	const FIntPoint DetailSize;
	const float DetailLimit;

	FTextureRHIRef Heights, Colors, Detail, Wet;
	WSFTerrainMetrics::FAllocation Memory;
};

namespace WSFTerrainGPU
{
	using FResource = TSharedPtr<FWSFTerrainHeightResource, ESPMode::ThreadSafe>;

	bool IsSupported(FIntPoint Size, FIntPoint Detail);
	FResource Create(FIntPoint Size, bool bFineColors, FIntPoint Detail, float Limit);
	void Upload(const FResource& Resource, FIntRect Rect, TArray<float>&& HeightCm, TArray<uint8>&& Wet);
	void UploadColors(const FResource& Resource, FIntRect Rect, TArray<FColor>&& Colors);
	void UploadDetail(const FResource& Resource, const TArray<float>& Detail);
	void Bind(const FWSFTerrainRenderPacket& Packet, FWSFTerrainVFParameters& Params);
}

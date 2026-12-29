// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFTerrainLayers.generated.h"

/**
 * 随场地序列化的附加栅格。左下为原点，按行存储，像素中心对齐地面格心。
 * 独立保存原始残差和权重，不向仿真单格、地形指纹或地表通行代价添加字段。
 */
USTRUCT()
struct WSFENVIRONMENT_API FWSFTerrainLayers
{
	GENERATED_BODY()

	/** 旧场地保持原有自适应网格。附加图层存在时也需要分块采样。 */
	UPROPERTY(EditAnywhere, Category="WSF|Terrain")
	bool bChunked = false;

	/** 每轴近景细分，支持 1、2 或 4。远景可以退回逻辑格精度。 */
	UPROPERTY(EditAnywhere, Category="WSF|Terrain", meta=(ClampMin="1", ClampMax="4"))
	int32 RenderScale = 2;

	UPROPERTY(EditAnywhere, Category="WSF|Terrain", meta=(ClampMin="0", Units="cm"))
	float DetailLimitCm = 10.f;

	UPROPERTY(EditAnywhere, Category="WSF|Terrain", meta=(ClampMin="1", Units="cm"))
	float LodDistanceCm = 6000.f;

	/** 高频残差以厘米保存。限制只作用于显示，调小后仍可恢复原始细节。 */
	UPROPERTY()
	int32 DetailWidth = 0;
	UPROPERTY()
	int32 DetailHeight = 0;
	UPROPERTY()
	TArray<float> DetailCm;

	/** 两组独立线性字节权重。未提供的组全为零，避免浪费一整张空图。 */
	UPROPERTY()
	int32 MaskWidth = 0;
	UPROPERTY()
	int32 MaskHeight = 0;
	UPROPERTY()
	TArray<FColor> Weights0;
	UPROPERTY()
	TArray<FColor> Weights1;

	/** 空数组按通道编号直连。显式映射允许将 8 个通道指向任意本地地表槽。 */
	UPROPERTY(EditAnywhere, Category="WSF|Terrain")
	TArray<uint8> LayerSlots;

	uint8 Slot(int32 Channel) const { return LayerSlots.IsValidIndex(Channel) ? LayerSlots[Channel] : uint8(Channel); }
	bool HasImages() const { return !DetailCm.IsEmpty() || !Weights0.IsEmpty() || !Weights1.IsEmpty(); }
	bool Validate(int32 PaletteSize, FString& Error) const;

	/** 双线性采样。图外钳制到边缘，返回未限幅的残差与未归一化的八个线性权重。 */
	float SampleDetail(float U, float V) const;
	void SampleWeights(float U, float V, float* Out8) const;
};

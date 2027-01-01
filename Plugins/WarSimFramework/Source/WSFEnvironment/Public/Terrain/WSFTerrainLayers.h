// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"
#include "WSFTerrainLayers.generated.h"

/**
 * 随场地序列化的附加栅格。左下为原点，按行存储，像素中心对齐地面格心。
 * 保留独立分辨率的原始残差和权重。笔刷按受影响格心生成主地表，战局装配时再编译混合表。
 */
USTRUCT()
struct WSFENVIRONMENT_API FWSFTerrainLayers
{
	GENERATED_BODY()

	/** 以下设置仅为旧资产反序列化保留，关卡显示统一自动分块，近景每轴 2 倍。 */
	UPROPERTY()
	bool bChunked = false;

	UPROPERTY()
	int32 RenderScale = 2;

	/** 只影响旧图已存的视觉偏移。 */
	UPROPERTY()
	float DetailLimitCm = 10.f;

	UPROPERTY()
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

	/** 默认查询玩法。视觉查询包含固定底色，即使策划手动覆盖了通行规则也不改变底色。 */
	FWSFSurfaceRecipe SurfaceAt(const FWSFBattleField25D& Field, int32 CellIndex, bool bVisual = false) const;

	/** 首次绘制记录底层。清除覆盖后从当前权重重新求主地表，重复执行不改变底色。 */
	void BakeSurface(FWSFBattleField25D& Field, int32 CellIndex, bool bClearOverrides = false) const;
	void BakeSurfaces(FWSFBattleField25D& Field, FIntRect DirtyCells,
		bool bClearOverrides = false, bool bActiveOnly = false) const;

	/** 只在场景装配的私有副本生成配方索引。纯地表不分配索引表，绝不改写关卡源数据。 */
	bool CompileSurfaces(FWSFBattleField25D& Field, FString& Error) const;
};

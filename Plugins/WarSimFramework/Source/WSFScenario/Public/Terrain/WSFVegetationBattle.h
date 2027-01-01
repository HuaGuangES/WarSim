// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Terrain/WSFVegetation.h"
#include "UObject/StrongObjectPtr.h"
#include "WSFEnvironmentTypes.h"

class FWSFBattleSimulation;
class UWSFBattleFieldAsset;

/**
 * 同格内多株的双线性采样可能只有部分通过高程限制。整格命中或剔除由快照密度直接表达，
 * 只有出现部分命中时才为该层分配索引和实际涉及的 64 格小块，每格 16 位对应最多 16 株。
 */
struct FWSFVegetationSlotMask
{
	void Record(int32 Cells, int32 Index, uint16 Bits);
	uint16 Get(int32 Index) const;

private:
	static constexpr int32 BlockSize = 64;
	TArray<int32> BlockOffsets;
	TArray<uint16> Masks;
};

/**
 * 开局只烘焙一次玩法数据。预检和实战向各自的仿真副本提交相同的有序形状和格覆盖。
 * 纯表现类型不参与玩法。只有需要生成战场画面时才额外保留一份密度和类型快照。
 */
struct WSFSCENARIO_API FWSFVegetationBake
{
	static constexpr int32 MaxSolids = 65536;

	bool Bake(const UWSFBattleFieldAsset& Asset, FString& Error, bool bCaptureVisuals = false);
	/** 装配时与导航共用已经从最新权重推导的战场副本，不能再从模板读取旧编号。 */
	bool Bake(const FWSFBattleField25D& Field, const FWSFVegetationData& Data, FString& Error, bool bCaptureVisuals,
		const FWSFTerrainLayers* SourceLayers = nullptr);
	bool Deploy(FWSFBattleSimulation& Sim, TMap<uint64, FWSFObstacleId>& Handles, FString& Error) const;
	const FWSFVegetationData& GetVisualData() const { return VisualData; }
	/** 城市入口试排使用的只读形状，和 Deploy 提交顺序一致。 */
	TConstArrayView<FWSFObstacleShape25D> GetTrunks() const { return Trunks; }
	/** 按开局时已经通过过滤的株位生成，当前战场仅提供接地高程。 */
	bool GenerateVisuals(const FWSFBattleField25D& Field, const UWSFVegetationType& Type,
		const FIntRect& Bounds, TArray<FWSFVegetationInstance>& Out) const;

private:
	/** 默认平原无需烘焙。显式烘焙失败时拒绝使用半成品。 */
	bool bReady = true;
	FIntPoint GridSize = FIntPoint::ZeroValue;
	FVector2f Origin = FVector2f::ZeroVector;
	float CellSize = 0.f;
	TArray<FWSFObstacleShape25D> Trunks;
	TArray<uint64> StableIds;
	TArray<int32> BurnableIndices;
	TArray<FWSFCellGroundCover> Cover;

	/** 预检和开战回调可修改下一局资产。本局独立持有复制的类型和值，模型和材质资源仍然共享。 */
	TStrongObjectPtr<UWSFVegetationLibrary> VisualLibrary;
	FWSFVegetationData VisualData;
	TArray<FWSFVegetationSlotMask> VisualSlots;
};

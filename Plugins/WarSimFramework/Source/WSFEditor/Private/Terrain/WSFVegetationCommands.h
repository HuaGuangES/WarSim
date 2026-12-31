// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FWSFChecksum;
class UWSFBattleFieldAsset;
struct FWSFVegetationData;

namespace WSFTerrainEditor::Plants
{
	/** 这里的版本检查只服务编辑器的乐观并发控制，不进入战斗同步指纹。 */
	void AppendVersion(const FWSFVegetationData& Data, FWSFChecksum& Hash);
	void Describe(const FWSFVegetationData& Data, FJsonObject& Out);
	void Sample(const FWSFVegetationData& Data, int32 Cell, FJsonObject& Out);
	bool Select(const FWSFVegetationData& Data, const FJsonObject& Args, FName& Id, FString& Error);
	bool Configure(UWSFBattleFieldAsset& Draft, const FJsonObject& Args, FString& Error);
	/** 用与视口相同的分布规则生成鸟瞰图标记。统计通过筛选的实例数，未计入视距裁剪。 */
	void Overlay(const UWSFBattleFieldAsset& Asset, TArray<FColor>& Pixels, int32 Width, int32 Height, FJsonObject& Out);
}

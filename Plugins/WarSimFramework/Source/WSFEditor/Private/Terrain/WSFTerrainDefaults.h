// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFBattleFieldAsset;
class UWSFTerrainPalette;

namespace WSFTerrainEditor
{
	/** 右键创建使用默认尺寸，地形面板可在创建前指定尺寸。创建资产前先检查预览预算，避免为无效输入分配格子。 */
	struct FFieldSize
	{
		int32 Width = 64;
		int32 Height = 32;
		float CellSize = 100.f;

		bool Validate(FString& Error) const;
	};

	/** 仅供新建空资产使用。以世界原点为中心，初始地表作为场地的子对象一起存储。 */
	bool InitializeFlatField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size = {});

	/** 从右键菜单创建独立地表库，保持与新建平地一致的地表顺序与配色。 */
	void InitializeDefaultPalette(UWSFTerrainPalette& Library);
}

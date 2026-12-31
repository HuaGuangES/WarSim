// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	/** 单次只修复一个缺失类型的密度层。NewId 为空表示已明确确认删除，拒绝合并或覆盖既有层。 */
	bool RepairMissingPlant(UWSFBattleFieldAsset& Asset, FName OldId, FName NewId, FString& Error);
}

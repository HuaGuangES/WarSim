// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFTerrainEdMode;
struct FAssetData;

namespace WSFTerrainEditor
{
	/** 首次绑定旧场地前，按原编号核对名称及影响格数。用户取消或目标变化都不得写入。 */
	void ConfirmFirstPalette(TWeakObjectPtr<UWSFTerrainEdMode> Mode, const FAssetData& Item);
}

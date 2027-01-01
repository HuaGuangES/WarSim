// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class SWidget;
class UWSFTerrainEdMode;

namespace WSFTerrainPanel
{
	/** 色板、吸管和图像交换统一显示美术命名。序号只在各自的数据读写环节使用。 */
	FText SurfaceLabel(const UWSFTerrainEdMode& Mode, int32 Index);
	TSharedRef<SWidget> SurfaceSwatches(TWeakObjectPtr<UWSFTerrainEdMode> Mode);
}

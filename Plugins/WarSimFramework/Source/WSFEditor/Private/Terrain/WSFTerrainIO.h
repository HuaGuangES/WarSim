// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	/**
	 * 从描述文件或独立图层读入现有场地，按目标格心采样高度，保留独立分辨率的地表权重。
	 * 权重单独导入时默认联动地表属性，编号单独导入时覆盖规则。整套快照恢复底色及覆盖状态。
	 * 数据校验全部通过才替换高度和图层。事务、脏标记、刷新及保存由调用者控制。
	 * 外部工具须传受信的 allowedRoot，描述文件本身不能覆盖这个限制。
	 */
	bool ImportTerrain(UWSFBattleFieldAsset& Asset, const TSharedRef<FJsonObject>& Options, FString& Error);

	/** 写出独立文件或带相对路径的整套描述。图像值按数值原样处理，不做色彩转换。 */
	bool ExportTerrain(const UWSFBattleFieldAsset& Asset, const TSharedRef<FJsonObject>& Options, FString& Error);
}

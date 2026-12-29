// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	/** 面板和外部命令共用的数据入口。批量修改先落到草稿，全部校验通过才向编辑器提交一笔事务。 */
	bool ExecuteTerrainCommand(UWSFBattleFieldAsset& Asset, const FString& Command,
		const TSharedRef<FJsonObject>& Options, FString& Error, FJsonObject* Result = nullptr);

	/** 仅供本地桥调用。资产路径限定在本工程内容目录，文件限定在专用的地形交换目录。 */
	bool DispatchTerrainRequest(const TSharedRef<FJsonObject>& Request, FJsonObject& Result, FString& Error);

	/** 模块卸载时主动移除轮询任务。编辑器默认关闭，命令行或面板显式启用。 */
	void RegisterTerrainMCP();
	void UnregisterTerrainMCP();
	void SetTerrainMCPEnabled(bool bEnabled);
	bool IsTerrainMCPEnabled();
}

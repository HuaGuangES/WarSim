// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class UWSFBattleFieldAsset;

namespace WSFTerrainEditor
{
	/** 面板和外部命令共用的数据入口。批量修改先落到草稿，全部校验通过才向编辑器提交一笔事务。
	 * FirstPaletteIds 只用于面板首次绑定地表库时确认的编号顺序。外部命令和后续同步继续使用原映射契约。 */
	bool ExecuteTerrainCommand(UWSFBattleFieldAsset& Asset, const FString& Command,
		const TSharedRef<FJsonObject>& Options, FString& Error, FJsonObject* Result = nullptr,
		const TArray<FName>* FirstPaletteIds = nullptr);

	/** 在调度前校验外部请求。批处理内只能包含可编辑步骤，禁止覆盖顶层的资产与版本。 */
	bool ValidateTerrainRequest(const FJsonObject& Request, FString& Error);

	/** 仅供本地桥调用。资产路径限定在本工程内容目录，文件限定在专用的地形交换目录。 */
	bool DispatchTerrainRequest(const TSharedRef<FJsonObject>& Request, FJsonObject& Result, FString& Error);

	/** 只在编辑器主线程完成一次 MCP 创建、修改或撤销后通知。接收方不应更改资产或开启事务。 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMCPFieldEdited, UWSFBattleFieldAsset*);
	FOnMCPFieldEdited& OnMCPFieldEdited();

	/** 模块卸载时主动移除轮询任务。编辑器默认关闭，命令行或面板显式启用。 */
	void RegisterTerrainMCP();
	void UnregisterTerrainMCP();
	void SetTerrainMCPEnabled(bool bEnabled);
	bool IsTerrainMCPEnabled();
}

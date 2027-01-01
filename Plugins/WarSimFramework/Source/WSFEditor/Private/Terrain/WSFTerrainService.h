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

	/** 在调度前校验外部请求。批处理内只能包含可编辑步骤，禁止指定其他目标或版本。 */
	bool ValidateTerrainRequest(const FJsonObject& Request, FString& Error);

	/** 本地桥只操作当前关卡地形。模板与共享库从工程内容目录读取，图像交换限专用目录。 */
	bool DispatchTerrainRequest(const TSharedRef<FJsonObject>& Request, FJsonObject& Result, FString& Error);

	/** 只在编辑器主线程完成一次 MCP 创建、修改或撤销后通知。接收方不应更改资产或开启事务。 */
	DECLARE_MULTICAST_DELEGATE_OneParam(FOnMCPFieldEdited, UWSFBattleFieldAsset*);
	FOnMCPFieldEdited& OnMCPFieldEdited();

	/** 仅关卡地形模式管理本地会话。退出模式、进入 PIE 或卸载模块时撤销会话和轮询。 */
	void StartTerrainMCP();
	void StopTerrainMCP();
	bool IsTerrainMCPEnabled();
}

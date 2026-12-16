// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFEDITOR_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFEditor, Log, All);

/** 管理配表校验台的菜单与页签，命令行校验只使用原生资产注册。 */
class WSFEDITOR_API FWSFEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
	void RegisterMenus();
};

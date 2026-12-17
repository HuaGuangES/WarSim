// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFSCENARIO_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFScenario, Log, All);

/** 连接关卡配置、战局调度与正式表现。编辑和调试工具只依赖这里的公开契约。 */
class WSFSCENARIO_API FWSFScenarioModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

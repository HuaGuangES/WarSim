// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/**
 * @file WSFBattleModule.h
 * @brief 战术单局模块入口与日志分类。
 */

WSFBATTLE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFBattle, Log, All);

/** 管理战术模块的加载与卸载。每个世界的战局由世界子系统独立持有。 */
class WSFBATTLE_API FWSFBattleModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

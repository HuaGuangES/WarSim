// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

/** WSFCore 模块专属日志分类（时钟、确定性随机流、状态指纹、世代对象池、Tag 账本与属性修饰器）。 */
WSFCORE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCore, Log, All);

/**
 * @file WSFCoreModule.h
 * @brief WarSimFramework 最底层零业务耦合基础模块（WSFCore）生命周期接口与模块日志声明。
 */
class WSFCORE_API FWSFCoreModule : public IModuleInterface
{
public:
	/** 模块加载启动回调。 */
	virtual void StartupModule() override;

	/** 模块卸载清理回调。 */
	virtual void ShutdownModule() override;
};

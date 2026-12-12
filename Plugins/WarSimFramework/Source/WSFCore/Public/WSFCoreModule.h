// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

/**
 * @file WSFCoreModule.h
 * @brief WarSimFramework 最底层零业务耦合基础模块（WSFCore）生命周期接口。
 * 承载强类型世代句柄、固定步长纯整数帧时钟、确定性随机数流、状态哈希指纹、原生 GameplayTags 及轻量化属性修饰器管线。
 */
class WSFCORE_API FWSFCoreModule : public IModuleInterface
{
public:
	/** 模块加载启动回调。 */
	virtual void StartupModule() override;

	/** 模块卸载清理回调。 */
	virtual void ShutdownModule() override;
};

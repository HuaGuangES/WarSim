// Copyright WarSim Team. All Rights Reserved.

#include "WSFCoreModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Modules/ModuleManager.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


/** WSFCore 模块专属日志分类实体定义。 */
DEFINE_LOG_CATEGORY(LogWSFCore);

void FWSFCoreModule::StartupModule()
{
	// WSFCore 均为纯值确定性数据结构，无需额外运行时堆对象初始化
}

void FWSFCoreModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFCoreModule, WSFCore)

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

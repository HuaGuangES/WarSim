// Copyright WarSim Team. All Rights Reserved.

#include "WSFCoreModule.h"
#include "Modules/ModuleManager.h"

void FWSFCoreModule::StartupModule()
{
	// WSFCore 均为纯值确定性数据结构与原生静态 GameplayTag 注册，无需额外运行时堆对象初始化
}

void FWSFCoreModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFCoreModule, WSFCore)

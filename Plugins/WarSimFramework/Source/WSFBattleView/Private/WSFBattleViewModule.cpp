// Copyright WarSim Team. All Rights Reserved.

#include "WSFBattleViewModule.h"
#include "Modules/ModuleManager.h"
#include "Interfaces/IPluginManager.h"
#include "ShaderCore.h"
#if !UE_BUILD_SHIPPING
#include "Debug/DebugDrawService.h"
#include "Terrain/WSFTerrainOverlay.h"
#endif

DEFINE_LOG_CATEGORY(LogWSFBattleView);

void FWSFBattleViewModule::StartupModule()
{
	// 全局着色器在引擎初始化前注册。映射仅指向本插件，不借用宿主内容目录。
	const auto Plugin = IPluginManager::Get().FindPlugin(TEXT("WarSimFramework"));
	check(Plugin.IsValid());
	AddShaderSourceDirectoryMapping(TEXT("/Plugin/WarSimFramework"), Plugin->GetBaseDir() / TEXT("Shaders"));
#if !UE_BUILD_SHIPPING
	TerrainOverlay = UDebugDrawService::Register(TEXT("Rendering"), FDebugDrawDelegate::CreateStatic(&WSFTerrainOverlay::Draw));
#endif
}

void FWSFBattleViewModule::ShutdownModule()
{
#if !UE_BUILD_SHIPPING
	UDebugDrawService::Unregister(TerrainOverlay);
#endif
}

IMPLEMENT_MODULE(FWSFBattleViewModule, WSFBattleView)

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"

WSFCAMPAIGNVIEW_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCampaignView, Log, All);

/**
 * 战略表现模块入口。当前没有常驻视图、输入映射或世界委托，沿用引擎默认启动与卸载行为。
 * 后续视图按世界管理生命周期，避免多个 PIE 实例共享战略画面状态。
 */
class WSFCAMPAIGNVIEW_API FWSFCampaignViewModule : public IModuleInterface
{
};

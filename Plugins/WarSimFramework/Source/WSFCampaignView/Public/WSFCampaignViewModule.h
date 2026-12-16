// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"

WSFCAMPAIGNVIEW_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCampaignView, Log, All);

/** 视图和输入归属当前世界的战略 Pawn，模块入口不注册跨世界的常驻委托。 */
class WSFCAMPAIGNVIEW_API FWSFCampaignViewModule : public IModuleInterface
{
};

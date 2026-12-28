// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreTypes.h"
#include "Logging/LogMacros.h"
#include "Modules/ModuleInterface.h"

WSFCAMPAIGN_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCampaign, Log, All);

/** 战略层模块入口。句柄与空间节点的映射不依赖世界实例或战斗状态。 */
class WSFCAMPAIGN_API FWSFCampaignModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

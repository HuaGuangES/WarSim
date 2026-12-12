// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFCAMPAIGNVIEW_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCampaignView, Log, All);

class WSFCAMPAIGNVIEW_API FWSFCampaignViewModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

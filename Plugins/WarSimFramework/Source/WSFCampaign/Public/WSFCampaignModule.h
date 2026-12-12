// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFCAMPAIGN_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFCampaign, Log, All);

class WSFCAMPAIGN_API FWSFCampaignModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

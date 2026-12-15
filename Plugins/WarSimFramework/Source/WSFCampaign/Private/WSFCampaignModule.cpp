// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Modules/ModuleManager.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


DEFINE_LOG_CATEGORY(LogWSFCampaign);

void FWSFCampaignModule::StartupModule()
{
}

void FWSFCampaignModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFCampaignModule, WSFCampaign)

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

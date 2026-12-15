// Copyright WarSim Team. All Rights Reserved.

#include "WSFEnvironmentModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Modules/ModuleManager.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


DEFINE_LOG_CATEGORY(LogWSFEnvironment);

void FWSFEnvironmentModule::StartupModule()
{
}

void FWSFEnvironmentModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFEnvironmentModule, WSFEnvironment)

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

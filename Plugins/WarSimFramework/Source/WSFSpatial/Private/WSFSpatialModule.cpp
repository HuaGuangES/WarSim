// Copyright WarSim Team. All Rights Reserved.

#include "WSFSpatialModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Modules/ModuleManager.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


DEFINE_LOG_CATEGORY(LogWSFSpatial);

void FWSFSpatialModule::StartupModule()
{
}

void FWSFSpatialModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFSpatialModule, WSFSpatial)

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

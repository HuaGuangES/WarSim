// Copyright WarSim Team. All Rights Reserved.

#include "WSFUnitModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Modules/ModuleManager.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


DEFINE_LOG_CATEGORY(LogWSFUnit);

void FWSFUnitModule::StartupModule()
{
}

void FWSFUnitModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFUnitModule, WSFUnit)

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

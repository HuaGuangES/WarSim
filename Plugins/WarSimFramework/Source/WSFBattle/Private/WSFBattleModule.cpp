// Copyright WarSim Team. All Rights Reserved.

#include "WSFBattleModule.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Modules/ModuleManager.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


DEFINE_LOG_CATEGORY(LogWSFBattle);

void FWSFBattleModule::StartupModule()
{
}

void FWSFBattleModule::ShutdownModule()
{
}

IMPLEMENT_MODULE(FWSFBattleModule, WSFBattle)

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

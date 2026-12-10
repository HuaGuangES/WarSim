// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class WSFBATTLE_API FWSFBattleModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

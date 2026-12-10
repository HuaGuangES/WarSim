// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class WSFHERO_API FWSFHeroModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class WSFUNIT_API FWSFUnitModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

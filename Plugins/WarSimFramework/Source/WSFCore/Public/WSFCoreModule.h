// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class WSFCORE_API FWSFCoreModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

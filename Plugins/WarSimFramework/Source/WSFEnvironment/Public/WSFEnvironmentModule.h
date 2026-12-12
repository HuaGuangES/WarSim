// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFENVIRONMENT_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFEnvironment, Log, All);

class WSFENVIRONMENT_API FWSFEnvironmentModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

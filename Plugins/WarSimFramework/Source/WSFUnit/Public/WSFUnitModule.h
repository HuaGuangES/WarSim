// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFUNIT_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFUnit, Log, All);

class WSFUNIT_API FWSFUnitModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

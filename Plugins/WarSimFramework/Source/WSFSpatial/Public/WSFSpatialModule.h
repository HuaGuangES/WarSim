// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFSPATIAL_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFSpatial, Log, All);

class WSFSPATIAL_API FWSFSpatialModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

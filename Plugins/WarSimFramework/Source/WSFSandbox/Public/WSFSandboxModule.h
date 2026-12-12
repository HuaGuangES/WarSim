// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFSANDBOX_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFSandbox, Log, All);

class WSFSANDBOX_API FWSFSandboxModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

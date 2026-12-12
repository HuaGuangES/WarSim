// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFBATTLE_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFBattle, Log, All);

class WSFBATTLE_API FWSFBattleModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFBATTLEVIEW_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFBattleView, Log, All);

class WSFBATTLEVIEW_API FWSFBattleViewModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;

private:
#if !UE_BUILD_SHIPPING
	FDelegateHandle TerrainOverlay;
#endif
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Modules/ModuleInterface.h"

WSFEDITOR_API DECLARE_LOG_CATEGORY_EXTERN(LogWSFEditor, Log, All);

class WSFEDITOR_API FWSFEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

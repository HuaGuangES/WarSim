// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Modules/ModuleInterface.h"

class WSFEDITOR_API FWSFEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override;
	virtual void ShutdownModule() override;
};

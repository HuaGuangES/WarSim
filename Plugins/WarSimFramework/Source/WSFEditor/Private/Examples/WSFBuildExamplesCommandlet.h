// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Commandlets/Commandlet.h"
#include "WSFBuildExamplesCommandlet.generated.h"

/** 按依赖顺序在干净副本中生成范例。显式指定阶段，避免打开编辑器时隐式修改内容。 */
UCLASS()
class UWSFBuildExamplesCommandlet final : public UCommandlet
{
	GENERATED_BODY()

public:
	UWSFBuildExamplesCommandlet();
	virtual int32 Main(const FString& Params) override;
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFVegetationType;
class UWSFTerrainEdMode;

namespace WSFTerrainEditor::Plants
{
	/** 只修改类型参数，密度层使用的稳定标识由资产管理流程维护。验证失败或取消不写入原对象。 */
	bool ApplyTypeSettings(UWSFVegetationType& Type, const UWSFVegetationType& Draft, FString& Error);
	void ShowTypeSettings(UWSFTerrainEdMode& Mode);
}

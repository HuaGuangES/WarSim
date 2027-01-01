// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFBattleField25D.h"

class UWSFTerrainProfile;

/** 同一配方只在装配或地表配置更新时计算一次战斗属性。标签和植被仍按主地表识别。 */
struct FWSFSurfaceProperties
{
	float Defense = 1.f;
	float Evasion = 0.f;
	float Charge = 1.f;
	int32 FuelTicks = 0;
	bool bFlammable = false;
	bool bBlocksDirectProjectiles = false;

	bool operator==(const FWSFSurfaceProperties&) const = default;
};

namespace WSFSurfaceBlend
{
	/** 禁行覆盖率达到一半即拦截。可通行时只在正代价之间归一，避免零代价反而提高速度。 */
	WSFENVIRONMENT_API float Traversal(const FWSFSurfaceRecipe& Recipe, TConstArrayView<float> Costs);
	WSFENVIRONMENT_API float Climb(const FWSFSurfaceRecipe& Recipe, TConstArrayView<float> Scales);
	/** 前 256 项保留本地图层槽位。只扩展调用者提供的非空数组，允许地表代价热更新。 */
	WSFENVIRONMENT_API void ExtendNavigation(const FWSFBattleField25D& Field, TArray<float>& Traversal, TArray<float>& Climb);

	WSFENVIRONMENT_API FWSFSurfaceProperties Resolve(const FWSFSurfaceRecipe& Recipe,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> Palette);
	WSFENVIRONMENT_API FWSFSurfaceProperties FromProfile(const UWSFTerrainProfile* Profile);
	/** 环境传播独立于战斗模拟，允许直接对纯场地运行。只在实际查询燃料时解析混合格。 */
	WSFENVIRONMENT_API FWSFSurfaceProperties At(const FWSFBattleField25D& Field, int32 CellIndex,
		TConstArrayView<TObjectPtr<UWSFTerrainProfile>> Palette);
}

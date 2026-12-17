// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

struct FWSFBattleField25D;

/**
 * @file WSFBattleTerrainPicking.h
 * @brief 统一屏幕反投影后的战术地表拾取。地面以仿真格心高度为准，独立于装饰网格和异步碰撞。
 */
namespace WSFBattleGroundPicking
{
	/** 求向下射线在场地内第一次接触连续地表的位置。起点位于地表下方或仅从场外穿过时返回 false。 */
	WSFBATTLEVIEW_API bool IntersectHeightField(const FWSFBattleField25D& Field, const FVector& Start,
		const FVector& Direction, FVector& OutHit);
}

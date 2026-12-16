// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

/**
 * @file WSFBattleVisualDebugger.h
 * @brief 开发环境中的战场透视层绘制入口。
 */

class AWSFBattlePlayerController;
class FWSFBattleSimulation;
class UCanvas;

/**
 * 只读采样战局，通过画布叠加五个独立调试层。
 * F1 显示碰撞与架阵状态，F2 显示阵型槽位及偏移。
 * F3 区分格心净空和目标可达性，F4 显示弹道、基础射程与当前目标方向的加成。
 * F5 显示合成光照边界与己方夜视范围。
 */
class WSFSANDBOX_API FWSFBattleVisualDebugger
{
public:
	static void DrawActiveLayers(
		UCanvas* Canvas,
		const AWSFBattlePlayerController* BattlePC,
		const FWSFBattleSimulation& Sim,
		float InterpAlpha);
};

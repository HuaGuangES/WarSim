// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Simulation/WSFBattleSimulation.h"

/**
 * @file WSFSandboxNavigation.h
 * @brief F3 以移动体的实际净空区分格心禁行、可站立但无路径、可到达三种情况。
 */
namespace WSFSandboxNavigation
{
	enum class ECellState : uint8
	{
		Blocked,
		Unknown,
		Unreachable,
		Reachable
	};

	/** 通行代价引用战局缓存，每次绘制重新取得。布阵尚未生成流场时只标记确定的禁行格。 */
	inline ECellState Classify(
		const FWSFBattleSimulation& Sim,
		const FWSFMovementBodySpec& Body,
		const FWSFFlowField25D& Flow,
		int32 X,
		int32 Y)
	{
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		if (!Field.IsValidCell(X, Y) || !Sim.GetObstacleField().IsFree(Field, Field.CellToWorldCenter(X, Y), Body))
		{
			return ECellState::Blocked;
		}
		if (Sim.AreFlowFieldsDirty() || !Flow.IsValidForField(Field))
		{
			return ECellState::Unknown;
		}
		return Flow.IsCellReachable(X, Y) ? ECellState::Reachable : ECellState::Unreachable;
	}
}

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"
#include "WSFSpatialTypes.h"

class FWSFBattleSimulation;
class FWSFFlowField25D;
class FWSFObstacleField25D;
class FWSFSquadMarch;
struct FWSFBattleField25D;
struct FWSFMarchMember;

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

	/** 固定行军目标与战斗 F3 共用净空、过期和无路判定。 */
	ECellState Classify(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& Obstacles,
		bool bDirty,
		const FWSFMovementBodySpec& Body,
		const FWSFFlowField25D& Flow,
		int32 X,
		int32 Y);

	/** 战局入口保留原来的调用方式，流场重建前不绘制旧方向。 */
	ECellState Classify(
		const FWSFBattleSimulation& Sim,
		const FWSFMovementBodySpec& Body,
		const FWSFFlowField25D& Flow,
		int32 X,
		int32 Y);

	/**
	 * 同一帧内完成流场选择、移动体查询和格心分类。指令的集结流场与交战通行组有各自的失效条件。
	 * 通行代价与路径只在本次绘制期间有效，严禁将视图保存在调试器中跨帧复用。
	 */
	struct FFlowView
	{
		const FWSFBattleSimulation& Simulation;
		const FWSFSquadMarch* March;
		const FWSFFlowField25D& Flow;
		bool bPending;
		FWSFNavTerrainCostProfile Costs;
		FWSFMovementBodySpec Body;

		FFlowView(const FWSFBattleSimulation& Sim, FWSFSquadId Squad);

		FFlowView(const FFlowView&) = delete;
		FFlowView& operator=(const FFlowView&) = delete;

		ECellState Sample(int32 X, int32 Y) const;

		/** 高亮一条尚在执行的槽位路线，避免在图层上重复绘制整队重合的路径。 */
		const FWSFMarchMember* Representative() const;

		/** 长直线可能经过多个高低起伏。每段至多一格，供两种调试界面逐点投影到实时表面。 */
		void VisitRoute(TFunctionRef<void(FVector2f, FVector2f)> Visit) const;
	};
}

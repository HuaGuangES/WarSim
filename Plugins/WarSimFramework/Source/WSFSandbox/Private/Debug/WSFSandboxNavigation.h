// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFSquadMarch.h"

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

	/** 固定目标的实验关与战斗 F3 共用净空、过期和无路判定。 */
	inline ECellState Classify(
		const FWSFBattleField25D& Field,
		const FWSFObstacleField25D& Obstacles,
		bool bDirty,
		const FWSFMovementBodySpec& Body,
		const FWSFFlowField25D& Flow,
		int32 X,
		int32 Y)
	{
		if (!Field.IsValidCell(X, Y) || !Obstacles.IsFree(Field, Field.CellToWorldCenter(X, Y), Body))
		{
			return ECellState::Blocked;
		}
		if (bDirty || !Flow.IsValidForField(Field))
		{
			return ECellState::Unknown;
		}
		return Flow.IsCellReachable(X, Y) ? ECellState::Reachable : ECellState::Unreachable;
	}

	/** 战局入口保留原来的调用方式，流场重建前不绘制旧方向。 */
	inline ECellState Classify(
		const FWSFBattleSimulation& Sim,
		const FWSFMovementBodySpec& Body,
		const FWSFFlowField25D& Flow,
		int32 X,
		int32 Y)
	{
		return Classify(Sim.GetBattleField(), Sim.GetObstacleField(), Sim.AreFlowFieldsDirty(), Body, Flow, X, Y);
	}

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

		FFlowView(const FWSFBattleSimulation& Sim, FWSFSquadId Squad)
			: Simulation(Sim)
			, March(Sim.GetSquadMarch(Squad))
			, Flow(March ? March->GetFlow() : Sim.GetSquadFlowField(Squad))
			, bPending((March ? Sim.IsSquadMarchDirty(Squad) : Sim.AreFlowFieldsDirty())
				|| !Flow.IsValidForField(Sim.GetBattleField()))
			, Body(Sim.GetSquadMovementBody(Squad, Costs))
		{
		}

		FFlowView(const FFlowView&) = delete;
		FFlowView& operator=(const FFlowView&) = delete;

		ECellState Sample(int32 X, int32 Y) const
		{
			return Classify(Simulation.GetBattleField(), Simulation.GetObstacleField(), bPending, Body, Flow, X, Y);
		}

		/** 高亮一条尚在执行的槽位路线，避免在图层上重复绘制整队重合的路径。 */
		const FWSFMarchMember* Representative() const
		{
			return March && !bPending ? March->GetMembers().FindByPredicate([](const FWSFMarchMember& Member)
			{
				return Member.Route.IsSuccess() && !Member.IsArrived();
			}) : nullptr;
		}

		/** 长直线可能经过多个高低起伏。每段至多一格，供两种调试界面逐点投影到实时表面。 */
		void VisitRoute(TFunctionRef<void(FVector2f, FVector2f)> Visit) const
		{
			const auto* Member = Representative();
			if (!Member)
			{
				return;
			}
			const float Spacing = Simulation.GetBattleField().CellSize;
			FVector2f Previous = Member->Position;
			for (int32 I = Member->Next; I < Member->Route.Waypoints.Num(); ++I)
			{
				const FVector2f Start = Previous;
				const FVector2f End = Member->Route.Waypoints[I];
				const int32 Steps = FMath::Max(1, FMath::CeilToInt(FVector2f::Distance(Start, End) / Spacing));
				for (int32 Step = 1; Step <= Steps; ++Step)
				{
					const auto Next = Step == Steps ? End : FMath::Lerp(Start, End, static_cast<float>(Step) / Steps);
					Visit(Previous, Next);
					Previous = Next;
				}
			}
		}
	};
}

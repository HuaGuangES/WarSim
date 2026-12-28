// Copyright WarSim Team. All Rights Reserved.

#include "Debug/WSFSandboxNavigation.h"

#include "BattleField/WSFBattleField25D.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Navigation/WSFFlowField25D.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Simulation/WSFSquadMarch.h"

/**
 * @file WSFSandboxNavigation.cpp
 * @brief 调试层按当前行军状态选择流场，仅在绘制期间借用仿真持有的数据。
 */
namespace WSFSandboxNavigation
{
	ECellState Classify(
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

	ECellState Classify(
		const FWSFBattleSimulation& Sim,
		const FWSFMovementBodySpec& Body,
		const FWSFFlowField25D& Flow,
		int32 X,
		int32 Y)
	{
		return Classify(Sim.GetBattleField(), Sim.GetObstacleField(), Sim.AreFlowFieldsDirty(), Body, Flow, X, Y);
	}

	FFlowView::FFlowView(const FWSFBattleSimulation& Sim, FWSFSquadId Squad)
		: Simulation(Sim)
		, March(Sim.GetSquadMarch(Squad))
		, Flow(March ? March->GetFlow() : Sim.GetSquadFlowField(Squad))
		, bPending((March ? Sim.IsSquadMarchDirty(Squad) : Sim.AreFlowFieldsDirty())
			|| !Flow.IsValidForField(Sim.GetBattleField()))
		, Body(Sim.GetSquadMovementBody(Squad, Costs))
	{
	}

	ECellState FFlowView::Sample(int32 X, int32 Y) const
	{
		return Classify(Simulation.GetBattleField(), Simulation.GetObstacleField(), bPending, Body, Flow, X, Y);
	}

	const FWSFMarchMember* FFlowView::Representative() const
	{
		if (!March || bPending)
		{
			return nullptr;
		}
		return March->GetMembers().FindByPredicate([](const FWSFMarchMember& Member)
		{
			return Member.Route.IsSuccess() && !Member.IsArrived();
		});
	}

	void FFlowView::VisitRoute(TFunctionRef<void(FVector2f, FVector2f)> Visit) const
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
}

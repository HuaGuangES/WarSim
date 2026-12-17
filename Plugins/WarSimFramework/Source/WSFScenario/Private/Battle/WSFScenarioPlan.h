// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Battle/WSFBattleScenario.h"

/**
 * 只在装配期间保留的有序描述。编辑器预检与运行时都按同一顺序放置障碍、校验阵型和下令。
 * 不缓存上一次运行的槽位、格子视图或障碍句柄。
 */
struct FWSFScenarioPlan
{
	struct FDeployment
	{
		FWSFSquadId Squad;
		EWSFFormationType Formation;
		TOptional<FVector2f> Goal;
	};

	struct FBarrier
	{
		AWSFScenarioBarrier* Source = nullptr;
		TArray<FWSFObstacleShape25D> Shapes;
		TArray<int32> GateIndices;
		TArray<FWSFObstacleId> Handles;
	};

	FWSFBattleInitContext Context;
	TMap<FName, FWSFTroopTableRow> Troops;
	TMap<FName, FWSFHeroTableRow> Heroes;
	TArray<FDeployment> Deployments;
	TArray<FBarrier> Walls;
	TArray<FWSFScenarioGateState> Gates;
	TArray<FWSFObstacleId> GateHandles;

	bool AddBarrier(AWSFScenarioBarrier& Actor, const FWSFBattleField25D& Field, float FirstWidth, FString& Error);
	bool Deploy(FWSFBattleSimulation& Sim, FString& Error);
};

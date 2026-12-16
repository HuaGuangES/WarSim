// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"

/**
 * @file WSFCampaignEconomy.cpp
 * @brief 施工排队、相邻增产与沿己方道路的补给。所有资源按整数结算。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

const FWSFCampaignCity* FWSFCampaignSimulation::FindCity(FWSFSettlementId Id) const
{
	return State.Cities.FindByPredicate([Id](const auto& City) { return City.Id == Id; });
}

bool FWSFCampaignSimulation::CanBuild(FWSFSettlementId Id, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation) const
{
	const auto* City = FindCity(Id);
	return City && !HasEncounter() && City->NextBuildingId < MAX_int32 && !Spec.Type.IsNone()
		&& Spec.Cost >= 0 && Spec.Cost <= City->Materials && Spec.Phases > 0
		&& Spec.Grain >= 0 && Spec.Materials >= 0 && Spec.NeighborBonus >= 0
		&& City->Grid.CanPlaceBuilding(Anchor, Spec.Size, Rotation);
}

int32 FWSFCampaignSimulation::Build(FWSFSettlementId Id, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation)
{
	if (!CanBuild(Id, Spec, Anchor, Rotation))
	{
		return INDEX_NONE;
	}
	auto& City = *State.Cities.FindByPredicate([Id](const auto& Item) { return Item.Id == Id; });
	if (!City.Grid.PlaceBuilding(City.NextBuildingId, Anchor, Spec.Size, Rotation))
	{
		return INDEX_NONE;
	}
	// Spec 可能直接引用已有建筑的模板，扩容前先复制为独立记录。
	FWSFConstruction Project;
	Project.Id = City.NextBuildingId++;
	Project.Spec = Spec;
	Project.Remaining = Spec.Phases;
	City.Materials -= Spec.Cost;
	City.Buildings.Add(Project);
	return Project.Id;
}

bool FWSFCampaignSimulation::Demolish(FWSFSettlementId Id, int32 BuildingId)
{
	auto* City = State.Cities.FindByPredicate([Id](const auto& Item) { return Item.Id == Id; });
	if (!City || HasEncounter() || !City->Grid.RemoveBuilding(BuildingId))
	{
		return false;
	}
	City->Buildings.RemoveAll([BuildingId](const auto& Item) { return Item.Id == BuildingId; });
	return true;
}

void FWSFCampaignSimulation::Produce(FWSFCampaignCity& City)
{
	// 每座城一支施工队，维护原始开工顺序。完工当期计入产出和邻接。
	if (auto* Active = City.Buildings.FindByPredicate([](const auto& Item) { return Item.Remaining > 0; }))
	{
		--Active->Remaining;
	}
	TSet<int32> Finished;
	for (const auto& Building : City.Buildings)
	{
		if (Building.Remaining == 0)
		{
			Finished.Add(Building.Id);
		}
	}
	TArray<int32> Neighbors;
	for (const auto& Building : City.Buildings)
	{
		if (Building.Remaining > 0)
		{
			continue;
		}
		const auto& Spec = Building.Spec;
		int64 Grain = static_cast<int64>(City.Grain) + Spec.Grain;
		if (Spec.NeighborBonus > 0)
		{
			City.Grid.QueryAdjacentBuildings4Way(Building.Id, Neighbors);
			for (const int32 Neighbor : Neighbors)
			{
				if (Finished.Contains(Neighbor))
				{
					Grain += Spec.NeighborBonus;
				}
			}
		}
		City.Grain = static_cast<int32>(FMath::Min<int64>(MAX_int32, Grain));
		City.Materials = static_cast<int32>(FMath::Min<int64>(MAX_int32, static_cast<int64>(City.Materials) + Spec.Materials));
	}
}

void FWSFCampaignSimulation::Supply(FWSFCampaignArmy& Army)
{
	const int32 Group = Army.Faction.Value;
	const FWSFGraphNodeId Goal = Army.Station.ToGraphNodeId();
	if (Army.Grain >= Army.GrainCapacity || State.Graph.FindNode(Goal)->OwnerGroupId != Group)
	{
		return;
	}
	// 粮车从仓库向集团军出发行进。方向不可反转，敌占和中立据点均不能中转补给。
	FWSFGraphPathParams Params;
	Params.MovingGroupId = Group;
	Params.TerrainCostMultipliers = Army.TerrainCosts;
	Params.CustomEdgeCostScaleFn = [this, Group](const FWSFGraphEdge&, FWSFGraphNodeId, FWSFGraphNodeId To)
	{
		return State.Graph.FindNode(To)->OwnerGroupId == Group ? 1.0f : 0.0f;
	};
	TArray<FWSFGraphNodeId> Nodes;
	TArray<int32> Edges;
	FWSFCampaignCity* Source = nullptr;
	float Best = MAX_flt;
	for (auto& City : State.Cities)
	{
		const auto From = City.Id.ToGraphNodeId();
		if (City.Grain == 0 || State.Graph.FindNode(From)->OwnerGroupId != Group)
		{
			continue;
		}
		float Cost = 0;
		if (From != Goal && !State.Graph.FindShortestPathAStar(From, Goal, Params, Nodes, Edges, &Cost))
		{
			continue;
		}
		if (Cost < Best)
		{
			Source = &City;
			Best = Cost;
		}
	}
	if (Source)
	{
		const int32 Transfer = FMath::Min(Army.GrainCapacity - Army.Grain, Source->Grain);
		Source->Grain -= Transfer;
		Army.Grain += Transfer;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

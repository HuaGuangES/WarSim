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
	// 战略视图在未打开城市时传入空句柄，直接返回，避免每帧遍历全图。
	if (!Id.IsValid()) { return nullptr; }
	return State.Cities.FindByPredicate([Id](const auto& City) { return City.Id == Id; });
}

bool FWSFCampaignSimulation::CanBuild(FWSFSettlementId Id, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation) const
{
	return CheckBuild(Id, Spec, Anchor, Rotation) == EWSFBuildCheck::Allowed;
}

EWSFBuildCheck FWSFCampaignSimulation::CheckBuild(FWSFSettlementId Id, const FWSFConstructionSpec& Spec, FIntPoint Anchor, int32 Rotation) const
{
	const auto* City = FindCity(Id);
	if (!City || City->NextBuildingId >= MAX_int32 || Spec.Type.IsNone() || Spec.Cost < 0 || Spec.Phases <= 0
		|| Spec.Grain < 0 || Spec.Materials < 0 || Spec.NeighborBonus < 0 || Spec.Size.X <= 0 || Spec.Size.Y <= 0)
	{
		return EWSFBuildCheck::Invalid;
	}
	if (HasEncounter()) { return EWSFBuildCheck::Encounter; }
	if (Spec.Cost > City->Materials) { return EWSFBuildCheck::Materials; }
	switch (City->Grid.CheckPlacement(Anchor, Spec.Size, Rotation))
	{
	case EWSFGridPlacement::Allowed: return EWSFBuildCheck::Allowed;
	case EWSFGridPlacement::Bounds: return EWSFBuildCheck::Bounds;
	case EWSFGridPlacement::Occupied: return EWSFBuildCheck::Occupied;
	case EWSFGridPlacement::Terrain: return EWSFBuildCheck::Terrain;
	default: return EWSFBuildCheck::Invalid;
	}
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
	if (City.Ground.IsBound())
	{
		// 只遍历已通过网格检查的旋转足迹，按固定行序求均值，避免边界重复取样。
		const FIntPoint Size = City.Grid.FindPlacedBuilding(Project.Id)->GetRotatedSize();
		auto Visit = [&](auto&& Apply)
		{
			for (int32 Y = 0; Y < Size.Y; ++Y)
			{
				for (int32 X = 0; X < Size.X; ++X)
				{
					Apply((Anchor.Y + Y) * City.Grid.GridWidth + Anchor.X + X);
				}
			}
		};
		double Sum = 0;
		Visit([&](int32 I) { Sum += City.Ground.Levels[I]; });
		const float Level = static_cast<float>(Sum / (Size.X * Size.Y));
		Visit([&](int32 I)
		{
			City.Ground.Levels[I] = Level;
			City.Ground.Cleared[I] = 1;
		});
	}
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
	// 只在观察城池复用明细缓冲。金额取库存上限截断后的实际增量。
	const bool bRecord = City.Id == ObservedCity;
	if (bRecord)
	{
		Receipt.Phase = State.Clock.TotalElapsedPhases;
		Receipt.BaseGrain = Receipt.BonusGrain = Receipt.Materials = Receipt.Supplied = 0;
		Receipt.Bonuses.Reset();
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
		if (bRecord)
		{
			Receipt.BaseGrain += FMath::Min(MAX_int32 - City.Grain, Spec.Grain);
			Receipt.Materials += FMath::Min(MAX_int32 - City.Materials, Spec.Materials);
		}
		if (Spec.NeighborBonus > 0)
		{
			City.Grid.QueryAdjacentBuildings4Way(Building.Id, Neighbors);
			for (const int32 Neighbor : Neighbors)
			{
				if (Finished.Contains(Neighbor))
				{
					if (bRecord)
					{
						const int32 Added = static_cast<int32>(FMath::Min<int64>(Spec.NeighborBonus, FMath::Max<int64>(0, MAX_int32 - Grain)));
						Receipt.BonusGrain += Added;
						Receipt.Bonuses.Add(FWSFCityReceipt::FBonus{Building.Id, Neighbor, Added});
					}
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
	// 控制权已过滤，不同势力不会共用同一出发点。同一阶段内库存只减不增，
	// 最近仓未耗尽时仍是最优解，耗尽后立即重新寻源。自定义地形代价不能共用此索引。
	auto TransferFrom = [&](FWSFCampaignCity& Source)
	{
		const int32 Transfer = FMath::Min(Army.GrainCapacity - Army.Grain, Source.Grain);
		Source.Grain -= Transfer;
		if (Source.Id == ObservedCity) { Receipt.Supplied += Transfer; }
		Army.Grain += Transfer;
		Supplies.Add(Army.Id, FWSFSupplyReceipt{Source.Id, Transfer});
	};
	const bool bShared = Army.TerrainCosts.IsEmpty();
	if (bShared)
	{
		if (const int32* Index = SupplySources.Find(Army.Station))
		{
			if (*Index == INDEX_NONE) { return; }
			auto& Source = State.Cities[*Index];
			if (Source.Grain > 0) { TransferFrom(Source); return; }
		}
	}
	// 本地仓库的运输代价为零，优先直取。其余粮车从仓库向军团出发地行进。
	FWSFGraphPathParams Params;
	Params.MovingGroupId = Group;
	Params.TerrainCostMultipliers = Army.TerrainCosts;
	// 自定义过滤只返回 0 或 1，可通行路径的倍率下界为 1，保留 A* 启发式。
	Params.MinPossibleCustomCostScale = 1.f;
	Params.CustomEdgeCostScaleFn = [this, Group](const FWSFGraphEdge&, FWSFGraphNodeId, FWSFGraphNodeId To)
	{
		return State.Graph.FindNode(To)->OwnerGroupId == Group ? 1.0f : 0.0f;
	};
	TArray<FWSFGraphNodeId> Nodes;
	TArray<int32> Edges;
	int32 Source = State.Cities.IndexOfByPredicate([&](const auto& City)
	{
		return City.Id == Army.Station && City.Grain > 0;
	});
	float Best = MAX_flt;
	if (Source != INDEX_NONE) { Best = 0; }
	for (int32 I = 0; Best > 0 && I < State.Cities.Num(); ++I)
	{
		const auto& City = State.Cities[I];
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
			Source = I;
			Best = Cost;
		}
	}
	if (bShared) { SupplySources.Add(Army.Station, Source); }
	if (Source != INDEX_NONE) { TransferFrom(State.Cities[Source]); }
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

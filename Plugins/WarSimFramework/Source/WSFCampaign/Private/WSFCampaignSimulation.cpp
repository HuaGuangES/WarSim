// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"

/**
 * @file WSFCampaignSimulation.cpp
 * @brief 按时段更新内政与军令，在时段内按到达和同边相遇事件分段推进，不能穿过对向部队。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaign
{
	static FWSFGraphPathParams PathParams(const FWSFCampaignArmy& Army)
	{
		FWSFGraphPathParams Params;
		Params.MovingGroupId = Army.Faction.Value;
		Params.TerrainCostMultipliers = Army.TerrainCosts;
		return Params;
	}

	/** 统一换算到从道路 A 端起算的进度，正反向及追越使用同一相交方程。 */
	static float AlongEdge(const FWSFCampaignArmy& Army, const FWSFGraphEdge& Edge)
	{
		return Army.Station.ToGraphNodeId() == Edge.NodeA ? Army.Progress : 1.0f - Army.Progress;
	}
}

const FWSFCampaignArmy* FWSFCampaignSimulation::FindArmy(FWSFArmyId Id) const
{
	return State.Armies.FindByPredicate([Id](const auto& Army) { return Army.Id == Id; });
}

FVector2f FWSFCampaignSimulation::GetMapPosition(const FWSFCampaignArmy& Army) const
{
	const auto* From = State.Graph.FindNode(Army.Station.ToGraphNodeId());
	const auto* To = State.Graph.FindNode(Army.Next.ToGraphNodeId());
	if (!From)
	{
		return FVector2f::ZeroVector;
	}
	return To ? FMath::Lerp(From->MapPos2D, To->MapPos2D, Army.Progress) : From->MapPos2D;
}

void FWSFCampaignSimulation::SetTimeScale(float Scale)
{
	if (FMath::IsFinite(Scale) && Scale >= 0.0f)
	{
		State.Clock.SetTimeScale(Scale);
	}
}

bool FWSFCampaignSimulation::StepPhase()
{
	auto& Clock = State.Clock;
	if (!bInitialized || HasEncounter() || !Clock.IsPaused() ||
		Clock.TotalElapsedPhases > MAX_int64 - Clock.MaxPhasesPerAdvance || Clock.Year > MAX_int32 - Clock.MaxPhasesPerAdvance)
	{
		return false;
	}
	// 手动推进到下一边界，丢弃当前时段已显示的零头。沿用实时路径的生产、补给与事件顺序。
	const float Scale = Clock.TimeScale;
	Clock.SetPaused(false);
	Clock.TimeScale = 1;
	Clock.PhaseProgressSeconds = 0;
	const int32 Count = Advance(Clock.SecondsPerPhase);
	Clock.TimeScale = Scale;
	Clock.SetPaused(true);
	return Count == 1;
}

bool FWSFCampaignSimulation::SetRoadCost(int32 EdgeId, float Cost)
{
	const auto* Road = State.Graph.FindEdge(EdgeId);
	if (!bInitialized || HasEncounter() || !Road || !FMath::IsFinite(Cost) || (Cost != 0 && Cost <= KINDA_SMALL_NUMBER) ||
		!FMath::IsFinite(State.Graph.GetEffectiveEdgeLength(*Road) * Cost) ||
		State.Armies.ContainsByPredicate([EdgeId](const auto& A) { return A.EdgeId == EdgeId; }))
	{
		return false;
	}
	auto Changed = *Road;
	Changed.BaseCostMultiplier = Cost;
	State.Graph.AddOrUpdateEdge(Changed);
	return true;
}

bool FWSFCampaignSimulation::SetControl(FWSFSettlementId Site, int32 Group)
{
	if (!bInitialized || HasEncounter() || Group < INDEX_NONE || !Site.IsValid() ||
		State.Armies.ContainsByPredicate([Site](const auto& A)
		{
			return A.Soldiers > 0 && A.EdgeId == INDEX_NONE && A.Station == Site;
		}))
	{
		return false;
	}
	return State.Graph.SetNodeOwner(Site.ToGraphNodeId(), Group);
}

bool FWSFCampaignSimulation::PreviewRoute(FWSFArmyId Id, TArray<FWSFGraphNodeId>& Nodes) const
{
	Nodes.Reset();
	const auto* Army = FindArmy(Id);
	if (!Army || !Army->Destination.IsValid()) { return false; }
	const auto From = Army->Next.IsValid() ? Army->Next : Army->Station;
	if (From == Army->Destination)
	{
		Nodes.Add(From.ToGraphNodeId());
		return true;
	}
	TArray<int32> Edges;
	return State.Graph.FindShortestPathAStar(From.ToGraphNodeId(), Army->Destination.ToGraphNodeId(),
		WSFCampaign::PathParams(*Army), Nodes, Edges);
}

bool FWSFCampaignSimulation::March(FWSFArmyId Id, FWSFSettlementId Destination)
{
	auto* Army = State.Armies.FindByPredicate([Id](const auto& Item) { return Item.Id == Id; });
	if (HasEncounter() || !Army || Army->Soldiers <= 0 || Army->EdgeId != INDEX_NONE || !Destination.IsValid())
	{
		return false;
	}
	if (Destination == Army->Station)
	{
		Army->Destination.Invalidate();
		return true;
	}
	TArray<FWSFGraphNodeId> Nodes;
	TArray<int32> Edges;
	if (!State.Graph.FindShortestPathAStar(Army->Station.ToGraphNodeId(), Destination.ToGraphNodeId(),
		WSFCampaign::PathParams(*Army), Nodes, Edges))
	{
		return false;
	}
	Army->Destination = Destination;
	return true;
}

void FWSFCampaignSimulation::ChooseDestination(FWSFCampaignArmy& Army)
{
	const auto Params = WSFCampaign::PathParams(Army);
	TArray<FWSFGraphNodeId> Nodes;
	TArray<int32> Edges;
	float Best = MAX_flt;
	for (const auto& City : State.Cities)
	{
		const auto* Node = State.Graph.FindNode(City.Id.ToGraphNodeId());
		if (Node->OwnerGroupId == Army.Faction.Value || Node->OwnerGroupId == INDEX_NONE || Army.Station == City.Id)
		{
			continue;
		}
		float Cost = 0;
		if (State.Graph.FindShortestPathAStar(Army.Station.ToGraphNodeId(), Node->NodeId, Params, Nodes, Edges, &Cost)
			&& Cost < Best)
		{
			Best = Cost;
			Army.Destination = City.Id;
		}
	}
}

bool FWSFCampaignSimulation::EnterRoad(FWSFCampaignArmy& Army)
{
	if (Army.Soldiers <= 0 || !Army.Destination.IsValid() || Army.EdgeId != INDEX_NONE)
	{
		return false;
	}
	// 每次到达节点再规划，确保中途归属变更能够关闭原来的通路。
	TArray<FWSFGraphNodeId> Nodes;
	TArray<int32> Edges;
	if (!State.Graph.FindShortestPathAStar(Army.Station.ToGraphNodeId(), Army.Destination.ToGraphNodeId(),
		WSFCampaign::PathParams(Army), Nodes, Edges) || Nodes.Num() < 2 || Edges.IsEmpty())
	{
		Army.Destination.Invalidate();
		return false;
	}
	Army.Next = FWSFSettlementId::FromGraphNodeId(Nodes[1]);
	Army.ArrivalFrom.Invalidate();
	Army.EdgeId = Edges[0];
	Army.Progress = 0;
	return true;
}

void FWSFCampaignSimulation::BeginPhase()
{
	Supplies.Reset();
	SupplySources.Reset();
	for (auto& City : State.Cities)
	{
		Produce(City);
	}
	for (auto& Army : State.Armies)
	{
		Army.ArrivalFrom.Invalidate();
		if (Army.Soldiers <= 0)
		{
			continue;
		}
		if (Army.bAutoMarch && !Army.Destination.IsValid())
		{
			ChooseDestination(Army);
		}
		if (Army.Destination.IsValid())
		{
			Supply(Army);
			Army.bSupplied = Army.Grain >= Army.Rations;
			Army.Grain = FMath::Max(0, Army.Grain - Army.Rations);
		}
	}
	State.RemainingPhase = 1.0f;
	ContinuePhase();
}

bool FWSFCampaignSimulation::CheckEncounter()
{
	// 每个位置只需保留先到的同阵营代表。集团军按句柄排序，多个同刻遭遇的顺序固定。
	TMap<FWSFSettlementId, const FWSFCampaignArmy*> Stations;
	TMultiMap<int32, const FWSFCampaignArmy*> Roads;
	for (const auto& Army : State.Armies)
	{
		if (Army.Soldiers <= 0)
		{
			continue;
		}
		const FWSFCampaignArmy* Opponent = nullptr;
		if (Army.EdgeId == INDEX_NONE)
		{
			auto& First = Stations.FindOrAdd(Army.Station);
			if (!First)
			{
				First = &Army;
			}
			else if (First->Faction != Army.Faction)
			{
				Opponent = First;
			}
		}
		else
		{
			const auto& Edge = *State.Graph.FindEdge(Army.EdgeId);
			for (auto It = Roads.CreateConstKeyIterator(Army.EdgeId); It; ++It)
			{
				const auto* Other = It.Value();
				if (Other->Faction != Army.Faction && FMath::Abs(WSFCampaign::AlongEdge(Army, Edge)
					- WSFCampaign::AlongEdge(*Other, Edge)) <= KINDA_SMALL_NUMBER
					&& (!Opponent || Other->Id < Opponent->Id))
				{
					Opponent = Other;
				}
			}
			Roads.Add(Army.EdgeId, &Army);
		}
		if (Opponent)
		{
			++State.Encounter.Serial;
			State.Encounter.Left = Opponent->Id;
			State.Encounter.Right = Army.Id;
			return true;
		}
	}
	return false;
}

void FWSFCampaignSimulation::CaptureUndefended()
{
	for (const auto& Army : State.Armies)
	{
		if (Army.Soldiers > 0 && Army.EdgeId == INDEX_NONE && FindCity(Army.Station))
		{
			State.Graph.SetNodeOwner(Army.Station.ToGraphNodeId(), Army.Faction.Value);
		}
	}
}

void FWSFCampaignSimulation::ContinuePhase()
{
	RecentLegs.Reset();
	const float Start = State.RemainingPhase;
	TArray<double> Rates;
	TMultiMap<int32, int32> Roads;
	for (;;)
	{
		if (CheckEncounter())
		{
			return;
		}
		CaptureUndefended();
		if (State.RemainingPhase <= 0.0f)
		{
			return;
		}

		Rates.Reset();
		Roads.Reset();
		double Step = State.RemainingPhase;
		for (int32 Index = 0; Index < State.Armies.Num(); ++Index)
		{
			auto& Army = State.Armies[Index];
			EnterRoad(Army);
			if (Army.EdgeId == INDEX_NONE)
			{
				Rates.Add(0.0f);
				continue;
			}
			const auto& Edge = *State.Graph.FindEdge(Army.EdgeId);
			const float Cost = State.Graph.EvaluateDirectedEdgeTraversalCost(Edge, Army.Station.ToGraphNodeId(),
				Army.Next.ToGraphNodeId(), WSFCampaign::PathParams(Army));
			// 断粮改为降速觅食，不能让无补给的集团军永久困在路中。
			const double Rate = static_cast<double>(Army.Speed) * (Army.bSupplied ? 1.0 : State.ForageSpeedScale) / Cost;
			Rates.Add(Rate);
			Step = FMath::Min(Step, (1.0f - Army.Progress) / Rate);
			for (auto It = Roads.CreateConstKeyIterator(Army.EdgeId); It; ++It)
			{
				const auto& Other = State.Armies[It.Value()];
				if (Other.Faction == Army.Faction)
				{
					continue;
				}
				const double Relative = (Army.Station.ToGraphNodeId() == Edge.NodeA ? Rate : -Rate)
					- (Other.Station.ToGraphNodeId() == Edge.NodeA ? Rates[It.Value()] : -Rates[It.Value()]);
				if (Relative != 0.0f)
				{
					const double Contact = (WSFCampaign::AlongEdge(Other, Edge) - WSFCampaign::AlongEdge(Army, Edge)) / Relative;
					if (Contact > 0.0f)
					{
						Step = FMath::Min(Step, Contact);
					}
				}
			}
			Roads.Add(Army.EdgeId, Index);
		}
		const float Begin = Start - State.RemainingPhase;
		State.RemainingPhase = static_cast<float>(State.RemainingPhase - Step);
		for (int32 Index = 0; Index < State.Armies.Num(); ++Index)
		{
			auto& Army = State.Armies[Index];
			if (Army.EdgeId == INDEX_NONE)
			{
				continue;
			}
			const auto& Edge = *State.Graph.FindEdge(Army.EdgeId);
			const float From = WSFCampaign::AlongEdge(Army, Edge);
			Army.Progress = FMath::Min(1.0f, static_cast<float>(Army.Progress + Step * Rates[Index]));
			RecentLegs.Add({ Army.Id, Army.EdgeId, Begin, Start - State.RemainingPhase, From, WSFCampaign::AlongEdge(Army, Edge) });
			if (Army.Progress >= 1.0f - SMALL_NUMBER)
			{
				const auto* Site = FindCity(Army.Next);
				Army.ArrivalFrom = Site && Site->Ground.IsBound() ? Army.Station : FWSFSettlementId();
				Army.Station = Army.Next;
				Army.Next.Invalidate();
				Army.Progress = 0;
				Army.EdgeId = INDEX_NONE;
				if (Army.Station == Army.Destination)
				{
					Army.Destination.Invalidate();
				}
			}
		}
	}
}

int32 FWSFCampaignSimulation::Advance(float DeltaSeconds)
{
	if (!bInitialized || HasEncounter() || State.Clock.IsPaused() || !FMath::IsFinite(DeltaSeconds) || DeltaSeconds <= 0)
	{
		return 0;
	}
	auto& Clock = State.Clock;
	// 先在副本上按 Core 规则计算本帧应进入的时段。逐段提交，遭遇发生后不透支未来日历。
	if (Clock.TotalElapsedPhases > MAX_int64 - Clock.MaxPhasesPerAdvance || Clock.Year > MAX_int32 - Clock.MaxPhasesPerAdvance)
	{
		return 0;
	}
	FWSFCampaignClock End = Clock;
	bool Phase = false;
	bool Day = false;
	bool Month = false;
	bool Year = false;
	const int32 Count = End.Advance(DeltaSeconds, Phase, Day, Month, Year);
	for (int32 Index = 0; Index < Count; ++Index)
	{
		// 先统一结算刚走完的天气区间，再推进日历、生产和行军。战后只会续行，不会再入此处。
		if (!AdvanceCityWater()) { return Index; }
		const float Scale = Clock.TimeScale;
		Clock.TimeScale = 1.0f;
		Clock.PhaseProgressSeconds = 0.0f;
		Clock.Advance(Clock.SecondsPerPhase, Phase, Day, Month, Year);
		Clock.TimeScale = Scale;
		BeginPhase();
		if (HasEncounter())
		{
			return Index + 1;
		}
	}
	Clock = End;
	return Count;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/Crc.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"
#include "Serialization/NameAsStringProxyArchive.h"

/**
 * @file WSFCampaignSave.cpp
 * @brief 存档先验证版本、长度和校验值，再在临时快照中复建索引并检查跨表引用。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFCampaignSave
{
	static constexpr uint32 Magic = 0x57434631;
	// 使用定序属性流，不逐格重复写入字段名。结构布局或字段顺序变化必须升级版本。
	static constexpr uint32 Legacy = 2;
	static constexpr uint32 GroundVersion = 3;
	static constexpr uint32 WaterVersion = 4;
	static constexpr uint32 RiverVersion = 5;

	struct FSnapshotArchive final : FNameAsStringProxyArchive
	{
		explicit FSnapshotArchive(FArchive& Inner, uint32 Format)
			: FNameAsStringProxyArchive(Inner), Version(Format)
		{
			SetWantBinaryPropertySerialization(true);
		}

		// 旧档是定序属性流。只按所属结构和字段名跳过确切的新增成员，不能依赖编辑器元数据。
		virtual bool ShouldSkipProperty(const FProperty* Property) const override
		{
			if (Version < RiverVersion && Property)
			{
				const auto* Owner = Property->GetOwnerStruct();
				const FName Name = Property->GetFName();
				if (Owner == FWSFCampaignState::StaticStruct() && Name == GET_MEMBER_NAME_CHECKED(FWSFCampaignState, WaterRoutes))
				{
					return true;
				}
				if (Owner == FWSFWaterWeather::StaticStruct() && (Name == GET_MEMBER_NAME_CHECKED(FWSFWaterWeather, SnowMmPerHour)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterWeather, TemperatureC))) { return true; }
				if (Owner == FWSFWaterCycleConfig::StaticStruct() && (Name == GET_MEMBER_NAME_CHECKED(FWSFWaterCycleConfig, Supply)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterCycleConfig, Works)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterCycleConfig, Season))) { return true; }
				if (Owner == FWSFWaterState::StaticStruct() && (Name == GET_MEMBER_NAME_CHECKED(FWSFWaterState, Supply)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterState, Season))) { return true; }
				if (Owner == FWSFWaterBudget::StaticStruct() && (Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, SnowfallM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, SnowM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, SnowmeltM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, GroundwaterM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, RechargeM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, SpringM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, IrrigationM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, TranspirationM3)
					|| Name == GET_MEMBER_NAME_CHECKED(FWSFWaterBudget, ConsumptionM3))) { return true; }
			}
			return (Version < WaterVersion && Property && Property->GetOwnerStruct() == FWSFCityGround::StaticStruct()
					&& Property->GetFName() == GET_MEMBER_NAME_CHECKED(FWSFCityGround, Water))
				|| (Version == Legacy && Property &&
				((Property->GetOwnerStruct() == FWSFCampaignCity::StaticStruct()
					&& Property->GetFName() == GET_MEMBER_NAME_CHECKED(FWSFCampaignCity, Ground))
				|| (Property->GetOwnerStruct() == FWSFCampaignArmy::StaticStruct()
					&& Property->GetFName() == GET_MEMBER_NAME_CHECKED(FWSFCampaignArmy, ArrivalFrom))))
				|| FNameAsStringProxyArchive::ShouldSkipProperty(Property);
		}

		uint32 Version;
	};

	static constexpr int32 HeaderSize = 4 * sizeof(uint32);

	static bool ValidCity(const FWSFCampaignCity& City)
	{
		if (!City.Grid.IsValidGrid() || City.Materials < 0 || City.Grain < 0 || City.NextBuildingId < 1
			|| City.Grid.PlacedBuildings.Num() != City.Buildings.Num())
		{
			return false;
		}
		// 由足迹重放占地，检测同格重叠、越界和孤立单元。只修改临时网格。
		const auto& Ground = City.Ground;
		const int32 Count = Ground.IsBound() ? City.Grid.Cells.Num() : 0;
		if (Ground.Levels.Num() != Count || Ground.Cleared.Num() != Count
			|| (!Ground.IsBound() && !Ground.Removed.IsEmpty())) { return false; }
		for (int32 I = 1; I < Ground.Removed.Num(); ++I)
		{
			if (Ground.Removed[I - 1] >= Ground.Removed[I]) { return false; }
		}
		for (int32 I = 0; I < Count; ++I)
		{
			if (!FMath::IsFinite(Ground.Levels[I]) || Ground.Cleared[I] > 1) { return false; }
			const auto* Placement = City.Grid.FindPlacedBuilding(City.Grid.Cells[I].BuildingInstanceId);
			if (Placement && (!Ground.Cleared[I] || !City.Grid.IsValidCell(Placement->AnchorCell)
				|| Ground.Levels[I] != Ground.Levels[Placement->AnchorCell.Y * City.Grid.GridWidth + Placement->AnchorCell.X]))
			{
				return false;
			}
		}
		FWSFCityGrid2D Grid;
		Grid.Initialize(City.Grid.GridWidth, City.Grid.GridHeight);
		for (int32 Index = 0; Index < Grid.Cells.Num(); ++Index)
		{
			Grid.Cells[Index].TerrainMask = City.Grid.Cells[Index].TerrainMask;
		}
		int32 Previous = 0;
		for (const auto& Building : City.Buildings)
		{
			const auto& Spec = Building.Spec;
			const auto* Placement = City.Grid.FindPlacedBuilding(Building.Id);
			if (Building.Id <= Previous || Building.Id >= City.NextBuildingId || !Placement
				|| Spec.Type.IsNone() || Spec.Cost < 0 || Spec.Phases <= 0 || Spec.Grain < 0 || Spec.Materials < 0
				|| Spec.NeighborBonus < 0 || Building.Remaining < 0 || Building.Remaining > Spec.Phases
				|| Placement->RotationQuarterTurns > 3 || Spec.Size != Placement->BaseSize
				|| !Grid.PlaceBuilding(Building.Id, Placement->AnchorCell, Spec.Size, Placement->RotationQuarterTurns))
			{
				return false;
			}
			Previous = Building.Id;
		}
		for (int32 Index = 0; Index < Grid.Cells.Num(); ++Index)
		{
			if (Grid.Cells[Index].BuildingInstanceId != City.Grid.Cells[Index].BuildingInstanceId)
			{
				return false;
			}
		}
		return true;
	}

	static bool ValidClock(const FWSFCampaignClock& Clock)
	{
		return Clock.Year > 0 && Clock.Year < MAX_int32 && Clock.Month > 0 && Clock.Month <= Clock.MonthsPerYear
			&& Clock.MonthsPerYear < MAX_int32 && Clock.Day > 0 && Clock.Day <= Clock.DaysPerMonth
			&& Clock.DaysPerMonth < MAX_int32 && Clock.PhaseOfDay >= 0 && Clock.PhaseOfDay < Clock.PhasesPerDay
			&& Clock.PhasesPerDay < MAX_int32 && Clock.TotalElapsedPhases >= 0 && Clock.TotalElapsedPhases < MAX_int64
			&& FMath::IsFinite(Clock.SecondsPerPhase) && Clock.SecondsPerPhase >= 0.1f
			&& FMath::IsFinite(Clock.PhaseProgressSeconds) && Clock.PhaseProgressSeconds >= 0
			&& Clock.PhaseProgressSeconds < Clock.SecondsPerPhase && Clock.MaxPhasesPerAdvance > 0
			&& FMath::IsFinite(Clock.TimeScale) && Clock.TimeScale >= 0 && Clock.TimeScale <= Clock.MaxAllowedTimeScale
			&& FMath::IsFinite(Clock.MaxAllowedTimeScale);
	}
}

bool FWSFCampaignSimulation::Initialize(FWSFCampaignState Initial)
{
	auto& Graph = Initial.Graph;
	if (!WSFCampaignSave::ValidClock(Initial.Clock) || Graph.GetNodes().IsEmpty()
		|| Initial.BattleExperience < 0 || Initial.ExperiencePerLevel < 0
		|| !FMath::IsFinite(Initial.ForageSpeedScale) || Initial.ForageSpeedScale <= 0 || Initial.ForageSpeedScale > 1
		|| !FMath::IsFinite(Initial.RemainingPhase) || Initial.RemainingPhase < 0 || Initial.RemainingPhase > 1)
	{
		return false;
	}
	Graph.RebuildAdjacency();
	for (const auto& Node : Graph.GetNodes())
	{
		if (!Node.NodeId.IsValid() || Node.MapPos2D.ContainsNaN() || Graph.FindNode(Node.NodeId) != &Node)
		{
			return false;
		}
	}
	for (const auto& Edge : Graph.GetEdges())
	{
		if (Edge.EdgeId < 0 || Graph.FindEdge(Edge.EdgeId) != &Edge || Edge.NodeA == Edge.NodeB
			|| !Graph.FindNode(Edge.NodeA) || !Graph.FindNode(Edge.NodeB) || !FMath::IsFinite(Edge.BaseCostMultiplier)
			|| !FMath::IsFinite(Edge.Length) || !FMath::IsFinite(Graph.GetEffectiveEdgeLength(Edge))
			|| Graph.GetEffectiveEdgeLength(Edge) <= 0.0f)
		{
			return false;
		}
	}

	Initial.Cities.Sort([](const auto& A, const auto& B) { return A.Id < B.Id; });
	FWSFSettlementId Previous;
	for (const auto& City : Initial.Cities)
	{
		if (Previous == City.Id || !Graph.FindNode(City.Id.ToGraphNodeId()) || !WSFCampaignSave::ValidCity(City)
			|| (City.Ground.Water.IsEnabled() && !City.Ground.IsBound())
			|| !City.Ground.Water.IsValid(City.Grid, Initial.Clock.TotalElapsedPhases))
		{
			return false;
		}
		Previous = City.Id;
	}
	if (!ValidateWaterRoutes(Initial)) { return false; }
	Initial.Armies.Sort([](const auto& A, const auto& B) { return A.Id < B.Id; });
	FWSFArmyId Last;
	TMap<int32, int32> Generations;
	TSet<FWSFHeroId> Heroes;
	for (const auto& Army : Initial.Armies)
	{
		if (!Army.Id.IsValid() || Last == Army.Id || !Army.Faction.IsValid() || Army.Soldiers < 0 || Army.TroopRow.IsNone()
			|| Army.Grain < 0 || Army.GrainCapacity < Army.Grain || Army.Rations < 0 || !FMath::IsFinite(Army.Speed)
			|| Army.Speed <= 0 || !Graph.FindNode(Army.Station.ToGraphNodeId())
			|| (Army.Destination.IsValid() && !Graph.FindNode(Army.Destination.ToGraphNodeId()))
			|| !FMath::IsFinite(Army.Progress) || Army.Progress < 0 || Army.Progress >= 1)
		{
			return false;
		}
		Last = Army.Id;
		if (Army.ArrivalFrom.IsValid() && (Army.EdgeId != INDEX_NONE || Army.Station == Army.ArrivalFrom
			|| !Graph.FindNode(Army.ArrivalFrom.ToGraphNodeId())
			|| !Initial.Cities.ContainsByPredicate([&](const auto& City) { return City.Id == Army.Station && City.Ground.IsBound(); })
			|| !Graph.GetEdges().ContainsByPredicate([&](const auto& Edge)
			{
				const auto A = Army.ArrivalFrom.ToGraphNodeId(), B = Army.Station.ToGraphNodeId();
				return (Edge.NodeA == A && Edge.NodeB == B) || (Edge.bBidirectional && Edge.NodeA == B && Edge.NodeB == A);
			})))
		{
			return false;
		}
		// 空间图归属分组只存槽位，同一剧本禁止两代阵营共享同一分组。
		if (Generations.FindOrAdd(Army.Faction.Value, Army.Faction.Generation) != Army.Faction.Generation)
		{
			return false;
		}
		for (const auto& Hero : Army.Heroes)
		{
			if (!Hero.HeroId.IsValid() || Hero.FactionId != Army.Faction || Heroes.Contains(Hero.HeroId)
				|| Hero.HeroRowName.IsNone() || Hero.Level <= 0 || Hero.Experience < 0 || !FMath::IsFinite(Hero.CurrentStamina))
			{
				return false;
			}
			Heroes.Add(Hero.HeroId);
		}
		for (const auto& Entry : Army.TerrainCosts)
		{
			if (!FMath::IsFinite(Entry.CostMultiplier))
			{
				return false;
			}
		}
		if (Army.EdgeId != INDEX_NONE)
		{
			const auto* Road = Graph.FindEdge(Army.EdgeId);
			if (!Road || !Army.Next.IsValid() || !Army.Destination.IsValid() || Army.Soldiers == 0)
			{
				return false;
			}
			FWSFGraphPathParams Params;
			Params.TerrainCostMultipliers = Army.TerrainCosts;
			const float Cost = Graph.EvaluateDirectedEdgeTraversalCost(*Road, Army.Station.ToGraphNodeId(), Army.Next.ToGraphNodeId(), Params);
			if (!FMath::IsFinite(Cost) || Cost <= 0)
			{
				return false;
			}
		}
		else if (Army.Next.IsValid() || Army.Progress != 0.0f)
		{
			return false;
		}
	}

	const auto& Encounter = Initial.Encounter;
	if (Encounter.Serial < 0 || Encounter.Serial >= MAX_int64 || Encounter.Left.IsValid() != Encounter.Right.IsValid()
		|| (!Encounter.Left.IsValid() && Initial.RemainingPhase > 0))
	{
		return false;
	}
	// 在候选战局重新检测实际相遇，防止存档把不相邻的两个集团军强行配对。
	FWSFCampaignSimulation Candidate;
	Candidate.State = MoveTemp(Initial);
	const auto Saved = Candidate.State.Encounter;
	if (Candidate.CheckEncounter())
	{
		if (Saved.Left.IsValid())
		{
			if (Saved.Serial == 0 || Saved.Left != Candidate.State.Encounter.Left || Saved.Right != Candidate.State.Encounter.Right)
			{
				return false;
			}
			Candidate.State.Encounter = Saved;
		}
	}
	else if (Saved.Left.IsValid())
	{
		return false;
	}
	State = MoveTemp(Candidate.State);
	RecentLegs.Reset();
	WaterReceipts.Reset();
	RiverReceipts.Reset();
	Supplies.Reset();
	ObserveCity({});
	SupplySources.Reset();
	bInitialized = true;
	return true;
}

bool FWSFCampaignSimulation::Save(TArray<uint8>& Bytes) const
{
	if (!bInitialized)
	{
		return false;
	}
	TArray<uint8> Output;
	FMemoryWriter Writer(Output, true);
	Output.AddZeroed(WSFCampaignSave::HeaderSize);
	Writer.Seek(WSFCampaignSave::HeaderSize);
	uint32 Version = State.WaterRoutes.IsEmpty() ? WSFCampaignSave::Legacy : WSFCampaignSave::RiverVersion;
	for (const auto& City : State.Cities)
	{
		if (Version == WSFCampaignSave::RiverVersion) { break; }
		if (City.Ground.Water.IsEnabled())
		{
			Version = City.Ground.Water.State.HasExtendedState() ? WSFCampaignSave::RiverVersion : WSFCampaignSave::WaterVersion;
		}
		else if (City.Ground.IsBound() && Version == WSFCampaignSave::Legacy) { Version = WSFCampaignSave::GroundVersion; }
	}
	WSFCampaignSave::FSnapshotArchive Archive(Writer, Version);
	// 保存完整配置，包含 Core 时钟的每时段秒数和 Spatial 的通行倍率。快照中没有对象指针。
	FWSFCampaignState::StaticStruct()->SerializeItem(Archive, const_cast<FWSFCampaignState*>(&State), nullptr);
	if (Archive.IsError())
	{
		return false;
	}
	uint32 Magic = WSFCampaignSave::Magic;
	uint32 Length = Output.Num() - WSFCampaignSave::HeaderSize;
	uint32 Checksum = FCrc::MemCrc32(Output.GetData() + WSFCampaignSave::HeaderSize, Length);
	Writer.Seek(0);
	Writer << Magic << Version << Length << Checksum;
	Bytes = MoveTemp(Output);
	return true;
}

bool FWSFCampaignSimulation::Load(TConstArrayView<uint8> Bytes)
{
	if (Bytes.Num() < WSFCampaignSave::HeaderSize)
	{
		return false;
	}
	FMemoryReaderView Reader(FMemoryView(Bytes.GetData(), Bytes.Num()), true);
	uint32 Magic, Version, Length, Checksum;
	Reader << Magic << Version << Length << Checksum;
	if (Magic != WSFCampaignSave::Magic || Version < WSFCampaignSave::Legacy || Version > WSFCampaignSave::RiverVersion
		|| Length != static_cast<uint32>(Bytes.Num() - WSFCampaignSave::HeaderSize)
		|| Checksum != FCrc::MemCrc32(Bytes.GetData() + WSFCampaignSave::HeaderSize, Length))
	{
		return false;
	}
	WSFCampaignSave::FSnapshotArchive Archive(Reader, Version);
	FWSFCampaignState Candidate;
	FWSFCampaignState::StaticStruct()->SerializeItem(Archive, &Candidate, nullptr);
	return !Archive.IsError() && Reader.AtEnd() && Initialize(MoveTemp(Candidate));
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

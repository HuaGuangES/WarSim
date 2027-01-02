// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCityBattle.h"
#include "Battle/WSFScenarioPlan.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFHeroDeployment.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFSurfaceBlend.h"
#include "WSFEnvironmentSimulator.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFEncounterDeployment
{
	/** 整次试排共用一份抓地力，并按移动类型各建一张代价表。混合配方较多时尤其要避免逐武将复制整表。 */
	struct FEntryTerrain
	{
		const FWSFBattleField25D& Field;
		const FWSFBattleInitContext& Context;
		TArray<float> Climb;
		TMap<FGameplayTag, TArray<float>> TraversalByType;

		FEntryTerrain(const FWSFBattleField25D& InField, const FWSFBattleInitContext& InContext)
			: Field(InField), Context(InContext)
		{
			Climb.Reserve(Field.SurfaceTableSize(Context.TerrainPalette.Num()));
			for (const UWSFTerrainProfile* Profile : Context.TerrainPalette)
			{
				Climb.Add(Profile ? FMath::Max(0.f, Profile->MaxClimbScale) : 1.f);
			}
			TArray<float> Unused;
			WSFSurfaceBlend::ExtendNavigation(Field, Unused, Climb);
		}

		TConstArrayView<float> GetTraversal(FGameplayTag MovementType)
		{
			if (const auto* Costs = TraversalByType.Find(MovementType)) { return *Costs; }
			auto& Costs = TraversalByType.Add(MovementType);
			Costs.Reserve(Field.SurfaceTableSize(Context.TerrainPalette.Num()));
			for (const UWSFTerrainProfile* Profile : Context.TerrainPalette)
			{
				Costs.Add(Profile ? Profile->GetTraversalCostForMoveType(MovementType) : 1.f);
			}
			TArray<float> Unused;
			WSFSurfaceBlend::ExtendNavigation(Field, Costs, Unused);
			// 完成后不再改写这张表。视图引用数组独立的数据缓冲，不保留可能随映射扩容迁移的容器地址。
			return Costs;
		}
	};

	/** 在正式战局创建前用同一批树干、建筑和兵种参数试排。只在选择来路时保留临时障碍场。 */
	struct FEntryProbe
	{
		/** 候选阵心或单个武将的世界位置。士兵槽位始终相对阵心，保持和正式部署相同的加法顺序。 */
		FVector2f Anchor = FVector2f::ZeroVector;
		TArray<FVector2f> Slots;
		TConstArrayView<float> Traversal;
		TConstArrayView<float> Climb;
		FWSFMovementBodySpec Body;

		void Setup(FEntryTerrain& Terrain, FGameplayTag MovementType, float Radius)
		{
			Body.Radius = Radius;
			Traversal = Terrain.GetTraversal(MovementType);
			Climb = Terrain.Climb;
		}

		FWSFMovementBodySpec Movement(FWSFNavTerrainCostProfile& Costs) const
		{
			Costs.PaletteTraversalCosts = Traversal;
			Costs.PaletteMaxClimbScales = Climb;
			auto Probe = Body;
			Probe.TerrainCostProfile = &Costs;
			return Probe;
		}

		bool Fits(const FWSFBattleField25D& Field, const FWSFObstacleField25D& Obstacles,
			TConstArrayView<float> Hazards, FVector2f Exit) const
		{
			FWSFNavTerrainCostProfile Costs;
			Costs.ExternalCellCostPenalties = Hazards;
			const auto Probe = Movement(Costs);
			const float Margin = Probe.Radius + 1.f;
			const FVector2f Max = Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize;
			Exit.X = FMath::Clamp(Exit.X, Field.Origin2D.X + Margin, Max.X - Margin);
			Exit.Y = FMath::Clamp(Exit.Y, Field.Origin2D.Y + Margin, Max.Y - Margin);
			if (!Obstacles.IsFree(Field, Exit, Probe)) { return false; }
			for (const auto& Slot : Slots)
			{
				if (!Obstacles.IsFree(Field, Anchor + Slot, Probe)) { return false; }
			}
			return true;
		}
	};

	/** 先生成本方全部武将，再按正式出场顺序解决重叠。士兵、武将和出口均须通过最终水层与障碍检查。 */
	bool FitHeroes(const FWSFBattleField25D& Field, const FWSFObstacleField25D& Obstacles,
		TUniquePtr<FWSFObstacleField25D>& TerrainOnly, TConstArrayView<float> Hazards,
		TArrayView<FEntryProbe> Probes, int32 Squads, FVector2f Inward)
	{
		if (Squads == Probes.Num()) { return true; }
		FVector2f Mean = FVector2f::ZeroVector;
		for (int32 I = 0; I < Squads; ++I) { Mean += Probes[I].Anchor; }
		Mean /= static_cast<float>(Squads);
		for (int32 I = Squads; I < Probes.Num(); ++I)
		{
			const auto Point = WSFHeroDeployment::FormationPoint(Mean, Inward, {-Inward.Y, Inward.X}, I - Squads);
			Probes[I].Anchor = WSFHeroDeployment::ClampPoint(Field, Point, Probes[I].Body.Radius);
		}
		for (int32 I = Squads; I < Probes.Num(); ++I)
		{
			auto& Hero = Probes[I];
			const auto Overlaps = [&](FVector2f Point)
			{
				for (const auto& Other : Probes)
				{
					if (&Hero == &Other) { continue; }
					const float Limit = FMath::Square(Hero.Body.Radius + Other.Body.Radius);
					if (Other.Slots.IsEmpty() && FVector2f::DistSquared(Point, Other.Anchor) < Limit) { return true; }
					for (const FVector2f Slot : Other.Slots)
					{
						if (FVector2f::DistSquared(Point, Other.Anchor + Slot) < Limit) { return true; }
					}
				}
				return false;
			};
			FWSFNavTerrainCostProfile Costs;
			const auto Body = Hero.Movement(Costs);
			if (Overlaps(Hero.Anchor))
			{
				// 正式战局先处理单位重叠，之后才安装城市建筑、树干和水区。按需构造一次裸地并跨候选复用。
				if (!TerrainOnly)
				{
					TerrainOnly = MakeUnique<FWSFObstacleField25D>();
					TerrainOnly->RebuildFromField(Field, 0.f);
				}
				const auto Best = WSFHeroDeployment::NearestFree(Field, Hero.Anchor, [&](FVector2f Point)
				{
					return !Overlaps(Point) && TerrainOnly->IsFree(Field, Point, Body);
				});
				if (Best == Hero.Anchor) { return false; }
				Hero.Anchor = Best;
			}
			Costs.ExternalCellCostPenalties = Hazards;
			if (!Obstacles.IsFree(Field, Hero.Anchor, Body)) { return false; }
		}
		return true;
	}

	/** 占地相对阵心，允许的阵心范围及候选位置均为世界厘米。 */
	struct FFootprint
	{
		FBox2f Bounds{ForceInit};
		FVector2f MinAnchor;
		FVector2f MaxAnchor;
		FVector2f Anchor;

		bool Measure(const FWSFSquadSpawnSnapshot& Spawn, FWSFTroopTableRow Troop, const FWSFBattleField25D& Field,
			FEntryProbe* Probe = nullptr)
		{
			// 与战局预检一样先修正表行副本，再用圆盘总面积排除明显放不下的编制，避免按异常人数分配槽位。
			Troop.NormalizeParameters();
			const float Radius = Troop.CollisionRadius;
			const FVector2f Size(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize);
			if (Spawn.InitialSoldierCount <= 0 || Size.ContainsNaN()
				|| static_cast<double>(Radius) * Radius * UE_DOUBLE_PI * Spawn.InitialSoldierCount > static_cast<double>(Size.X) * Size.Y)
			{
				return false;
			}

			// 未填满的末排会使阵心偏移。直接使用正式阵型生成的全部槽位，不能把前后纵深假定为相等。
			FWSFSquadRuntime Formation;
			Formation.AliveCount = Spawn.InitialSoldierCount;
			Formation.Formation = Spawn.InitialFormation;
			Formation.BaseSlotSpacing = Troop.FormationSlotSpacing;
			Formation.RebuildFormationSlots();
			float Sin, Cos;
			WSFFloatMath::SinCosRad(FMath::DegreesToRadians(Spawn.InitialFacingYaw), Sin, Cos);
			for (const FVector2f& Slot : Formation.LocalSlotOffsets)
			{
				const FVector2f Offset(Slot.X * Cos - Slot.Y * Sin, Slot.X * Sin + Slot.Y * Cos);
				if (Offset.ContainsNaN())
				{
					return false;
				}
				if (Probe) { Probe->Slots.Add(Offset); }
				Bounds += Offset;
			}
			Bounds = Bounds.ExpandBy(Radius);
			MinAnchor = Field.Origin2D - Bounds.Min;
			MaxAnchor = Field.Origin2D + Size - Bounds.Max;
			if (MinAnchor.ContainsNaN() || MaxAnchor.ContainsNaN() || MinAnchor.X > MaxAnchor.X || MinAnchor.Y > MaxAnchor.Y)
			{
				return false;
			}
			Anchor.X = FMath::Clamp(Spawn.DeployOffset2D.X, MinAnchor.X, MaxAnchor.X);
			Anchor.Y = FMath::Clamp(Spawn.DeployOffset2D.Y, MinAnchor.Y, MaxAnchor.Y);
			return true;
		}
	};

	/** 只调整两支默认军团的整队阵心。真实地表、水区、武将和逐兵净空仍由正式部署统一裁决。 */
	bool FitDefaultArmies(FWSFScenarioPlan& Plan, const FWSFBattleField25D& Field)
	{
		auto& Squads = Plan.Context.ParticipatingSquads;
		// 未采用分队配置时，Expand 保证左军在前，且兵种已由 ResolveEncounterTroops 全部解析。
		FFootprint Left, Right;
		if (Squads.Num() != 2 || !Left.Measure(Squads[0], Plan.Troops.FindChecked(Squads[0].TroopRowName), Field)
			|| !Right.Measure(Squads[1], Plan.Troops.FindChecked(Squads[1].TroopRowName), Field))
		{
			return false;
		}

		const float Required = Left.Bounds.Max.X - Right.Bounds.Min.X;
		const float Available = Right.MaxAnchor.X - Left.MinAnchor.X;
		if (Available < Required)
		{
			return false;
		}
		// 武将重叠时按格心找空位。两军前排即使没有相交，过窄的间隙也可能连一个武将都放不下。
		// 留出最大武将的直径和一格对齐余量，仅作为展开目标。场地受限时仍交给战局逐人找位。
		float HeroClearance = 0.0f;
		for (const auto& Pair : Plan.Heroes)
		{
			auto Hero = Pair.Value;
			Hero.NormalizeParameters();
			HeroClearance = FMath::Max(HeroClearance, 2.0f * Hero.CollisionRadius + Field.CellSize);
		}
		const float CurrentDistance = Right.Anchor.X - Left.Anchor.X;
		if (CurrentDistance < Required + HeroClearance)
		{
			// 尽量把原阵心间距留给两军前沿，留出开战前的接近距离。
			// 狭窄场地先缩减空隙，再由未抵边的一侧补足退距。两队均能落位才一起提交。
			const float OriginalDistance = Squads[1].DeployOffset2D.X - Squads[0].DeployOffset2D.X;
			const float Distance = FMath::Min(Required + FMath::Max(OriginalDistance, HeroClearance), Available);
			const float CenteredLeft = Left.Anchor.X - (Distance - CurrentDistance) * 0.5f;
			Left.Anchor.X = FMath::Max(Left.MinAnchor.X, FMath::Min(CenteredLeft, Right.MaxAnchor.X - Distance));
			Right.Anchor.X = FMath::Min(Left.Anchor.X + Distance, Right.MaxAnchor.X);
		}
		Squads[0].DeployOffset2D = Left.Anchor;
		Squads[1].DeployOffset2D = Right.Anchor;
		return true;
	}
}

bool FWSFCityBattle::DeployFromRoads(const FWSFCampaignSimulation& Campaign, FWSFScenarioPlan& Plan,
	const FWSFBattleField25D& Field)
{
	const auto* Site = Encounter(Campaign);
	if (!Site || !Field.IsValidGrid()) { return false; }
	auto& Context = Plan.Context;
	const auto& State = Campaign.GetState();
	const auto Center = State.Graph.FindNode(Site->Id.ToGraphNodeId())->MapPos2D;
	// 战略阵营可能因玩家视角对调。始终按完整阵营句柄匹配来路，不按数组顺序判断。
	FVector2f Out[2] = {FVector2f::ZeroVector, FVector2f::ZeroVector};
	for (auto Id : {State.Encounter.Left, State.Encounter.Right})
	{
		const auto* Army = Campaign.FindArmy(Id);
		const auto* From = State.Graph.FindNode(Army->ArrivalFrom.ToGraphNodeId());
		if (!From) { continue; }
		const auto Delta = From->MapPos2D - Center;
		if (Delta.IsNearlyZero()) { continue; }
		Out[Army->Faction == Context.LeftSideFactionId ? 0 : 1] = FMath::Abs(Delta.X) >= FMath::Abs(Delta.Y)
			? FVector2f(Delta.X > 0 ? 1 : -1, 0) : FVector2f(0, Delta.Y > 0 ? 1 : -1);
	}
	if (Out[0].IsZero()) { Out[0] = Out[1].IsZero() ? FVector2f(-1, 0) : -Out[1]; }
	if (Out[1].IsZero()) { Out[1] = -Out[0]; }
	const bool bSharedEdge = Out[0] == Out[1];
	const FVector2f Size = FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize;
	const FVector2f Middle = Field.Origin2D + Size * .5f;
	// 水区和障碍与来路无关，即使整条边均不可通行，也不为每次平移重复创建整张场地。
	FWSFEnvironmentSimulator Water;
	if (!Plan.ApplyInitialWater(Field, Water)) { return false; }
	const auto Hazards = Water.GetCellHazardCosts();
	TUniquePtr<FWSFObstacleField25D> TerrainOnly;
	FWSFObstacleField25D Obstacles;
	Obstacles.RebuildFromField(Field, 0.f);
	TArray<FWSFObstacleId> Temporary;
	if (!Plan.CityStructures.IsEmpty() && !Obstacles.AddObstacles(Field, Plan.CityStructures, Temporary)) { return false; }
	// 预摆墙段和门的初始开关也约束入场，顺序与正式 Deploy 一致。
	for (const auto& Wall : Plan.Walls)
	{
		if (!Obstacles.AddObstacles(Field, Wall.Shapes, Temporary)) { return false; }
	}
	if (!Plan.VegetationBake.GetTrunks().IsEmpty() && !Obstacles.AddObstacles(Field, Plan.VegetationBake.GetTrunks(), Temporary)) { return false; }
	TArray<FBox2f> Used;
	WSFEncounterDeployment::FEntryTerrain Terrain(Field, Context);
	for (int32 Side = 0; Side < 2; ++Side)
	{
		const FVector2f Axis = Out[Side];
		const bool bY = Axis.Y != 0.f;
		const FVector2f Along = bY ? FVector2f(1, 0) : FVector2f(0, 1);
		const float Across = bY ? Size.X : Size.Y;
		const float Depth = bY ? Size.Y : Size.X;
		auto& Exit = Side ? Context.RightRetreatExit : Context.LeftRetreatExit;
		Exit.Edge = bY ? (Axis.Y < 0 ? EWSFRetreatEdge::NegativeY : EWSFRetreatEdge::PositiveY)
			: (Axis.X < 0 ? EWSFRetreatEdge::NegativeX : EWSFRetreatEdge::PositiveX);
		const FVector2f Lane = Middle + Along * (bSharedEdge ? (Side ? .25f : -.25f) * Across : 0.f);
		const float Inset = FMath::Min3(Field.CellSize * .5f, Depth * .25f, 260.f);
		Exit.Point2D = Lane + Axis * (Depth * .5f - Inset);
		TArray<WSFEncounterDeployment::FEntryProbe> Probes;

		// 将作者给出的分队相对阵型整体转向城内；整队平移，保留前后排距离。
		FBox2f Bounds(ForceInit);
		TArray<FWSFSquadSpawnSnapshot*> Group;
		for (auto& Spawn : Context.ParticipatingSquads)
		{
			if (Spawn.FactionId != (Side ? Context.RightSideFactionId : Context.LeftSideFactionId)) { continue; }
			Spawn.InitialFacingYaw = bY ? -90.f * Axis.Y : (Axis.X < 0 ? 0.f : 180.f);
			const auto P = Spawn.DeployOffset2D;
			Spawn.DeployOffset2D = Axis * (Side ? P.X : -P.X) + Along * P.Y;
			WSFEncounterDeployment::FFootprint Shape;
			const auto* Troop = Plan.Troops.Find(Spawn.TroopRowName);
			auto& Probe = Probes.AddDefaulted_GetRef();
			if (!Troop || !Shape.Measure(Spawn, *Troop, Field, &Probe)) { return false; }
			auto Normalized = *Troop;
			Normalized.NormalizeParameters();
			Probe.Setup(Terrain, Normalized.MovementTypeTag, Normalized.CollisionRadius);
			if (Normalized.MaxWalkableSlopeDegrees >= 0)
			{
				Probe.Body.MaxClimbHeightDelta = FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(
					Normalized.MaxWalkableSlopeDegrees, Field.CellSize);
			}
			Bounds += Shape.Bounds.Min + Spawn.DeployOffset2D;
			Bounds += Shape.Bounds.Max + Spawn.DeployOffset2D;
			Group.Add(&Spawn);
		}
		for (const auto& Hero : Context.ParticipatingHeroes)
		{
			if (Hero.FactionId != (Side ? Context.RightSideFactionId : Context.LeftSideFactionId)) { continue; }
			const auto* Row = Plan.Heroes.Find(Hero.HeroRowName);
			if (!Row) { return false; }
			auto Normalized = *Row;
			Normalized.NormalizeParameters();
			Probes.AddDefaulted_GetRef().Setup(Terrain, {}, Normalized.CollisionRadius);
		}
		if (Group.IsEmpty()) { return false; }
		const FVector2f Extent = Bounds.GetExtent();
		const float Half = bY ? Extent.Y : Extent.X;
		const float Margin = FMath::Min(Field.CellSize * 1.5f, FMath::Max(0.f, Depth * .25f - Half));
		if (Half * 2.f > Depth || (bY ? Extent.X : Extent.Y) * 2.f > (bSharedEdge ? Across * .5f : Across)) { return false; }
		const FVector2f Base = Lane + Axis * (Depth * .5f - Margin - Half);
		bool bFound = false;
		// 中心被城建占用时沿同一条边向两侧寻找，不把部队移到对面或用局部地图替代。
		for (int32 Step = 0; Step <= 2 * (bY ? Field.GridWidth : Field.GridHeight); ++Step)
		{
			const float Shift = ((Step + 1) / 2) * Field.CellSize * (Step % 2 ? 1.f : -1.f);
			if (FMath::Abs(Shift) + (bY ? Extent.X : Extent.Y) > Across * (bSharedEdge ? .25f : .5f)) { break; }
			const FVector2f Goal = Base + Along * Shift;
			const FBox2f Box(Goal - Extent, Goal + Extent);
			if (Used.ContainsByPredicate([&](const auto& Other) { return Box.Intersect(Other); })
				|| Plan.CityStructures.ContainsByPredicate([&](const auto& Shape)
				{
					return Box.Intersect(FBox2f(Shape.Center2D - Shape.HalfExtents2D, Shape.Center2D + Shape.HalfExtents2D));
				})) { continue; }
			const FVector2f Delta = Goal - Bounds.GetCenter();
			for (int32 I = 0; I < Group.Num(); ++I) { Probes[I].Anchor = Group[I]->DeployOffset2D + Delta; }
			if (Probes.ContainsByPredicate([&](const auto& Probe)
				{ return !Probe.Fits(Field, Obstacles, Hazards, Exit.Point2D + Along * Shift); })
				|| !WSFEncounterDeployment::FitHeroes(Field, Obstacles, TerrainOnly, Hazards, Probes, Group.Num(), -Axis)) { continue; }
			Used.Add(Box);
			for (int32 I = 0; I < Group.Num(); ++I) { Group[I]->DeployOffset2D = Probes[I].Anchor; }
			Exit.Point2D += Along * Shift;
			bFound = true;
			break;
		}
		if (!bFound) { return false; }
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

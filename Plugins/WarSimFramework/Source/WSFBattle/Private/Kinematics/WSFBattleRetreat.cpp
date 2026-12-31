// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"

// 入口所在边定义局部纵深与横向。军团、武将和离场判定共享同一份世界坐标，不要求地图以零点为中心。
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFBattleSimulation::FRetreatZone::Prepare(const FWSFRetreatExit& Exit, const FWSFBattleField25D& Field)
{
	if (Exit.Edge == EWSFRetreatEdge::Default) { return true; }
	if (!Field.IsValidGrid() || Exit.Point2D.ContainsNaN()) { return false; }
	const FVector2f Size(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize);
	const FVector2f Max = Field.Origin2D + Size;
	Border = Exit.Point2D;
	if (Max.ContainsNaN() || Border.X < Field.Origin2D.X || Border.X >= Max.X
		|| Border.Y < Field.Origin2D.Y || Border.Y >= Max.Y) { return false; }
	switch (Exit.Edge)
	{
	case EWSFRetreatEdge::NegativeX: Border.X = Field.Origin2D.X; Inward = {1.f, 0.f}; break;
	case EWSFRetreatEdge::PositiveX: Border.X = Max.X; Inward = {-1.f, 0.f}; break;
	case EWSFRetreatEdge::NegativeY: Border.Y = Field.Origin2D.Y; Inward = {0.f, 1.f}; break;
	case EWSFRetreatEdge::PositiveY: Border.Y = Max.Y; Inward = {0.f, -1.f}; break;
	default: return false;
	}

	// 沿用旧撤离带的纵深。另限制横向距离，防止远离入口的同边单位原地消失。
	Depth = FMath::Min(260.f, (Inward.X != 0.f ? Size.X : Size.Y) * .25f);
	HalfWidth = FMath::Min(260.f, (Inward.X != 0.f ? Size.Y : Size.X) * .25f);
	Point = Border + Inward * FMath::Min(Depth, FVector2f::DotProduct(Exit.Point2D - Border, Inward));
	return true;
}

FVector2f FWSFBattleSimulation::FRetreatZone::AdvanceGoal(const FWSFBattleField25D& Field, FVector2f From, float Margin) const
{
	const float Span = (Inward.X != 0.f ? Field.GridWidth : Field.GridHeight) * Field.CellSize;
	const float Distance = Span - FMath::Min(Margin, Span * .5f) - FVector2f::DotProduct(From - Border, Inward);
	return From + Inward * Distance;
}

FVector2f FWSFBattleSimulation::FRetreatZone::Target(const FWSFBattleField25D& Field, float Radius) const
{
	// 入口可位于首格角落。将圆心内收至实体有净空的位置，外框仍使用真实地图边界。
	const float Margin = Radius + 1.f;
	const FVector2f& Min = Field.Origin2D;
	return {
		FMath::Clamp(Point.X, Min.X + Margin, Min.X + Field.GridWidth * Field.CellSize - Margin),
		FMath::Clamp(Point.Y, Min.Y + Margin, Min.Y + Field.GridHeight * Field.CellSize - Margin)
	};
}

bool FWSFBattleSimulation::FRetreatZone::Contains(FVector2f Position, float Radius) const
{
	const auto Offset = Position - Border;
	return FVector2f::DotProduct(Offset, Inward) <= FMath::Max(Depth, Radius + 1.f)
		&& FMath::Abs(FVector2f::DotProduct(Offset, Lateral())) <= FMath::Max(HalfWidth, Radius + 1.f);
}

bool FWSFBattleSimulation::UsesRetreatExit(int32 Unit) const
{
	const auto Faction = Units.FactionId[Unit];
	if (!ExitFor(Faction == LeftFactionId).IsSet()) { return false; }
	if (CurrentPhase == EWSFBattlePhase::Pursuit && Faction != FinalResult.WinnerFactionId) { return true; }
	if (CurrentPhase == EWSFBattlePhase::CombatActive && GetFactionMacroCommand(Faction) == EWSFMacroCommandType::SoundRetreat)
	{
		return true;
	}
	const int32 Squad = Units.SquadIndex[Unit];
	return Squads.IsValidIndex(Squad) && Squads[Squad].bIsRouting;
}

bool FWSFBattleSimulation::ReachedRetreatExit(int32 Unit) const
{
	const auto& Exit = ExitFor(Units.FactionId[Unit] == LeftFactionId);
	if (!Exit.Contains(Units.Pos2D[Unit], Units.Radius[Unit])) { return false; }
	// 在撤离带内仍可能隔着城门或高差。只允许能直接走到出口的单位从战场移除。
	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetMovementBody(Unit, Costs);
	return ObstacleField.IsCorridorClear(BattleField, Units.Pos2D[Unit], Exit.Target(BattleField, Body.Radius), Body);
}

FVector2f FWSFBattleSimulation::RetreatDirection(int32 Unit)
{
	const bool bLeft = Units.FactionId[Unit] == LeftFactionId;
	const auto& Exit = ExitFor(bLeft);
	auto& Group = NavigationGroups[MovementGroup(Unit)];
	auto& Cache = bLeft ? Group.LeftRetreat : Group.RightRetreat;
	const FVector2f From = Units.Pos2D[Unit];
	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetMovementBody(Unit, Costs);
	const FVector2f Goal = Exit.Target(BattleField, Body.Radius);
	const FVector2f Direct = Goal - From;
	const float Step = BattleField.CellSize;
	if (Direct.SizeSquared() <= FMath::Square(3.f * Step)
		&& ObstacleField.IsCorridorClear(BattleField, From, Goal, Body))
	{
		return Direct.GetSafeNormal();
	}

	// 单兵依次决策。同一通行组、同阵营的第一名撤退者负责更新，其余成员只读流场。
	const auto Geometry = ObstacleField.GetGeometryRevision();
	const auto Hazard = EnvironmentSimulator.GetHazardCostRevision();
	if (Cache.GeometryRevision != Geometry || Cache.HazardRevision != Hazard || Cache.PaletteRevision != PaletteRevision)
	{
		// 出口所在格心可能落在障碍内，取周围能直达实际出口的合法格心作为最后一段的起点。
		TArray<FIntPoint, TInlineAllocator<9>> Seeds;
		const auto Center = BattleField.WorldToCell(Goal);
		for (int32 Y = Center.Y - 1; Y <= Center.Y + 1; ++Y)
		{
			for (int32 X = Center.X - 1; X <= Center.X + 1; ++X)
			{
				if (BattleField.IsValidCell(X, Y)
					&& ObstacleField.IsCorridorClear(BattleField, BattleField.CellToWorldCenter(X, Y), Goal, Body))
				{
					Seeds.Add(FIntPoint(X, Y));
				}
			}
		}
		FWSFFlowFieldCostParams Params;
		Params.TerrainCosts = Costs;
		Params.MaxClimbHeightDelta = Body.MaxClimbHeightDelta;
		Params.ObstacleProbeRadius = Body.Radius;
		Params.ObstacleField = &ObstacleField;
		Cache.Flow.GenerateFlowField(BattleField, Seeds, Params);
		Cache.GeometryRevision = Geometry;
		Cache.HazardRevision = Hazard;
		Cache.PaletteRevision = PaletteRevision;
	}

	// 用格心方向避开薄墙两侧方向插值相消。偏离格心后若斜向被挡，按格号检查能直达的低代价邻格。
	const auto Cell = BattleField.WorldToCell(From);
	const auto& Flow = Cache.Flow;
	const auto Center = BattleField.CellToWorldCenter(Cell);
	const auto Direction = Flow.GetCellFlowVector(Cell.X, Cell.Y);
	const auto Next = Center + Direction * Step;
	if (!Direction.IsNearlyZero() && ObstacleField.IsCorridorClear(BattleField, From, Next, Body))
	{
		return (Next - From).GetSafeNormal();
	}
	float Best = Flow.GetCellIntegrationCost(Cell.X, Cell.Y);
	FVector2f Waypoint = Best < FWSFFlowField25D::UnreachableCost
		&& ObstacleField.IsCorridorClear(BattleField, From, Center, Body) ? Center : From;
	for (int32 Y = Cell.Y - 1; Y <= Cell.Y + 1; ++Y)
	{
		for (int32 X = Cell.X - 1; X <= Cell.X + 1; ++X)
		{
			const float Cost = Flow.GetCellIntegrationCost(X, Y);
			if (Cost >= Best) { continue; }
			const auto Other = BattleField.CellToWorldCenter(X, Y);
			if (ObstacleField.IsCorridorClear(BattleField, From, Other, Body))
			{
				Best = Cost;
				Waypoint = Other;
			}
		}
	}
	return (Waypoint - From).GetSafeNormal();
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

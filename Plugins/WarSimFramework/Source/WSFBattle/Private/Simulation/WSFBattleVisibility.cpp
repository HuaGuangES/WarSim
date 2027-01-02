// Copyright WarSim Team. All Rights Reserved.

// 照明快照、单次视线查询与阵营可见性更新。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

bool FWSFBattleSimulation::IsWorldPosIlluminated(FVector2f WorldPos2D, float LightSourceRadiusCells) const
{
	if (!Environment.IsNightBattle())
	{
		return true;
	}
	const FIntPoint Cell = BattleField.WorldToCell(WorldPos2D);
	if (!BattleField.IsValidCell(Cell) || LightSourceRadiusCells < 0.0f)
	{
		return false;
	}
	if (LightSourceRadiusCells == StaticLightRadiusCells)
	{
		return GetCellLight(BattleField.GetCellIndex(Cell)) > 0.0f;
	}

	// 保留外部调用者自定义固定光源半径的点查询；火把仍以相同格心和世界半径计算。
	const FVector2f Center = BattleField.CellToWorldCenter(Cell);
	for (const FVector2f& Torch : TorchPositions)
	{
		if (BattleField.WorldToCell(Torch) == Cell || FVector2f::DistSquared(Center, Torch) <= FMath::Square(TorchRadiusCm))
		{
			return true;
		}
	}
	return FWSFWeatherSystem::IsWorldPosIlluminated(
		BattleField, EnvironmentSimulator.GetElementCells(), WorldPos2D, true, LightSourceRadiusCells);
}

bool FWSFBattleSimulation::HasUnitSight(int32 Observer, int32 Target) const
{
	if (!Units.bAlive.IsValidIndex(Observer) || !Units.bAlive[Observer]
		|| !Units.bAlive.IsValidIndex(Target) || !Units.bAlive[Target])
	{
		return false;
	}
	const FVector2f A = Units.Pos2D[Observer];
	const FVector2f B = Units.Pos2D[Target];
	if (IsDayVisionLimited() && FVector2f::DistSquared(A, B) > FMath::Square(GetDayVisionRadius()))
	{
		return false;
	}
	// 照明可以补足暗处的视距，仍须验证观察者本人到目标的通路。
	if (Environment.IsNightBattle() && !IsWorldPosIlluminated(B))
	{
		const int32 Squad = Units.SquadIndex[Observer];
		const float Radius = Squads.IsValidIndex(Squad) ? GetNightVisionRadius(Squads[Squad]) : GetHeroNightVisionRadius();
		if (Radius <= 0 || FVector2f::DistSquared(A, B) > FMath::Square(Radius))
		{
			return false;
		}
	}
	if (EnvironmentSimulator.MayHaveSmoke() && FWSFWeatherSystem::IsSightBlockedBySmoke(
		BattleField, EnvironmentSimulator.GetElementCells(), A, B))
	{
		return false;
	}
	constexpr uint8 Mask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Vision);
	if (!ObstacleField.HasActiveShapeLayers(Mask))
	{
		return true;
	}
	// 眼线采用双方所在地表上的同一观察高度，与较低的平射出膛点分离。
	// 阵营情报允许隔棱线抛射，地形仍由弹道扫掠检测；这里只处理带视野通道的三维形状。
	constexpr float EyeHeight = 150.0f;
	FWSFSpatialRayHit3D Hit;
	return !ObstacleField.RaycastShapes3D({A.X, A.Y, SampleSurfaceHeight(A) + EyeHeight},
		{B.X, B.Y, SampleSurfaceHeight(B) + EyeHeight}, Mask, Hit);
}

bool FWSFBattleSimulation::IsPositionVisibleToFaction(FVector2f Position, FWSFFactionId Observer) const
{
	const bool bLimitedDay = IsDayVisionLimited();
	if (!bLimitedDay && IsWorldPosIlluminated(Position))
	{
		return true;
	}
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == Observer && Squad.AliveCount > 0
			&& (bLimitedDay || Squad.NightVisionRadius > 0.0f)
			&& FVector2f::DistSquared(Position, Squad.AnchorPos2D)
				<= FMath::Square(bLimitedDay ? GetDayVisionRadius() : GetNightVisionRadius(Squad)))
		{
			return true;
		}
	}
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.FactionId == Observer && Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex]
			&& FVector2f::DistSquared(Position, Units.Pos2D[Hero.UnitSoAIndex])
				<= FMath::Square(bLimitedDay ? GetDayVisionRadius() : GetHeroNightVisionRadius()))
		{
			return true;
		}
	}
	return false;
}

void FWSFBattleSimulation::RefreshVisibility(bool bForce)
{
	++VisibilityRevision;
	const bool bNight = Environment.IsNightBattle();
	// 静态光只跟踪发光格，火把移动不重扫全图，水位变化也不再令整张光照网格失效。
	const bool bSourcesChanged = bNight && EnvironmentSimulator.ReviewLightSources();
	const bool bStaticChanged = bForce || bSourcesChanged
		|| (bNight && CachedLightSourceRevision != EnvironmentSimulator.GetLightSourceRevision());
	bool bTorchesChanged = false;

	// 按单位顺序比对光源快照。未移动的军团、同一帧的多次查询均不重复铺光。
	int32 TorchCount = 0;
	if (bNight)
	{
		for (int32 Index = 0; Index < Units.NumUnits; ++Index)
		{
			if (!Units.bAlive[Index] || !Units.bCarriesTorch[Index])
			{
				continue;
			}
			if (!TorchPositions.IsValidIndex(TorchCount))
			{
				TorchPositions.Add(Units.Pos2D[Index]);
				bTorchesChanged = true;
			}
			else if (TorchPositions[TorchCount] != Units.Pos2D[Index])
			{
				TorchPositions[TorchCount] = Units.Pos2D[Index];
				bTorchesChanged = true;
			}
			++TorchCount;
		}
	}
	if (TorchCount != TorchPositions.Num())
	{
		TorchPositions.SetNum(TorchCount, EAllowShrinking::No);
		bTorchesChanged = true;
	}
	EnvironmentSimulator.WeatherSystem.UpdateIlluminationGrid(BattleField, EnvironmentSimulator.GetElementCells(),
		Environment, TorchPositions, StaticLightRadiusCells, TorchRadiusCm, bStaticChanged, bTorchesChanged, CellLight);
	CachedLightSourceRevision = EnvironmentSimulator.GetLightSourceRevision();

	// 批量完成可见性更新后再做索敌，避免前面的方阵读到后面方阵上一帧的标志。
	for (FWSFSquadRuntime& Squad : Squads)
	{
		const FWSFFactionId Observer = Squad.FactionId == LeftFactionId ? RightFactionId : LeftFactionId;
		const bool bWasVisible = Squad.bVisibleToEnemy;
		Squad.bVisibleToEnemy = Squad.AliveCount > 0 && IsPositionVisibleToFaction(Squad.AnchorPos2D, Observer);
		if (Squad.AliveCount > 0 && !Squad.bVisibleToEnemy)
		{
			for (int32 Index : Squad.MemberUnitIndices)
			{
				if (Units.bAlive[Index] && IsPositionVisibleToFaction(Units.Pos2D[Index], Observer))
				{
					Squad.bVisibleToEnemy = true;
					break;
				}
			}
		}
		bReviewFlowGoals |= bWasVisible != Squad.bVisibleToEnemy;
	}
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		const FWSFFactionId Observer = Hero.FactionId == LeftFactionId ? RightFactionId : LeftFactionId;
		const bool bVisible = Units.bAlive[Hero.UnitSoAIndex]
			&& IsPositionVisibleToFaction(Units.Pos2D[Hero.UnitSoAIndex], Observer);
		bReviewFlowGoals |= Hero.bVisibleToEnemy != bVisible;
		Hero.bVisibleToEnemy = bVisible;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

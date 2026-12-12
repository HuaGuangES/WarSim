// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainProfile.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainProfile)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

float UWSFTerrainProfile::GetTraversalCostForMoveType(const FGameplayTag& MoveTypeTag, float DefaultCost) const
{
	if (MoveTypeTag.IsValid())
	{
		if (const float* FoundCost = TraversalCostByMoveType.Find(MoveTypeTag))
		{
			return *FoundCost;
		}
	}
	return DefaultCost;
}

bool FWSFTerrainDeformSolver::ApplyCraterOrMound(
	FWSFBattleField25D& Field,
	FVector2f WorldCenter,
	float WorldRadius,
	float HeightDelta,
	float CliffStepHeight)
{
	// 直接复用 WSFSpatial::FWSFBattleField25D 底层统一几何形变原语，消除双份重复实现
	return Field.DeformHeightCircle(WorldCenter, WorldRadius, HeightDelta, CliffStepHeight);
}

bool FWSFTerrainDeformSolver::ApplyDynamicObstacleRect(
	FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	uint8 FlagsToSet,
	uint8 FlagsToClear)
{
	// 直接复用 WSFSpatial::FWSFBattleField25D 底层统一矩形阻挡改写原语
	return Field.SetDynamicObstacleRect(WorldMin, WorldMax, FlagsToSet, FlagsToClear);
}

bool FWSFTerrainDeformSolver::BreachObstacleOrDamRect(
	FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax)
{
	return Field.SetDynamicObstacleRect(WorldMin, WorldMax, 0, FWSFBattleCell::DefaultBlockingMask);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainProfile.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainProfile)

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
	if (!Field.IsValidGrid() || WorldRadius <= KINDA_SMALL_NUMBER || FMath::IsNearlyZero(HeightDelta))
	{
		return false;
	}

	const FIntPoint MinCell = Field.WorldToCell(WorldCenter - FVector2f(WorldRadius, WorldRadius));
	const FIntPoint MaxCell = Field.WorldToCell(WorldCenter + FVector2f(WorldRadius, WorldRadius));

	if (MaxCell.X < 0 || MaxCell.Y < 0 || MinCell.X >= Field.GridWidth || MinCell.Y >= Field.GridHeight)
	{
		return false;
	}

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const float RadiusSq = WorldRadius * WorldRadius;
	const float InvRadius = 1.0f / WorldRadius;
	const bool bUpdateCliffTier = (CliffStepHeight > KINDA_SMALL_NUMBER);
	const float InvCliffStep = bUpdateCliffTier ? (1.0f / CliffStepHeight) : 0.0f;

	bool bChanged = false;

	for (int32 Y = ClampedMinY; Y <= ClampedMaxY; ++Y)
	{
		const int32 RowOffset = Y * Field.GridWidth;
		for (int32 X = ClampedMinX; X <= ClampedMaxX; ++X)
		{
			const FVector2f CellCenter = Field.CellToWorldCenter(X, Y);
			const float DistSq = FVector2f::DistSquared(CellCenter, WorldCenter);
			if (DistSq >= RadiusSq)
			{
				continue;
			}

			const float NormDist = FMath::Sqrt(DistSq) * InvRadius;
			const float Falloff = FMath::SmoothStep(0.0f, 1.0f, 1.0f - NormDist);
			const float AppliedDelta = HeightDelta * Falloff;
			if (FMath::IsNearlyZero(AppliedDelta))
			{
				continue;
			}

			FWSFBattleCell& Cell = Field.Cells[RowOffset + X];
			Cell.BaseHeight += AppliedDelta;
			bChanged = true;

			if (bUpdateCliffTier && !Cell.bIsRamp)
			{
				const int32 NewTier = FMath::FloorToInt(FMath::Max(0.0f, Cell.BaseHeight) * InvCliffStep);
				Cell.CliffLevel = static_cast<uint8>(FMath::Clamp(NewTier, 0, 255));
			}
		}
	}

	return bChanged;
}

bool FWSFTerrainDeformSolver::ApplyDynamicObstacleRect(
	FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax,
	uint8 FlagsToSet,
	uint8 FlagsToClear)
{
	if (!Field.IsValidGrid() || (FlagsToSet == 0 && FlagsToClear == 0))
	{
		return false;
	}

	const FVector2f ActualMin(FMath::Min(WorldMin.X, WorldMax.X), FMath::Min(WorldMin.Y, WorldMax.Y));
	const FVector2f ActualMax(FMath::Max(WorldMin.X, WorldMax.X), FMath::Max(WorldMin.Y, WorldMax.Y));

	const FVector2f GridMaxWorld(
		Field.Origin2D.X + static_cast<float>(Field.GridWidth) * Field.CellSize,
		Field.Origin2D.Y + static_cast<float>(Field.GridHeight) * Field.CellSize);

	if (ActualMax.X < Field.Origin2D.X
		|| ActualMax.Y < Field.Origin2D.Y
		|| ActualMin.X > GridMaxWorld.X
		|| ActualMin.Y > GridMaxWorld.Y)
	{
		return false;
	}

	const float InvCellSize = (Field.CellSize > KINDA_SMALL_NUMBER) ? (1.0f / Field.CellSize) : 0.0f;
	const FIntPoint MinCell = Field.WorldToCell(ActualMin);
	const FIntPoint MaxCell(
		(ActualMax.X > ActualMin.X) ? (FMath::CeilToInt((ActualMax.X - Field.Origin2D.X) * InvCellSize) - 1) : MinCell.X,
		(ActualMax.Y > ActualMin.Y) ? (FMath::CeilToInt((ActualMax.Y - Field.Origin2D.Y) * InvCellSize) - 1) : MinCell.Y);

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, Field.GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, Field.GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, Field.GridHeight - 1);

	const uint8 PreserveMask = static_cast<uint8>(~FlagsToClear);
	bool bChanged = false;

	for (int32 Y = ClampedMinY; Y <= ClampedMaxY; ++Y)
	{
		const int32 RowOffset = Y * Field.GridWidth;
		for (int32 X = ClampedMinX; X <= ClampedMaxX; ++X)
		{
			FWSFBattleCell& Cell = Field.Cells[RowOffset + X];
			const uint8 NewFlags = static_cast<uint8>((Cell.ObstacleFlags & PreserveMask) | FlagsToSet);
			if (Cell.ObstacleFlags != NewFlags)
			{
				Cell.ObstacleFlags = NewFlags;
				bChanged = true;
			}
		}
	}

	return bChanged;
}

bool FWSFTerrainDeformSolver::BreachObstacleOrDamRect(
	FWSFBattleField25D& Field,
	FVector2f WorldMin,
	FVector2f WorldMax)
{
	constexpr uint8 ClearFlags = static_cast<uint8>(EWSFCellObstacleFlags::StaticBlock)
		| static_cast<uint8>(EWSFCellObstacleFlags::DynamicBlock)
		| static_cast<uint8>(EWSFCellObstacleFlags::WaterDam);
	return ApplyDynamicObstacleRect(Field, WorldMin, WorldMax, 0, ClearFlags);
}

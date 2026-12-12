// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFBattleField25D.h"
#include "HAL/UnrealMemory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleField25D)

void FWSFBattleField25D::Initialize(
	int32 InGridWidth,
	int32 InGridHeight,
	float InCellSize,
	FVector2f InOrigin2D,
	const FWSFBattleCell& DefaultCell)
{
	GridWidth = FMath::Max(0, InGridWidth);
	GridHeight = FMath::Max(0, InGridHeight);
	CellSize = FMath::Max(1.0f, InCellSize);
	Origin2D = InOrigin2D;

	const int32 TotalCells = GridWidth * GridHeight;
	Cells.Init(DefaultCell, TotalCells);
}

void FWSFBattleField25D::Reset()
{
	Cells.Reset();
	GridWidth = 0;
	GridHeight = 0;
}

float FWSFBattleField25D::SampleGroundHeight(FVector2f WorldPos2D) const
{
	if (!IsValidGrid())
	{
		return 0.0f;
	}

	const float InvCellSize = 1.0f / CellSize;
	const float ContinuousX = ((WorldPos2D.X - Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Origin2D.Y) * InvCellSize) - 0.5f;

	const int32 RawX0 = FMath::FloorToInt(ContinuousX);
	const int32 RawY0 = FMath::FloorToInt(ContinuousY);

	const float FracX = FMath::Clamp(ContinuousX - static_cast<float>(RawX0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ContinuousY - static_cast<float>(RawY0), 0.0f, 1.0f);

	const int32 X0 = FMath::Clamp(RawX0, 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(RawX0 + 1, 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(RawY0, 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(RawY0 + 1, 0, GridHeight - 1);

	const float H00 = Cells[Y0 * GridWidth + X0].BaseHeight;
	const float H10 = Cells[Y0 * GridWidth + X1].BaseHeight;
	const float H01 = Cells[Y1 * GridWidth + X0].BaseHeight;
	const float H11 = Cells[Y1 * GridWidth + X1].BaseHeight;

	const float H0 = FMath::Lerp(H00, H10, FracX);
	const float H1 = FMath::Lerp(H01, H11, FracX);
	return FMath::Lerp(H0, H1, FracY);
}

float FWSFBattleField25D::SampleSurfaceHeight(FVector2f WorldPos2D) const
{
	if (!IsValidGrid())
	{
		return 0.0f;
	}

	const float InvCellSize = 1.0f / CellSize;
	const float ContinuousX = ((WorldPos2D.X - Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Origin2D.Y) * InvCellSize) - 0.5f;

	const int32 RawX0 = FMath::FloorToInt(ContinuousX);
	const int32 RawY0 = FMath::FloorToInt(ContinuousY);

	const float FracX = FMath::Clamp(ContinuousX - static_cast<float>(RawX0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ContinuousY - static_cast<float>(RawY0), 0.0f, 1.0f);

	const int32 X0 = FMath::Clamp(RawX0, 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(RawX0 + 1, 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(RawY0, 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(RawY0 + 1, 0, GridHeight - 1);

	const float H00 = Cells[Y0 * GridWidth + X0].GetSurfaceHeight();
	const float H10 = Cells[Y0 * GridWidth + X1].GetSurfaceHeight();
	const float H01 = Cells[Y1 * GridWidth + X0].GetSurfaceHeight();
	const float H11 = Cells[Y1 * GridWidth + X1].GetSurfaceHeight();

	const float H0 = FMath::Lerp(H00, H10, FracX);
	const float H1 = FMath::Lerp(H01, H11, FracX);
	return FMath::Lerp(H0, H1, FracY);
}

FVector2f FWSFBattleField25D::SampleSlopeGradient(FVector2f WorldPos2D) const
{
	if (!IsValidGrid())
	{
		return FVector2f::ZeroVector;
	}

	const float InvCellSize = 1.0f / CellSize;
	const float ContinuousX = ((WorldPos2D.X - Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Origin2D.Y) * InvCellSize) - 0.5f;

	// Clamp continuous cell coordinates into valid interior patch range so border cells also yield valid finite differences.
	const float ClampedContX = FMath::Clamp(ContinuousX, 0.0f, static_cast<float>(FMath::Max(0, GridWidth - 1)));
	const float ClampedContY = FMath::Clamp(ContinuousY, 0.0f, static_cast<float>(FMath::Max(0, GridHeight - 1)));

	const int32 X0 = (GridWidth > 1) ? FMath::Clamp(FMath::FloorToInt(ClampedContX), 0, GridWidth - 2) : 0;
	const int32 Y0 = (GridHeight > 1) ? FMath::Clamp(FMath::FloorToInt(ClampedContY), 0, GridHeight - 2) : 0;
	const int32 X1 = FMath::Min(X0 + 1, GridWidth - 1);
	const int32 Y1 = FMath::Min(Y0 + 1, GridHeight - 1);

	const float FracX = FMath::Clamp(ClampedContX - static_cast<float>(X0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ClampedContY - static_cast<float>(Y0), 0.0f, 1.0f);

	const float H00 = Cells[Y0 * GridWidth + X0].BaseHeight;
	const float H10 = Cells[Y0 * GridWidth + X1].BaseHeight;
	const float H01 = Cells[Y1 * GridWidth + X0].BaseHeight;
	const float H11 = Cells[Y1 * GridWidth + X1].BaseHeight;

	const float DhDx = (X1 > X0) ? (FMath::Lerp(H10 - H00, H11 - H01, FracY) * InvCellSize) : 0.0f;
	const float DhDy = (Y1 > Y0) ? (FMath::Lerp(H01 - H00, H11 - H10, FracX) * InvCellSize) : 0.0f;

	return FVector2f(DhDx, DhDy);
}

bool FWSFBattleField25D::CanTraverseBetweenAdjacentCells(
	int32 FromX,
	int32 FromY,
	int32 ToX,
	int32 ToY,
	float MaxClimbHeightDelta) const
{
	if (!IsValidGrid() || !IsValidCell(FromX, FromY) || !IsValidCell(ToX, ToY))
	{
		return false;
	}

	const int32 DeltaX = FMath::Abs(ToX - FromX);
	const int32 DeltaY = FMath::Abs(ToY - FromY);
	if (DeltaX > 1 || DeltaY > 1)
	{
		return false;
	}

	const FWSFBattleCell& FromCell = Cells[FromY * GridWidth + FromX];
	const FWSFBattleCell& ToCell = Cells[ToY * GridWidth + ToX];
	if (FromCell.IsBlocked() || ToCell.IsBlocked())
	{
		return false;
	}

	if (DeltaX == 0 && DeltaY == 0)
	{
		return true;
	}

	const int32 CliffDiff = FMath::Abs(static_cast<int32>(ToCell.CliffLevel) - static_cast<int32>(FromCell.CliffLevel));
	if (CliffDiff > 1 || (CliffDiff == 1 && !FromCell.bIsRamp && !ToCell.bIsRamp))
	{
		return false;
	}

	if (MaxClimbHeightDelta >= 0.0f)
	{
		const float HeightDiff = FMath::Abs(ToCell.BaseHeight - FromCell.BaseHeight);
		if (HeightDiff > MaxClimbHeightDelta)
		{
			return false;
		}
	}

	return true;
}

void FWSFBattleField25D::DeformHeightCircle(
	FVector2f WorldCenter,
	float WorldRadius,
	float HeightDelta,
	float CliffStepHeight)
{
	if (!IsValidGrid() || WorldRadius <= KINDA_SMALL_NUMBER || FMath::IsNearlyZero(HeightDelta))
	{
		return;
	}

	const FIntPoint MinCell = WorldToCell(WorldCenter - FVector2f(WorldRadius, WorldRadius));
	const FIntPoint MaxCell = WorldToCell(WorldCenter + FVector2f(WorldRadius, WorldRadius));

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, GridHeight - 1);

	const float RadiusSq = WorldRadius * WorldRadius;
	const float InvRadius = 1.0f / WorldRadius;
	const bool bUpdateCliffTier = (CliffStepHeight > KINDA_SMALL_NUMBER);
	const float InvCliffStep = bUpdateCliffTier ? (1.0f / CliffStepHeight) : 0.0f;

	for (int32 Y = ClampedMinY; Y <= ClampedMaxY; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = ClampedMinX; X <= ClampedMaxX; ++X)
		{
			const FVector2f CellCenter = CellToWorldCenter(X, Y);
			const float DistSq = FVector2f::DistSquared(CellCenter, WorldCenter);
			if (DistSq > RadiusSq)
			{
				continue;
			}

			const float NormDist = FMath::Sqrt(DistSq) * InvRadius;
			const float Falloff = FMath::SmoothStep(0.0f, 1.0f, 1.0f - NormDist);

			FWSFBattleCell& Cell = Cells[RowOffset + X];
			Cell.BaseHeight += HeightDelta * Falloff;

			if (bUpdateCliffTier && !Cell.bIsRamp)
			{
				const int32 NewTier = FMath::FloorToInt(FMath::Max(0.0f, Cell.BaseHeight) * InvCliffStep);
				Cell.CliffLevel = static_cast<uint8>(FMath::Clamp(NewTier, 0, 255));
			}
		}
	}
}

void FWSFBattleField25D::SetDynamicObstacleRect(
	FVector2f WorldMin,
	FVector2f WorldMax,
	uint8 FlagsToSet,
	uint8 FlagsToClear)
{
	if (!IsValidGrid() || (FlagsToSet == 0 && FlagsToClear == 0))
	{
		return;
	}

	const FVector2f ActualMin(FMath::Min(WorldMin.X, WorldMax.X), FMath::Min(WorldMin.Y, WorldMax.Y));
	const FVector2f ActualMax(FMath::Max(WorldMin.X, WorldMax.X), FMath::Max(WorldMin.Y, WorldMax.Y));

	const FVector2f GridMaxWorld(
		Origin2D.X + static_cast<float>(GridWidth) * CellSize,
		Origin2D.Y + static_cast<float>(GridHeight) * CellSize);

	if (ActualMax.X < Origin2D.X || ActualMax.Y < Origin2D.Y || ActualMin.X > GridMaxWorld.X || ActualMin.Y > GridMaxWorld.Y)
	{
		return;
	}

	const float InvCellSize = (CellSize > KINDA_SMALL_NUMBER) ? (1.0f / CellSize) : 0.0f;
	const FIntPoint MinCell = WorldToCell(ActualMin);
	const FIntPoint MaxCell(
		(ActualMax.X > ActualMin.X) ? (FMath::CeilToInt((ActualMax.X - Origin2D.X) * InvCellSize) - 1) : MinCell.X,
		(ActualMax.Y > ActualMin.Y) ? (FMath::CeilToInt((ActualMax.Y - Origin2D.Y) * InvCellSize) - 1) : MinCell.Y);

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, GridHeight - 1);

	const uint8 PreserveMask = static_cast<uint8>(~FlagsToClear);

	for (int32 Y = ClampedMinY; Y <= ClampedMaxY; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = ClampedMinX; X <= ClampedMaxX; ++X)
		{
			FWSFBattleCell& Cell = Cells[RowOffset + X];
			Cell.ObstacleFlags = static_cast<uint8>((Cell.ObstacleFlags & PreserveMask) | FlagsToSet);
		}
	}
}

bool FWSFBattleField25D::RaycastHeightField25D(
	const FVector3f& Start3D,
	const FVector3f& End3D,
	float RidgeClearanceCm,
	uint8 BlockingObstacleMask,
	float& OutHitFraction,
	FIntPoint& OutBlockedCell) const
{
	OutHitFraction = 1.0f;
	OutBlockedCell = FIntPoint(INDEX_NONE, INDEX_NONE);

	if (!IsValidGrid())
	{
		return false;
	}

	const FVector2f StartXY(Start3D.X, Start3D.Y);
	const FVector2f EndXY(End3D.X, End3D.Y);
	const float SegmentLen2D = FVector2f::Distance(StartXY, EndXY);
	const float StepSize = FMath::Max(20.0f, CellSize * 0.45f);
	const int32 NumSamples = FMath::Clamp(FMath::CeilToInt(SegmentLen2D / StepSize), 1, 128);

	for (int32 SampleIdx = 1; SampleIdx <= NumSamples; ++SampleIdx)
	{
		const float Alpha = static_cast<float>(SampleIdx) / static_cast<float>(NumSamples);
		const FVector3f SamplePos = FMath::Lerp(Start3D, End3D, Alpha);
		const FVector2f SampleXY(SamplePos.X, SamplePos.Y);

		if (SamplePos.Z < (SampleGroundHeight(SampleXY) + RidgeClearanceCm))
		{
			OutHitFraction = Alpha;
			OutBlockedCell = WorldToCell(SampleXY);
			return true;
		}

		if (BlockingObstacleMask != 0)
		{
			const FIntPoint CellCoord = WorldToCell(SampleXY);
			if (IsValidCell(CellCoord) && (GetCell(CellCoord).ObstacleFlags & BlockingObstacleMask) != 0)
			{
				OutHitFraction = Alpha;
				OutBlockedCell = CellCoord;
				return true;
			}
		}
	}

	return false;
}

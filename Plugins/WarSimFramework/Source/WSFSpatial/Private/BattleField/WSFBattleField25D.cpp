// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFBattleField25D.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleField25D)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleField25D::Initialize(
	int32 InGridWidth,
	int32 InGridHeight,
	float InCellSize,
	FVector2f InOrigin2D,
	const FWSFBattleCell& DefaultCell)
{
	const int32 TotalCells = WSFGridDimensions::CheckedBattleCellCount(InGridWidth, InGridHeight);
	if (TotalCells == 0)
	{
		Reset();
		return;
	}
	GridWidth = InGridWidth;
	GridHeight = InGridHeight;
	CellSize = FMath::Max(1.0f, InCellSize);
	Origin2D = InOrigin2D;

	SurfaceKeys.Empty();
	SurfaceRecipes.Empty();
	Cells.Init(DefaultCell, TotalCells);
}

void FWSFBattleField25D::Reset()
{
	Cells.Reset();
	SurfaceKeys.Empty();
	SurfaceRecipes.Empty();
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

FVector2f FWSFBattleField25D::SampleSlopeGradient(FVector2f WorldPos2D) const
{
	if (!IsValidGrid())
	{
		return FVector2f::ZeroVector;
	}

	const float InvCellSize = 1.0f / CellSize;
	const float ContinuousX = ((WorldPos2D.X - Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Origin2D.Y) * InvCellSize) - 0.5f;

	// 将连续网格中心坐标钳制在有效内部差分面片范围内，使边缘格子也能取得平滑有限差分梯度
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

	if (DeltaX == 0 && DeltaY == 0)
	{
		return true;
	}

	const FWSFBattleCell& FromCell = Cells[FromY * GridWidth + FromX];
	const FWSFBattleCell& ToCell = Cells[ToY * GridWidth + ToX];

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

bool FWSFBattleField25D::DeformHeightCircle(
	FVector2f WorldCenter,
	float WorldRadius,
	float HeightDelta)
{
	if (!IsValidGrid() || WorldRadius <= KINDA_SMALL_NUMBER || FMath::IsNearlyZero(HeightDelta))
	{
		return false;
	}

	const FIntPoint MinCell = WorldToCell(WorldCenter - FVector2f(WorldRadius, WorldRadius));
	const FIntPoint MaxCell = WorldToCell(WorldCenter + FVector2f(WorldRadius, WorldRadius));

	if (MaxCell.X < 0 || MaxCell.Y < 0 || MinCell.X >= GridWidth || MinCell.Y >= GridHeight)
	{
		return false;
	}

	const int32 ClampedMinX = FMath::Clamp(MinCell.X, 0, GridWidth - 1);
	const int32 ClampedMaxX = FMath::Clamp(MaxCell.X, 0, GridWidth - 1);
	const int32 ClampedMinY = FMath::Clamp(MinCell.Y, 0, GridHeight - 1);
	const int32 ClampedMaxY = FMath::Clamp(MaxCell.Y, 0, GridHeight - 1);

	const float RadiusSq = WorldRadius * WorldRadius;
	const float InvRadius = 1.0f / WorldRadius;

	bool bAnyCellChanged = false;

	for (int32 Y = ClampedMinY; Y <= ClampedMaxY; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = ClampedMinX; X <= ClampedMaxX; ++X)
		{
			const FVector2f CellCenter = CellToWorldCenter(X, Y);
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

			FWSFBattleCell& Cell = Cells[RowOffset + X];
			Cell.BaseHeight += AppliedDelta;
			bAnyCellChanged = true;
		}
	}

	return bAnyCellChanged;
}

bool FWSFBattleField25D::RaycastHeightField25D(
	const FVector3f& Start3D,
	const FVector3f& End3D,
	float RidgeClearanceCm,
	float& OutHitFraction,
	FIntPoint& OutBlockedCell) const
{
	OutHitFraction = 1.0f;
	OutBlockedCell = FIntPoint(INDEX_NONE, INDEX_NONE);

	if (!IsValidGrid())
	{
		return false;
	}

	const FVector2f GridMin = Origin2D;
	const FVector2f GridMax(
		Origin2D.X + static_cast<float>(GridWidth) * CellSize,
		Origin2D.Y + static_cast<float>(GridHeight) * CellSize);

	const float DeltaX = End3D.X - Start3D.X;
	const float DeltaY = End3D.Y - Start3D.Y;

	// 第一步：使用二维 Slab 裁剪计算线段 [Start3D -> End3D] 进入与离开战场有效网格边界的参数区间 [TEnter, TExit]
	float TEnter = 0.0f;
	float TExit = 1.0f;

	auto ClipAxisSlab = [](float StartVal, float DeltaVal, float MinBound, float MaxBound, float& InOutTEnter, float& InOutTExit) -> bool
	{
		if (FMath::Abs(DeltaVal) <= 1.0e-6f)
		{
			return (StartVal >= MinBound) && (StartVal <= MaxBound);
		}
		const float InvDelta = 1.0f / DeltaVal;
		float T0 = (MinBound - StartVal) * InvDelta;
		float T1 = (MaxBound - StartVal) * InvDelta;
		if (T0 > T1)
		{
			const float Tmp = T0;
			T0 = T1;
			T1 = Tmp;
		}
		InOutTEnter = FMath::Max(InOutTEnter, T0);
		InOutTExit = FMath::Min(InOutTExit, T1);
		return InOutTEnter <= InOutTExit;
	};

	if (!ClipAxisSlab(Start3D.X, DeltaX, GridMin.X, GridMax.X, TEnter, TExit)
		|| !ClipAxisSlab(Start3D.Y, DeltaY, GridMin.Y, GridMax.Y, TEnter, TExit))
	{
		return false;
	}

	const float InvCellSize = 1.0f / CellSize;
	auto EvalSampleHeightBlocked = [&](float ParamT, FIntPoint FallbackCell) -> bool
	{
		const float ClampedT = FMath::Clamp(ParamT, 0.0f, 1.0f);
		const FVector3f Pos = FMath::Lerp(Start3D, End3D, ClampedT);
		const FVector2f PosXY(Pos.X, Pos.Y);
		if (Pos.Z < (SampleGroundHeight(PosXY) + RidgeClearanceCm))
		{
			OutHitFraction = ClampedT;
			const FIntPoint RawCell = WorldToCell(PosXY);
			OutBlockedCell = IsValidCell(RawCell) ? RawCell : FallbackCell;
			return true;
		}
		return false;
	};

	// 退化情况：纯垂直线段或极短二维投影线段（直接在所在单格内检测地表高程）
	if (FMath::Abs(DeltaX) <= 1.0e-5f && FMath::Abs(DeltaY) <= 1.0e-5f)
	{
		const FVector2f EnterXY(Start3D.X + TEnter * DeltaX, Start3D.Y + TEnter * DeltaY);
		const FIntPoint SingleCell(
			FMath::Clamp(FMath::FloorToInt((EnterXY.X - Origin2D.X) * InvCellSize), 0, GridWidth - 1),
			FMath::Clamp(FMath::FloorToInt((EnterXY.Y - Origin2D.Y) * InvCellSize), 0, GridHeight - 1));

		if ((TEnter > 0.0f && EvalSampleHeightBlocked(TEnter, SingleCell))
			|| EvalSampleHeightBlocked(TExit, SingleCell))
		{
			return true;
		}
		return false;
	}

	// 第二步：Amanatides & Woo 精确 2D 网格 DDA 体素遍历（保证射线路径穿过的每一个格子 100% 不漏检山脊棱线）
	const int32 StepX = (DeltaX > 1.0e-6f) ? 1 : ((DeltaX < -1.0e-6f) ? -1 : 0);
	const int32 StepY = (DeltaY > 1.0e-6f) ? 1 : ((DeltaY < -1.0e-6f) ? -1 : 0);

	const float ProbeX = Start3D.X + TEnter * DeltaX + static_cast<float>(StepX) * 1.0e-4f;
	const float ProbeY = Start3D.Y + TEnter * DeltaY + static_cast<float>(StepY) * 1.0e-4f;

	int32 CellX = FMath::Clamp(FMath::FloorToInt((ProbeX - Origin2D.X) * InvCellSize), 0, GridWidth - 1);
	int32 CellY = FMath::Clamp(FMath::FloorToInt((ProbeY - Origin2D.Y) * InvCellSize), 0, GridHeight - 1);

	float TMaxX = 1.0e30f;
	float TDeltaX = 1.0e30f;
	if (StepX != 0)
	{
		const float NextGridLineX = Origin2D.X + static_cast<float>(StepX > 0 ? (CellX + 1) : CellX) * CellSize;
		TMaxX = FMath::Max(TEnter, (NextGridLineX - Start3D.X) / DeltaX);
		TDeltaX = CellSize / FMath::Abs(DeltaX);
	}

	float TMaxY = 1.0e30f;
	float TDeltaY = 1.0e30f;
	if (StepY != 0)
	{
		const float NextGridLineY = Origin2D.Y + static_cast<float>(StepY > 0 ? (CellY + 1) : CellY) * CellSize;
		TMaxY = FMath::Max(TEnter, (NextGridLineY - Start3D.Y) / DeltaY);
		TDeltaY = CellSize / FMath::Abs(DeltaY);
	}

	float TCellIn = TEnter;
	const int32 MaxDDASteps = GridWidth + GridHeight + 4;

	for (int32 StepCount = 0; StepCount < MaxDDASteps; ++StepCount)
	{
		if (!IsValidCell(CellX, CellY))
		{
			break;
		}

		const float TNextBoundary = FMath::Min(TMaxX, TMaxY);
		const float TCellOut = FMath::Min(TNextBoundary, TExit);
		const FIntPoint CurrCellCoord(CellX, CellY);

		if (TCellOut > TCellIn + 1.0e-6f)
		{
			if (TCellIn > 0.0f && EvalSampleHeightBlocked(TCellIn, CurrCellCoord))
			{
				return true;
			}
			if (EvalSampleHeightBlocked(0.5f * (TCellIn + TCellOut), CurrCellCoord))
			{
				return true;
			}
			if (TCellOut < 1.0f && EvalSampleHeightBlocked(TCellOut, CurrCellCoord))
			{
				return true;
			}
		}

		if (TNextBoundary >= TExit - 1.0e-6f)
		{
			break;
		}

		TCellIn = TNextBoundary;

		const float TieEpsilon = 1.0e-6f;
		if (TMaxX < TMaxY - TieEpsilon)
		{
			CellX += StepX;
			TMaxX += TDeltaX;
		}
		else if (TMaxY < TMaxX - TieEpsilon)
		{
			CellY += StepY;
			TMaxY += TDeltaY;
		}
		else
		{
			// 射线精确穿过网格对角顶点：同步推进 X/Y 并顺带校验两侧共享格中心高程，杜绝穿过对角山脊缝隙
			const int32 SideAX = CellX + StepX;
			const int32 SideAY = CellY;
			const int32 SideBX = CellX;
			const int32 SideBY = CellY + StepY;

			if (IsValidCell(SideAX, SideAY) && IsValidCell(SideBX, SideBY))
			{
				const FVector3f VertexPos = FMath::Lerp(Start3D, End3D, FMath::Clamp(TNextBoundary, 0.0f, 1.0f));
				const float PeakCornerGround = FMath::Max(GetCell(SideAX, SideAY).BaseHeight, GetCell(SideBX, SideBY).BaseHeight);
				if (VertexPos.Z < (PeakCornerGround + RidgeClearanceCm))
				{
					OutHitFraction = FMath::Clamp(TNextBoundary, 0.0f, 1.0f);
					OutBlockedCell = (GetCell(SideAX, SideAY).BaseHeight >= GetCell(SideBX, SideBY).BaseHeight)
						? FIntPoint(SideAX, SideAY)
						: FIntPoint(SideBX, SideBY);
					return true;
				}
			}

			CellX += StepX;
			CellY += StepY;
			TMaxX += TDeltaX;
			TMaxY += TDeltaY;
		}
	}

	return false;
}

void FWSFBattleField25D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(GridWidth);
	Checksum.AddInt32(GridHeight);
	Checksum.AddFloat(CellSize);
	Checksum.AddVector2f(Origin2D);
	Checksum.AddInt32(Cells.Num());
	for (const FWSFBattleCell& Cell : Cells)
	{
		Cell.AppendChecksum(Checksum);
	}
	// 纯图不写入新增字段，保留旧战局指纹。混合图同时核对各格映射和配方本身。
	if (!SurfaceKeys.IsEmpty() || !SurfaceRecipes.IsEmpty())
	{
		Checksum.AddInt32(SurfaceKeys.Num());
		for (int32 I = 0; I < SurfaceKeys.Num(); ++I)
		{
			Checksum.AddUInt16(Cells.IsValidIndex(I) ? SurfaceKey(I) : SurfaceKeys[I]);
		}
		Checksum.AddInt32(SurfaceRecipes.Num());
		for (const FWSFSurfaceRecipe& Recipe : SurfaceRecipes)
		{
			Checksum.AddUInt8(Recipe.Count);
			Checksum.AddBytes(Recipe.Slots, sizeof(Recipe.Slots));
			Checksum.AddBytes(Recipe.Weights, sizeof(Recipe.Weights));
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "Navigation/WSFFlowField25D.h"
#include "HAL/UnrealMemory.h"

void FWSFFlowField25D::ReserveForGrid(int32 InGridWidth, int32 InGridHeight)
{
	const int32 SafeWidth = FMath::Max(0, InGridWidth);
	const int32 SafeHeight = FMath::Max(0, InGridHeight);
	const int32 TotalCells = SafeWidth * SafeHeight;

	IntegrationCost.Reserve(TotalCells);
	FlowVectors.Reserve(TotalCells);
	OpenHeapCellIndices.Reserve(TotalCells);
	CellHeapPositions.Reserve(TotalCells);
}

void FWSFFlowField25D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	IntegrationCost.Reset();
	FlowVectors.Reset();
	OpenHeapCellIndices.Reset();
	CellHeapPositions.Reset();
}

float FWSFFlowField25D::EvaluateCellBaseCostMultiplier(
	const FWSFBattleCell& Cell,
	int32 CellIndex,
	const FWSFFlowFieldCostParams& CostParams,
	bool& bOutPassable)
{
	if (Cell.IsBlocked())
	{
		bOutPassable = false;
		return UnreachableCost;
	}

	float CostMultiplier = 1.0f;
	const int32 PaletteIdx = static_cast<int32>(Cell.TerrainPaletteIndex);
	if (!CostParams.PaletteTraversalCosts.IsEmpty() && PaletteIdx < CostParams.PaletteTraversalCosts.Num())
	{
		CostMultiplier = CostParams.PaletteTraversalCosts[PaletteIdx];
		if (CostMultiplier <= 0.0f)
		{
			bOutPassable = false;
			return UnreachableCost;
		}
	}

	// Liquid water depth passability & wading penalty (SolidSurfaceBridge such as frozen ice/pontoon bypasses liquid wading).
	if (Cell.HasLiquidWater())
	{
		if (!CostParams.bAllowDeepWater && Cell.WaterDepth >= CostParams.DeepWaterThreshold)
		{
			bOutPassable = false;
			return UnreachableCost;
		}

		if (CostParams.DeepWaterThreshold > KINDA_SMALL_NUMBER)
		{
			const float WadingRatio = FMath::Clamp(Cell.WaterDepth / CostParams.DeepWaterThreshold, 0.0f, 2.0f);
			CostMultiplier += WadingRatio;
		}
	}

	if (CellIndex >= 0 && CellIndex < CostParams.ExternalCellCostPenalties.Num())
	{
		const float ExtraPenalty = CostParams.ExternalCellCostPenalties[CellIndex];
		if (ExtraPenalty > 0.0f)
		{
			CostMultiplier += ExtraPenalty;
		}
	}

	bOutPassable = true;
	return CostMultiplier;
}

void FWSFFlowField25D::GenerateFlowField(
	const FWSFBattleField25D& Field,
	TConstArrayView<FIntPoint> GoalCells,
	const FWSFFlowFieldCostParams& CostParams)
{
	if (!Field.IsValidGrid())
	{
		Reset();
		return;
	}

	GridWidth = Field.GridWidth;
	GridHeight = Field.GridHeight;
	const int32 NumCells = GridWidth * GridHeight;

	IntegrationCost.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FlowVectors.SetNumUninitialized(NumCells, EAllowShrinking::No);
	CellHeapPositions.SetNumUninitialized(NumCells, EAllowShrinking::No);
	OpenHeapCellIndices.Reset();
	OpenHeapCellIndices.Reserve(NumCells);

	static_assert(HeapPosNotVisited == -1, "Memset 0xFF assumes HeapPosNotVisited == -1");
	FMemory::Memset(CellHeapPositions.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(NumCells));
	FMemory::Memzero(FlowVectors.GetData(), sizeof(FVector2f) * static_cast<SIZE_T>(NumCells));

	float* RESTRICT CostData = IntegrationCost.GetData();
	for (int32 Index = 0; Index < NumCells; ++Index)
	{
		CostData[Index] = UnreachableCost;
	}

	if (GoalCells.IsEmpty())
	{
		return;
	}

	const FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();

	// Seed valid passable goal cells at cost 0.
	for (const FIntPoint& GoalCoord : GoalCells)
	{
		if (!Field.IsValidCell(GoalCoord))
		{
			continue;
		}

		const int32 GoalIndex = Field.GetCellIndex(GoalCoord);
		if (CostData[GoalIndex] == 0.0f)
		{
			continue;
		}

		bool bGoalPassable = false;
		EvaluateCellBaseCostMultiplier(CellData[GoalIndex], GoalIndex, CostParams, bGoalPassable);
		if (!bGoalPassable)
		{
			continue;
		}

		CostData[GoalIndex] = 0.0f;
		HeapPushOrDecreaseKey(GoalIndex);
	}

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	static constexpr float NeighborStepDist[8] =
	{
		1.0f, 1.0f, 1.0f, 1.0f,
		1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f
	};

	const float InvCellSize = 1.0f / Field.CellSize;
	int32* RESTRICT HeapPosData = CellHeapPositions.GetData();

	// Backwards 8-neighbor Dijkstra wave propagation from GoalCells outward.
	while (OpenHeapCellIndices.Num() > 0)
	{
		const int32 CurrIndex = HeapPopMin();
		HeapPosData[CurrIndex] = HeapPosClosed;

		const float CurrCost = CostData[CurrIndex];
		const int32 CurrX = CurrIndex % GridWidth;
		const int32 CurrY = CurrIndex / GridWidth;
		const FWSFBattleCell& CurrCell = CellData[CurrIndex];
		bool bCurrPassableDummy = true;
		const float CurrBaseMultiplier = EvaluateCellBaseCostMultiplier(CurrCell, CurrIndex, CostParams, bCurrPassableDummy);

		for (int32 Dir = 0; Dir < 8; ++Dir)
		{
			const int32 DX = NeighborDX[Dir];
			const int32 DY = NeighborDY[Dir];
			const int32 NX = CurrX + DX;
			const int32 NY = CurrY + DY;

			if (NX < 0 || NX >= GridWidth || NY < 0 || NY >= GridHeight)
			{
				continue;
			}

			const int32 NeighborIndex = NY * GridWidth + NX;
			if (HeapPosData[NeighborIndex] == HeapPosClosed)
			{
				continue;
			}

			const FWSFBattleCell& NeighborCell = CellData[NeighborIndex];
			bool bNeighborPassable = false;
			const float NeighborBaseMultiplier = EvaluateCellBaseCostMultiplier(NeighborCell, NeighborIndex, CostParams, bNeighborPassable);
			if (!bNeighborPassable)
			{
				continue;
			}

			// Agent walks FROM Neighbor (NX, NY) TO Curr (CurrX, CurrY).
			if (!Field.CanTraverseBetweenAdjacentCells(NX, NY, CurrX, CurrY, CostParams.MaxClimbHeightDelta))
			{
				continue;
			}

			// Prevent diagonal corner-cutting across blocked, deep-water, impassable-terrain, or cliff-separated flanking orthogonal cells.
			if (Dir >= 4)
			{
				const int32 FlankAX = CurrX + DX;
				const int32 FlankAY = CurrY;
				const int32 FlankBX = CurrX;
				const int32 FlankBY = CurrY + DY;

				const int32 FlankAIdx = FlankAY * GridWidth + FlankAX;
				const int32 FlankBIdx = FlankBY * GridWidth + FlankBX;
				bool bFlankAPassable = false;
				bool bFlankBPassable = false;
				EvaluateCellBaseCostMultiplier(CellData[FlankAIdx], FlankAIdx, CostParams, bFlankAPassable);
				EvaluateCellBaseCostMultiplier(CellData[FlankBIdx], FlankBIdx, CostParams, bFlankBPassable);

				if (!bFlankAPassable || !bFlankBPassable
					|| !Field.CanTraverseBetweenAdjacentCells(NX, NY, FlankAX, FlankAY, CostParams.MaxClimbHeightDelta)
					|| !Field.CanTraverseBetweenAdjacentCells(FlankAX, FlankAY, CurrX, CurrY, CostParams.MaxClimbHeightDelta)
					|| !Field.CanTraverseBetweenAdjacentCells(NX, NY, FlankBX, FlankBY, CostParams.MaxClimbHeightDelta)
					|| !Field.CanTraverseBetweenAdjacentCells(FlankBX, FlankBY, CurrX, CurrY, CostParams.MaxClimbHeightDelta))
				{
					continue;
				}
			}

			const float StepCellsDist = NeighborStepDist[Dir];

			// Uphill slope penalty when agent climbs from NeighborCell up onto CurrCell.
			float SlopePenalty = 0.0f;
			const float HeightGain = CurrCell.BaseHeight - NeighborCell.BaseHeight;
			if (HeightGain > 0.0f && CostParams.UphillSlopePenaltyScale > 0.0f)
			{
				const float SlopeRiseOverRun = (HeightGain * InvCellSize) / StepCellsDist;
				SlopePenalty = SlopeRiseOverRun * CostParams.UphillSlopePenaltyScale;
			}

			const float StepCost = StepCellsDist * (0.5f * (CurrBaseMultiplier + NeighborBaseMultiplier) + SlopePenalty);
			const float CandidateCost = CurrCost + StepCost;

			if (CandidateCost < CostData[NeighborIndex])
			{
				CostData[NeighborIndex] = CandidateCost;
				HeapPushOrDecreaseKey(NeighborIndex);
			}
		}
	}

	// Compute normalized 2D steering FlowVectors pointing down the integration gradient.
	const float ReachableThreshold = UnreachableCost * 0.5f;
	FVector2f* RESTRICT FlowData = FlowVectors.GetData();

	for (int32 Y = 0; Y < GridHeight; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = 0; X < GridWidth; ++X)
		{
			const int32 CenterIndex = RowOffset + X;
			const float CenterCost = CostData[CenterIndex];

			// Goal cells (Cost == 0) and unreachable/blocked cells emit zero steering vector.
			if (CenterCost <= 0.0f || CenterCost >= ReachableThreshold)
			{
				FlowData[CenterIndex] = FVector2f::ZeroVector;
				continue;
			}

			auto EvalOrthoNeighbor = [&](int32 OrthoX, int32 OrthoY, bool& bOutTraversable) -> float
			{
				if (OrthoX < 0 || OrthoX >= GridWidth || OrthoY < 0 || OrthoY >= GridHeight)
				{
					bOutTraversable = false;
					return CenterCost;
				}
				const int32 OrthoIndex = OrthoY * GridWidth + OrthoX;
				const float OrthoCost = CostData[OrthoIndex];
				if (OrthoCost >= ReachableThreshold
					|| !Field.CanTraverseBetweenAdjacentCells(X, Y, OrthoX, OrthoY, CostParams.MaxClimbHeightDelta))
				{
					bOutTraversable = false;
					return CenterCost;
				}
				bOutTraversable = true;
				return OrthoCost;
			};

			bool bCanRight = false;
			bool bCanLeft = false;
			bool bCanUp = false;
			bool bCanDown = false;

			const float RightCost = EvalOrthoNeighbor(X + 1, Y, bCanRight);
			const float LeftCost = EvalOrthoNeighbor(X - 1, Y, bCanLeft);
			const float UpCost = EvalOrthoNeighbor(X, Y + 1, bCanUp);
			const float DownCost = EvalOrthoNeighbor(X, Y - 1, bCanDown);

			float GradX = LeftCost - RightCost;
			float GradY = DownCost - UpCost;

			// Wall-safe directional clamp: never push into an untraversable orthogonal neighbor.
			if (!bCanRight && GradX > 0.0f) { GradX = 0.0f; }
			if (!bCanLeft  && GradX < 0.0f) { GradX = 0.0f; }
			if (!bCanUp    && GradY > 0.0f) { GradY = 0.0f; }
			if (!bCanDown  && GradY < 0.0f) { GradY = 0.0f; }

			// Also find the steepest valid 8-neighbor descent (handling diagonal-only exits or local saddles).
			float BestDescentDelta = 0.0f;
			FVector2f BestNeighborDir = FVector2f::ZeroVector;

			for (int32 Dir = 0; Dir < 8; ++Dir)
			{
				const int32 DX = NeighborDX[Dir];
				const int32 DY = NeighborDY[Dir];
				const int32 NX = X + DX;
				const int32 NY = Y + DY;
				if (NX < 0 || NX >= GridWidth || NY < 0 || NY >= GridHeight)
				{
					continue;
				}

				const int32 NeighborIndex = NY * GridWidth + NX;
				const float NeighborCost = CostData[NeighborIndex];
				if (NeighborCost >= CenterCost)
				{
					continue;
				}

				if (!Field.CanTraverseBetweenAdjacentCells(X, Y, NX, NY, CostParams.MaxClimbHeightDelta))
				{
					continue;
				}

				if (Dir >= 4)
				{
					const int32 FlankAX = X + DX;
					const int32 FlankAY = Y;
					const int32 FlankBX = X;
					const int32 FlankBY = Y + DY;
					const int32 FlankAIndex = FlankAY * GridWidth + FlankAX;
					const int32 FlankBIndex = FlankBY * GridWidth + FlankBX;

					if (CostData[FlankAIndex] >= ReachableThreshold || CostData[FlankBIndex] >= ReachableThreshold
						|| !Field.CanTraverseBetweenAdjacentCells(X, Y, FlankAX, FlankAY, CostParams.MaxClimbHeightDelta)
						|| !Field.CanTraverseBetweenAdjacentCells(FlankAX, FlankAY, NX, NY, CostParams.MaxClimbHeightDelta)
						|| !Field.CanTraverseBetweenAdjacentCells(X, Y, FlankBX, FlankBY, CostParams.MaxClimbHeightDelta)
						|| !Field.CanTraverseBetweenAdjacentCells(FlankBX, FlankBY, NX, NY, CostParams.MaxClimbHeightDelta))
					{
						continue;
					}
				}

				const float InvDist = 1.0f / NeighborStepDist[Dir];
				const float DescentRate = (CenterCost - NeighborCost) * InvDist;
				if (DescentRate > BestDescentDelta)
				{
					BestDescentDelta = DescentRate;
					BestNeighborDir = FVector2f(static_cast<float>(DX) * InvDist, static_cast<float>(DY) * InvDist);
				}
			}

			FVector2f Steering(GradX, GradY);
			const float SteeringLenSq = Steering.SizeSquared();
			if (SteeringLenSq > KINDA_SMALL_NUMBER && (BestDescentDelta <= 0.0f || FVector2f::DotProduct(Steering, BestNeighborDir) > 0.0f))
			{
				FlowData[CenterIndex] = Steering * FMath::InvSqrt(SteeringLenSq);
			}
			else
			{
				FlowData[CenterIndex] = BestNeighborDir;
			}
		}
	}
}

FVector2f FWSFFlowField25D::SampleFlowVector(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const
{
	if (!IsValidForField(Field))
	{
		return FVector2f::ZeroVector;
	}

	const float InvCellSize = 1.0f / Field.CellSize;
	const float ContinuousX = ((WorldPos2D.X - Field.Origin2D.X) * InvCellSize) - 0.5f;
	const float ContinuousY = ((WorldPos2D.Y - Field.Origin2D.Y) * InvCellSize) - 0.5f;

	const int32 RawX0 = FMath::FloorToInt(ContinuousX);
	const int32 RawY0 = FMath::FloorToInt(ContinuousY);

	const float FracX = FMath::Clamp(ContinuousX - static_cast<float>(RawX0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ContinuousY - static_cast<float>(RawY0), 0.0f, 1.0f);

	const int32 X0 = FMath::Clamp(RawX0, 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(RawX0 + 1, 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(RawY0, 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(RawY0 + 1, 0, GridHeight - 1);

	const int32 Indices[4] =
	{
		Y0 * GridWidth + X0,
		Y0 * GridWidth + X1,
		Y1 * GridWidth + X0,
		Y1 * GridWidth + X1
	};

	const float Weights[4] =
	{
		(1.0f - FracX) * (1.0f - FracY),
		FracX * (1.0f - FracY),
		(1.0f - FracX) * FracY,
		FracX * FracY
	};

	const FIntPoint ContainingCell = Field.WorldToCell(WorldPos2D);
	const int32 ClampedX = FMath::Clamp(ContainingCell.X, 0, GridWidth - 1);
	const int32 ClampedY = FMath::Clamp(ContainingCell.Y, 0, GridHeight - 1);
	const FWSFBattleCell& RefCell = Field.Cells[ClampedY * GridWidth + ClampedX];

	const float ReachableThreshold = UnreachableCost * 0.5f;
	FVector2f Blended = FVector2f::ZeroVector;
	float TotalWeight = 0.0f;

	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const int32 CellIdx = Indices[Corner];
		const FWSFBattleCell& CornerCell = Field.Cells[CellIdx];
		const bool bCliffCompatible = (CornerCell.CliffLevel == RefCell.CliffLevel) || RefCell.bIsRamp || CornerCell.bIsRamp;
		if (bCliffCompatible && IntegrationCost[CellIdx] < ReachableThreshold)
		{
			Blended += FlowVectors[CellIdx] * Weights[Corner];
			TotalWeight += Weights[Corner];
		}
	}

	if (TotalWeight > KINDA_SMALL_NUMBER)
	{
		const float LenSq = Blended.SizeSquared();
		if (LenSq > KINDA_SMALL_NUMBER)
		{
			return Blended * FMath::InvSqrt(LenSq);
		}
	}

	return FlowVectors[ClampedY * GridWidth + ClampedX];
}

void FWSFFlowField25D::HeapPushOrDecreaseKey(int32 CellIndex)
{
	const int32 ExistingSlot = CellHeapPositions[CellIndex];
	if (ExistingSlot >= 0)
	{
		HeapSiftUp(ExistingSlot);
	}
	else
	{
		const int32 NewSlot = OpenHeapCellIndices.Add(CellIndex);
		CellHeapPositions[CellIndex] = NewSlot;
		HeapSiftUp(NewSlot);
	}
}

int32 FWSFFlowField25D::HeapPopMin()
{
	checkSlow(OpenHeapCellIndices.Num() > 0);

	const int32 MinCellIndex = OpenHeapCellIndices[0];
	const int32 LastSlot = OpenHeapCellIndices.Num() - 1;

	if (LastSlot > 0)
	{
		const int32 MovedCellIndex = OpenHeapCellIndices[LastSlot];
		OpenHeapCellIndices[0] = MovedCellIndex;
		CellHeapPositions[MovedCellIndex] = 0;
		OpenHeapCellIndices.Pop(EAllowShrinking::No);
		HeapSiftDown(0);
	}
	else
	{
		OpenHeapCellIndices.Pop(EAllowShrinking::No);
	}

	CellHeapPositions[MinCellIndex] = HeapPosClosed;
	return MinCellIndex;
}

void FWSFFlowField25D::HeapSiftUp(int32 HeapSlot)
{
	int32* RESTRICT HeapData = OpenHeapCellIndices.GetData();
	int32* RESTRICT PosData = CellHeapPositions.GetData();
	const float* RESTRICT CostData = IntegrationCost.GetData();

	const int32 MovingCell = HeapData[HeapSlot];
	const float MovingCost = CostData[MovingCell];

	int32 CurrentSlot = HeapSlot;
	while (CurrentSlot > 0)
	{
		const int32 ParentSlot = (CurrentSlot - 1) >> 1;
		const int32 ParentCell = HeapData[ParentSlot];
		if (MovingCost >= CostData[ParentCell])
		{
			break;
		}

		HeapData[CurrentSlot] = ParentCell;
		PosData[ParentCell] = CurrentSlot;
		CurrentSlot = ParentSlot;
	}

	HeapData[CurrentSlot] = MovingCell;
	PosData[MovingCell] = CurrentSlot;
}

void FWSFFlowField25D::HeapSiftDown(int32 HeapSlot)
{
	const int32 HeapCount = OpenHeapCellIndices.Num();
	int32* RESTRICT HeapData = OpenHeapCellIndices.GetData();
	int32* RESTRICT PosData = CellHeapPositions.GetData();
	const float* RESTRICT CostData = IntegrationCost.GetData();

	const int32 MovingCell = HeapData[HeapSlot];
	const float MovingCost = CostData[MovingCell];

	int32 CurrentSlot = HeapSlot;
	for (;;)
	{
		const int32 LeftChild = (CurrentSlot << 1) + 1;
		if (LeftChild >= HeapCount)
		{
			break;
		}

		int32 BestChild = LeftChild;
		const int32 RightChild = LeftChild + 1;
		if (RightChild < HeapCount && CostData[HeapData[RightChild]] < CostData[HeapData[LeftChild]])
		{
			BestChild = RightChild;
		}

		const int32 BestChildCell = HeapData[BestChild];
		if (MovingCost <= CostData[BestChildCell])
		{
			break;
		}

		HeapData[CurrentSlot] = BestChildCell;
		PosData[BestChildCell] = CurrentSlot;
		CurrentSlot = BestChild;
	}

	HeapData[CurrentSlot] = MovingCell;
	PosData[MovingCell] = CurrentSlot;
}

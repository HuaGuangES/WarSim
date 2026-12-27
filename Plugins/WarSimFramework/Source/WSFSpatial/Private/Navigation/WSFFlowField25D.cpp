// Copyright WarSim Team. All Rights Reserved.

#include "Navigation/WSFFlowField25D.h"

#include "BattleField/WSFObstacleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFFlowFieldInternal
{
	/** 格心净空和转向扫掠共用同一套体型，代价视图仅在本次流场生成期间有效。 */
	FORCEINLINE FWSFMovementBodySpec MakeFlowProbe(const FWSFFlowFieldCostParams& Params)
	{
		FWSFMovementBodySpec Probe;
		Probe.Radius = FMath::Max(0.0f, Params.ObstacleProbeRadius);
		Probe.BottomClearance = Params.UnitBottomClearance;
		Probe.BodyHeight = Params.UnitBodyHeight;
		Probe.BlockingLayerMask = Params.ObstacleBlockingLayerMask;
		Probe.MaxClimbHeightDelta = Params.MaxClimbHeightDelta;
		Probe.TerrainCostProfile = &Params.TerrainCosts;
		return Probe;
	}

	/**
	 * 二叉堆严格全序比较：优先按积分代价升序；当积分代价完全相等时，严格按网格线性下标 CellIndex 升序决胜，
	 * 彻底消除堆元素交换历史引起的跨帧/跨端平局弹出顺序差异。
	 */
	FORCEINLINE bool IsCellLowerCost(const float* RESTRICT CostData, int32 CellA, int32 CellB)
	{
		const float CostA = CostData[CellA];
		const float CostB = CostData[CellB];
		return (CostA != CostB) ? (CostA < CostB) : (CellA < CellB);
	}

	/** 严格 IEEE-754 确定性二维向量归一化（禁用依赖平台近似指令的 FMath::InvSqrt）。 */
	FORCEINLINE FVector2f NormalizeDeterministic2D(FVector2f Vec)
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= KINDA_SMALL_NUMBER)
		{
			return FVector2f::ZeroVector;
		}
		const float InvLen = 1.0f / FMath::Sqrt(LenSq);
		return Vec * InvLen;
	}
}

void FWSFFlowField25D::ReserveForGrid(int32 InGridWidth, int32 InGridHeight)
{
	const int32 TotalCells = WSFGridDimensions::CheckedBattleCellCount(InGridWidth, InGridHeight);

	IntegrationCost.Reserve(TotalCells);
	FlowVectors.Reserve(TotalCells);
	OpenHeapCellIndices.Reserve(TotalCells);
	CellHeapPositions.Reserve(TotalCells);
	ScratchSingleCellCosts.Reserve(TotalCells);
	ScratchFootprintCosts.Reserve(TotalCells);
}

void FWSFFlowField25D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	ActiveClearanceCells = 1;
	ActiveMaxClimbHeightDelta = 150.0f;
	ActivePaletteClimbScales.Reset();
	IntegrationCost.Reset();
	FlowVectors.Reset();
	OpenHeapCellIndices.Reset();
	CellHeapPositions.Reset();
	ScratchSingleCellCosts.Reset();
	ScratchFootprintCosts.Reset();
	ScratchShapeNeighbors.Reset();
}

float FWSFFlowField25D::EvaluateCellBaseCostMultiplier(
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY,
	const FWSFFlowFieldCostParams& CostParams,
	bool& bOutPassable)
{
	const int32 CellIndex = CellY * Field.GridWidth + CellX;

	// 半径不超过半格时，格心圆盘至多与格边相切，只需额外检查亚格障碍。
	// 较大的圆盘还可能侵入邻格的禁行地表、坡边或地图外部，须按实际移动规则判定。
	if (const FWSFObstacleField25D* Obstacles = CostParams.ObstacleField)
	{
		const bool bBlocked = CostParams.ObstacleProbeRadius > 0.5f * Field.CellSize
			? !Obstacles->IsFree(Field, Field.CellToWorldCenter(CellX, CellY), WSFFlowFieldInternal::MakeFlowProbe(CostParams))
			: Obstacles->IsCellCenterBlockedByShapes(Field, CellX, CellY, CostParams.ObstacleProbeRadius,
				CostParams.UnitBottomClearance, CostParams.UnitBodyHeight, CostParams.ObstacleBlockingLayerMask);
		if (bBlocked)
		{
			bOutPassable = false;
			return UnreachableCost;
		}
	}

	// 委托共享纯空间地形代价契约求值（静动态禁行与地形倍率）。
	return CostParams.TerrainCosts.EvaluateCellCost(Field, CellIndex, bOutPassable);
}

void FWSFFlowField25D::ComputeTrueClearanceMap(
	const FWSFBattleField25D& Field,
	const FWSFFlowFieldCostParams& CostParams,
	int32 MaxClearance,
	TArray<uint8>& OutCellClearance)
{
	if (!Field.IsValidGrid())
	{
		OutCellClearance.Reset();
		return;
	}

	const int32 Width = Field.GridWidth;
	const int32 Height = Field.GridHeight;
	const int32 NumCells = Width * Height;
	const uint8 ClampedCap = static_cast<uint8>(FMath::Clamp(MaxClearance, 1, 255));

	OutCellClearance.SetNumZeroed(NumCells);
	const FWSFBattleCell* RESTRICT CellData = Field.Cells.GetData();
	uint8* RESTRICT ClearData = OutCellClearance.GetData();

	// 自右下向左上 O(NumCells) 扫描计算每个锚点格可容纳的最大连通无悬崖割裂正方形尺寸
	for (int32 Y = Height - 1; Y >= 0; --Y)
	{
		for (int32 X = Width - 1; X >= 0; --X)
		{
			const int32 Idx = Y * Width + X;
			bool bPassable = false;
			EvaluateCellBaseCostMultiplier(Field, X, Y, CostParams, bPassable);
			if (!bPassable)
			{
				ClearData[Idx] = 0;
				continue;
			}

			uint8 BestK = 1;
			if (X + 1 < Width && Y + 1 < Height && ClampedCap > 1)
			{
				const uint8 RightK = ClearData[Idx + 1];
				const uint8 DownK = ClearData[(Y + 1) * Width + X];
				const uint8 DiagK = ClearData[(Y + 1) * Width + (X + 1)];
				const uint8 CandidateExtra = FMath::Min3(RightK, DownK, DiagK);

				if (CandidateExtra > 0
					&& CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, X, Y, X + 1, Y, CostParams.MaxClimbHeightDelta)
					&& CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, X, Y, X, Y + 1, CostParams.MaxClimbHeightDelta))
				{
					// 验证新增首行与首列的内部连通性，防止陡坡台阶在 KxK 方块内部发生断层割裂
					uint8 VerifiedExtra = 0;
					for (uint8 Step = 1; Step <= CandidateExtra && (1 + Step) <= ClampedCap; ++Step)
					{
						if (!CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, X + Step - 1, Y, X + Step, Y, CostParams.MaxClimbHeightDelta)
							|| !CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, X, Y + Step - 1, X, Y + Step, CostParams.MaxClimbHeightDelta)
							|| !CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, X + Step, Y, X + Step, Y + 1, CostParams.MaxClimbHeightDelta)
							|| !CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, X, Y + Step, X + 1, Y + Step, CostParams.MaxClimbHeightDelta))
						{
							break;
						}
						VerifiedExtra = Step;
					}
					BestK = static_cast<uint8>(1 + VerifiedExtra);
				}
			}

			ClearData[Idx] = FMath::Min(BestK, ClampedCap);
		}
	}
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
	ActiveClearanceCells = FMath::Clamp(CostParams.RequiredClearanceCells, 1, FMath::Max(1, FMath::Min(GridWidth, GridHeight)));
	ActiveMaxClimbHeightDelta = CostParams.MaxClimbHeightDelta;
	if (!CostParams.TerrainCosts.PaletteMaxClimbScales.IsEmpty())
	{
		const int32 NumScales = CostParams.TerrainCosts.PaletteMaxClimbScales.Num();
		ActivePaletteClimbScales.SetNumUninitialized(NumScales, EAllowShrinking::No);
		FMemory::Memcpy(ActivePaletteClimbScales.GetData(), CostParams.TerrainCosts.PaletteMaxClimbScales.GetData(), sizeof(float) * static_cast<SIZE_T>(NumScales));
	}
	else
	{
		ActivePaletteClimbScales.Reset();
	}
	const int32 ClearanceK = ActiveClearanceCells;
	const int32 NumCells = GridWidth * GridHeight;
	const float ReachableThreshold = UnreachableCost * 0.5f;

	IntegrationCost.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FlowVectors.SetNumUninitialized(NumCells, EAllowShrinking::No);
	CellHeapPositions.SetNumUninitialized(NumCells, EAllowShrinking::No);
	ScratchSingleCellCosts.SetNumUninitialized(NumCells, EAllowShrinking::No);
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
	float* RESTRICT SingleCosts = ScratchSingleCellCosts.GetData();

	// 第一阶段：单趟线性预计算所有单格的基础行动代价（消除 Dijkstra 8 邻域扩张中的重复求值）
	for (int32 CY = 0; CY < GridHeight; ++CY)
	{
		const int32 RowOffset = CY * GridWidth;
		for (int32 CX = 0; CX < GridWidth; ++CX)
		{
			bool bPassable = false;
			SingleCosts[RowOffset + CX] = EvaluateCellBaseCostMultiplier(Field, CX, CY, CostParams, bPassable);
		}
	}

	// 第二阶段：当 ClearanceK > 1 时，聚合计算每个锚点 (FX, FY) 对应的 KxK 足迹代价（足迹内所有格均可达且无内部悬崖断层，代价取足迹内最慢格）
	const float* RESTRICT ActiveFootprintCosts = SingleCosts;
	if (ClearanceK > 1)
	{
		ScratchFootprintCosts.SetNumUninitialized(NumCells, EAllowShrinking::No);
		float* RESTRICT FootCosts = ScratchFootprintCosts.GetData();

		for (int32 FY = 0; FY < GridHeight; ++FY)
		{
			const int32 RowOffset = FY * GridWidth;
			for (int32 FX = 0; FX < GridWidth; ++FX)
			{
				const int32 AnchorIdx = RowOffset + FX;
				if (FX + ClearanceK > GridWidth || FY + ClearanceK > GridHeight)
				{
					FootCosts[AnchorIdx] = UnreachableCost;
					continue;
				}

				bool bFootprintValid = true;
				float MaxSubCellCost = 0.0f;

				for (int32 SubY = 0; SubY < ClearanceK && bFootprintValid; ++SubY)
				{
					const int32 CY = FY + SubY;
					for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
					{
						const int32 CX = FX + SubX;
						const float SubCost = SingleCosts[CY * GridWidth + CX];
						if (SubCost >= ReachableThreshold)
						{
							bFootprintValid = false;
							break;
						}
						if (SubX > 0
							&& (!CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, CX - 1, CY, CX, CY, CostParams.MaxClimbHeightDelta)
								|| (CostParams.ObstacleField && CostParams.ObstacleField->IsCellStepBlockedByShapes(Field, CX - 1, CY, CX, CY, CostParams.ObstacleProbeRadius, CostParams.UnitBottomClearance, CostParams.UnitBodyHeight, CostParams.ObstacleBlockingLayerMask))))
						{
							bFootprintValid = false;
							break;
						}
						if (SubY > 0
							&& (!CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, CX, CY - 1, CX, CY, CostParams.MaxClimbHeightDelta)
								|| (CostParams.ObstacleField && CostParams.ObstacleField->IsCellStepBlockedByShapes(Field, CX, CY - 1, CX, CY, CostParams.ObstacleProbeRadius, CostParams.UnitBottomClearance, CostParams.UnitBodyHeight, CostParams.ObstacleBlockingLayerMask))))
						{
							bFootprintValid = false;
							break;
						}
						MaxSubCellCost = FMath::Max(MaxSubCellCost, SubCost);
					}
				}

				FootCosts[AnchorIdx] = bFootprintValid ? MaxSubCellCost : UnreachableCost;
			}
		}

		ActiveFootprintCosts = FootCosts;
	}

	// 校验两个相邻 KxK 足迹锚点 FromAnchor -> ToAnchor 之间是否可物理平滑推移（无悬崖跳变且无跨格缝三维形状阻挡）
	const bool bHasShapes = CostParams.ObstacleField && CostParams.ObstacleField->HasActiveShapeLayers(CostParams.ObstacleBlockingLayerMask);
	// 半径不超过半格时，相邻格心间任意直线的形状查询最多覆盖起点周围九格。
	// 逐行桶偏移单调，相等即整段为空。只排除空桶，绝不由格心可站立推断跨格可达。
	// 大体型、复合足迹和未同步的场继续使用完整扫掠。每个方向持有独立工作区。
	const uint8* NearShape = nullptr;
	if (bHasShapes && ClearanceK == 1 && CostParams.ObstacleField->IsSynchronizedWithField(Field)
		&& CostParams.ObstacleProbeRadius <= 0.5f * CostParams.ObstacleField->CellSize)
	{
		const int32* Offsets = CostParams.ObstacleField->ShapeCellOffsets.GetData();
		ScratchShapeNeighbors.SetNumUninitialized(NumCells, EAllowShrinking::No);
		for (int32 Y = 0; Y < GridHeight; ++Y)
		{
			const int32 Row = Y * GridWidth;
			const int32 Above = FMath::Max(0, Row - GridWidth);
			const int32 Below = FMath::Min(NumCells - GridWidth, Row + GridWidth);
			for (int32 X = 0; X < GridWidth; ++X)
			{
				const int32 L = FMath::Max(0, X - 1);
				const int32 R = FMath::Min(GridWidth, X + 2);
				ScratchShapeNeighbors[Row + X] = Offsets[Row + L] != Offsets[Row + R]
					|| Offsets[Above + L] != Offsets[Above + R] || Offsets[Below + L] != Offsets[Below + R];
			}
		}
		NearShape = ScratchShapeNeighbors.GetData();
	}
	auto CanStepFootprint = [&](int32 FromFX, int32 FromFY, int32 ToFX, int32 ToFY) -> bool
	{
		if (ClearanceK == 1)
		{
			// 调用处已经筛过边界和单格代价。同高相邻格必然通过坡度检查，无需为每条边重复解算抓地力。
			if (CellData[FromFY * GridWidth + FromFX].BaseHeight != CellData[ToFY * GridWidth + ToFX].BaseHeight
				&& !CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(Field, FromFX, FromFY, ToFX, ToFY, CostParams.MaxClimbHeightDelta))
			{
				return false;
			}
			if (bHasShapes && (!NearShape || NearShape[FromFY * GridWidth + FromFX])
				&& CostParams.ObstacleField->IsCellStepBlockedByShapes(
					Field,
					FromFX,
					FromFY,
					ToFX,
					ToFY,
					CostParams.ObstacleProbeRadius,
					CostParams.UnitBottomClearance,
					CostParams.UnitBodyHeight,
					CostParams.ObstacleBlockingLayerMask))
			{
				return false;
			}
			return true;
		}

		for (int32 SubY = 0; SubY < ClearanceK; ++SubY)
		{
			for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
			{
				if (!CostParams.TerrainCosts.CanTraverseSlopeBetweenCells(
					Field,
					FromFX + SubX,
					FromFY + SubY,
					ToFX + SubX,
					ToFY + SubY,
					CostParams.MaxClimbHeightDelta))
				{
					return false;
				}
				if (CostParams.ObstacleField
					&& CostParams.ObstacleField->IsCellStepBlockedByShapes(
						Field,
						FromFX + SubX,
						FromFY + SubY,
						ToFX + SubX,
						ToFY + SubY,
						CostParams.ObstacleProbeRadius,
						CostParams.UnitBottomClearance,
						CostParams.UnitBodyHeight,
						CostParams.ObstacleBlockingLayerMask))
				{
					return false;
				}
			}
		}
		return true;
	};

	auto SampleFootprintMeanHeight = [&](int32 FX, int32 FY) -> float
	{
		if (ClearanceK == 1)
		{
			return CellData[FY * GridWidth + FX].BaseHeight;
		}
		float SumH = 0.0f;
		for (int32 SubY = 0; SubY < ClearanceK; ++SubY)
		{
			const int32 RowOff = (FY + SubY) * GridWidth;
			for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
			{
				SumH += CellData[RowOff + FX + SubX].BaseHeight;
			}
		}
		return SumH / static_cast<float>(ClearanceK * ClearanceK);
	};

	// 第三阶段：植入目标种子（当 ClearanceK > 1 时，优先植入以 Goal 为中心的 KxK 足迹；若靠墙偏移则自动吸纳所有覆盖 Goal 格的合法 KxK 足迹）
	auto TrySeedAnchor = [&](int32 FX, int32 FY) -> bool
	{
		if (FX < 0 || FX + ClearanceK > GridWidth || FY < 0 || FY + ClearanceK > GridHeight)
		{
			return false;
		}
		const int32 AnchorIndex = FY * GridWidth + FX;
		if (ActiveFootprintCosts[AnchorIndex] >= ReachableThreshold)
		{
			return false;
		}
		if (CostData[AnchorIndex] > 0.0f)
		{
			CostData[AnchorIndex] = 0.0f;
			HeapPushOrDecreaseKey(AnchorIndex);
		}
		return true;
	};

	for (const FIntPoint& GoalCoord : GoalCells)
	{
		if (!Field.IsValidCell(GoalCoord))
		{
			continue;
		}

		if (ClearanceK == 1)
		{
			TrySeedAnchor(GoalCoord.X, GoalCoord.Y);
		}
		else
		{
			const int32 HalfOffset = (ClearanceK - 1) / 2;
			if (!TrySeedAnchor(GoalCoord.X - HalfOffset, GoalCoord.Y - HalfOffset))
			{
				for (int32 FY = GoalCoord.Y - ClearanceK + 1; FY <= GoalCoord.Y; ++FY)
				{
					for (int32 FX = GoalCoord.X - ClearanceK + 1; FX <= GoalCoord.X; ++FX)
					{
						TrySeedAnchor(FX, FY);
					}
				}
			}
		}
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
	const int32 MaxAnchorX = GridWidth - ClearanceK;
	const int32 MaxAnchorY = GridHeight - ClearanceK;

	// 第四阶段：从目标种子向外执行 8 邻域确定性反向 Dijkstra 波前传播
	while (OpenHeapCellIndices.Num() > 0)
	{
		const int32 CurrIndex = HeapPopMin();
		HeapPosData[CurrIndex] = HeapPosClosed;

		const float CurrCost = CostData[CurrIndex];
		const int32 CurrX = CurrIndex % GridWidth;
		const int32 CurrY = CurrIndex / GridWidth;
		const float CurrBaseMultiplier = ActiveFootprintCosts[CurrIndex];
		const float CurrElevation = SampleFootprintMeanHeight(CurrX, CurrY);

		for (int32 Dir = 0; Dir < 8; ++Dir)
		{
			const int32 DX = NeighborDX[Dir];
			const int32 DY = NeighborDY[Dir];
			const int32 NX = CurrX + DX;
			const int32 NY = CurrY + DY;

			if (NX < 0 || NX > MaxAnchorX || NY < 0 || NY > MaxAnchorY)
			{
				continue;
			}

			const int32 NeighborIndex = NY * GridWidth + NX;
			if (HeapPosData[NeighborIndex] == HeapPosClosed)
			{
				continue;
			}

			const float NeighborBaseMultiplier = ActiveFootprintCosts[NeighborIndex];
			if (NeighborBaseMultiplier >= ReachableThreshold)
			{
				continue;
			}

			// 单位实际行进方向：从 Neighbor (NX, NY) 走向 Curr (CurrX, CurrY)
			if (!CanStepFootprint(NX, NY, CurrX, CurrY))
			{
				continue;
			}

			// 严禁对角穿墙切角：对角移动时两侧正交侧翼足迹也必须可达且双向连通
			if (Dir >= 4)
			{
				const int32 FlankAX = CurrX + DX;
				const int32 FlankAY = CurrY;
				const int32 FlankBX = CurrX;
				const int32 FlankBY = CurrY + DY;

				const int32 FlankAIdx = FlankAY * GridWidth + FlankAX;
				const int32 FlankBIdx = FlankBY * GridWidth + FlankBX;

				if (ActiveFootprintCosts[FlankAIdx] >= ReachableThreshold
					|| ActiveFootprintCosts[FlankBIdx] >= ReachableThreshold
					|| !CanStepFootprint(NX, NY, FlankAX, FlankAY)
					|| !CanStepFootprint(FlankAX, FlankAY, CurrX, CurrY)
					|| !CanStepFootprint(NX, NY, FlankBX, FlankBY)
					|| !CanStepFootprint(FlankBX, FlankBY, CurrX, CurrY))
				{
					continue;
				}
			}

			const float StepCellsDist = NeighborStepDist[Dir];
			const float NeighborElevation = SampleFootprintMeanHeight(NX, NY);
			const float HeightGain = CurrElevation - NeighborElevation;

			float SlopePenalty = 0.0f;
			if (HeightGain > 0.0f && CostParams.TerrainCosts.UphillSlopePenaltyScale > 0.0f)
			{
				const float SlopeRiseOverRun = (HeightGain * InvCellSize) / StepCellsDist;
				SlopePenalty = SlopeRiseOverRun * CostParams.TerrainCosts.UphillSlopePenaltyScale;
			}
			else if (HeightGain < 0.0f && CostParams.TerrainCosts.DownhillSlopePenaltyScale > 0.0f)
			{
				const float SlopeDropOverRun = ((-HeightGain) * InvCellSize) / StepCellsDist;
				SlopePenalty = SlopeDropOverRun * CostParams.TerrainCosts.DownhillSlopePenaltyScale;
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

	// 第五阶段：沿积分梯度下降方向生成防贴墙归一化 2D 导向矢量 FlowVectors
	FVector2f* RESTRICT FlowData = FlowVectors.GetData();

	// 正交方向和 45° 对角方向已由邻接检测覆盖。其余角度的梯度可能恰好扫过两条
	// 合法连线之间的细障碍，按足迹逐格检查到主轴下一格中心线为止的实际扫掠。
	auto IsSteeringCorridorClear = [&](int32 FX, int32 FY, FVector2f Steering) -> bool
	{
		const float AbsX = FMath::Abs(Steering.X);
		const float AbsY = FMath::Abs(Steering.Y);
		if (!CostParams.ObstacleField || CostParams.ObstacleField->GetNumObstacles() == 0
			|| AbsX == 0.0f || AbsY == 0.0f || AbsX == AbsY)
		{
			return true;
		}

		const FWSFMovementBodySpec Probe = WSFFlowFieldInternal::MakeFlowProbe(CostParams);
		const FVector2f Step = Steering * (Field.CellSize / FMath::Max(AbsX, AbsY));
		for (int32 SubY = 0; SubY < ClearanceK; ++SubY)
		{
			for (int32 SubX = 0; SubX < ClearanceK; ++SubX)
			{
				const FVector2f Start = Field.CellToWorldCenter(FX + SubX, FY + SubY);
				if (!CostParams.ObstacleField->IsCorridorClear(Field, Start, Start + Step, Probe))
				{
					return false;
				}
			}
		}
		return true;
	};

	for (int32 Y = 0; Y <= MaxAnchorY; ++Y)
	{
		const int32 RowOffset = Y * GridWidth;
		for (int32 X = 0; X <= MaxAnchorX; ++X)
		{
			const int32 CenterIndex = RowOffset + X;
			const float CenterCost = CostData[CenterIndex];

			if (CenterCost <= 0.0f || CenterCost >= ReachableThreshold)
			{
				FlowData[CenterIndex] = FVector2f::ZeroVector;
				continue;
			}

			auto EvalOrthoNeighbor = [&](int32 OrthoX, int32 OrthoY, bool& bOutTraversable) -> float
			{
				if (OrthoX < 0 || OrthoX > MaxAnchorX || OrthoY < 0 || OrthoY > MaxAnchorY)
				{
					bOutTraversable = false;
					return CenterCost;
				}
				const int32 OrthoIndex = OrthoY * GridWidth + OrthoX;
				const float OrthoCost = CostData[OrthoIndex];
				if (OrthoCost >= ReachableThreshold || !CanStepFootprint(X, Y, OrthoX, OrthoY))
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

			// 防贴墙方向钳制：严禁中心差分分量推向不可通行的正交墙壁/悬崖方向
			if (!bCanRight && GradX > 0.0f) { GradX = 0.0f; }
			if (!bCanLeft  && GradX < 0.0f) { GradX = 0.0f; }
			if (!bCanUp    && GradY > 0.0f) { GradY = 0.0f; }
			if (!bCanDown  && GradY < 0.0f) { GradY = 0.0f; }

			// 同步检索 8 邻域最速合法下降方向（处理仅对角出口或局部鞍点）
			float BestDescentDelta = 0.0f;
			FVector2f BestNeighborDir = FVector2f::ZeroVector;
			// 两条正交边均可走，不代表其合成方向可走。复用下方通过侧翼和步进
			// 校验的下降邻居，只有对应象限的对角边也合法时才接纳双轴梯度。
			bool bSteeringAllowed = GradX == 0.0f || GradY == 0.0f;

			for (int32 Dir = 0; Dir < 8; ++Dir)
			{
				const int32 DX = NeighborDX[Dir];
				const int32 DY = NeighborDY[Dir];
				const int32 NX = X + DX;
				const int32 NY = Y + DY;
				if (NX < 0 || NX > MaxAnchorX || NY < 0 || NY > MaxAnchorY)
				{
					continue;
				}

				const int32 NeighborIndex = NY * GridWidth + NX;
				const float NeighborCost = CostData[NeighborIndex];
				if (NeighborCost >= CenterCost || !CanStepFootprint(X, Y, NX, NY))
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
						|| !CanStepFootprint(X, Y, FlankAX, FlankAY)
						|| !CanStepFootprint(FlankAX, FlankAY, NX, NY)
						|| !CanStepFootprint(X, Y, FlankBX, FlankBY)
						|| !CanStepFootprint(FlankBX, FlankBY, NX, NY))
					{
						continue;
					}
					if (GradX * DX > 0.0f && GradY * DY > 0.0f)
					{
						bSteeringAllowed = true;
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

			const FVector2f Steering(GradX, GradY);
			const float SteeringLenSq = Steering.SizeSquared();
			if (bSteeringAllowed && SteeringLenSq > KINDA_SMALL_NUMBER
				&& FVector2f::DotProduct(Steering, BestNeighborDir) > 0.0f
				&& IsSteeringCorridorClear(X, Y, Steering))
			{
				FlowData[CenterIndex] = WSFFlowFieldInternal::NormalizeDeterministic2D(Steering);
			}
			else
			{
				FlowData[CenterIndex] = BestNeighborDir;
			}
		}
	}
}

bool FWSFFlowField25D::IsWorldPosReachable(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const
{
	if (!IsValidForField(Field))
	{
		return false;
	}

	const float InvCellSize = 1.0f / Field.CellSize;
	const float HalfFootprint = 0.5f * static_cast<float>(ActiveClearanceCells);
	const int32 AnchorX = FMath::Clamp(FMath::RoundToInt32(((WorldPos2D.X - Field.Origin2D.X) * InvCellSize) - HalfFootprint), 0, FMath::Max(0, GridWidth - ActiveClearanceCells));
	const int32 AnchorY = FMath::Clamp(FMath::RoundToInt32(((WorldPos2D.Y - Field.Origin2D.Y) * InvCellSize) - HalfFootprint), 0, FMath::Max(0, GridHeight - ActiveClearanceCells));
	return IsCellReachable(AnchorX, AnchorY);
}

FVector2f FWSFFlowField25D::SampleFlowVector(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const
{
	if (!IsValidForField(Field))
	{
		return FVector2f::ZeroVector;
	}

	const float InvCellSize = 1.0f / Field.CellSize;
	// KxK 足迹锚点 (FX, FY) 的几何中心位于 Origin2D + (FX + 0.5*K, FY + 0.5*K) * CellSize（K=1 时恰好为 0.5，与单格中心 100% 一致）
	const float HalfFootprint = 0.5f * static_cast<float>(ActiveClearanceCells);
	const float ContinuousX = ((WorldPos2D.X - Field.Origin2D.X) * InvCellSize) - HalfFootprint;
	const float ContinuousY = ((WorldPos2D.Y - Field.Origin2D.Y) * InvCellSize) - HalfFootprint;

	const int32 RawX0 = FMath::FloorToInt(ContinuousX);
	const int32 RawY0 = FMath::FloorToInt(ContinuousY);

	const float FracX = FMath::Clamp(ContinuousX - static_cast<float>(RawX0), 0.0f, 1.0f);
	const float FracY = FMath::Clamp(ContinuousY - static_cast<float>(RawY0), 0.0f, 1.0f);

	const int32 MaxAnchorX = FMath::Max(0, GridWidth - ActiveClearanceCells);
	const int32 MaxAnchorY = FMath::Max(0, GridHeight - ActiveClearanceCells);

	const int32 X0 = FMath::Clamp(RawX0, 0, MaxAnchorX);
	const int32 X1 = FMath::Clamp(RawX0 + 1, 0, MaxAnchorX);
	const int32 Y0 = FMath::Clamp(RawY0, 0, MaxAnchorY);
	const int32 Y1 = FMath::Clamp(RawY0 + 1, 0, MaxAnchorY);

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
	const int32 ClampedCellX = FMath::Clamp(ContainingCell.X, 0, GridWidth - 1);
	const int32 ClampedCellY = FMath::Clamp(ContainingCell.Y, 0, GridHeight - 1);
	const FWSFBattleCell& RefCell = Field.Cells[ClampedCellY * GridWidth + ClampedCellX];

	const float ReachableThreshold = UnreachableCost * 0.5f;
	FVector2f Blended = FVector2f::ZeroVector;
	float TotalWeight = 0.0f;
	bool bCornerReachable[4] = { false, false, false, false };

	FWSFNavTerrainCostProfile ActiveClimbProfile;
	ActiveClimbProfile.PaletteMaxClimbScales = ActivePaletteClimbScales;

	for (int32 Corner = 0; Corner < 4; ++Corner)
	{
		const int32 CellIdx = Indices[Corner];
		const FWSFBattleCell& CornerCell = Field.Cells[CellIdx];
		const float EffectiveCornerClimb = ActiveClimbProfile.ComputeEffectiveMaxClimb(
			ActiveMaxClimbHeightDelta,
			RefCell.TerrainPaletteIndex,
			CornerCell.TerrainPaletteIndex);
		const bool bSlopeCompatible = (ActiveClearanceCells > 1)
			|| (EffectiveCornerClimb < 0.0f)
			|| (FMath::Abs(CornerCell.BaseHeight - RefCell.BaseHeight) <= EffectiveCornerClimb);
		if (bSlopeCompatible && IntegrationCost[CellIdx] < ReachableThreshold)
		{
			bCornerReachable[Corner] = true;
			Blended += FlowVectors[CellIdx] * Weights[Corner];
			TotalWeight += Weights[Corner];
		}
	}

	// 当大体积单位（K >= 2）贴近狭窄桥面/城门侧壁（一侧锚点不可达、另一侧锚点可达）时，施加温和的通道中轴向心导引，防止车身擦挂城门角
	if (ActiveClearanceCells > 1 && TotalWeight > KINDA_SMALL_NUMBER)
	{
		const bool bLeftAny = bCornerReachable[0] || bCornerReachable[2];
		const bool bRightAny = bCornerReachable[1] || bCornerReachable[3];
		if (!bLeftAny && bRightAny)
		{
			Blended.X += (1.0f - FracX) * 0.55f;
		}
		else if (bLeftAny && !bRightAny)
		{
			Blended.X -= FracX * 0.55f;
		}

		const bool bBottomAny = bCornerReachable[0] || bCornerReachable[1];
		const bool bTopAny = bCornerReachable[2] || bCornerReachable[3];
		if (!bBottomAny && bTopAny)
		{
			Blended.Y += (1.0f - FracY) * 0.55f;
		}
		else if (bBottomAny && !bTopAny)
		{
			Blended.Y -= FracY * 0.55f;
		}
	}

	if (TotalWeight > KINDA_SMALL_NUMBER)
	{
		const FVector2f NormalizedBlended = WSFFlowFieldInternal::NormalizeDeterministic2D(Blended);
		if (!NormalizedBlended.IsNearlyZero())
		{
			return NormalizedBlended;
		}
	}

	const int32 NearestAnchorX = FMath::Clamp(FMath::RoundToInt32(ContinuousX), 0, MaxAnchorX);
	const int32 NearestAnchorY = FMath::Clamp(FMath::RoundToInt32(ContinuousY), 0, MaxAnchorY);
	return FlowVectors[NearestAnchorY * GridWidth + NearestAnchorX];
}

void FWSFFlowField25D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(GridWidth);
	Checksum.AddInt32(GridHeight);
	Checksum.AddInt32(ActiveClearanceCells);
	Checksum.AddInt32(IntegrationCost.Num());
	for (const float Cost : IntegrationCost)
	{
		Checksum.AddFloat(Cost);
	}
	Checksum.AddInt32(FlowVectors.Num());
	for (const FVector2f& Flow : FlowVectors)
	{
		Checksum.AddVector2f(Flow);
	}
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

	int32 CurrentSlot = HeapSlot;
	while (CurrentSlot > 0)
	{
		const int32 ParentSlot = (CurrentSlot - 1) >> 1;
		const int32 ParentCell = HeapData[ParentSlot];
		if (!WSFFlowFieldInternal::IsCellLowerCost(CostData, MovingCell, ParentCell))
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
		if (RightChild < HeapCount && WSFFlowFieldInternal::IsCellLowerCost(CostData, HeapData[RightChild], HeapData[LeftChild]))
		{
			BestChild = RightChild;
		}

		const int32 BestChildCell = HeapData[BestChild];
		if (!WSFFlowFieldInternal::IsCellLowerCost(CostData, BestChildCell, MovingCell))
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

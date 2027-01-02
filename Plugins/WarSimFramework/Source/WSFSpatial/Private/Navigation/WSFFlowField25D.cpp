// Copyright WarSim Team. All Rights Reserved.

#include "Navigation/WSFFlowField25D.h"

#include "BattleField/WSFObstacleField25D.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Navigation/WSFFlowFieldInternal.h"

/** 流场存储、净空判定与连续采样。分阶段生成逻辑见 WSFFlowFieldBuild.cpp。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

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

SIZE_T FWSFFlowField25D::GetAllocatedSize() const
{
	return IntegrationCost.GetAllocatedSize() + FlowVectors.GetAllocatedSize() + ActivePaletteClimbScales.GetAllocatedSize()
		+ OpenHeapCellIndices.GetAllocatedSize() + CellHeapPositions.GetAllocatedSize() + ScratchSingleCellCosts.GetAllocatedSize()
		+ ScratchFootprintCosts.GetAllocatedSize() + ScratchShapeNeighbors.GetAllocatedSize();
}

SIZE_T FWSFLocalFlowField25D::GetAllocatedSize() const
{
	return Storage.GetAllocatedSize() + TileBases.GetAllocatedSize() + Origins.GetAllocatedSize() + TileState.GetAllocatedSize()
		+ Checked.GetAllocatedSize() + Passable.GetAllocatedSize();
}

FVector2f FWSFFlowField25D::SampleFlowVector(const FWSFBattleField25D& Field, FVector2f WorldPos2D) const
{
	if (!IsValidForField(Field))
	{
		return FVector2f::ZeroVector;
	}
	return SamplePrepared(Field, WorldPos2D, nullptr);
}

FVector2f FWSFFlowField25D::SamplePrepared(const FWSFBattleField25D& Field, FVector2f WorldPos2D,
	const FWSFLocalFlowField25D* Local) const
{
	// 四角、坡度与最近格回退共用同一套采样计算。只有读取积分和方向时才换为块内下标。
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
	const int32 RefIndex = ClampedCellY * GridWidth + ClampedCellX;
	const FWSFBattleCell& RefCell = Field.Cells[RefIndex];
	const uint16 RefKey = Field.SurfaceKeyForTable(RefIndex, ActivePaletteClimbScales.Num());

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
			RefKey,
			Field.SurfaceKeyForTable(CellIdx, ActivePaletteClimbScales.Num()));
		const bool bSlopeCompatible = (ActiveClearanceCells > 1)
			|| (EffectiveCornerClimb < 0.0f)
			|| (FMath::Abs(CornerCell.BaseHeight - RefCell.BaseHeight) <= EffectiveCornerClimb);
		const int32 Slot = Local ? Local->Slot(Corner & 1 ? X1 : X0, Corner & 2 ? Y1 : Y0) : CellIdx;
		if (bSlopeCompatible && IntegrationCost[Slot] < ReachableThreshold)
		{
			bCornerReachable[Corner] = true;
			Blended += FlowVectors[Slot] * Weights[Corner];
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
	return FlowVectors[Local ? Local->Slot(NearestAnchorX, NearestAnchorY) : NearestAnchorY * GridWidth + NearestAnchorX];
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

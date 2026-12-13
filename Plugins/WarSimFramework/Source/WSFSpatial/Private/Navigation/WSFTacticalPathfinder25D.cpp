// Copyright WarSim Team. All Rights Reserved.

#include "Navigation/WSFTacticalPathfinder25D.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTacticalPathInternal
{
	static constexpr float UnreachableCost = 1.0e30f;

	/** 将厘米浮点尺寸量化为 0.01cm (0.1mm) 整数键，用于确定性净空表缓存索引。 */
	FORCEINLINE int32 QuantizeToTenthsMm(float ValueCm)
	{
		return FMath::RoundToInt32(ValueCm * 100.0f);
	}
}

FWSFTacticalPathParams FWSFTacticalPathParams::FromFlowFieldParams(
	const FWSFFlowFieldCostParams& FlowParams,
	float InUnitRadiusCm)
{
	FWSFTacticalPathParams Out;
	Out.BodySpec.Radius = FMath::Max(0.0f, InUnitRadiusCm);
	Out.BodySpec.BodyHeight = FlowParams.UnitBodyHeight;
	Out.BodySpec.BottomClearance = FlowParams.UnitBottomClearance;
	Out.BodySpec.BlockingMask = FlowParams.BlockingObstacleMask;
	Out.BodySpec.MaxClimbHeightDelta = FlowParams.MaxClimbHeightDelta;
	Out.BodySpec.DeepWaterThreshold = FlowParams.DeepWaterThreshold;
	Out.BodySpec.bAllowDeepWater = FlowParams.bAllowDeepWater;

	Out.PaletteTraversalCosts = FlowParams.PaletteTraversalCosts;
	Out.DefaultTerrainCostMultiplier = FlowParams.DefaultTerrainCostMultiplier;
	Out.UphillSlopePenaltyScale = FlowParams.UphillSlopePenaltyScale;
	Out.DownhillSlopePenaltyScale = FlowParams.DownhillSlopePenaltyScale;
	Out.LiquidWadingCostScale = FlowParams.LiquidWadingCostScale;
	Out.PartialCoverCostPenalty = FlowParams.PartialCoverCostPenalty;
	Out.ExternalCellCostPenalties = FlowParams.ExternalCellCostPenalties;
	Out.bSmoothPath = true;
	return Out;
}

void FWSFTacticalPathfinder25D::ReserveForGrid(int32 InGridWidth, int32 InGridHeight)
{
	const int32 TotalCells = FMath::Max(0, InGridWidth) * FMath::Max(0, InGridHeight);
	GScoreBuffer.Reserve(TotalCells);
	FScoreBuffer.Reserve(TotalCells);
	HScoreBuffer.Reserve(TotalCells);
	SingleCellCostBuffer.Reserve(TotalCells);
	ParentCellBuffer.Reserve(TotalCells);
	CellHeapPosBuffer.Reserve(TotalCells);
	OpenHeapCells.Reserve(TotalCells);
}

void FWSFTacticalPathfinder25D::Reset()
{
	CacheAccessCounter = 0;
	ClearanceCache.Reset();
	GScoreBuffer.Reset();
	FScoreBuffer.Reset();
	HScoreBuffer.Reset();
	SingleCellCostBuffer.Reset();
	ParentCellBuffer.Reset();
	CellHeapPosBuffer.Reset();
	OpenHeapCells.Reset();
}

const TArray<uint8>& FWSFTacticalPathfinder25D::GetOrBuildClearanceMap(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& ObstacleField,
	const FWSFMovementBodySpec& BodySpec)
{
	FClearanceCacheKey TargetKey;
	TargetKey.GridWidth = Field.GridWidth;
	TargetKey.GridHeight = Field.GridHeight;
	TargetKey.GeometryRevision = ObstacleField.GetGeometryRevision();
	TargetKey.RadiusTenthsMm = WSFTacticalPathInternal::QuantizeToTenthsMm(BodySpec.Radius);
	TargetKey.BottomClearanceTenthsMm = WSFTacticalPathInternal::QuantizeToTenthsMm(BodySpec.BottomClearance);
	TargetKey.BodyHeightTenthsMm = WSFTacticalPathInternal::QuantizeToTenthsMm(BodySpec.BodyHeight);
	TargetKey.DeepWaterTenthsMm = WSFTacticalPathInternal::QuantizeToTenthsMm(BodySpec.DeepWaterThreshold);
	TargetKey.BlockingMask = BodySpec.BlockingMask;
	TargetKey.bAllowDeepWater = BodySpec.bAllowDeepWater;

	++CacheAccessCounter;

	for (FClearanceCacheSlot& Slot : ClearanceCache)
	{
		if (Slot.Key == TargetKey && Slot.CellCenterFree.Num() == Field.GetNumCells())
		{
			Slot.LastUseStamp = CacheAccessCounter;
			return Slot.CellCenterFree;
		}
	}

	int32 ChosenSlotIdx = INDEX_NONE;
	if (ClearanceCache.Num() < MaxClearanceCacheEntries)
	{
		ChosenSlotIdx = ClearanceCache.AddDefaulted();
	}
	else
	{
		// 淘汰最久未使用的槽位（定容有界缓存，绝不无限膨胀）
		ChosenSlotIdx = 0;
		uint64 OldestStamp = ClearanceCache[0].LastUseStamp;
		for (int32 Idx = 1; Idx < ClearanceCache.Num(); ++Idx)
		{
			if (ClearanceCache[Idx].LastUseStamp < OldestStamp)
			{
				OldestStamp = ClearanceCache[Idx].LastUseStamp;
				ChosenSlotIdx = Idx;
			}
		}
	}

	FClearanceCacheSlot& TargetSlot = ClearanceCache[ChosenSlotIdx];
	TargetSlot.Key = TargetKey;
	TargetSlot.LastUseStamp = CacheAccessCounter;

	const int32 NumCells = Field.GetNumCells();
	TargetSlot.CellCenterFree.SetNumUninitialized(NumCells, EAllowShrinking::No);
	uint8* RESTRICT FreeData = TargetSlot.CellCenterFree.GetData();

	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		const int32 RowOff = Y * Field.GridWidth;
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			const FVector2f CenterPos = Field.CellToWorldCenter(X, Y);
			FreeData[RowOff + X] = ObstacleField.IsFree(Field, CenterPos, BodySpec) ? 1u : 0u;
		}
	}

	return TargetSlot.CellCenterFree;
}

float FWSFTacticalPathfinder25D::EvaluateCellTraversalMultiplier(
	const FWSFBattleField25D& Field,
	int32 CellIndex,
	const FWSFTacticalPathParams& Params,
	bool& bOutPassable)
{
	const FWSFBattleCell& Cell = Field.Cells[CellIndex];
	if (Cell.IsBlockedByMask(Params.BodySpec.BlockingMask))
	{
		bOutPassable = false;
		return WSFTacticalPathInternal::UnreachableCost;
	}

	float Multiplier = Params.DefaultTerrainCostMultiplier;
	const int32 PaletteIdx = static_cast<int32>(Cell.TerrainPaletteIndex);
	if (!Params.PaletteTraversalCosts.IsEmpty() && PaletteIdx < Params.PaletteTraversalCosts.Num())
	{
		Multiplier = Params.PaletteTraversalCosts[PaletteIdx];
	}

	if (Multiplier <= 0.0f)
	{
		bOutPassable = false;
		return WSFTacticalPathInternal::UnreachableCost;
	}

	if (Params.PartialCoverCostPenalty > 0.0f && Cell.HasObstacleFlag(EWSFCellObstacleFlags::PartialCover))
	{
		Multiplier += Params.PartialCoverCostPenalty;
	}

	if (Cell.HasLiquidWater())
	{
		if (!Params.BodySpec.bAllowDeepWater && Cell.WaterDepth >= Params.BodySpec.DeepWaterThreshold)
		{
			bOutPassable = false;
			return WSFTacticalPathInternal::UnreachableCost;
		}
		if (Params.BodySpec.DeepWaterThreshold > KINDA_SMALL_NUMBER && Params.LiquidWadingCostScale > 0.0f)
		{
			const float WadingRatio = FMath::Clamp(Cell.WaterDepth / Params.BodySpec.DeepWaterThreshold, 0.0f, 2.0f);
			Multiplier += WadingRatio * Params.LiquidWadingCostScale;
		}
	}

	if (CellIndex >= 0 && CellIndex < Params.ExternalCellCostPenalties.Num())
	{
		const float Extra = Params.ExternalCellCostPenalties[CellIndex];
		if (Extra < 0.0f)
		{
			bOutPassable = false;
			return WSFTacticalPathInternal::UnreachableCost;
		}
		if (Extra > 0.0f)
		{
			Multiplier += Extra;
		}
	}

	bOutPassable = true;
	return Multiplier;
}

float FWSFTacticalPathfinder25D::EvaluateChordIntegratedCost(
	const FWSFBattleField25D& Field,
	FVector2f PointA,
	FVector2f PointB,
	const TArray<float>& CellMultipliers,
	const FWSFTacticalPathParams& Params,
	bool& bOutAllPassable)
{
	const FVector2f Delta = PointB - PointA;
	const float Dist = FMath::Sqrt(Delta.SizeSquared());
	if (Dist <= 1.0e-5f)
	{
		bOutAllPassable = true;
		return 0.0f;
	}

	const float ReachableThreshold = WSFTacticalPathInternal::UnreachableCost * 0.5f;
	const float InvCell = 1.0f / Field.CellSize;
	const int32 NumSegments = FMath::Max(1, FMath::CeilToInt(Dist / (0.5f * Field.CellSize)));
	const float SegmentLen = Dist / static_cast<float>(NumSegments);

	float AccumulatedCost = 0.0f;
	float PrevHeight = Field.SampleGroundHeight(PointA);

	for (int32 Seg = 0; Seg < NumSegments; ++Seg)
	{
		const float MidAlpha = (static_cast<float>(Seg) + 0.5f) / static_cast<float>(NumSegments);
		const float EndAlpha = static_cast<float>(Seg + 1) / static_cast<float>(NumSegments);
		const FVector2f MidPos = PointA + Delta * MidAlpha;
		const FVector2f EndPos = PointA + Delta * EndAlpha;

		const int32 CX = FMath::Clamp(FMath::FloorToInt((MidPos.X - Field.Origin2D.X) * InvCell), 0, Field.GridWidth - 1);
		const int32 CY = FMath::Clamp(FMath::FloorToInt((MidPos.Y - Field.Origin2D.Y) * InvCell), 0, Field.GridHeight - 1);
		const float CellMult = CellMultipliers[CY * Field.GridWidth + CX];
		if (CellMult >= ReachableThreshold)
		{
			bOutAllPassable = false;
			return WSFTacticalPathInternal::UnreachableCost;
		}

		const float NextHeight = Field.SampleGroundHeight(EndPos);
		const float HeightDiff = NextHeight - PrevHeight;
		PrevHeight = NextHeight;

		float SlopePenalty = 0.0f;
		if (HeightDiff > 0.0f && Params.UphillSlopePenaltyScale > 0.0f)
		{
			SlopePenalty = (HeightDiff / SegmentLen) * Params.UphillSlopePenaltyScale;
		}
		else if (HeightDiff < 0.0f && Params.DownhillSlopePenaltyScale > 0.0f)
		{
			SlopePenalty = ((-HeightDiff) / SegmentLen) * Params.DownhillSlopePenaltyScale;
		}

		AccumulatedCost += SegmentLen * (CellMult + SlopePenalty);
	}

	bOutAllPassable = true;
	return AccumulatedCost;
}

bool FWSFTacticalPathfinder25D::PlanRoute(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& ObstacleField,
	FVector2f Start2D,
	FVector2f Goal2D,
	const FWSFTacticalPathParams& Params,
	FWSFTacticalRoute25D& OutRoute)
{
	OutRoute.Reset();
	OutRoute.Goal2D = Goal2D;
	OutRoute.GeometryRevision = ObstacleField.GetGeometryRevision();

	if (!Field.IsValidGrid()
		|| Params.BodySpec.Radius < 0.0f
		|| Params.BodySpec.Radius > Field.CellSize * MaxSupportedRadiusInCells)
	{
		OutRoute.Outcome = EWSFTacticalPathOutcome::InvalidEndpoints;
		return false;
	}

	if (!ObstacleField.IsFree(Field, Start2D, Params.BodySpec)
		|| !ObstacleField.IsFree(Field, Goal2D, Params.BodySpec))
	{
		OutRoute.Outcome = EWSFTacticalPathOutcome::InvalidEndpoints;
		return false;
	}

	const int32 Width = Field.GridWidth;
	const int32 Height = Field.GridHeight;
	const int32 NumCells = Width * Height;
	const float CellSize = Field.CellSize;
	const float InvCell = 1.0f / CellSize;
	const float ReachableThreshold = WSFTacticalPathInternal::UnreachableCost * 0.5f;

	// 预计算单格地形行动代价与全局可采纳启发下界倍率 MinTerrainMultiplier
	SingleCellCostBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	float* RESTRICT CellCosts = SingleCellCostBuffer.GetData();
	float MinPositiveMultiplier = WSFTacticalPathInternal::UnreachableCost;

	for (int32 Idx = 0; Idx < NumCells; ++Idx)
	{
		bool bPassable = false;
		const float Mult = EvaluateCellTraversalMultiplier(Field, Idx, Params, bPassable);
		CellCosts[Idx] = Mult;
		if (bPassable && Mult < MinPositiveMultiplier)
		{
			MinPositiveMultiplier = Mult;
		}
	}

	const FIntPoint StartCellCoord(
		FMath::Clamp(FMath::FloorToInt((Start2D.X - Field.Origin2D.X) * InvCell), 0, Width - 1),
		FMath::Clamp(FMath::FloorToInt((Start2D.Y - Field.Origin2D.Y) * InvCell), 0, Height - 1));
	const FIntPoint GoalCellCoord(
		FMath::Clamp(FMath::FloorToInt((Goal2D.X - Field.Origin2D.X) * InvCell), 0, Width - 1),
		FMath::Clamp(FMath::FloorToInt((Goal2D.Y - Field.Origin2D.Y) * InvCell), 0, Height - 1));

	if (CellCosts[StartCellCoord.Y * Width + StartCellCoord.X] >= ReachableThreshold
		|| CellCosts[GoalCellCoord.Y * Width + GoalCellCoord.X] >= ReachableThreshold
		|| MinPositiveMultiplier >= ReachableThreshold)
	{
		OutRoute.Outcome = EWSFTacticalPathOutcome::InvalidEndpoints;
		return false;
	}

	// 阶段 1：开阔走廊 0 节点展开直达快检（当走廊无阻挡，且直线代价已达理论最优下界时直接交付）
	const bool bDirectCorridorClear = ObstacleField.IsCorridorClear(Field, Start2D, Goal2D, Params.BodySpec);
	float DirectChordCost = WSFTacticalPathInternal::UnreachableCost;
	if (bDirectCorridorClear)
	{
		bool bChordPassable = false;
		DirectChordCost = EvaluateChordIntegratedCost(Field, Start2D, Goal2D, SingleCellCostBuffer, Params, bChordPassable);
		if (bChordPassable)
		{
			const float EuclidDist = FMath::Sqrt((Goal2D - Start2D).SizeSquared());
			const float TheoreticalLowerBound = EuclidDist * MinPositiveMultiplier;
			if (DirectChordCost <= TheoreticalLowerBound * 1.02f + 1.0e-3f)
			{
				OutRoute.Waypoints.Add(Goal2D);
				OutRoute.Outcome = EWSFTacticalPathOutcome::DirectClear;
				OutRoute.ExpandedNodes = 0;
				OutRoute.TotalCost = DirectChordCost;
				return true;
			}
		}
	}

	// 阶段 2：获取当前体型对应的网格中心净空表，并将 Start2D 附着到周围合法净空网格节点
	const TArray<uint8>& CellFreeMap = GetOrBuildClearanceMap(Field, ObstacleField, Params.BodySpec);
	const uint8* RESTRICT FreeData = CellFreeMap.GetData();

	GScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	HScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	ParentCellBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	CellHeapPosBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	OpenHeapCells.Reset();
	OpenHeapCells.Reserve(NumCells);

	for (int32 Idx = 0; Idx < NumCells; ++Idx)
	{
		GScoreBuffer[Idx] = WSFTacticalPathInternal::UnreachableCost;
		FScoreBuffer[Idx] = WSFTacticalPathInternal::UnreachableCost;
		HScoreBuffer[Idx] = WSFTacticalPathInternal::UnreachableCost;
		ParentCellBuffer[Idx] = INDEX_NONE;
	}
	static_assert(HeapPosNotVisited == -1, "Memset 0xFF requires HeapPosNotVisited == -1");
	FMemory::Memset(CellHeapPosBuffer.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(NumCells));

	auto EvalOctileHeuristic = [&](FVector2f Pos) -> float
	{
		const float DX = FMath::Abs(Pos.X - Goal2D.X);
		const float DY = FMath::Abs(Pos.Y - Goal2D.Y);
		const float OctileDist = FMath::Max(DX, DY) + 0.41421356f * FMath::Min(DX, DY);
		return OctileDist * MinPositiveMultiplier;
	};

	const int32 AttachSearchRadius = FMath::Max(1, FMath::CeilToInt(Params.BodySpec.Radius * InvCell));
	int32 AttachedSeedCount = 0;

	for (int32 Y = FMath::Max(0, StartCellCoord.Y - AttachSearchRadius); Y <= FMath::Min(Height - 1, StartCellCoord.Y + AttachSearchRadius); ++Y)
	{
		for (int32 X = FMath::Max(0, StartCellCoord.X - AttachSearchRadius); X <= FMath::Min(Width - 1, StartCellCoord.X + AttachSearchRadius); ++X)
		{
			const int32 Idx = Y * Width + X;
			if (!FreeData[Idx] || CellCosts[Idx] >= ReachableThreshold)
			{
				continue;
			}
			const FVector2f CellPos = Field.CellToWorldCenter(X, Y);
			if (!ObstacleField.IsCorridorClear(Field, Start2D, CellPos, Params.BodySpec))
			{
				continue;
			}
			bool bAttachPassable = false;
			const float AttachCost = EvaluateChordIntegratedCost(Field, Start2D, CellPos, SingleCellCostBuffer, Params, bAttachPassable);
			if (!bAttachPassable)
			{
				continue;
			}

			GScoreBuffer[Idx] = AttachCost;
			HScoreBuffer[Idx] = EvalOctileHeuristic(CellPos);
			FScoreBuffer[Idx] = AttachCost + HScoreBuffer[Idx];
			ParentCellBuffer[Idx] = INDEX_NONE;
			HeapPushOrDecrease(Idx);
			++AttachedSeedCount;
		}
	}

	// 若直线走廊本身合法（例如起点与终点均在极窄巷内无法附着网格中心，但两点之间直线通畅），仍可由 DirectChord 兜底交付
	if (AttachedSeedCount == 0)
	{
		if (bDirectCorridorClear && DirectChordCost < ReachableThreshold)
		{
			OutRoute.Waypoints.Add(Goal2D);
			OutRoute.Outcome = EWSFTacticalPathOutcome::DirectClear;
			OutRoute.ExpandedNodes = 0;
			OutRoute.TotalCost = DirectChordCost;
			return true;
		}
		OutRoute.Outcome = EWSFTacticalPathOutcome::NoRoute;
		return false;
	}

	// 阶段 3：8 邻域防切角确定性 A* 搜索
	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };
	static constexpr float NeighborStepFactor[8] =
	{
		1.0f, 1.0f, 1.0f, 1.0f,
		1.41421356f, 1.41421356f, 1.41421356f, 1.41421356f
	};

	const float GoalAttachReachCm = FMath::Max(1.5f * CellSize, Params.BodySpec.Radius + CellSize);
	float BestGoalCost = (bDirectCorridorClear && DirectChordCost < ReachableThreshold)
		? DirectChordCost
		: WSFTacticalPathInternal::UnreachableCost;
	int32 BestGoalLastCell = INDEX_NONE;
	bool bBestIsDirectChord = (BestGoalCost < ReachableThreshold);

	int32 ExpandedCount = 0;

	while (OpenHeapCells.Num() > 0)
	{
		const int32 TopPeek = OpenHeapCells[0];
		if (FScoreBuffer[TopPeek] >= BestGoalCost)
		{
			break;
		}

		const int32 CurrIdx = HeapPopMin();
		++ExpandedCount;

		const int32 CurrX = CurrIdx % Width;
		const int32 CurrY = CurrIdx / Width;
		const FVector2f CurrPos = Field.CellToWorldCenter(CurrX, CurrY);
		const float CurrG = GScoreBuffer[CurrIdx];
		const float CurrMult = CellCosts[CurrIdx];
		const float CurrElevation = Field.Cells[CurrIdx].BaseHeight;

		// 检测当前网格中心是否可直接连入亚格目标点 Goal2D
		if (FMath::Abs(CurrPos.X - Goal2D.X) <= GoalAttachReachCm
			&& FMath::Abs(CurrPos.Y - Goal2D.Y) <= GoalAttachReachCm
			&& ObstacleField.IsCorridorClear(Field, CurrPos, Goal2D, Params.BodySpec))
		{
			bool bGoalChordPassable = false;
			const float GoalChordCost = EvaluateChordIntegratedCost(Field, CurrPos, Goal2D, SingleCellCostBuffer, Params, bGoalChordPassable);
			if (bGoalChordPassable && (CurrG + GoalChordCost) < BestGoalCost)
			{
				BestGoalCost = CurrG + GoalChordCost;
				BestGoalLastCell = CurrIdx;
				bBestIsDirectChord = false;
			}
		}

		for (int32 Dir = 0; Dir < 8; ++Dir)
		{
			const int32 DX = NeighborDX[Dir];
			const int32 DY = NeighborDY[Dir];
			const int32 NX = CurrX + DX;
			const int32 NY = CurrY + DY;

			if (NX < 0 || NX >= Width || NY < 0 || NY >= Height)
			{
				continue;
			}

			const int32 NextIdx = NY * Width + NX;
			if (CellHeapPosBuffer[NextIdx] == HeapPosClosed || !FreeData[NextIdx])
			{
				continue;
			}

			const float NextMult = CellCosts[NextIdx];
			if (NextMult >= ReachableThreshold)
			{
				continue;
			}

			if (!Field.CanTraverseBetweenAdjacentCells(CurrX, CurrY, NX, NY, Params.BodySpec.MaxClimbHeightDelta, Params.BodySpec.BlockingMask))
			{
				continue;
			}

			// 对角步进严禁切墙角：两侧正交侧翼格均须净空且地形可达
			if (Dir >= 4)
			{
				const int32 FlankAIdx = CurrY * Width + NX;
				const int32 FlankBIdx = NY * Width + CurrX;
				if (!FreeData[FlankAIdx] || !FreeData[FlankBIdx]
					|| CellCosts[FlankAIdx] >= ReachableThreshold
					|| CellCosts[FlankBIdx] >= ReachableThreshold)
				{
					continue;
				}
			}

			const FVector2f NextPos = Field.CellToWorldCenter(NX, NY);
			if (!ObstacleField.IsCorridorClear(Field, CurrPos, NextPos, Params.BodySpec))
			{
				continue;
			}

			const float StepWorldDist = NeighborStepFactor[Dir] * CellSize;
			const float HeightDiff = Field.Cells[NextIdx].BaseHeight - CurrElevation;

			float SlopePenalty = 0.0f;
			if (HeightDiff > 0.0f && Params.UphillSlopePenaltyScale > 0.0f)
			{
				SlopePenalty = (HeightDiff / StepWorldDist) * Params.UphillSlopePenaltyScale;
			}
			else if (HeightDiff < 0.0f && Params.DownhillSlopePenaltyScale > 0.0f)
			{
				SlopePenalty = ((-HeightDiff) / StepWorldDist) * Params.DownhillSlopePenaltyScale;
			}

			const float StepCost = StepWorldDist * (0.5f * (CurrMult + NextMult) + SlopePenalty);
			const float CandidateG = CurrG + StepCost;

			if (CandidateG < GScoreBuffer[NextIdx])
			{
				GScoreBuffer[NextIdx] = CandidateG;
				const float H = EvalOctileHeuristic(NextPos);
				HScoreBuffer[NextIdx] = H;
				FScoreBuffer[NextIdx] = CandidateG + H;
				ParentCellBuffer[NextIdx] = CurrIdx;
				HeapPushOrDecrease(NextIdx);
			}
		}
	}

	OutRoute.ExpandedNodes = ExpandedCount;

	if (BestGoalCost >= ReachableThreshold)
	{
		OutRoute.Outcome = EWSFTacticalPathOutcome::NoRoute;
		return false;
	}

	if (bBestIsDirectChord)
	{
		OutRoute.Waypoints.Add(Goal2D);
		OutRoute.Outcome = (ExpandedCount == 0) ? EWSFTacticalPathOutcome::DirectClear : EWSFTacticalPathOutcome::PathFound;
		OutRoute.TotalCost = BestGoalCost;
		return true;
	}

	// 回溯构造原始节点序列 [Start2D, Cell_0, ..., Cell_k, Goal2D] 及其累计代价
	TArray<int32> ReversedCells;
	for (int32 Walk = BestGoalLastCell; Walk != INDEX_NONE; Walk = ParentCellBuffer[Walk])
	{
		ReversedCells.Add(Walk);
	}

	TArray<FVector2f> RawPoints;
	TArray<float> RawCumCosts;
	RawPoints.Reserve(ReversedCells.Num() + 2);
	RawCumCosts.Reserve(ReversedCells.Num() + 2);

	RawPoints.Add(Start2D);
	RawCumCosts.Add(0.0f);

	for (int32 RevIdx = ReversedCells.Num() - 1; RevIdx >= 0; --RevIdx)
	{
		const int32 CellIdx = ReversedCells[RevIdx];
		const FVector2f Pt = Field.CellToWorldCenter(CellIdx % Width, CellIdx / Width);
		if (!Pt.Equals(RawPoints.Last(), 1.0e-3f))
		{
			RawPoints.Add(Pt);
			RawCumCosts.Add(GScoreBuffer[CellIdx]);
		}
	}

	if (!Goal2D.Equals(RawPoints.Last(), 1.0e-3f))
	{
		RawPoints.Add(Goal2D);
		RawCumCosts.Add(BestGoalCost);
	}
	else
	{
		RawPoints.Last() = Goal2D;
		RawCumCosts.Last() = BestGoalCost;
	}

	// 阶段 4：代价感知连续胶囊体折线拉直（String-Pulling）
	if (!Params.bSmoothPath || RawPoints.Num() <= 2)
	{
		for (int32 Idx = 1; Idx < RawPoints.Num(); ++Idx)
		{
			OutRoute.Waypoints.Add(RawPoints[Idx]);
		}
		OutRoute.Outcome = EWSFTacticalPathOutcome::PathFound;
		OutRoute.TotalCost = BestGoalCost;
		return true;
	}

	int32 AnchorIdx = 0;
	float SmoothedTotalCost = 0.0f;

	while (AnchorIdx < RawPoints.Num() - 1)
	{
		int32 ChosenNextIdx = AnchorIdx + 1;
		float ChosenStepCost = RawCumCosts[ChosenNextIdx] - RawCumCosts[AnchorIdx];

		for (int32 ProbeIdx = RawPoints.Num() - 1; ProbeIdx > AnchorIdx + 1; --ProbeIdx)
		{
			if (!ObstacleField.IsCorridorClear(Field, RawPoints[AnchorIdx], RawPoints[ProbeIdx], Params.BodySpec))
			{
				continue;
			}
			bool bShortcutPassable = false;
			const float ShortcutCost = EvaluateChordIntegratedCost(
				Field,
				RawPoints[AnchorIdx],
				RawPoints[ProbeIdx],
				SingleCellCostBuffer,
				Params,
				bShortcutPassable);

			const float ChainSegmentCost = RawCumCosts[ProbeIdx] - RawCumCosts[AnchorIdx];
			// 仅当拉直弦既无几何碰撞，又不会因切入高代价泥沼/火海使行动代价劣化超过 2% 时才采纳拉直
			if (bShortcutPassable && ShortcutCost <= ChainSegmentCost * 1.02f + 1.0f)
			{
				ChosenNextIdx = ProbeIdx;
				ChosenStepCost = ShortcutCost;
				break;
			}
		}

		OutRoute.Waypoints.Add(RawPoints[ChosenNextIdx]);
		SmoothedTotalCost += ChosenStepCost;
		AnchorIdx = ChosenNextIdx;
	}

	OutRoute.Outcome = EWSFTacticalPathOutcome::PathFound;
	OutRoute.TotalCost = SmoothedTotalCost;
	return true;
}

EWSFEscapeOutcome FWSFTacticalPathfinder25D::PlanEscapeFromShape(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& CurrentObstacles,
	const FWSFObstacleShape25D& CandidateNewShape,
	FVector2f Start2D,
	const FWSFMovementBodySpec& BodySpec,
	TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
	FWSFEscapePlan25D& OutEscapePlan)
{
	FWSFObstacleShape25D SanitizedShape = CandidateNewShape;
	SanitizedShape.RefreshDerivedGeometry();
	return PlanEscapeInternal(
		Field,
		CurrentObstacles,
		/*OptionalAfterField=*/nullptr,
		&SanitizedShape,
		Start2D,
		BodySpec,
		OccupiedDiscs,
		OutEscapePlan);
}

EWSFEscapeOutcome FWSFTacticalPathfinder25D::PlanEscapeToTargetField(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& CurrentObstacles,
	const FWSFObstacleField25D& AfterChangeObstacles,
	FVector2f Start2D,
	const FWSFMovementBodySpec& BodySpec,
	TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
	FWSFEscapePlan25D& OutEscapePlan)
{
	return PlanEscapeInternal(
		Field,
		CurrentObstacles,
		&AfterChangeObstacles,
		/*OptionalCandidateShape=*/nullptr,
		Start2D,
		BodySpec,
		OccupiedDiscs,
		OutEscapePlan);
}

EWSFEscapeOutcome FWSFTacticalPathfinder25D::PlanEscapeInternal(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& CurrentObstacles,
	const FWSFObstacleField25D* OptionalAfterField,
	const FWSFObstacleShape25D* OptionalCandidateShape,
	FVector2f Start2D,
	const FWSFMovementBodySpec& BodySpec,
	TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
	FWSFEscapePlan25D& OutEscapePlan)
{
	OutEscapePlan = FWSFEscapePlan25D();
	OutEscapePlan.Route.GeometryRevision = OptionalAfterField
		? OptionalAfterField->GetGeometryRevision()
		: CurrentObstacles.GetGeometryRevision();

	if (!Field.IsValidGrid() || !CurrentObstacles.IsFree(Field, Start2D, BodySpec))
	{
		OutEscapePlan.Outcome = EWSFEscapeOutcome::InvalidStart;
		return OutEscapePlan.Outcome;
	}

	auto IsFreeAfter = [&](FVector2f Pos) -> bool
	{
		return OptionalAfterField
			? OptionalAfterField->IsFree(Field, Pos, BodySpec)
			: CurrentObstacles.IsFree(Field, Pos, BodySpec, OptionalCandidateShape);
	};

	auto IsCorridorClearAfter = [&](FVector2f A, FVector2f B) -> bool
	{
		return OptionalAfterField
			? OptionalAfterField->IsCorridorClear(Field, A, B, BodySpec)
			: CurrentObstacles.IsCorridorClear(Field, A, B, BodySpec, OptionalCandidateShape);
	};

	// 单向退出混合走廊规则（与 RTSMovement EscapeSearch 一致）：
	// 尚未脱离待生效障碍区时按当前旧几何退出；一旦踏入待生效障碍外部合法区，严禁借让位路径重新穿回待生效障碍区！
	auto IsHybridEscapeStepClear = [&](FVector2f A, FVector2f B) -> bool
	{
		return IsFreeAfter(A)
			? IsCorridorClearAfter(A, B)
			: CurrentObstacles.IsCorridorClear(Field, A, B, BodySpec);
	};

	auto CanInteractAfter = [&](FVector2f A, FVector2f B) -> bool
	{
		if (OptionalAfterField)
		{
			return OptionalAfterField->CanInteractLocally(Field, A, B, BodySpec.BodyHeight, BodySpec.BlockingMask);
		}
		if (!CurrentObstacles.CanInteractLocally(Field, A, B, BodySpec.BodyHeight, BodySpec.BlockingMask))
		{
			return false;
		}
		if (OptionalCandidateShape)
		{
			const float MinGZ = FMath::Min(Field.SampleGroundHeight(A), Field.SampleGroundHeight(B));
			const float MaxGZ = FMath::Max(Field.SampleGroundHeight(A), Field.SampleGroundHeight(B));
			const bool bInfH = (BodySpec.BodyHeight <= 0.0f);
			if (FWSFObstacleField25D::DoesShapeBlockCapsule25D(
				*OptionalCandidateShape,
				A,
				B,
				/*Radius=*/0.0f,
				MinGZ + BodySpec.BottomClearance,
				MaxGZ + FMath::Max(BodySpec.BottomClearance, BodySpec.BodyHeight),
				bInfH,
				BodySpec.BlockingMask))
			{
				return false;
			}
		}
		return true;
	};

	// 若当前位置在新几何下本来就完全合法，无需任何逃逸移动
	if (IsFreeAfter(Start2D))
	{
		OutEscapePlan.bHasTerrainExit = true;
		OutEscapePlan.Outcome = EWSFEscapeOutcome::AlreadyClear;
		return OutEscapePlan.Outcome;
	}

	const int32 Width = Field.GridWidth;
	const int32 Height = Field.GridHeight;
	const int32 NumCells = Width * Height;
	const float InvCell = 1.0f / Field.CellSize;

	GScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	HScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	ParentCellBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	CellHeapPosBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	OpenHeapCells.Reset();
	OpenHeapCells.Reserve(NumCells);

	for (int32 Idx = 0; Idx < NumCells; ++Idx)
	{
		GScoreBuffer[Idx] = WSFTacticalPathInternal::UnreachableCost;
		FScoreBuffer[Idx] = WSFTacticalPathInternal::UnreachableCost;
		HScoreBuffer[Idx] = 0.0f;
		ParentCellBuffer[Idx] = INDEX_NONE;
	}
	FMemory::Memset(CellHeapPosBuffer.GetData(), 0xFF, sizeof(int32) * static_cast<SIZE_T>(NumCells));

	const int32 StartCellX = FMath::Clamp(FMath::FloorToInt((Start2D.X - Field.Origin2D.X) * InvCell), 0, Width - 1);
	const int32 StartCellY = FMath::Clamp(FMath::FloorToInt((Start2D.Y - Field.Origin2D.Y) * InvCell), 0, Height - 1);
	const int32 AttachRadius = FMath::Max(1, FMath::CeilToInt(BodySpec.Radius * InvCell));

	for (int32 Y = FMath::Max(0, StartCellY - AttachRadius); Y <= FMath::Min(Height - 1, StartCellY + AttachRadius); ++Y)
	{
		for (int32 X = FMath::Max(0, StartCellX - AttachRadius); X <= FMath::Min(Width - 1, StartCellX + AttachRadius); ++X)
		{
			const int32 Idx = Y * Width + X;
			const FVector2f CellPos = Field.CellToWorldCenter(X, Y);
			if (IsHybridEscapeStepClear(Start2D, CellPos))
			{
				const float Dist = FMath::Sqrt((CellPos - Start2D).SizeSquared());
				GScoreBuffer[Idx] = Dist;
				FScoreBuffer[Idx] = Dist;
				HeapPushOrDecrease(Idx);
			}
		}
	}

	if (OpenHeapCells.IsEmpty())
	{
		OutEscapePlan.Outcome = EWSFEscapeOutcome::InvalidStart;
		return OutEscapePlan.Outcome;
	}

	static constexpr int32 NeighborDX[8] = { 1, -1, 0, 0, 1, 1, -1, -1 };
	static constexpr int32 NeighborDY[8] = { 0, 0, 1, -1, 1, -1, 1, -1 };

	int32 ExpandedCount = 0;

	while (OpenHeapCells.Num() > 0)
	{
		const int32 CurrIdx = HeapPopMin();
		++ExpandedCount;

		const int32 CurrX = CurrIdx % Width;
		const int32 CurrY = CurrIdx / Width;
		const FVector2f CurrPos = Field.CellToWorldCenter(CurrX, CurrY);
		const float CurrDist = GScoreBuffer[CurrIdx];

		if (IsFreeAfter(CurrPos))
		{
			OutEscapePlan.bHasTerrainExit = true;

			bool bOccupiedByPeer = false;
			for (const FWSFOccupiedDisc2D& PeerDisc : OccupiedDiscs)
			{
				const float CombinedR = BodySpec.Radius + FMath::Max(0.0f, PeerDisc.Radius);
				if ((CurrPos - PeerDisc.Position2D).SizeSquared() < (CombinedR * CombinedR)
					&& CanInteractAfter(CurrPos, PeerDisc.Position2D))
				{
					bOccupiedByPeer = true;
					break;
				}
			}

			if (!bOccupiedByPeer)
			{
				TArray<FVector2f> ReversedPoints;
				for (int32 Walk = CurrIdx; Walk != INDEX_NONE; Walk = ParentCellBuffer[Walk])
				{
					ReversedPoints.Add(Field.CellToWorldCenter(Walk % Width, Walk / Width));
				}

				OutEscapePlan.Route.Waypoints.Reset();
				for (int32 RevIdx = ReversedPoints.Num() - 1; RevIdx >= 0; --RevIdx)
				{
					OutEscapePlan.Route.Waypoints.Add(ReversedPoints[RevIdx]);
				}
				OutEscapePlan.Route.Goal2D = CurrPos;
				OutEscapePlan.Route.Outcome = EWSFTacticalPathOutcome::PathFound;
				OutEscapePlan.Route.ExpandedNodes = ExpandedCount;
				OutEscapePlan.Route.TotalCost = CurrDist;
				OutEscapePlan.Outcome = EWSFEscapeOutcome::EscapeRouteFound;
				return OutEscapePlan.Outcome;
			}
		}

		for (int32 Dir = 0; Dir < 8; ++Dir)
		{
			const int32 NX = CurrX + NeighborDX[Dir];
			const int32 NY = CurrY + NeighborDY[Dir];
			if (NX < 0 || NX >= Width || NY < 0 || NY >= Height)
			{
				continue;
			}

			const int32 NextIdx = NY * Width + NX;
			if (CellHeapPosBuffer[NextIdx] == HeapPosClosed)
			{
				continue;
			}

			const FVector2f NextPos = Field.CellToWorldCenter(NX, NY);
			const float StepDist = FMath::Sqrt((NextPos - CurrPos).SizeSquared());
			const float NextDist = CurrDist + StepDist;

			if (NextDist < GScoreBuffer[NextIdx] && IsHybridEscapeStepClear(CurrPos, NextPos))
			{
				GScoreBuffer[NextIdx] = NextDist;
				FScoreBuffer[NextIdx] = NextDist;
				ParentCellBuffer[NextIdx] = CurrIdx;
				HeapPushOrDecrease(NextIdx);
			}
		}
	}

	OutEscapePlan.Route.ExpandedNodes = ExpandedCount;
	OutEscapePlan.Outcome = OutEscapePlan.bHasTerrainExit
		? EWSFEscapeOutcome::AllExitsOccupied
		: EWSFEscapeOutcome::TrappedByTerrain;
	return OutEscapePlan.Outcome;
}

bool FWSFTacticalPathfinder25D::IsNodeLowerPriority(int32 CellA, int32 CellB) const
{
	const float FA = FScoreBuffer[CellA];
	const float FB = FScoreBuffer[CellB];
	if (FA != FB)
	{
		return FA < FB;
	}
	const float HA = HScoreBuffer[CellA];
	const float HB = HScoreBuffer[CellB];
	if (HA != HB)
	{
		return HA < HB;
	}
	return CellA < CellB;
}

void FWSFTacticalPathfinder25D::HeapPushOrDecrease(int32 CellIndex)
{
	const int32 ExistingSlot = CellHeapPosBuffer[CellIndex];
	if (ExistingSlot >= 0)
	{
		HeapSiftUp(ExistingSlot);
	}
	else
	{
		const int32 NewSlot = OpenHeapCells.Add(CellIndex);
		CellHeapPosBuffer[CellIndex] = NewSlot;
		HeapSiftUp(NewSlot);
	}
}

int32 FWSFTacticalPathfinder25D::HeapPopMin()
{
	checkSlow(OpenHeapCells.Num() > 0);
	const int32 MinCell = OpenHeapCells[0];
	const int32 LastSlot = OpenHeapCells.Num() - 1;

	if (LastSlot > 0)
	{
		const int32 MovedCell = OpenHeapCells[LastSlot];
		OpenHeapCells[0] = MovedCell;
		CellHeapPosBuffer[MovedCell] = 0;
		OpenHeapCells.Pop(EAllowShrinking::No);
		HeapSiftDown(0);
	}
	else
	{
		OpenHeapCells.Pop(EAllowShrinking::No);
	}

	CellHeapPosBuffer[MinCell] = HeapPosClosed;
	return MinCell;
}

void FWSFTacticalPathfinder25D::HeapSiftUp(int32 Slot)
{
	int32* RESTRICT HeapData = OpenHeapCells.GetData();
	int32* RESTRICT PosData = CellHeapPosBuffer.GetData();
	const int32 MovingCell = HeapData[Slot];

	int32 CurrSlot = Slot;
	while (CurrSlot > 0)
	{
		const int32 ParentSlot = (CurrSlot - 1) >> 1;
		const int32 ParentCell = HeapData[ParentSlot];
		if (!IsNodeLowerPriority(MovingCell, ParentCell))
		{
			break;
		}
		HeapData[CurrSlot] = ParentCell;
		PosData[ParentCell] = CurrSlot;
		CurrSlot = ParentSlot;
	}

	HeapData[CurrSlot] = MovingCell;
	PosData[MovingCell] = CurrSlot;
}

void FWSFTacticalPathfinder25D::HeapSiftDown(int32 Slot)
{
	const int32 Count = OpenHeapCells.Num();
	int32* RESTRICT HeapData = OpenHeapCells.GetData();
	int32* RESTRICT PosData = CellHeapPosBuffer.GetData();
	const int32 MovingCell = HeapData[Slot];

	int32 CurrSlot = Slot;
	for (;;)
	{
		const int32 Left = (CurrSlot << 1) + 1;
		if (Left >= Count)
		{
			break;
		}
		int32 BestChild = Left;
		const int32 Right = Left + 1;
		if (Right < Count && IsNodeLowerPriority(HeapData[Right], HeapData[Left]))
		{
			BestChild = Right;
		}
		const int32 BestChildCell = HeapData[BestChild];
		if (!IsNodeLowerPriority(BestChildCell, MovingCell))
		{
			break;
		}
		HeapData[CurrSlot] = BestChildCell;
		PosData[BestChildCell] = CurrSlot;
		CurrSlot = BestChild;
	}

	HeapData[CurrSlot] = MovingCell;
	PosData[MovingCell] = CurrSlot;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

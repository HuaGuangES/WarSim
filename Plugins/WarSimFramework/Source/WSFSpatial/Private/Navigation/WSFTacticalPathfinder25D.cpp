// Copyright WarSim Team. All Rights Reserved.

#include "Navigation/WSFTacticalPathfinder25D.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "HAL/UnrealMemory.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFTacticalPathInternal
{
	static constexpr float UnreachableCost = FWSFNavTerrainCostProfile::UnreachableCost;
}

FWSFTacticalPathParams FWSFTacticalPathParams::FromFlowFieldParams(
	const FWSFFlowFieldCostParams& FlowParams,
	float InUnitRadiusCm)
{
	FWSFTacticalPathParams Out;
	Out.BodySpec.Radius = FMath::Max(0.0f, InUnitRadiusCm);
	Out.BodySpec.BodyHeight = FlowParams.UnitBodyHeight;
	Out.BodySpec.BottomClearance = FlowParams.UnitBottomClearance;
	Out.BodySpec.BlockingLayerMask = FlowParams.ObstacleBlockingLayerMask;
	Out.BodySpec.MaxClimbHeightDelta = FlowParams.MaxClimbHeightDelta;
	Out.TerrainCosts = FlowParams.TerrainCosts;
	Out.bSmoothPath = true;
	return Out;
}

void FWSFTacticalPathfinder25D::ReserveForGrid(int32 InGridWidth, int32 InGridHeight)
{
	const int32 TotalCells = WSFGridDimensions::CheckedBattleCellCount(InGridWidth, InGridHeight);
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
	CorridorMasks.Reset();
	ParentCellBuffer.Reset();
	CellHeapPosBuffer.Reset();
	OpenHeapCells.Reset();
}

const TArray<uint8>& FWSFTacticalPathfinder25D::GetOrBuildClearanceMap(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& ObstacleField,
	const FWSFMovementBodySpec& GeometryOnlySpec)
{
	FClearanceCacheKey TargetKey;
	TargetKey.GridWidth = Field.GridWidth;
	TargetKey.GridHeight = Field.GridHeight;
	TargetKey.CellSize = Field.CellSize;
	TargetKey.Origin2D = Field.Origin2D;
	TargetKey.GeometryHash = ObstacleField.GetClearanceGeometryHash();
	TargetKey.Radius = GeometryOnlySpec.Radius;
	TargetKey.BottomClearance = GeometryOnlySpec.BottomClearance;
	TargetKey.BodyHeight = GeometryOnlySpec.BodyHeight;
	TargetKey.MaxClimbHeightDelta = GeometryOnlySpec.MaxClimbHeightDelta;
	TargetKey.BlockingLayerMask = GeometryOnlySpec.BlockingLayerMask;

	if (GeometryOnlySpec.TerrainCostProfile && !GeometryOnlySpec.TerrainCostProfile->PaletteMaxClimbScales.IsEmpty())
	{
		FWSFChecksum ScaleHash;
		for (float Scale : GeometryOnlySpec.TerrainCostProfile->PaletteMaxClimbScales)
		{
			ScaleHash.AddFloat(Scale);
		}
		TargetKey.PaletteClimbScalesHash = ScaleHash.Finalize();
	}
	else
	{
		TargetKey.PaletteClimbScalesHash = 0;
	}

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

	// 净空缓存仅缓存纯几何（边界/陡坡屏障 + 3D 形状 + 地表抓地缩放），外部动态地形代价在每次寻路时叠加过滤，避免不同移速代价配置击穿缓存！
	FWSFNavTerrainCostProfile ClimbScalesOnlyProfile;
	if (GeometryOnlySpec.TerrainCostProfile && !GeometryOnlySpec.TerrainCostProfile->PaletteMaxClimbScales.IsEmpty())
	{
		ClimbScalesOnlyProfile.PaletteMaxClimbScales = GeometryOnlySpec.TerrainCostProfile->PaletteMaxClimbScales;
	}

	FWSFMovementBodySpec PureGeomSpec = GeometryOnlySpec;
	PureGeomSpec.TerrainCostProfile = ClimbScalesOnlyProfile.PaletteMaxClimbScales.IsEmpty() ? nullptr : &ClimbScalesOnlyProfile;

	const int32 NumCells = Field.GetNumCells();
	TargetSlot.CellCenterFree.SetNumUninitialized(NumCells, EAllowShrinking::No);
	uint8* RESTRICT FreeData = TargetSlot.CellCenterFree.GetData();

	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		const int32 RowOff = Y * Field.GridWidth;
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			const FVector2f CenterPos = Field.CellToWorldCenter(X, Y);
			FreeData[RowOff + X] = ObstacleField.IsFree(Field, CenterPos, PureGeomSpec) ? 1u : 0u;
		}
	}

	return TargetSlot.CellCenterFree;
}

float FWSFTacticalPathfinder25D::EvaluateChordIntegratedCost(
	const FWSFBattleField25D& Field,
	FVector2f PointA,
	FVector2f PointB,
	const TArray<float>& CellMultipliers,
	const FWSFNavTerrainCostProfile& TerrainCosts,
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
		if (HeightDiff > 0.0f && TerrainCosts.UphillSlopePenaltyScale > 0.0f)
		{
			SlopePenalty = (HeightDiff / SegmentLen) * TerrainCosts.UphillSlopePenaltyScale;
		}
		else if (HeightDiff < 0.0f && TerrainCosts.DownhillSlopePenaltyScale > 0.0f)
		{
			SlopePenalty = ((-HeightDiff) / SegmentLen) * TerrainCosts.DownhillSlopePenaltyScale;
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
	float Minimum = 0.0f;
	return PlanRouteInternal(Field, ObstacleField, Start2D, Goal2D, Params, OutRoute, Minimum, false);
}

void FWSFTacticalRouteBatch25D::Begin(const FWSFBattleField25D& InField, const FWSFObstacleField25D& InObstacles,
	const FWSFTacticalPathParams& InParams)
{
	Field = &InField;
	Obstacles = &InObstacles;
	Params = InParams;
	// 来自调用方的 Body 可能指向栈上临时代价结构。内部搜索始终绑定自己的 TerrainCosts。
	Params.BodySpec.TerrainCostProfile = nullptr;
	Minimum = 0;
	if (Field->IsValidGrid())
	{
		Solver.ReserveForGrid(Field->GridWidth, Field->GridHeight);
		Solver.CorridorMasks.Init(0, Field->GetNumCells());
	}
}

bool FWSFTacticalRouteBatch25D::Plan(FVector2f Start, FVector2f Goal, FWSFTacticalRoute25D& OutRoute)
{
	if (!Field)
	{
		OutRoute.Reset();
		return false;
	}
	return Solver.PlanRouteInternal(*Field, *Obstacles, Start, Goal, Params, OutRoute, Minimum, true);
}

void FWSFTacticalPathfinder25D::PlanRoutes(const FWSFBattleField25D& Field, const FWSFObstacleField25D& Obstacles,
	const FWSFTacticalPathParams& Params, TConstArrayView<FRouteRequest> Requests)
{
	// 不跨批次复用判定。地形、障碍或兵种变化后，即使数组地址不变也不会读到旧结果。
	float Minimum = 0.0f;
	const bool bBatch = Requests.Num() > 1 && Field.IsValidGrid();
	if (bBatch)
	{
		CorridorMasks.Init(0, Field.GetNumCells());
	}
	for (const auto& Request : Requests)
	{
		PlanRouteInternal(Field, Obstacles, Request.Start, Request.Goal, Params, Request.Route, Minimum, bBatch);
	}
}

bool FWSFTacticalPathfinder25D::PlanRouteInternal(const FWSFBattleField25D& Field, const FWSFObstacleField25D& ObstacleField,
	FVector2f Start2D, FVector2f Goal2D, const FWSFTacticalPathParams& Params,
	FWSFTacticalRoute25D& OutRoute, float& MinPositiveMultiplier, bool bBatch)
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

	// 将本次寻路的地形通行代价契约绑定至有效 BodySpec，确保 IsFree / IsCorridorClear 同步遵守静动态禁行格
	FWSFMovementBodySpec EffectiveBodySpec = Params.BodySpec;
	EffectiveBodySpec.TerrainCostProfile = &Params.TerrainCosts;

	if (!ObstacleField.IsFree(Field, Start2D, EffectiveBodySpec)
		|| !ObstacleField.IsFree(Field, Goal2D, EffectiveBodySpec))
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

	SingleCellCostBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	float* RESTRICT CellCosts = SingleCellCostBuffer.GetData();
	if (MinPositiveMultiplier == 0.0f)
	{
		MinPositiveMultiplier = WSFTacticalPathInternal::UnreachableCost;

		for (int32 Idx = 0; Idx < NumCells; ++Idx)
		{
			bool bPassable = false;
			const float Mult = Params.TerrainCosts.EvaluateCellCost(Field, Idx, bPassable);
			CellCosts[Idx] = Mult;
			if (bPassable && Mult < MinPositiveMultiplier)
			{
				MinPositiveMultiplier = Mult;
			}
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

	const bool bDirectCorridorClear = ObstacleField.IsCorridorClear(Field, Start2D, Goal2D, EffectiveBodySpec);
	float DirectChordCost = WSFTacticalPathInternal::UnreachableCost;
	if (bDirectCorridorClear)
	{
		bool bChordPassable = false;
		DirectChordCost = EvaluateChordIntegratedCost(Field, Start2D, Goal2D, SingleCellCostBuffer, Params.TerrainCosts, bChordPassable);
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

	const TArray<uint8>& CellFreeMap = GetOrBuildClearanceMap(Field, ObstacleField, EffectiveBodySpec);
	const uint8* RESTRICT FreeData = CellFreeMap.GetData();

	GScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	FScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	HScoreBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	ParentCellBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	CellHeapPosBuffer.SetNumUninitialized(NumCells, EAllowShrinking::No);
	OpenHeapCells.Reset();
	OpenHeapCells.Reserve(NumCells);

	// 堆位置是本次查询有效性的唯一标记。起点和邻居均在首次入堆前写完 G、H、F 和父格，
	// 未访问格按不可达计分，避免每个成员都清空另外四张全图缓冲。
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
			if (!ObstacleField.IsCorridorClear(Field, Start2D, CellPos, EffectiveBodySpec))
			{
				continue;
			}
			bool bAttachPassable = false;
			const float AttachCost = EvaluateChordIntegratedCost(Field, Start2D, CellPos, SingleCellCostBuffer, Params.TerrainCosts, bAttachPassable);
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

		if (FMath::Abs(CurrPos.X - Goal2D.X) <= GoalAttachReachCm
			&& FMath::Abs(CurrPos.Y - Goal2D.Y) <= GoalAttachReachCm
			&& ObstacleField.IsCorridorClear(Field, CurrPos, Goal2D, EffectiveBodySpec))
		{
			bool bGoalChordPassable = false;
			const float GoalChordCost = EvaluateChordIntegratedCost(Field, CurrPos, Goal2D, SingleCellCostBuffer, Params.TerrainCosts, bGoalChordPassable);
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

			if (!Params.TerrainCosts.CanTraverseSlopeBetweenCells(Field, CurrX, CurrY, NX, NY, Params.BodySpec.MaxClimbHeightDelta))
			{
				continue;
			}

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

			const float StepWorldDist = NeighborStepFactor[Dir] * CellSize;
			const float HeightDiff = Field.Cells[NextIdx].BaseHeight - CurrElevation;

			float SlopePenalty = 0.0f;
			if (HeightDiff > 0.0f && Params.TerrainCosts.UphillSlopePenaltyScale > 0.0f)
			{
				SlopePenalty = (HeightDiff / StepWorldDist) * Params.TerrainCosts.UphillSlopePenaltyScale;
			}
			else if (HeightDiff < 0.0f && Params.TerrainCosts.DownhillSlopePenaltyScale > 0.0f)
			{
				SlopePenalty = ((-HeightDiff) / StepWorldDist) * Params.TerrainCosts.DownhillSlopePenaltyScale;
			}

			const float StepCost = StepWorldDist * (0.5f * (CurrMult + NextMult) + SlopePenalty);
			const float CandidateG = CurrG + StepCost;

			const float PreviousG = CellHeapPosBuffer[NextIdx] == HeapPosNotVisited
				? WSFTacticalPathInternal::UnreachableCost : GScoreBuffer[NextIdx];
			if (CandidateG < PreviousG)
			{
				// 只有更短的候选路径才需要扫掠。反向经过同一格边时仍按原方向独立判断。
				const FVector2f NextPos = Field.CellToWorldCenter(NX, NY);
				const uint16 Bit = static_cast<uint16>(1u << Dir);
				uint16 Mask = bBatch ? CorridorMasks[CurrIdx] : 0;
				if ((Mask & Bit) == 0)
				{
					Mask |= Bit;
					if (ObstacleField.IsCorridorClear(Field, CurrPos, NextPos, EffectiveBodySpec))
					{
						Mask |= static_cast<uint16>(Bit << 8);
					}
					if (bBatch)
					{
						CorridorMasks[CurrIdx] = Mask;
					}
				}
				if ((Mask & (Bit << 8)) == 0)
				{
					continue;
				}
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
			if (!ObstacleField.IsCorridorClear(Field, RawPoints[AnchorIdx], RawPoints[ProbeIdx], EffectiveBodySpec))
			{
				continue;
			}
			bool bShortcutPassable = false;
			const float ShortcutCost = EvaluateChordIntegratedCost(
				Field,
				RawPoints[AnchorIdx],
				RawPoints[ProbeIdx],
				SingleCellCostBuffer,
				Params.TerrainCosts,
				bShortcutPassable);

			const float ChainSegmentCost = RawCumCosts[ProbeIdx] - RawCumCosts[AnchorIdx];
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
		nullptr,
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
	FWSFEscapePlan25D& OutEscapePlan,
	const FWSFNavTerrainCostProfile* AfterTerrainCosts)
{
	return PlanEscapeInternal(
		Field,
		CurrentObstacles,
		&AfterChangeObstacles,
		nullptr,
		Start2D,
		BodySpec,
		OccupiedDiscs,
		OutEscapePlan,
		AfterTerrainCosts);
}

EWSFEscapeOutcome FWSFTacticalPathfinder25D::PlanEscapeInternal(
	const FWSFBattleField25D& Field,
	const FWSFObstacleField25D& CurrentObstacles,
	const FWSFObstacleField25D* OptionalAfterField,
	const FWSFObstacleShape25D* OptionalCandidateShape,
	FVector2f Start2D,
	const FWSFMovementBodySpec& BodySpec,
	TConstArrayView<FWSFOccupiedDisc2D> OccupiedDiscs,
	FWSFEscapePlan25D& OutEscapePlan,
	const FWSFNavTerrainCostProfile* AfterTerrainCosts)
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

	// 形状变化与地表禁行共用单向退出搜索。姿态、碰撞半径、坡度能力始终沿用同一实体的规格。
	FWSFMovementBodySpec AfterBody = BodySpec;
	if (AfterTerrainCosts)
	{
		AfterBody.TerrainCostProfile = AfterTerrainCosts;
	}
	auto IsFreeAfter = [&](FVector2f Pos) -> bool
	{
		return OptionalAfterField
			? OptionalAfterField->IsFree(Field, Pos, AfterBody)
			: CurrentObstacles.IsFree(Field, Pos, BodySpec, OptionalCandidateShape);
	};

	auto IsCorridorClearAfter = [&](FVector2f A, FVector2f B) -> bool
	{
		return OptionalAfterField
			? OptionalAfterField->IsCorridorClear(Field, A, B, AfterBody)
			: CurrentObstacles.IsCorridorClear(Field, A, B, BodySpec, OptionalCandidateShape);
	};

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
			return OptionalAfterField->CanInteractLocally(Field, A, B, BodySpec.BodyHeight, BodySpec.BlockingLayerMask);
		}
		if (!CurrentObstacles.CanInteractLocally(Field, A, B, BodySpec.BodyHeight, BodySpec.BlockingLayerMask))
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
				0.0f,
				MinGZ + BodySpec.BottomClearance,
				MaxGZ + FMath::Max(BodySpec.BottomClearance, BodySpec.BodyHeight),
				bInfH,
				BodySpec.BlockingLayerMask))
			{
				return false;
			}
		}
		return true;
	};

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

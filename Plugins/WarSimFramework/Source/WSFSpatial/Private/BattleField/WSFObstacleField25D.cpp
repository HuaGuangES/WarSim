// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFObstacleField25D)

/** 障碍场负责唯一的对象池、屏障与形状索引。所有修改在这里同步派生缓存，查询代码只读已发布的场。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFObstacleField25D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	CellSize = 100.0f;
	Origin2D = FVector2f::ZeroVector;
	GeometryRevision = 0;
	ClearanceTerrainHash = 0;
	ClearanceGeometryHash = 0;
	Obstacles.Reset();
	ActiveShapeLayers = 0;
	AliveObstacleHandles.Reset();
	Barriers.Reset();
	BarrierCellOffsets.Reset();
	BarrierCellIndices.Reset();
	ShapeCellOffsets.Reset();
	ShapeCellHandles.Reset();
	InteractionPrefixSum.Reset();
}

void FWSFObstacleField25D::RefreshAliveHandleCache()
{
	AliveObstacleHandles.Reset();
	AliveObstacleHandles.Reserve(Obstacles.NumAlive());
	Obstacles.ForEachAlive([&](FWSFObstacleId Handle, const FWSFObstacleShape25D& /*Shape*/)
	{
		AliveObstacleHandles.Add(Handle);
	});
}

void FWSFObstacleField25D::RebuildFromField(
	const FWSFBattleField25D& Field,
	float MinSlopeBarrierHeightStep,
	TConstArrayView<uint8> OptionalImpassablePaletteFlags)
{
	RefreshAliveHandleCache();
	CachedMinSlopeBarrierHeightStep = MinSlopeBarrierHeightStep;
	if (!Field.IsValidGrid())
	{
		GridWidth = 0;
		GridHeight = 0;
		ActiveShapeLayers = 0xff;
		ClearanceTerrainHash = 0;
		ClearanceGeometryHash = 0;
		Barriers.Reset();
		BarrierCellOffsets.Reset();
		BarrierCellIndices.Reset();
		ShapeCellOffsets.Reset();
		ShapeCellHandles.Reset();
		InteractionPrefixSum.Reset();
		++GeometryRevision;
		return;
	}

	GridWidth = Field.GridWidth;
	GridHeight = Field.GridHeight;
	CellSize = Field.CellSize;
	Origin2D = Field.Origin2D;

	// 场实例独立计数，复制后分别修改或 Reset 后重建都可能产生相同版本号。
	// 净空还取决于脚下高程与静态禁行边界，在重建屏障时一次性记录这些输入。
	FWSFChecksum TerrainHash;
	Field.AppendChecksum(TerrainHash);
	TerrainHash.AddFloat(MinSlopeBarrierHeightStep);
	TerrainHash.AddBytes(OptionalImpassablePaletteFlags.GetData(), OptionalImpassablePaletteFlags.Num());
	ClearanceTerrainHash = TerrainHash.Finalize();

	BuildBarriersFromField(Field, MinSlopeBarrierHeightStep, OptionalImpassablePaletteFlags);
	RebuildShapeSpatialIndexAndPrefixSum();
	++GeometryRevision;
}

void FWSFObstacleField25D::RefreshShapeIndex(const FWSFBattleField25D& Field)
{
	if (!Field.IsValidGrid())
	{
		// 仍允许脱离有效网格使用三维射线。屏蔽过期的矩形和通道缓存，退回有序遍历。
		InteractionPrefixSum.Reset();
		ActiveShapeLayers = 0xff;
	}
	else if (!IsSynchronizedWithField(Field))
	{
		RebuildFromField(Field, CachedMinSlopeBarrierHeightStep);
		return;
	}
	else
	{
		RebuildShapeSpatialIndexAndPrefixSum();
	}
	++GeometryRevision;
}

FWSFObstacleId FWSFObstacleField25D::AddObstacle(const FWSFBattleField25D& Field, const FWSFObstacleShape25D& InShape)
{
	FWSFObstacleShape25D Sanitized = InShape;
	Sanitized.RefreshDerivedGeometry();

	const FWSFObstacleId NewId = Obstacles.Emplace(Sanitized);
	RefreshAliveHandleCache();
	RefreshShapeIndex(Field);
	return NewId;
}

bool FWSFObstacleField25D::RemoveObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId)
{
	if (!Obstacles.Release(ObstacleId))
	{
		return false;
	}
	RefreshAliveHandleCache();
	RefreshShapeIndex(Field);
	return true;
}

bool FWSFObstacleField25D::SetObstacleEnabled(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId, bool bNewEnabled)
{
	FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ObstacleId);
	if (!ShapePtr)
	{
		return false;
	}

	if (ShapePtr->bEnabled == bNewEnabled)
	{
		return true;
	}

	ShapePtr->bEnabled = bNewEnabled;
	RefreshShapeIndex(Field);
	return true;
}

bool FWSFObstacleField25D::UpdateObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId, const FWSFObstacleShape25D& NewShape)
{
	FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ObstacleId);
	if (!ShapePtr)
	{
		return false;
	}

	*ShapePtr = NewShape;
	ShapePtr->RefreshDerivedGeometry();
	RefreshShapeIndex(Field);
	return true;
}

const FWSFObstacleShape25D* FWSFObstacleField25D::FindObstacle(FWSFObstacleId ObstacleId) const
{
	return Obstacles.TryGet(ObstacleId);
}

// 先按固定顺序枚举地形共享边，再分两遍计算格桶的偏移和内容。相邻格共用一条边，端点格也要纳入查询。
void FWSFObstacleField25D::BuildBarriersFromField(
	const FWSFBattleField25D& Field,
	float MinSlopeBarrierHeightStep,
	TConstArrayView<uint8> ImpassablePaletteFlags)
{
	Barriers.Reset();
	const int32 NumCells = GridWidth * GridHeight;

	auto IsStaticImpassablePalette = [&](const FWSFBattleCell& Cell) -> bool
	{
		const int32 PaletteIdx = static_cast<int32>(Cell.TerrainPaletteIndex);
		return PaletteIdx < ImpassablePaletteFlags.Num() && ImpassablePaletteFlags[PaletteIdx] != 0;
	};

	auto EvaluateSharedEdgeBarrier = [&](
		bool bSideAValid,
		int32 AX,
		int32 AY,
		bool bSideBValid,
		int32 BX,
		int32 BY,
		float& OutHeightStepCm,
		uint8& OutPaletteA,
		uint8& OutPaletteB) -> bool
	{
		OutHeightStepCm = 0.0f;
		OutPaletteA = 0;
		OutPaletteB = 0;

		if (!bSideAValid && !bSideBValid)
		{
			return false;
		}
		// 地图四条外边界：绝对硬屏障（HeightStepCm = 0）
		if (!bSideAValid || !bSideBValid)
		{
			return true;
		}

		const FWSFBattleCell& CellA = Field.GetCell(AX, AY);
		const FWSFBattleCell& CellB = Field.GetCell(BX, BY);
		OutPaletteA = CellA.TerrainPaletteIndex;
		OutPaletteB = CellB.TerrainPaletteIndex;

		// 静态禁行地形（如深渊/岩壁）与可通行地面的交界边：绝对硬屏障（HeightStepCm = 0）
		if (IsStaticImpassablePalette(CellA) != IsStaticImpassablePalette(CellB))
		{
			return true;
		}

		// 潜在连续陡坡边：高差超过 MinSlopeBarrierHeightStep 时登记具体高差与两侧调色板，查询期按各兵种与地表抓地系数精确过滤
		if (MinSlopeBarrierHeightStep >= 0.0f)
		{
			const float HeightStep = FMath::Abs(CellA.BaseHeight - CellB.BaseHeight);
			if (HeightStep > MinSlopeBarrierHeightStep)
			{
				OutHeightStepCm = HeightStep;
				return true;
			}
		}

		return false;
	};

	for (int32 Y = 0; Y < GridHeight; ++Y)
	{
		const float WorldY0 = Origin2D.Y + static_cast<float>(Y) * CellSize;
		const float WorldY1 = Origin2D.Y + static_cast<float>(Y + 1) * CellSize;
		for (int32 X = 0; X <= GridWidth; ++X)
		{
			float HeightStepCm = 0.0f;
			uint8 PaletteA = 0;
			uint8 PaletteB = 0;
			if (EvaluateSharedEdgeBarrier(X > 0, X - 1, Y, X < GridWidth, X, Y, HeightStepCm, PaletteA, PaletteB))
			{
				const float WorldX = Origin2D.X + static_cast<float>(X) * CellSize;
				FWSFBarrierSegment25D& Seg = Barriers.AddDefaulted_GetRef();
				Seg.PointA = FVector2f(WorldX, WorldY0);
				Seg.PointB = FVector2f(WorldX, WorldY1);
				Seg.HeightStepCm = HeightStepCm;
				Seg.PaletteA = PaletteA;
				Seg.PaletteB = PaletteB;
			}
		}
	}

	for (int32 Y = 0; Y <= GridHeight; ++Y)
	{
		const float WorldY = Origin2D.Y + static_cast<float>(Y) * CellSize;
		for (int32 X = 0; X < GridWidth; ++X)
		{
			float HeightStepCm = 0.0f;
			uint8 PaletteA = 0;
			uint8 PaletteB = 0;
			if (EvaluateSharedEdgeBarrier(Y > 0, X, Y - 1, Y < GridHeight, X, Y, HeightStepCm, PaletteA, PaletteB))
			{
				const float WorldX0 = Origin2D.X + static_cast<float>(X) * CellSize;
				const float WorldX1 = Origin2D.X + static_cast<float>(X + 1) * CellSize;
				FWSFBarrierSegment25D& Seg = Barriers.AddDefaulted_GetRef();
				Seg.PointA = FVector2f(WorldX0, WorldY);
				Seg.PointB = FVector2f(WorldX1, WorldY);
				Seg.HeightStepCm = HeightStepCm;
				Seg.PaletteA = PaletteA;
				Seg.PaletteB = PaletteB;
			}
		}
	}

	// 构建扁平化 CSR 屏障网格分桶（同时登记格线两侧及相邻端点格，杜绝零半径贴线漏边）
	BarrierCellOffsets.Init(0, NumCells + 1);
	const float InvCellSize = 1.0f / CellSize;

	auto ComputeBarrierCellRange = [&](const FWSFBarrierSegment25D& Seg, int32& OutMinX, int32& OutMaxX, int32& OutMinY, int32& OutMaxY)
	{
		const float LocalMinX = (FMath::Min(Seg.PointA.X, Seg.PointB.X) - Origin2D.X) * InvCellSize;
		const float LocalMaxX = (FMath::Max(Seg.PointA.X, Seg.PointB.X) - Origin2D.X) * InvCellSize;
		const float LocalMinY = (FMath::Min(Seg.PointA.Y, Seg.PointB.Y) - Origin2D.Y) * InvCellSize;
		const float LocalMaxY = (FMath::Max(Seg.PointA.Y, Seg.PointB.Y) - Origin2D.Y) * InvCellSize;

		OutMinX = FMath::Clamp(FMath::FloorToInt(LocalMinX - 1.0e-3f), 0, GridWidth - 1);
		OutMaxX = FMath::Clamp(FMath::FloorToInt(LocalMaxX + 1.0e-3f), 0, GridWidth - 1);
		OutMinY = FMath::Clamp(FMath::FloorToInt(LocalMinY - 1.0e-3f), 0, GridHeight - 1);
		OutMaxY = FMath::Clamp(FMath::FloorToInt(LocalMaxY + 1.0e-3f), 0, GridHeight - 1);
	};

	for (int32 SegIdx = 0; SegIdx < Barriers.Num(); ++SegIdx)
	{
		int32 X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
		ComputeBarrierCellRange(Barriers[SegIdx], X0, X1, Y0, Y1);
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				++BarrierCellOffsets[RowOff + X + 1];
			}
		}
	}

	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		BarrierCellOffsets[CellIdx + 1] += BarrierCellOffsets[CellIdx];
	}

	BarrierCellIndices.SetNumUninitialized(BarrierCellOffsets[NumCells]);
	TArray<int32> WriteCursors = BarrierCellOffsets;

	for (int32 SegIdx = 0; SegIdx < Barriers.Num(); ++SegIdx)
	{
		int32 X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
		ComputeBarrierCellRange(Barriers[SegIdx], X0, X1, Y0, Y1);
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				BarrierCellIndices[WriteCursors[CellIdx]++] = SegIdx;
			}
		}
	}
}

// 形状桶与局部交互前缀和必须一起重建，确保净空缓存和早退判断对应同一版障碍。
void FWSFObstacleField25D::RebuildShapeSpatialIndexAndPrefixSum()
{
	const int32 NumCells = GridWidth * GridHeight;
	ShapeCellOffsets.Init(0, NumCells + 1);
	const float InvCellSize = 1.0f / CellSize;

	auto ComputeShapeCellBounds = [&](const FWSFObstacleShape25D& Shape, int32& OutMinX, int32& OutMaxX, int32& OutMinY, int32& OutMaxY) -> bool
	{
		FVector2f AABBMin, AABBMax;
		Shape.ComputeWorldAABB2D(AABBMin, AABBMax);

		const FVector2f GridMaxWorld(
			Origin2D.X + static_cast<float>(GridWidth) * CellSize,
			Origin2D.Y + static_cast<float>(GridHeight) * CellSize);

		if (AABBMax.X < Origin2D.X || AABBMax.Y < Origin2D.Y || AABBMin.X > GridMaxWorld.X || AABBMin.Y > GridMaxWorld.Y)
		{
			return false;
		}

		OutMinX = FMath::Clamp(FMath::FloorToInt(((AABBMin.X - Origin2D.X) * InvCellSize) - 1.0e-3f), 0, GridWidth - 1);
		OutMaxX = FMath::Clamp(FMath::FloorToInt(((AABBMax.X - Origin2D.X) * InvCellSize) + 1.0e-3f), 0, GridWidth - 1);
		OutMinY = FMath::Clamp(FMath::FloorToInt(((AABBMin.Y - Origin2D.Y) * InvCellSize) - 1.0e-3f), 0, GridHeight - 1);
		OutMaxY = FMath::Clamp(FMath::FloorToInt(((AABBMax.Y - Origin2D.Y) * InvCellSize) + 1.0e-3f), 0, GridHeight - 1);
		return true;
	};

	FWSFChecksum GeometryHash;
	GeometryHash.AddUInt64(ClearanceTerrainHash);
	ActiveShapeLayers = 0;
	ForEachObstacle([&](FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled)
		{
			return;
		}
		Shape.AppendChecksum(GeometryHash);
		ActiveShapeLayers |= Shape.CollisionLayerMask;
		int32 X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
		if (!ComputeShapeCellBounds(Shape, X0, X1, Y0, Y1))
		{
			return;
		}
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				++ShapeCellOffsets[RowOff + X + 1];
			}
		}
	});

	ClearanceGeometryHash = GeometryHash.Finalize();
	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		ShapeCellOffsets[CellIdx + 1] += ShapeCellOffsets[CellIdx];
	}

	ShapeCellHandles.SetNumUninitialized(ShapeCellOffsets[NumCells]);
	TArray<int32> WriteCursors = ShapeCellOffsets;

	ForEachObstacle([&](FWSFObstacleId Handle, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled)
		{
			return;
		}
		int32 X0 = 0, X1 = 0, Y0 = 0, Y1 = 0;
		if (!ComputeShapeCellBounds(Shape, X0, X1, Y0, Y1))
		{
			return;
		}
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				ShapeCellHandles[WriteCursors[CellIdx]++] = Handle;
			}
		}
	});

	// 构建 (GridWidth + 1) x (GridHeight + 1) 二维前缀和表（供 CanInteractLocally 执行 O(1) 无阻挡证明）
	const int32 Stride = GridWidth + 1;
	InteractionPrefixSum.Init(0, Stride * (GridHeight + 1));

	for (int32 Y = 0; Y < GridHeight; ++Y)
	{
		int32 RowRunningSum = 0;
		const int32 CellRowOff = Y * GridWidth;
		for (int32 X = 0; X < GridWidth; ++X)
		{
			const int32 CellIdx = CellRowOff + X;
			const bool bHasBarrier = (BarrierCellOffsets[CellIdx + 1] > BarrierCellOffsets[CellIdx]);

			// 所有通道共用前缀和，空矩形必须对任意查询掩码都安全。
			// 形状桶只登记已启用的障碍，具体通道与高度交给精确走廊检测过滤。
			const bool bHasShape = ShapeCellOffsets[CellIdx + 1] > ShapeCellOffsets[CellIdx];
			RowRunningSum += (bHasBarrier || bHasShape) ? 1 : 0;
			InteractionPrefixSum[(Y + 1) * Stride + (X + 1)] = InteractionPrefixSum[Y * Stride + (X + 1)] + RowRunningSum;
		}
	}
}

void FWSFObstacleField25D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(GridWidth);
	Checksum.AddInt32(GridHeight);
	Checksum.AddFloat(CellSize);
	Checksum.AddFloat(CachedMinSlopeBarrierHeightStep);
	Checksum.AddVector2f(Origin2D);
	Checksum.AddUInt64(GeometryRevision);
	Obstacles.AppendChecksum(Checksum, [](FWSFChecksum& Cs, FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
	{
		Shape.AppendChecksum(Cs);
	});
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

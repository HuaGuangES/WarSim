// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFObstacleField25D)

/** 障碍场负责唯一的对象池、屏障与形状索引。所有修改在这里同步派生缓存，查询代码只读已发布的场。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleBinding
{
	static void Align(const FWSFBattleField25D& Field, FWSFObstacleShape25D& Shape)
	{
		if (Shape.GroundHeightCm > 0.f && Field.IsValidGrid())
		{
			Shape.BottomZ = Field.SampleGroundHeight(Shape.Center2D);
			Shape.TopZ = Shape.BottomZ + Shape.GroundHeightCm;
		}
	}

	/** 预检与建桶共用半开格矩形。贴着格线的形状同时登记两侧，场外形状不消耗引用。 */
	struct FShapeGrid
	{
		int32 Width, Height;
		float Step;
		FVector2f Origin;

		bool GetBounds(const FWSFObstacleShape25D& Shape, FIntRect& Out) const
		{
			FVector2f Min, Max;
			Shape.ComputeWorldAABB2D(Min, Max);
			if (Min.ContainsNaN() || Max.ContainsNaN()) { return false; }
			if (!Shape.bEnabled || Max.X < Origin.X || Max.Y < Origin.Y
				|| Min.X > Origin.X + float(Width) * Step || Min.Y > Origin.Y + float(Height) * Step)
			{
				Out = FIntRect(0, 0, 0, 0);
				return true;
			}

			// 先按场地边界裁剪再转整数，避免横跨全场的超大形状在转换时回绕。
			const auto Cell = [](float Local, int32 Count)
			{
				if (Local <= 0.f) { return 0; }
				if (Local >= float(Count)) { return Count - 1; }
				return FMath::FloorToInt(Local);
			};
			const float InvStep = 1.f / Step;
			Out.Min.X = Cell((Min.X - Origin.X) * InvStep - 1.e-3f, Width);
			Out.Min.Y = Cell((Min.Y - Origin.Y) * InvStep - 1.e-3f, Height);
			Out.Max.X = Cell((Max.X - Origin.X) * InvStep + 1.e-3f, Width) + 1;
			Out.Max.Y = Cell((Max.Y - Origin.Y) * InvStep + 1.e-3f, Height) + 1;
			return true;
		}
	};
}

void FWSFObstacleShape25D::RefreshForField(const FWSFBattleField25D& Field)
{
	RefreshDerivedGeometry();
	WSFObstacleBinding::Align(Field, *this);
}

void FWSFObstacleField25D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	CellSize = 100.0f;
	Origin2D = FVector2f::ZeroVector;
	GeometryRevision = 0;
	++ShapeRevision;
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
		++ShapeRevision;
		return;
	}

	GridWidth = Field.GridWidth;
	GridHeight = Field.GridHeight;
	CellSize = Field.CellSize;
	Origin2D = Field.Origin2D;

	// 逻辑形变只更新显式跟随地面的形状。固定墙、门和悬空障碍继续使用初始世界高程。
	bool bMovedGroundShape = false;
	Obstacles.ForEachAlive([&](FWSFObstacleId, FWSFObstacleShape25D& Shape)
	{
		const float Bottom = Shape.BottomZ;
		const float Top = Shape.TopZ;
		WSFObstacleBinding::Align(Field, Shape);
		// 形状可能横跨多个块。仅在没有独立模型且世界高度确实变化时要求整图复查。
		bMovedGroundShape |= !Shape.bHasOwnVisual && (Bottom != Shape.BottomZ || Top != Shape.TopZ);
	});
	if (bMovedGroundShape) { ++ShapeRevision; }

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
	++ShapeRevision;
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
	Sanitized.RefreshForField(Field);

	const FWSFObstacleId NewId = Obstacles.Emplace(Sanitized);
	RefreshAliveHandleCache();
	RefreshShapeIndex(Field);
	return NewId;
}

bool FWSFObstacleField25D::AddObstacles(const FWSFBattleField25D& Field,
	TConstArrayView<FWSFObstacleShape25D> Shapes, TArray<FWSFObstacleId>& Out)
{
	Out.Reset();
	if (Shapes.IsEmpty()) { return true; }
	if (Shapes.Num() > 131072 || !Field.IsValidGrid() || !FMath::IsFinite(Field.CellSize) || Field.Origin2D.ContainsNaN()
		|| Shapes.Num() > MAX_int32 - Obstacles.NumAlive()) { return false; }

	// 已同步时沿用现有索引的网格参数和引用总数，和 RefreshShapeIndex 的选择一致。
	// 换网格会改变每个旧形状的覆盖格数，必须先按目标场重新计数，再决定能否分配新槽位。
	constexpr int64 MaxEntries = 8 * 1024 * 1024;
	const bool bReuseGrid = IsSynchronizedWithField(Field);
	const auto Grid = bReuseGrid
		? WSFObstacleBinding::FShapeGrid{GridWidth, GridHeight, CellSize, Origin2D}
		: WSFObstacleBinding::FShapeGrid{Field.GridWidth, Field.GridHeight, Field.CellSize, Field.Origin2D};
	int64 Entries = bReuseGrid ? ShapeCellHandles.Num() : 0;
	const auto Fits = [&](const FWSFObstacleShape25D& Shape)
	{
		FIntRect Bounds;
		if (!Grid.GetBounds(Shape, Bounds) || !FMath::IsFinite(Shape.BottomZ) || !FMath::IsFinite(Shape.TopZ))
		{
			return false;
		}
		Entries += int64(Bounds.Width()) * Bounds.Height();
		return Entries <= MaxEntries;
	};
	if (!bReuseGrid)
	{
		for (const auto Handle : AliveObstacleHandles)
		{
			auto Existing = Obstacles.GetChecked(Handle);
			WSFObstacleBinding::Align(Field, Existing);
			if (!Fits(Existing)) { return false; }
		}
	}

	// 先在独立缓冲内规范化全部形状。通过前不触碰世代池，失败也无需回滚已分配过的世代。
	TArray<FWSFObstacleShape25D> Prepared;
	Prepared.Reserve(Shapes.Num());
	for (const auto& Shape : Shapes)
	{
		if (Shape.Center2D.ContainsNaN() || Shape.HalfExtents2D.ContainsNaN()
			|| !FMath::IsFinite(Shape.Radius) || !FMath::IsFinite(Shape.YawRadians)
			|| !FMath::IsFinite(Shape.BottomZ) || !FMath::IsFinite(Shape.TopZ)
			|| !FMath::IsFinite(Shape.GroundHeightCm) || Shape.GroundHeightCm < 0.f
			|| uint8(Shape.Kind) > uint8(EWSFObstacleShapeKind::Capsule)) { return false; }
		auto& Item = Prepared.Add_GetRef(Shape);
		Item.RefreshForField(Field);
		if (!Fits(Item)) { return false; }
	}
	Out.Reserve(Shapes.Num());
	Obstacles.Reserve(Obstacles.NumAlive() + Shapes.Num());
	for (const auto& Shape : Prepared) { Out.Add(Obstacles.Emplace(Shape)); }
	RefreshAliveHandleCache();
	RefreshShapeIndex(Field);
	GeometryRevision += uint64(Shapes.Num() - 1);
	return true;
}

bool FWSFObstacleField25D::RemoveObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId)
{
	return RemoveObstacles(Field, MakeArrayView(&ObstacleId, 1)) == 1;
}

int32 FWSFObstacleField25D::RemoveObstacles(const FWSFBattleField25D& Field,
	TConstArrayView<FWSFObstacleId> Handles)
{
	if (Handles.IsEmpty() || !Obstacles.NumAlive()) { return 0; }
	int32 Released = 0;
	if (Handles.Num() == 1)
	{
		Released = Obstacles.Release(Handles[0]) ? 1 : 0;
	}
	else
	{
		// 先校验世代再按槽位去重，旧句柄不得误删同槽的新对象。批量回收只重排一次空闲栈，
		// 避免按槽位升序破障时逐个插到降序栈头，反复搬移所有已释放下标。
		TBitArray<> Pending(false, Obstacles.GetMaxSlotSpan());
		for (const auto Handle : Handles)
		{
			if (Obstacles.IsValidHandle(Handle)) { Pending[Handle.GetIndex()] = true; }
		}
		Released = Obstacles.ReleaseIf([&](FWSFObstacleId Handle, const FWSFObstacleShape25D&)
		{
			return bool(Pending[Handle.GetIndex()]);
		});
	}
	if (Released)
	{
		RefreshAliveHandleCache();
		RefreshShapeIndex(Field);
		GeometryRevision += uint64(Released - 1);
	}
	return Released;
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
	ShapePtr->RefreshForField(Field);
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

	auto IsStaticImpassablePalette = [&](int32 CellIndex) -> bool
	{
		const int32 PaletteIdx = Field.SurfaceKeyForTable(CellIndex, ImpassablePaletteFlags.Num());
		return PaletteIdx < ImpassablePaletteFlags.Num() && ImpassablePaletteFlags[PaletteIdx] != 0;
	};

	auto EvaluateSharedEdgeBarrier = [&](
		bool bSideAValid,
		int32 AX,
		int32 AY,
		bool bSideBValid,
		int32 BX,
		int32 BY,
		FWSFBarrierSegment25D& Segment) -> bool
	{
		if (!bSideAValid && !bSideBValid)
		{
			return false;
		}
		// 地图四条外边界：绝对硬屏障（HeightStepCm = 0）
		if (!bSideAValid || !bSideBValid)
		{
			return true;
		}

		const int32 IndexA = Field.GetCellIndex(AX, AY);
		const int32 IndexB = Field.GetCellIndex(BX, BY);
		const FWSFBattleCell& CellA = Field.Cells[IndexA];
		const FWSFBattleCell& CellB = Field.Cells[IndexB];

		// 静态禁行地形（如深渊/岩壁）与可通行地面的交界边：绝对硬屏障（HeightStepCm = 0）
		if (!ImpassablePaletteFlags.IsEmpty() && IsStaticImpassablePalette(IndexA) != IsStaticImpassablePalette(IndexB))
		{
			return true;
		}

		// 潜在连续陡坡边：高差超过 MinSlopeBarrierHeightStep 时登记具体高差与两侧调色板，查询期按各兵种与地表抓地系数精确过滤
		if (MinSlopeBarrierHeightStep >= 0.0f)
		{
			const float HeightStep = FMath::Abs(CellA.BaseHeight - CellB.BaseHeight);
			if (HeightStep > MinSlopeBarrierHeightStep)
			{
				Segment.HeightStepCm = HeightStep;
				Segment.PaletteA = CellA.TerrainPaletteIndex;
				Segment.PaletteB = CellB.TerrainPaletteIndex;
				Segment.SurfaceA = Field.SurfaceKey(IndexA);
				Segment.SurfaceB = Field.SurfaceKey(IndexB);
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
			FWSFBarrierSegment25D Seg;
			if (EvaluateSharedEdgeBarrier(X > 0, X - 1, Y, X < GridWidth, X, Y, Seg))
			{
				const float WorldX = Origin2D.X + static_cast<float>(X) * CellSize;
				Seg.PointA = FVector2f(WorldX, WorldY0);
				Seg.PointB = FVector2f(WorldX, WorldY1);
				Barriers.Add(Seg);
			}
		}
	}

	for (int32 Y = 0; Y <= GridHeight; ++Y)
	{
		const float WorldY = Origin2D.Y + static_cast<float>(Y) * CellSize;
		for (int32 X = 0; X < GridWidth; ++X)
		{
			FWSFBarrierSegment25D Seg;
			if (EvaluateSharedEdgeBarrier(Y > 0, X, Y - 1, Y < GridHeight, X, Y, Seg))
			{
				const float WorldX0 = Origin2D.X + static_cast<float>(X) * CellSize;
				const float WorldX1 = Origin2D.X + static_cast<float>(X + 1) * CellSize;
				Seg.PointA = FVector2f(WorldX0, WorldY);
				Seg.PointB = FVector2f(WorldX1, WorldY);
				Barriers.Add(Seg);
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
	const WSFObstacleBinding::FShapeGrid Grid{GridWidth, GridHeight, CellSize, Origin2D};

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
		FIntRect Bounds;
		if (!Grid.GetBounds(Shape, Bounds)) { return; }
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = Bounds.Min.X; X < Bounds.Max.X; ++X)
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
		FIntRect Bounds;
		if (!Grid.GetBounds(Shape, Bounds)) { return; }
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = Bounds.Min.X; X < Bounds.Max.X; ++X)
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

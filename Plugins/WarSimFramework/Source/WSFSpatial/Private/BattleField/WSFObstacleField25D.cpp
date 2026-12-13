// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFObstacleField25D)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleGeometryInternal
{
	/** 严格 IEEE-754 确定性二维向量归一化。 */
	FORCEINLINE FVector2f NormalizeSafe2D(FVector2f Vec, FVector2f Fallback = FVector2f(1.0f, 0.0f))
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= 1.0e-8f)
		{
			return Fallback;
		}
		return Vec * (1.0f / FMath::Sqrt(LenSq));
	}

	/** 严格 IEEE-754 确定性三维向量归一化。 */
	FORCEINLINE FVector3f NormalizeSafe3D(const FVector3f& Vec, const FVector3f& Fallback = FVector3f(0.0f, 0.0f, 1.0f))
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= 1.0e-8f)
		{
			return Fallback;
		}
		return Vec * (1.0f / FMath::Sqrt(LenSq));
	}

	/** 二维叉积 (B - A) x (C - A)。 */
	FORCEINLINE float Cross2D(FVector2f A, FVector2f B, FVector2f C)
	{
		return (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
	}

	/** 点 P 到闭线段 [U, V] 的最短距离平方（零除安全）。 */
	FORCEINLINE float PointToSegmentDistSq2D(FVector2f P, FVector2f U, FVector2f V, FVector2f* OutClosestPoint = nullptr)
	{
		const FVector2f UV = V - U;
		const FVector2f UP = P - U;
		const float LenSq = UV.SizeSquared();
		float Alpha = 0.0f;
		if (LenSq > 1.0e-8f)
		{
			Alpha = FMath::Clamp(FVector2f::DotProduct(UP, UV) / LenSq, 0.0f, 1.0f);
		}
		const FVector2f Closest = U + UV * Alpha;
		if (OutClosestPoint)
		{
			*OutClosestPoint = Closest;
		}
		return (P - Closest).SizeSquared();
	}

	/** 判断两条二维闭线段 [A, B] 与 [C, D] 是否相交（含端点接触与共线重叠）。 */
	FORCEINLINE bool SegmentsIntersect2D(FVector2f A, FVector2f B, FVector2f C, FVector2f D)
	{
		const float MinABX = FMath::Min(A.X, B.X);
		const float MaxABX = FMath::Max(A.X, B.X);
		const float MinABY = FMath::Min(A.Y, B.Y);
		const float MaxABY = FMath::Max(A.Y, B.Y);

		const float MinCDX = FMath::Min(C.X, D.X);
		const float MaxCDX = FMath::Max(C.X, D.X);
		const float MinCDY = FMath::Min(C.Y, D.Y);
		const float MaxCDY = FMath::Max(C.Y, D.Y);

		if (MaxABX < MinCDX - 1.0e-5f || MinABX > MaxCDX + 1.0e-5f
			|| MaxABY < MinCDY - 1.0e-5f || MinABY > MaxCDY + 1.0e-5f)
		{
			return false;
		}

		const float C1 = Cross2D(A, B, C);
		const float C2 = Cross2D(A, B, D);
		const float C3 = Cross2D(C, D, A);
		const float C4 = Cross2D(C, D, B);

		if (((C1 > 0.0f && C2 < 0.0f) || (C1 < 0.0f && C2 > 0.0f))
			&& ((C3 > 0.0f && C4 < 0.0f) || (C3 < 0.0f && C4 > 0.0f)))
		{
			return true;
		}

		constexpr float EpsSq = 1.0e-8f;
		if (PointToSegmentDistSq2D(C, A, B) <= EpsSq
			|| PointToSegmentDistSq2D(D, A, B) <= EpsSq
			|| PointToSegmentDistSq2D(A, C, D) <= EpsSq
			|| PointToSegmentDistSq2D(B, C, D) <= EpsSq)
		{
			return true;
		}

		return false;
	}

	/** 点 P 到局部原点中心轴对齐矩形 [-HalfExtents, +HalfExtents] 的最短距离平方。 */
	FORCEINLINE float PointToCenteredBoxDistSq2D(FVector2f LocalP, FVector2f HalfExtents)
	{
		const FVector2f Clamped(
			FMath::Clamp(LocalP.X, -HalfExtents.X, HalfExtents.X),
			FMath::Clamp(LocalP.Y, -HalfExtents.Y, HalfExtents.Y));
		return (LocalP - Clamped).SizeSquared();
	}

	/** 判断二维闭线段 [LocalA, LocalB] 是否与中心轴对齐闭矩形 [-HalfExtents, +HalfExtents] 相交。 */
	FORCEINLINE bool SegmentHitsCenteredBox2D(FVector2f LocalA, FVector2f LocalB, FVector2f HalfExtents)
	{
		float TMin = 0.0f;
		float TMax = 1.0f;
		const FVector2f Delta = LocalB - LocalA;

		auto ClipAxis = [&](float StartVal, float DeltaVal, float HalfExtent) -> bool
		{
			if (FMath::Abs(DeltaVal) <= 1.0e-7f)
			{
				return (StartVal >= -HalfExtent) && (StartVal <= HalfExtent);
			}
			const float InvD = 1.0f / DeltaVal;
			float T0 = (-HalfExtent - StartVal) * InvD;
			float T1 = (HalfExtent - StartVal) * InvD;
			if (T0 > T1)
			{
				const float Tmp = T0;
				T0 = T1;
				T1 = Tmp;
			}
			TMin = FMath::Max(TMin, T0);
			TMax = FMath::Min(TMax, T1);
			return TMin <= TMax;
		};

		return ClipAxis(LocalA.X, Delta.X, HalfExtents.X) && ClipAxis(LocalA.Y, Delta.Y, HalfExtents.Y);
	}

	/** 判断扫掠胶囊体 ([A -> B], Radius) 是否命中屏障线段 [EdgeA -> EdgeB]。 */
	FORCEINLINE bool CapsuleHitsBarrierSegment2D(FVector2f A, FVector2f B, float Radius, FVector2f EdgeA, FVector2f EdgeB)
	{
		const float SafeRadius = FMath::Max(0.0f, Radius);
		if (FMath::Max(A.X, B.X) + SafeRadius < FMath::Min(EdgeA.X, EdgeB.X)
			|| FMath::Min(A.X, B.X) - SafeRadius > FMath::Max(EdgeA.X, EdgeB.X)
			|| FMath::Max(A.Y, B.Y) + SafeRadius < FMath::Min(EdgeA.Y, EdgeB.Y)
			|| FMath::Min(A.Y, B.Y) - SafeRadius > FMath::Max(EdgeA.Y, EdgeB.Y))
		{
			return false;
		}

		if (SegmentsIntersect2D(A, B, EdgeA, EdgeB))
		{
			return true;
		}

		if (SafeRadius <= 0.0f)
		{
			return false;
		}

		const float RadiusSq = SafeRadius * SafeRadius;
		const float MinDistSq = FMath::Min(
			FMath::Min(PointToSegmentDistSq2D(A, EdgeA, EdgeB), PointToSegmentDistSq2D(B, EdgeA, EdgeB)),
			FMath::Min(PointToSegmentDistSq2D(EdgeA, A, B), PointToSegmentDistSq2D(EdgeB, A, B)));
		return MinDistSq < RadiusSq;
	}
}

// ============================================================================
// FWSFObstacleShape25D 实现
// ============================================================================

void FWSFObstacleShape25D::RefreshDerivedGeometry()
{
	Radius = FMath::Max(0.0f, Radius);
	HalfExtents2D.X = FMath::Max(0.0f, HalfExtents2D.X);
	HalfExtents2D.Y = FMath::Max(0.0f, HalfExtents2D.Y);
	if (TopZ < BottomZ)
	{
		const float Tmp = BottomZ;
		BottomZ = TopZ;
		TopZ = Tmp;
	}

	float SinYaw = 0.0f;
	float CosYaw = 1.0f;
	WSFFloatMath::SinCosRad(YawRadians, SinYaw, CosYaw);
	CachedAxisX = FVector2f(CosYaw, SinYaw);
	CachedAxisY = FVector2f(-SinYaw, CosYaw);
}

void FWSFObstacleShape25D::ComputeWorldAABB2D(FVector2f& OutMin, FVector2f& OutMax) const
{
	if (Kind == EWSFObstacleShapeKind::Circle)
	{
		const FVector2f Ext(FMath::Max(0.0f, Radius), FMath::Max(0.0f, Radius));
		OutMin = Center2D - Ext;
		OutMax = Center2D + Ext;
		return;
	}

	const float ExtentX = FMath::Abs(CachedAxisX.X) * HalfExtents2D.X + FMath::Abs(CachedAxisY.X) * HalfExtents2D.Y;
	const float ExtentY = FMath::Abs(CachedAxisX.Y) * HalfExtents2D.X + FMath::Abs(CachedAxisY.Y) * HalfExtents2D.Y;
	const FVector2f WorldExt(ExtentX, ExtentY);
	OutMin = Center2D - WorldExt;
	OutMax = Center2D + WorldExt;
}

FWSFObstacleShape25D FWSFObstacleShape25D::MakeGroundRelativeCircle(
	const FWSFBattleField25D& Field,
	FVector2f InCenter2D,
	float InRadius,
	float LocalBottomOffsetCm,
	float LocalTopOffsetCm,
	uint8 InObstacleFlags)
{
	const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(InCenter2D) : 0.0f;
	FWSFObstacleShape25D Shape;
	Shape.Kind = EWSFObstacleShapeKind::Circle;
	Shape.Center2D = InCenter2D;
	Shape.Radius = FMath::Max(0.0f, InRadius);
	Shape.BottomZ = GroundZ + LocalBottomOffsetCm;
	Shape.TopZ = GroundZ + LocalTopOffsetCm;
	Shape.ObstacleFlags = InObstacleFlags;
	Shape.RefreshDerivedGeometry();
	return Shape;
}

FWSFObstacleShape25D FWSFObstacleShape25D::MakeGroundRelativeBox(
	const FWSFBattleField25D& Field,
	FVector2f InCenter2D,
	FVector2f InHalfExtents2D,
	float InYawRadians,
	float LocalBottomOffsetCm,
	float LocalTopOffsetCm,
	uint8 InObstacleFlags)
{
	const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(InCenter2D) : 0.0f;
	FWSFObstacleShape25D Shape;
	Shape.Kind = EWSFObstacleShapeKind::OrientedBox;
	Shape.Center2D = InCenter2D;
	Shape.HalfExtents2D = InHalfExtents2D;
	Shape.YawRadians = InYawRadians;
	Shape.BottomZ = GroundZ + LocalBottomOffsetCm;
	Shape.TopZ = GroundZ + LocalTopOffsetCm;
	Shape.ObstacleFlags = InObstacleFlags;
	Shape.RefreshDerivedGeometry();
	return Shape;
}

void FWSFObstacleShape25D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddUInt8(static_cast<uint8>(Kind));
	Checksum.AddVector2f(Center2D);
	Checksum.AddFloat(Radius);
	Checksum.AddVector2f(HalfExtents2D);
	Checksum.AddFloat(YawRadians);
	Checksum.AddFloat(BottomZ);
	Checksum.AddFloat(TopZ);
	Checksum.AddUInt8(ObstacleFlags);
	Checksum.AddBool(bBlocksMovement);
	Checksum.AddBool(bBlocksProjectiles);
	Checksum.AddBool(bEnabled);
}

// ============================================================================
// FWSFObstacleField25D 实现
// ============================================================================

void FWSFObstacleField25D::Reset()
{
	GridWidth = 0;
	GridHeight = 0;
	CellSize = 100.0f;
	Origin2D = FVector2f::ZeroVector;
	GeometryRevision = 0;
	Obstacles.Reset();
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

void FWSFObstacleField25D::RebuildFromField(const FWSFBattleField25D& Field)
{
	RefreshAliveHandleCache();
	if (!Field.IsValidGrid())
	{
		GridWidth = 0;
		GridHeight = 0;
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

	BuildBarriersFromField(Field);
	RebuildShapeSpatialIndexAndPrefixSum(Field);
	++GeometryRevision;
}

FWSFObstacleId FWSFObstacleField25D::AddObstacle(const FWSFBattleField25D& Field, const FWSFObstacleShape25D& InShape)
{
	FWSFObstacleShape25D Sanitized = InShape;
	Sanitized.RefreshDerivedGeometry();

	const FWSFObstacleId NewId = Obstacles.Emplace(Sanitized);
	RefreshAliveHandleCache();

	if (Field.IsValidGrid())
	{
		if (!IsSynchronizedWithField(Field))
		{
			RebuildFromField(Field);
			return NewId;
		}
		RebuildShapeSpatialIndexAndPrefixSum(Field);
	}

	++GeometryRevision;
	return NewId;
}

bool FWSFObstacleField25D::RemoveObstacle(const FWSFBattleField25D& Field, FWSFObstacleId ObstacleId)
{
	if (!Obstacles.Release(ObstacleId))
	{
		return false;
	}
	RefreshAliveHandleCache();

	if (Field.IsValidGrid())
	{
		if (!IsSynchronizedWithField(Field))
		{
			RebuildFromField(Field);
			return true;
		}
		RebuildShapeSpatialIndexAndPrefixSum(Field);
	}

	++GeometryRevision;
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
	if (Field.IsValidGrid())
	{
		if (!IsSynchronizedWithField(Field))
		{
			RebuildFromField(Field);
			return true;
		}
		RebuildShapeSpatialIndexAndPrefixSum(Field);
	}

	++GeometryRevision;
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

	if (Field.IsValidGrid())
	{
		if (!IsSynchronizedWithField(Field))
		{
			RebuildFromField(Field);
			return true;
		}
		RebuildShapeSpatialIndexAndPrefixSum(Field);
	}

	++GeometryRevision;
	return true;
}

const FWSFObstacleShape25D* FWSFObstacleField25D::FindObstacle(FWSFObstacleId ObstacleId) const
{
	return Obstacles.TryGet(ObstacleId);
}

void FWSFObstacleField25D::BuildBarriersFromField(const FWSFBattleField25D& Field)
{
	Barriers.Reset();
	const int32 NumCells = GridWidth * GridHeight;
	constexpr uint8 PotentialCellBlockFlags = FWSFBattleCell::DefaultBlockingMask;

	// 判定相邻两格共享格边是否构成连续屏障线段，并输出屏障标志（0 = 无条件外框/断崖屏障，非 0 = 网格属性屏障）
	auto EvaluateSharedEdgeBarrier = [&](bool bSideAValid, int32 AX, int32 AY, bool bSideBValid, int32 BX, int32 BY, uint8& OutEdgeFlags) -> bool
	{
		if (!bSideAValid && !bSideBValid)
		{
			return false;
		}
		// 地图四条外边界：无条件物理阻挡
		if (!bSideAValid || !bSideBValid)
		{
			OutEdgeFlags = 0;
			return true;
		}

		const FWSFBattleCell& CellA = Field.GetCell(AX, AY);
		const FWSFBattleCell& CellB = Field.GetCell(BX, BY);

		// 星际 2 式离散悬崖断层边（层级差 > 1，或层级差 == 1 且两侧均非斜坡）：无条件物理断崖屏障
		const int32 CliffDiff = FMath::Abs(static_cast<int32>(CellA.CliffLevel) - static_cast<int32>(CellB.CliffLevel));
		if (CliffDiff > 1 || (CliffDiff == 1 && !CellA.bIsRamp && !CellB.bIsRamp))
		{
			OutEdgeFlags = 0;
			return true;
		}

		// 网格级硬阻挡边界（保留位标志并集，使忽略 DynamicBlock 的攻城兵种能穿过动态路障但仍被静态墙体拦截）
		const uint8 CombinedBlockFlags = static_cast<uint8>((CellA.ObstacleFlags | CellB.ObstacleFlags) & PotentialCellBlockFlags);
		if (CombinedBlockFlags != 0)
		{
			OutEdgeFlags = CombinedBlockFlags;
			return true;
		}

		return false;
	};

	// 1. 扫描所有竖直格线 X ∈ [0 .. GridWidth], Y ∈ [0 .. GridHeight - 1]
	for (int32 Y = 0; Y < GridHeight; ++Y)
	{
		const float WorldY0 = Origin2D.Y + static_cast<float>(Y) * CellSize;
		const float WorldY1 = Origin2D.Y + static_cast<float>(Y + 1) * CellSize;
		for (int32 X = 0; X <= GridWidth; ++X)
		{
			uint8 EdgeFlags = 0;
			if (EvaluateSharedEdgeBarrier(X > 0, X - 1, Y, X < GridWidth, X, Y, EdgeFlags))
			{
				const float WorldX = Origin2D.X + static_cast<float>(X) * CellSize;
				FWSFBarrierSegment25D& Seg = Barriers.AddDefaulted_GetRef();
				Seg.PointA = FVector2f(WorldX, WorldY0);
				Seg.PointB = FVector2f(WorldX, WorldY1);
				Seg.ObstacleFlags = EdgeFlags;
			}
		}
	}

	// 2. 扫描所有水平格线 Y ∈ [0 .. GridHeight], X ∈ [0 .. GridWidth - 1]
	for (int32 Y = 0; Y <= GridHeight; ++Y)
	{
		const float WorldY = Origin2D.Y + static_cast<float>(Y) * CellSize;
		for (int32 X = 0; X < GridWidth; ++X)
		{
			uint8 EdgeFlags = 0;
			if (EvaluateSharedEdgeBarrier(Y > 0, X, Y - 1, Y < GridHeight, X, Y, EdgeFlags))
			{
				const float WorldX0 = Origin2D.X + static_cast<float>(X) * CellSize;
				const float WorldX1 = Origin2D.X + static_cast<float>(X + 1) * CellSize;
				FWSFBarrierSegment25D& Seg = Barriers.AddDefaulted_GetRef();
				Seg.PointA = FVector2f(WorldX0, WorldY);
				Seg.PointB = FVector2f(WorldX1, WorldY);
				Seg.ObstacleFlags = EdgeFlags;
			}
		}
	}

	// 3. 构建扁平化 CSR 屏障网格分桶（将每条格线同时登记进格线两侧及端点相邻格，确保零半径与贴线滑移 100% 不漏边）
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

void FWSFObstacleField25D::RebuildShapeSpatialIndexAndPrefixSum(const FWSFBattleField25D& Field)
{
	const int32 NumCells = GridWidth * GridHeight;
	ShapeCellOffsets.Init(0, NumCells + 1);
	const float InvCellSize = 1.0f / CellSize;

	// 计算形状闭合包围盒覆盖的网格区间（恰在格线上时向两侧同时登记 1e-3f 裕度，保证闭集相接无遗漏）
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

	// 第一趟：统计每格关联的激活形状数量
	ForEachObstacle([&](FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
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
				++ShapeCellOffsets[RowOff + X + 1];
			}
		}
	});

	for (int32 CellIdx = 0; CellIdx < NumCells; ++CellIdx)
	{
		ShapeCellOffsets[CellIdx + 1] += ShapeCellOffsets[CellIdx];
	}

	ShapeCellHandles.SetNumUninitialized(ShapeCellOffsets[NumCells]);
	TArray<int32> WriteCursors = ShapeCellOffsets;

	// 第二趟：按确定性槽位顺序填充 CSR 形状句柄索引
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

	// 第三趟：构建 (GridWidth + 1) x (GridHeight + 1) 二维前缀和表（用于 CanInteractLocally 的 O(1) 矩形无阻挡证明）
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
			const bool bCellBlocked = Field.Cells[CellIdx].IsBlocked();

			bool bHasMovementShape = false;
			for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
				if (ShapePtr && ShapePtr->bEnabled && ShapePtr->bBlocksMovement)
				{
					bHasMovementShape = true;
					break;
				}
			}

			RowRunningSum += (bHasBarrier || bCellBlocked || bHasMovementShape) ? 1 : 0;
			InteractionPrefixSum[(Y + 1) * Stride + (X + 1)] = InteractionPrefixSum[Y * Stride + (X + 1)] + RowRunningSum;
		}
	}
}

bool FWSFObstacleField25D::DoesShapeBlockDisc25D(
	const FWSFObstacleShape25D& Shape,
	FVector2f WorldPos2D,
	float Radius,
	float AgentBottomZ,
	float AgentTopZ,
	bool bInfiniteAgentHeight,
	uint8 BlockingMask)
{
	if (!Shape.bEnabled || !Shape.bBlocksMovement)
	{
		return false;
	}
	if (Shape.ObstacleFlags != 0 && (Shape.ObstacleFlags & BlockingMask) == 0)
	{
		return false;
	}
	if (!bInfiniteAgentHeight && !Shape.OverlapsVerticalRange(AgentBottomZ, AgentTopZ))
	{
		return false;
	}

	const float SafeRadius = FMath::Max(0.0f, Radius);
	if (Shape.Kind == EWSFObstacleShapeKind::Circle)
	{
		const float CombinedR = Shape.Radius + SafeRadius;
		const float DistSq = (WorldPos2D - Shape.Center2D).SizeSquared();
		return (SafeRadius > 0.0f) ? (DistSq < CombinedR * CombinedR) : (DistSq <= Shape.Radius * Shape.Radius);
	}

	const FVector2f Rel = WorldPos2D - Shape.Center2D;
	const FVector2f LocalP(
		FVector2f::DotProduct(Rel, Shape.CachedAxisX),
		FVector2f::DotProduct(Rel, Shape.CachedAxisY));

	// 闭集语义：圆心落在箱体内部或边界上直接判定占用；外部则比较圆到矩形真实最短距离 < Radius（相切不误判）
	if (FMath::Abs(LocalP.X) <= Shape.HalfExtents2D.X && FMath::Abs(LocalP.Y) <= Shape.HalfExtents2D.Y)
	{
		return true;
	}
	if (SafeRadius <= 0.0f)
	{
		return false;
	}

	const float DistSq = WSFObstacleGeometryInternal::PointToCenteredBoxDistSq2D(LocalP, Shape.HalfExtents2D);
	return DistSq < (SafeRadius * SafeRadius);
}

bool FWSFObstacleField25D::DoesShapeBlockCapsule25D(
	const FWSFObstacleShape25D& Shape,
	FVector2f Start2D,
	FVector2f End2D,
	float Radius,
	float SegmentMinBottomZ,
	float SegmentMaxTopZ,
	bool bInfiniteAgentHeight,
	uint8 BlockingMask)
{
	if (!Shape.bEnabled || !Shape.bBlocksMovement)
	{
		return false;
	}
	if (Shape.ObstacleFlags != 0 && (Shape.ObstacleFlags & BlockingMask) == 0)
	{
		return false;
	}
	if (!bInfiniteAgentHeight && !Shape.OverlapsVerticalRange(SegmentMinBottomZ, SegmentMaxTopZ))
	{
		return false;
	}

	const float SafeRadius = FMath::Max(0.0f, Radius);
	if (Shape.Kind == EWSFObstacleShapeKind::Circle)
	{
		const float CombinedR = Shape.Radius + SafeRadius;
		const float DistSq = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(Shape.Center2D, Start2D, End2D);
		return (SafeRadius > 0.0f) ? (DistSq < CombinedR * CombinedR) : (DistSq <= Shape.Radius * Shape.Radius);
	}

	const FVector2f RelA = Start2D - Shape.Center2D;
	const FVector2f RelB = End2D - Shape.Center2D;
	const FVector2f LocalA(
		FVector2f::DotProduct(RelA, Shape.CachedAxisX),
		FVector2f::DotProduct(RelA, Shape.CachedAxisY));
	const FVector2f LocalB(
		FVector2f::DotProduct(RelB, Shape.CachedAxisX),
		FVector2f::DotProduct(RelB, Shape.CachedAxisY));

	const FVector2f ExpandedHalf = Shape.HalfExtents2D + FVector2f(SafeRadius, SafeRadius);
	if (FMath::Max(LocalA.X, LocalB.X) < -ExpandedHalf.X || FMath::Min(LocalA.X, LocalB.X) > ExpandedHalf.X
		|| FMath::Max(LocalA.Y, LocalB.Y) < -ExpandedHalf.Y || FMath::Min(LocalA.Y, LocalB.Y) > ExpandedHalf.Y)
	{
		return false;
	}

	if (WSFObstacleGeometryInternal::SegmentHitsCenteredBox2D(LocalA, LocalB, Shape.HalfExtents2D))
	{
		return true;
	}

	if (SafeRadius <= 0.0f)
	{
		return false;
	}

	const float HX = Shape.HalfExtents2D.X;
	const float HY = Shape.HalfExtents2D.Y;
	const float D0 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(-HX, -HY), LocalA, LocalB);
	const float D1 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(HX, -HY), LocalA, LocalB);
	const float D2 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(HX, HY), LocalA, LocalB);
	const float D3 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(-HX, HY), LocalA, LocalB);
	const float DA = WSFObstacleGeometryInternal::PointToCenteredBoxDistSq2D(LocalA, Shape.HalfExtents2D);
	const float DB = WSFObstacleGeometryInternal::PointToCenteredBoxDistSq2D(LocalB, Shape.HalfExtents2D);

	const float MinCornerDistSq = FMath::Min(FMath::Min(D0, D1), FMath::Min(D2, D3));
	const float MinDistSq = FMath::Min(MinCornerDistSq, FMath::Min(DA, DB));
	return MinDistSq < (SafeRadius * SafeRadius);
}

bool FWSFObstacleField25D::IsFree(
	const FWSFBattleField25D& Field,
	FVector2f WorldPos2D,
	const FWSFMovementBodySpec& BodySpec,
	const FWSFObstacleShape25D* ExtraCandidateShape) const
{
	if (!Field.IsValidGrid() || BodySpec.Radius < 0.0f)
	{
		return false;
	}

	const float SafeRadius = BodySpec.Radius;
	const FVector2f GridMin = Field.Origin2D;
	const FVector2f GridMax(
		Field.Origin2D.X + static_cast<float>(Field.GridWidth) * Field.CellSize,
		Field.Origin2D.Y + static_cast<float>(Field.GridHeight) * Field.CellSize);

	// 1. 战场外框边界净空校验（相切即 == SafeRadius 允许站立）
	if (WorldPos2D.X < GridMin.X + SafeRadius || WorldPos2D.Y < GridMin.Y + SafeRadius
		|| WorldPos2D.X > GridMax.X - SafeRadius || WorldPos2D.Y > GridMax.Y - SafeRadius)
	{
		return false;
	}

	// 2. 所在中心网格硬阻挡与液态深水校验
	const float InvCell = 1.0f / Field.CellSize;
	const int32 CenterX = FMath::Clamp(FMath::FloorToInt((WorldPos2D.X - GridMin.X) * InvCell), 0, Field.GridWidth - 1);
	const int32 CenterY = FMath::Clamp(FMath::FloorToInt((WorldPos2D.Y - GridMin.Y) * InvCell), 0, Field.GridHeight - 1);
	const FWSFBattleCell& CenterCell = Field.GetCell(CenterX, CenterY);

	if (CenterCell.IsBlockedByMask(BodySpec.BlockingMask))
	{
		return false;
	}
	if (!BodySpec.bAllowDeepWater && CenterCell.HasLiquidWater() && CenterCell.WaterDepth >= BodySpec.DeepWaterThreshold)
	{
		return false;
	}

	const float GroundZ = Field.SampleGroundHeight(WorldPos2D);
	const bool bInfiniteHeight = (BodySpec.BodyHeight <= 0.0f);
	const float AgentBottomZ = GroundZ + BodySpec.BottomClearance;
	const float AgentTopZ = GroundZ + FMath::Max(BodySpec.BottomClearance, BodySpec.BodyHeight);

	if (ExtraCandidateShape
		&& DoesShapeBlockDisc25D(*ExtraCandidateShape, WorldPos2D, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BodySpec.BlockingMask))
	{
		return false;
	}

	if (!IsSynchronizedWithField(Field))
	{
		return true;
	}

	const int32 X0 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.X - SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.X + SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.Y - SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.Y + SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const float RadiusSq = SafeRadius * SafeRadius;

	// 3. 局部桶屏障线段净空校验（断崖边缘与阻挡格边真实圆距离 < Radius 才阻挡）
	if (SafeRadius > 0.0f)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				if (!BodySpec.bAllowDeepWater)
				{
					const FWSFBattleCell& SubCell = Field.Cells[CellIdx];
					if (SubCell.HasLiquidWater() && SubCell.WaterDepth >= BodySpec.DeepWaterThreshold)
					{
						// 精确判定圆盘是否实质侵入该深水格（相切放行）
						const FVector2f CellMin(Origin2D.X + static_cast<float>(X) * CellSize, Origin2D.Y + static_cast<float>(Y) * CellSize);
						const FVector2f CellMax = CellMin + FVector2f(CellSize, CellSize);
						const FVector2f Nearest(FMath::Clamp(WorldPos2D.X, CellMin.X, CellMax.X), FMath::Clamp(WorldPos2D.Y, CellMin.Y, CellMax.Y));
						if ((WorldPos2D - Nearest).SizeSquared() < RadiusSq)
						{
							return false;
						}
					}
				}

				for (int32 Cursor = BarrierCellOffsets[CellIdx]; Cursor < BarrierCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFBarrierSegment25D& Seg = Barriers[BarrierCellIndices[Cursor]];
					if (Seg.ObstacleFlags != 0 && (Seg.ObstacleFlags & BodySpec.BlockingMask) == 0)
					{
						continue;
					}
					if (WSFObstacleGeometryInternal::PointToSegmentDistSq2D(WorldPos2D, Seg.PointA, Seg.PointB) < RadiusSq)
					{
						return false;
					}
				}
			}
		}
	}

	// 4. 局部桶亚格三维形状（[BottomZ, TopZ] 圆柱与有向箱体）净空校验
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			const int32 CellIdx = RowOff + X;
			for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
				if (ShapePtr && DoesShapeBlockDisc25D(*ShapePtr, WorldPos2D, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BodySpec.BlockingMask))
				{
					return false;
				}
			}
		}
	}

	return true;
}

bool FWSFObstacleField25D::IsCorridorClear(
	const FWSFBattleField25D& Field,
	FVector2f Start2D,
	FVector2f End2D,
	const FWSFMovementBodySpec& BodySpec,
	const FWSFObstacleShape25D* ExtraCandidateShape) const
{
	if (!IsFree(Field, Start2D, BodySpec, ExtraCandidateShape)
		|| !IsFree(Field, End2D, BodySpec, ExtraCandidateShape))
	{
		return false;
	}

	const FVector2f Delta = End2D - Start2D;
	const float DistSq = Delta.SizeSquared();
	if (DistSq <= 1.0e-8f)
	{
		return true;
	}

	const float SafeRadius = FMath::Max(0.0f, BodySpec.Radius);
	const float InvCell = 1.0f / Field.CellSize;

	// 1. 沿走廊中心线采样高度包络、深水格及最大爬坡高差约束
	float MinGroundZ = FMath::Min(Field.SampleGroundHeight(Start2D), Field.SampleGroundHeight(End2D));
	float MaxGroundZ = FMath::Max(Field.SampleGroundHeight(Start2D), Field.SampleGroundHeight(End2D));

	const float TotalDist = FMath::Sqrt(DistSq);
	const int32 NumSamples = FMath::Max(1, FMath::CeilToInt(TotalDist / (0.5f * Field.CellSize)));
	FIntPoint PrevCell(
		FMath::Clamp(FMath::FloorToInt((Start2D.X - Field.Origin2D.X) * InvCell), 0, Field.GridWidth - 1),
		FMath::Clamp(FMath::FloorToInt((Start2D.Y - Field.Origin2D.Y) * InvCell), 0, Field.GridHeight - 1));

	for (int32 Step = 1; Step <= NumSamples; ++Step)
	{
		const float Alpha = static_cast<float>(Step) / static_cast<float>(NumSamples);
		const FVector2f ProbePos = Start2D + Delta * Alpha;
		const float ProbeGroundZ = Field.SampleGroundHeight(ProbePos);
		MinGroundZ = FMath::Min(MinGroundZ, ProbeGroundZ);
		MaxGroundZ = FMath::Max(MaxGroundZ, ProbeGroundZ);

		const FIntPoint CurrCell(
			FMath::Clamp(FMath::FloorToInt((ProbePos.X - Field.Origin2D.X) * InvCell), 0, Field.GridWidth - 1),
			FMath::Clamp(FMath::FloorToInt((ProbePos.Y - Field.Origin2D.Y) * InvCell), 0, Field.GridHeight - 1));

		const FWSFBattleCell& CellRef = Field.GetCell(CurrCell);
		if (CellRef.IsBlockedByMask(BodySpec.BlockingMask))
		{
			return false;
		}
		if (!BodySpec.bAllowDeepWater && CellRef.HasLiquidWater() && CellRef.WaterDepth >= BodySpec.DeepWaterThreshold)
		{
			return false;
		}

		if (CurrCell != PrevCell)
		{
			const int32 StepDX = FMath::Abs(CurrCell.X - PrevCell.X);
			const int32 StepDY = FMath::Abs(CurrCell.Y - PrevCell.Y);
			if (StepDX <= 1 && StepDY <= 1)
			{
				if (!Field.CanTraverseBetweenAdjacentCells(PrevCell.X, PrevCell.Y, CurrCell.X, CurrCell.Y, BodySpec.MaxClimbHeightDelta, BodySpec.BlockingMask))
				{
					return false;
				}
			}
			PrevCell = CurrCell;
		}
	}

	const bool bInfiniteHeight = (BodySpec.BodyHeight <= 0.0f);
	const float SegmentMinBottomZ = MinGroundZ + BodySpec.BottomClearance;
	const float SegmentMaxTopZ = MaxGroundZ + FMath::Max(BodySpec.BottomClearance, BodySpec.BodyHeight);

	if (ExtraCandidateShape
		&& DoesShapeBlockCapsule25D(*ExtraCandidateShape, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ, bInfiniteHeight, BodySpec.BlockingMask))
	{
		return false;
	}

	if (!IsSynchronizedWithField(Field))
	{
		return true;
	}

	const int32 X0 = FMath::Clamp(FMath::FloorToInt((FMath::Min(Start2D.X, End2D.X) - SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt((FMath::Max(Start2D.X, End2D.X) + SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt((FMath::Min(Start2D.Y, End2D.Y) - SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt((FMath::Max(Start2D.Y, End2D.Y) + SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);

	const int64 BoxCells = static_cast<int64>(X1 - X0 + 1) * static_cast<int64>(Y1 - Y0 + 1);

	// 2. 扫掠胶囊体对屏障线段求交（借鉴 RTSMovement：当长段扫掠包围格数 >= 总屏障数时直接扫全表，避免大矩形重复桶扫描）
	if (BoxCells < static_cast<int64>(Barriers.Num()))
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				for (int32 Cursor = BarrierCellOffsets[CellIdx]; Cursor < BarrierCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFBarrierSegment25D& Seg = Barriers[BarrierCellIndices[Cursor]];
					if (Seg.ObstacleFlags != 0 && (Seg.ObstacleFlags & BodySpec.BlockingMask) == 0)
					{
						continue;
					}
					if (WSFObstacleGeometryInternal::CapsuleHitsBarrierSegment2D(Start2D, End2D, SafeRadius, Seg.PointA, Seg.PointB))
					{
						return false;
					}
				}
			}
		}
	}
	else
	{
		for (const FWSFBarrierSegment25D& Seg : Barriers)
		{
			if (Seg.ObstacleFlags != 0 && (Seg.ObstacleFlags & BodySpec.BlockingMask) == 0)
			{
				continue;
			}
			if (WSFObstacleGeometryInternal::CapsuleHitsBarrierSegment2D(Start2D, End2D, SafeRadius, Seg.PointA, Seg.PointB))
			{
				return false;
			}
		}
	}

	// 3. 扫掠胶囊体对深水网格（防止大半径圆盘侧翼擦过深水格边缘）与亚格三维形状求交
	if (!BodySpec.bAllowDeepWater && SafeRadius > 0.0f)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const FWSFBattleCell& SubCell = Field.Cells[RowOff + X];
				if (SubCell.HasLiquidWater() && SubCell.WaterDepth >= BodySpec.DeepWaterThreshold)
				{
					FWSFObstacleShape25D WaterBox;
					WaterBox.Kind = EWSFObstacleShapeKind::OrientedBox;
					WaterBox.Center2D = Field.CellToWorldCenter(X, Y);
					WaterBox.HalfExtents2D = FVector2f(0.5f * CellSize, 0.5f * CellSize);
					WaterBox.CachedAxisX = FVector2f(1.0f, 0.0f);
					WaterBox.CachedAxisY = FVector2f(0.0f, 1.0f);
					WaterBox.ObstacleFlags = 0;
					WaterBox.bEnabled = true;
					WaterBox.bBlocksMovement = true;
					if (DoesShapeBlockCapsule25D(WaterBox, Start2D, End2D, SafeRadius, 0.0f, 0.0f, /*bInfiniteAgentHeight=*/true, BodySpec.BlockingMask))
					{
						return false;
					}
				}
			}
		}
	}

	if (BoxCells < static_cast<int64>(FMath::Max(1, Obstacles.NumAlive()) * 4))
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
					if (ShapePtr && DoesShapeBlockCapsule25D(*ShapePtr, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ, bInfiniteHeight, BodySpec.BlockingMask))
					{
						return false;
					}
				}
			}
		}
	}
	else
	{
		bool bBlockedByAnyShape = false;
		ForEachObstacle([&](FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
		{
			if (!bBlockedByAnyShape
				&& DoesShapeBlockCapsule25D(Shape, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ, bInfiniteHeight, BodySpec.BlockingMask))
			{
				bBlockedByAnyShape = true;
			}
		});
		if (bBlockedByAnyShape)
		{
			return false;
		}
	}

	return true;
}

bool FWSFObstacleField25D::FindClosestBlockingNormalAtPosition(
	const FWSFBattleField25D& Field,
	FVector2f ProbePos2D,
	const FWSFMovementBodySpec& BodySpec,
	FVector2f& OutNormal2D) const
{
	OutNormal2D = FVector2f::ZeroVector;
	if (!IsSynchronizedWithField(Field))
	{
		return false;
	}

	const float SafeRadius = FMath::Max(0.0f, BodySpec.Radius);
	const float SearchPad = SafeRadius + 0.25f * CellSize;
	const float InvCell = 1.0f / CellSize;

	const int32 X0 = FMath::Clamp(FMath::FloorToInt((ProbePos2D.X - SearchPad - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt((ProbePos2D.X + SearchPad - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt((ProbePos2D.Y - SearchPad - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt((ProbePos2D.Y + SearchPad - Origin2D.Y) * InvCell), 0, GridHeight - 1);

	const float GroundZ = Field.SampleGroundHeight(ProbePos2D);
	const bool bInfiniteHeight = (BodySpec.BodyHeight <= 0.0f);
	const float AgentBottomZ = GroundZ + BodySpec.BottomClearance;
	const float AgentTopZ = GroundZ + FMath::Max(BodySpec.BottomClearance, BodySpec.BodyHeight);

	float BestPenetrationScore = -1.0e30f;
	bool bFound = false;

	// 1. 检索穿透最深的屏障线段法线
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			const int32 CellIdx = RowOff + X;
			for (int32 Cursor = BarrierCellOffsets[CellIdx]; Cursor < BarrierCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFBarrierSegment25D& Seg = Barriers[BarrierCellIndices[Cursor]];
				if (Seg.ObstacleFlags != 0 && (Seg.ObstacleFlags & BodySpec.BlockingMask) == 0)
				{
					continue;
				}
				FVector2f ClosestPt;
				const float DistSq = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(ProbePos2D, Seg.PointA, Seg.PointB, &ClosestPt);
				const float Dist = FMath::Sqrt(DistSq);
				const float Penetration = SafeRadius - Dist;
				if (Penetration > -1.0f && Penetration > BestPenetrationScore)
				{
					const FVector2f EdgeDir = WSFObstacleGeometryInternal::NormalizeSafe2D(Seg.PointB - Seg.PointA);
					const FVector2f Perp(-EdgeDir.Y, EdgeDir.X);
					OutNormal2D = (Dist > 1.0e-4f)
						? ((ProbePos2D - ClosestPt) * (1.0f / Dist))
						: Perp;
					BestPenetrationScore = Penetration;
					bFound = true;
				}
			}
		}
	}

	// 2. 检索穿透最深的亚格三维形状表面外法线（支撑圆柱巨石与 45° 旋转拒马排光滑切向滑墙）
	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			const int32 CellIdx = RowOff + X;
			for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
				if (!ShapePtr || !ShapePtr->bEnabled || !ShapePtr->bBlocksMovement)
				{
					continue;
				}
				if (ShapePtr->ObstacleFlags != 0 && (ShapePtr->ObstacleFlags & BodySpec.BlockingMask) == 0)
				{
					continue;
				}
				if (!bInfiniteHeight && !ShapePtr->OverlapsVerticalRange(AgentBottomZ, AgentTopZ))
				{
					continue;
				}

				if (ShapePtr->Kind == EWSFObstacleShapeKind::Circle)
				{
					const FVector2f Diff = ProbePos2D - ShapePtr->Center2D;
					const float Dist = FMath::Sqrt(Diff.SizeSquared());
					const float Penetration = (ShapePtr->Radius + SafeRadius) - Dist;
					if (Penetration > -1.0f && Penetration > BestPenetrationScore)
					{
						OutNormal2D = WSFObstacleGeometryInternal::NormalizeSafe2D(Diff);
						BestPenetrationScore = Penetration;
						bFound = true;
					}
				}
				else
				{
					const FVector2f Rel = ProbePos2D - ShapePtr->Center2D;
					const FVector2f LocalP(
						FVector2f::DotProduct(Rel, ShapePtr->CachedAxisX),
						FVector2f::DotProduct(Rel, ShapePtr->CachedAxisY));
					const FVector2f Clamped(
						FMath::Clamp(LocalP.X, -ShapePtr->HalfExtents2D.X, ShapePtr->HalfExtents2D.X),
						FMath::Clamp(LocalP.Y, -ShapePtr->HalfExtents2D.Y, ShapePtr->HalfExtents2D.Y));

					const FVector2f LocalOut = LocalP - Clamped;
					const float OutLenSq = LocalOut.SizeSquared();
					if (OutLenSq > 1.0e-8f)
					{
						const float Dist = FMath::Sqrt(OutLenSq);
						const float Penetration = SafeRadius - Dist;
						if (Penetration > -1.0f && Penetration > BestPenetrationScore)
						{
							const FVector2f LocalNormal = LocalOut * (1.0f / Dist);
							OutNormal2D = ShapePtr->CachedAxisX * LocalNormal.X + ShapePtr->CachedAxisY * LocalNormal.Y;
							BestPenetrationScore = Penetration;
							bFound = true;
						}
					}
					else
					{
						// ProbePos2D 已深入箱体内部：沿最近表面轴导出法线
						const float RemX = ShapePtr->HalfExtents2D.X - FMath::Abs(LocalP.X);
						const float RemY = ShapePtr->HalfExtents2D.Y - FMath::Abs(LocalP.Y);
						const float Penetration = SafeRadius + FMath::Min(RemX, RemY);
						if (Penetration > BestPenetrationScore)
						{
							const FVector2f LocalNormal = (RemX <= RemY)
								? FVector2f((LocalP.X >= 0.0f) ? 1.0f : -1.0f, 0.0f)
								: FVector2f(0.0f, (LocalP.Y >= 0.0f) ? 1.0f : -1.0f);
							OutNormal2D = ShapePtr->CachedAxisX * LocalNormal.X + ShapePtr->CachedAxisY * LocalNormal.Y;
							BestPenetrationScore = Penetration;
							bFound = true;
						}
					}
				}
			}
		}
	}

	return bFound;
}

FVector2f FWSFObstacleField25D::ClipMotion(
	const FWSFBattleField25D& Field,
	FVector2f Position2D,
	FVector2f DesiredMotion2D,
	const FWSFMovementBodySpec& BodySpec) const
{
	if (DesiredMotion2D.SizeSquared() <= 1.0e-10f)
	{
		return FVector2f::ZeroVector;
	}

	if (!IsFree(Field, Position2D, BodySpec))
	{
		return FVector2f::ZeroVector;
	}

	if (IsCorridorClear(Field, Position2D, Position2D + DesiredMotion2D, BodySpec))
	{
		return DesiredMotion2D;
	}

	// 阶段 1：优先尝试最近碰撞表面的切向滑移与正交轴向滑移，选取与原意图同向且有效推进最远的合法滑墙位移
	FVector2f BestSlide = FVector2f::ZeroVector;
	float BestSlideLenSq = 0.0f;

	auto ConsiderSlideCandidate = [&](FVector2f Candidate)
	{
		const float CandLenSq = Candidate.SizeSquared();
		if (CandLenSq <= BestSlideLenSq || CandLenSq <= 1.0e-8f)
		{
			return;
		}
		if (FVector2f::DotProduct(Candidate, DesiredMotion2D) < 0.0f)
		{
			return;
		}
		if (IsCorridorClear(Field, Position2D, Position2D + Candidate, BodySpec))
		{
			BestSlide = Candidate;
			BestSlideLenSq = CandLenSq;
		}
	};

	ConsiderSlideCandidate(FVector2f(DesiredMotion2D.X, 0.0f));
	ConsiderSlideCandidate(FVector2f(0.0f, DesiredMotion2D.Y));

	FVector2f BlockingNormal;
	if (FindClosestBlockingNormalAtPosition(Field, Position2D + DesiredMotion2D, BodySpec, BlockingNormal))
	{
		const float IntoWallDot = FVector2f::DotProduct(DesiredMotion2D, BlockingNormal);
		if (IntoWallDot < 0.0f)
		{
			const FVector2f TangentSlide = DesiredMotion2D - (BlockingNormal * IntoWallDot);
			ConsiderSlideCandidate(TangentSlide);
			// 若全额切向滑移因弧面曲率略微擦边（如贴着圆形巨石滑行），尝试 75% 切向步幅以保持流畅绕石
			ConsiderSlideCandidate(TangentSlide * 0.75f);
		}
	}

	if (BestSlideLenSq > 0.0f)
	{
		return BestSlide;
	}

	// 阶段 2：正撞死角时，采用固定 16 步精确 2 的幂次二分查找最大合法前进前缀位移（100% 跨架构比特级确定性）
	float LowAlpha = 0.0f;
	float HighAlpha = 1.0f;
	for (int32 Iter = 0; Iter < 16; ++Iter)
	{
		const float MidAlpha = 0.5f * (LowAlpha + HighAlpha);
		const FVector2f CandidateMotion = DesiredMotion2D * MidAlpha;
		if (IsCorridorClear(Field, Position2D, Position2D + CandidateMotion, BodySpec))
		{
			LowAlpha = MidAlpha;
		}
		else
		{
			HighAlpha = MidAlpha;
		}
	}

	return DesiredMotion2D * LowAlpha;
}

bool FWSFObstacleField25D::HasUnobstructedInteractionRect(FVector2f PosA, FVector2f PosB) const
{
	if (InteractionPrefixSum.IsEmpty() || GridWidth <= 0 || GridHeight <= 0)
	{
		return false;
	}

	const FVector2f GridMax(
		Origin2D.X + static_cast<float>(GridWidth) * CellSize,
		Origin2D.Y + static_cast<float>(GridHeight) * CellSize);

	if (PosA.X < Origin2D.X || PosA.Y < Origin2D.Y || PosA.X > GridMax.X || PosA.Y > GridMax.Y
		|| PosB.X < Origin2D.X || PosB.Y < Origin2D.Y || PosB.X > GridMax.X || PosB.Y > GridMax.Y)
	{
		return false;
	}

	const float InvCell = 1.0f / CellSize;
	const int32 X0 = FMath::Clamp(FMath::FloorToInt((FMath::Min(PosA.X, PosB.X) - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt((FMath::Min(PosA.Y, PosB.Y) - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt((FMath::Max(PosA.X, PosB.X) - Origin2D.X) * InvCell), 0, GridWidth - 1) + 1;
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt((FMath::Max(PosA.Y, PosB.Y) - Origin2D.Y) * InvCell), 0, GridHeight - 1) + 1;

	const int32 Stride = GridWidth + 1;
	const int32 BlockedCount = InteractionPrefixSum[Y1 * Stride + X1]
		+ InteractionPrefixSum[Y0 * Stride + X0]
		- InteractionPrefixSum[Y0 * Stride + X1]
		- InteractionPrefixSum[Y1 * Stride + X0];

	return (BlockedCount == 0);
}

bool FWSFObstacleField25D::CanInteractLocally(
	const FWSFBattleField25D& Field,
	FVector2f PosA,
	FVector2f PosB,
	float VerticalProbeHeightCm,
	uint8 BlockingMask) const
{
	if (!Field.IsValidGrid())
	{
		return false;
	}

	// 第一级 O(1) 二维前缀和快筛：闭合包围盒内无任何屏障、阻挡格或形状时，4 次整数加减直接证明可局部接触推挤
	if (IsSynchronizedWithField(Field) && HasUnobstructedInteractionRect(PosA, PosB))
	{
		return true;
	}

	// 第二级回退：精确零半径连线遮挡判定（同侧并排贴墙士兵不穿屏障 -> 允许互推；隔墙/断崖上下士兵连线穿屏障 -> 禁止隔空互推！）
	FWSFMovementBodySpec ZeroRadiusProbe;
	ZeroRadiusProbe.Radius = 0.0f;
	ZeroRadiusProbe.BodyHeight = VerticalProbeHeightCm;
	ZeroRadiusProbe.BottomClearance = 0.0f;
	ZeroRadiusProbe.BlockingMask = BlockingMask;
	ZeroRadiusProbe.MaxClimbHeightDelta = -1.0f;
	ZeroRadiusProbe.bAllowDeepWater = true;

	return IsCorridorClear(Field, PosA, PosB, ZeroRadiusProbe);
}

bool FWSFObstacleField25D::IsCellCenterBlockedByShapes(
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY,
	float ProbeRadiusCm,
	float UnitBottomClearanceCm,
	float UnitBodyHeightCm,
	uint8 BlockingMask) const
{
	if (!Field.IsValidGrid() || !Field.IsValidCell(CellX, CellY))
	{
		return true;
	}

	const FVector2f CenterPos = Field.CellToWorldCenter(CellX, CellY);
	const float GroundZ = Field.GetCell(CellX, CellY).BaseHeight;
	const bool bInfiniteHeight = (UnitBodyHeightCm <= 0.0f);
	const float AgentBottomZ = GroundZ + UnitBottomClearanceCm;
	const float AgentTopZ = GroundZ + FMath::Max(UnitBottomClearanceCm, UnitBodyHeightCm);
	const float SafeRadius = FMath::Max(0.0f, ProbeRadiusCm);

	if (IsSynchronizedWithField(Field))
	{
		const float InvCell = 1.0f / CellSize;
		const int32 X0 = FMath::Clamp(FMath::FloorToInt((CenterPos.X - SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
		const int32 X1 = FMath::Clamp(FMath::FloorToInt((CenterPos.X + SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
		const int32 Y0 = FMath::Clamp(FMath::FloorToInt((CenterPos.Y - SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);
		const int32 Y1 = FMath::Clamp(FMath::FloorToInt((CenterPos.Y + SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);

		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
					if (ShapePtr && DoesShapeBlockDisc25D(*ShapePtr, CenterPos, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BlockingMask))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	bool bBlocked = false;
	ForEachObstacle([&](FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
	{
		if (!bBlocked && DoesShapeBlockDisc25D(Shape, CenterPos, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BlockingMask))
		{
			bBlocked = true;
		}
	});
	return bBlocked;
}

bool FWSFObstacleField25D::IsCellStepBlockedByShapes(
	const FWSFBattleField25D& Field,
	int32 FromX,
	int32 FromY,
	int32 ToX,
	int32 ToY,
	float ProbeRadiusCm,
	float UnitBottomClearanceCm,
	float UnitBodyHeightCm,
	uint8 BlockingMask) const
{
	if (!Field.IsValidGrid() || !Field.IsValidCell(FromX, FromY) || !Field.IsValidCell(ToX, ToY))
	{
		return true;
	}

	const FVector2f StartPos = Field.CellToWorldCenter(FromX, FromY);
	const FVector2f EndPos = Field.CellToWorldCenter(ToX, ToY);
	const float GroundA = Field.GetCell(FromX, FromY).BaseHeight;
	const float GroundB = Field.GetCell(ToX, ToY).BaseHeight;
	const float MinGroundZ = FMath::Min(GroundA, GroundB);
	const float MaxGroundZ = FMath::Max(GroundA, GroundB);

	const bool bInfiniteHeight = (UnitBodyHeightCm <= 0.0f);
	const float SegMinBottomZ = MinGroundZ + UnitBottomClearanceCm;
	const float SegMaxTopZ = MaxGroundZ + FMath::Max(UnitBottomClearanceCm, UnitBodyHeightCm);
	const float SafeRadius = FMath::Max(0.0f, ProbeRadiusCm);

	if (IsSynchronizedWithField(Field))
	{
		const int32 X0 = FMath::Clamp(FMath::Min(FromX, ToX), 0, GridWidth - 1);
		const int32 X1 = FMath::Clamp(FMath::Max(FromX, ToX), 0, GridWidth - 1);
		const int32 Y0 = FMath::Clamp(FMath::Min(FromY, ToY), 0, GridHeight - 1);
		const int32 Y1 = FMath::Clamp(FMath::Max(FromY, ToY), 0, GridHeight - 1);

		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
					if (ShapePtr && DoesShapeBlockCapsule25D(*ShapePtr, StartPos, EndPos, SafeRadius, SegMinBottomZ, SegMaxTopZ, bInfiniteHeight, BlockingMask))
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	bool bBlocked = false;
	ForEachObstacle([&](FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
	{
		if (!bBlocked && DoesShapeBlockCapsule25D(Shape, StartPos, EndPos, SafeRadius, SegMinBottomZ, SegMaxTopZ, bInfiniteHeight, BlockingMask))
		{
			bBlocked = true;
		}
	});
	return bBlocked;
}

bool FWSFObstacleField25D::RaycastShapes3D(
	const FVector3f& Start3D,
	const FVector3f& End3D,
	uint8 BlockingMask,
	FWSFSpatialRayHit3D& OutHit) const
{
	OutHit = FWSFSpatialRayHit3D();

	const FVector3f RayDelta = End3D - Start3D;
	if (RayDelta.SizeSquared() <= 1.0e-10f)
	{
		return false;
	}

	float BestHitT = 2.0f;

	auto TestSingleShape3D = [&](FWSFObstacleId Handle, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled || !Shape.bBlocksProjectiles)
		{
			return;
		}
		if (Shape.ObstacleFlags != 0 && (Shape.ObstacleFlags & BlockingMask) == 0)
		{
			return;
		}

		// 第一步：Z 轴高度区间 [Shape.BottomZ, Shape.TopZ] Slab 裁剪
		float TZMin = 0.0f;
		float TZMax = 1.0f;
		float ZEnterNormalSign = 0.0f;

		if (FMath::Abs(RayDelta.Z) <= 1.0e-7f)
		{
			if (Start3D.Z < Shape.BottomZ || Start3D.Z > Shape.TopZ)
			{
				return;
			}
		}
		else
		{
			const float InvDZ = 1.0f / RayDelta.Z;
			float T0 = (Shape.BottomZ - Start3D.Z) * InvDZ;
			float T1 = (Shape.TopZ - Start3D.Z) * InvDZ;
			float EnterSign = -1.0f;
			if (T0 > T1)
			{
				const float Tmp = T0;
				T0 = T1;
				T1 = Tmp;
				EnterSign = 1.0f;
			}
			if (T0 > TZMin)
			{
				TZMin = T0;
				ZEnterNormalSign = EnterSign;
			}
			TZMax = FMath::Min(TZMax, T1);
			if (TZMin > TZMax)
			{
				return;
			}
		}

		if (TZMin >= BestHitT)
		{
			return;
		}

		if (Shape.Kind == EWSFObstacleShapeKind::Circle)
		{
			// 有限高三维直立圆柱求交
			const FVector2f O(Start3D.X - Shape.Center2D.X, Start3D.Y - Shape.Center2D.Y);
			const FVector2f D(RayDelta.X, RayDelta.Y);
			const float A = D.SizeSquared();
			const float C = O.SizeSquared() - (Shape.Radius * Shape.Radius);

			float TEnter = TZMin;
			float TExit = TZMax;
			bool bHitCap = (ZEnterNormalSign != 0.0f);

			if (A <= 1.0e-8f)
			{
				if (C > 0.0f)
				{
					return;
				}
			}
			else
			{
				const float HalfB = FVector2f::DotProduct(O, D);
				const float Disc = (HalfB * HalfB) - (A * C);
				if (Disc < 0.0f)
				{
					return;
				}
				const float SqrtDisc = FMath::Sqrt(Disc);
				const float InvA = 1.0f / A;
				const float TCyl0 = (-HalfB - SqrtDisc) * InvA;
				const float TCyl1 = (-HalfB + SqrtDisc) * InvA;

				if (TCyl0 > TEnter)
				{
					TEnter = TCyl0;
					bHitCap = false;
				}
				TExit = FMath::Min(TExit, TCyl1);
			}

			if (TEnter <= TExit && TEnter < BestHitT)
			{
				BestHitT = TEnter;
				OutHit.bBlocked = true;
				OutHit.HitFraction = TEnter;
				OutHit.HitLocation = Start3D + RayDelta * TEnter;
				OutHit.HitObstacleId = Handle;
				if (bHitCap && ZEnterNormalSign != 0.0f)
				{
					OutHit.HitNormal = FVector3f(0.0f, 0.0f, ZEnterNormalSign);
				}
				else
				{
					const FVector2f Radial = WSFObstacleGeometryInternal::NormalizeSafe2D(
						FVector2f(OutHit.HitLocation.X, OutHit.HitLocation.Y) - Shape.Center2D);
					OutHit.HitNormal = FVector3f(Radial.X, Radial.Y, 0.0f);
				}
			}
		}
		else
		{
			// 有限高三维有向箱体（OBB）Kay-Kajiya 三轴 Slab 求交
			const FVector2f RelStart(Start3D.X - Shape.Center2D.X, Start3D.Y - Shape.Center2D.Y);
			const FVector2f Delta2D(RayDelta.X, RayDelta.Y);

			const float LocalStartX = FVector2f::DotProduct(RelStart, Shape.CachedAxisX);
			const float LocalStartY = FVector2f::DotProduct(RelStart, Shape.CachedAxisY);
			const float LocalDirX = FVector2f::DotProduct(Delta2D, Shape.CachedAxisX);
			const float LocalDirY = FVector2f::DotProduct(Delta2D, Shape.CachedAxisY);

			float TEnter = TZMin;
			float TExit = TZMax;
			FVector3f EnterNormal = (ZEnterNormalSign != 0.0f)
				? FVector3f(0.0f, 0.0f, ZEnterNormalSign)
				: WSFObstacleGeometryInternal::NormalizeSafe3D(-RayDelta);

			auto ClipOBBAxis = [&](float StartVal, float DirVal, float HalfExtent, FVector2f WorldAxis) -> bool
			{
				if (FMath::Abs(DirVal) <= 1.0e-7f)
				{
					return (StartVal >= -HalfExtent) && (StartVal <= HalfExtent);
				}
				const float InvD = 1.0f / DirVal;
				float T0 = (-HalfExtent - StartVal) * InvD;
				float T1 = (HalfExtent - StartVal) * InvD;
				float Sign = -1.0f;
				if (T0 > T1)
				{
					const float Tmp = T0;
					T0 = T1;
					T1 = Tmp;
					Sign = 1.0f;
				}
				if (T0 > TEnter)
				{
					TEnter = T0;
					EnterNormal = FVector3f(WorldAxis.X * Sign, WorldAxis.Y * Sign, 0.0f);
				}
				TExit = FMath::Min(TExit, T1);
				return TEnter <= TExit;
			};

			if (!ClipOBBAxis(LocalStartX, LocalDirX, Shape.HalfExtents2D.X, Shape.CachedAxisX)
				|| !ClipOBBAxis(LocalStartY, LocalDirY, Shape.HalfExtents2D.Y, Shape.CachedAxisY))
			{
				return;
			}

			if (TEnter <= TExit && TEnter < BestHitT)
			{
				BestHitT = TEnter;
				OutHit.bBlocked = true;
				OutHit.HitFraction = TEnter;
				OutHit.HitLocation = Start3D + RayDelta * TEnter;
				OutHit.HitNormal = EnterNormal;
				OutHit.HitObstacleId = Handle;
			}
		}
	};

	ForEachObstacle(TestSingleShape3D);

	if (OutHit.bBlocked && GridWidth > 0 && GridHeight > 0 && CellSize > KINDA_SMALL_NUMBER)
	{
		const float InvCell = 1.0f / CellSize;
		const int32 CX = FMath::FloorToInt((OutHit.HitLocation.X - Origin2D.X) * InvCell);
		const int32 CY = FMath::FloorToInt((OutHit.HitLocation.Y - Origin2D.Y) * InvCell);
		if (CX >= 0 && CX < GridWidth && CY >= 0 && CY < GridHeight)
		{
			OutHit.BlockedCell = FIntPoint(CX, CY);
		}
	}

	return OutHit.bBlocked;
}

bool FWSFObstacleField25D::RaycastBattleFieldAndShapes3D(
	const FWSFBattleField25D& Field,
	const FVector3f& Start3D,
	const FVector3f& End3D,
	float TerrainRidgeClearanceCm,
	uint8 CellBlockingMask,
	uint8 ShapeBlockingMask,
	FWSFSpatialRayHit3D& OutHit) const
{
	OutHit = FWSFSpatialRayHit3D();

	float TerrainHitFraction = 1.0f;
	FIntPoint TerrainBlockedCell(INDEX_NONE, INDEX_NONE);
	const bool bHitTerrain = Field.RaycastHeightField25D(
		Start3D,
		End3D,
		TerrainRidgeClearanceCm,
		CellBlockingMask,
		TerrainHitFraction,
		TerrainBlockedCell);

	FWSFSpatialRayHit3D ShapeHit;
	const bool bHitShape = RaycastShapes3D(Start3D, End3D, ShapeBlockingMask, ShapeHit);

	if (!bHitTerrain && !bHitShape)
	{
		return false;
	}

	if (bHitShape && (!bHitTerrain || ShapeHit.HitFraction <= TerrainHitFraction))
	{
		OutHit = ShapeHit;
		return true;
	}

	OutHit.bBlocked = true;
	OutHit.HitFraction = TerrainHitFraction;
	OutHit.HitLocation = FMath::Lerp(Start3D, End3D, TerrainHitFraction);
	OutHit.BlockedCell = TerrainBlockedCell;
	OutHit.HitObstacleId = FWSFObstacleId::Invalid();

	const FVector2f SlopeGrad = Field.SampleSlopeGradient(FVector2f(OutHit.HitLocation.X, OutHit.HitLocation.Y));
	OutHit.HitNormal = WSFObstacleGeometryInternal::NormalizeSafe3D(FVector3f(-SlopeGrad.X, -SlopeGrad.Y, 1.0f));
	return true;
}

void FWSFObstacleField25D::AppendChecksum(FWSFChecksum& Checksum) const
{
	Checksum.AddInt32(GridWidth);
	Checksum.AddInt32(GridHeight);
	Checksum.AddFloat(CellSize);
	Checksum.AddVector2f(Origin2D);
	Checksum.AddUInt64(GeometryRevision);
	Obstacles.AppendChecksum(Checksum, [](FWSFChecksum& Cs, FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
	{
		Shape.AppendChecksum(Cs);
	});
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "Determinism/WSFFloatDeterminism.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFObstacleField25D)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleGeometryInternal
{
	/**
	 * 零半径走廊的禁行格检测。起终点已通过 IsFree，沿线按 DDA 逐格检查地表与外部动态代价。
	 * 点探针没有可供侧翼扫掠的面积，即使只穿过格角极短一段也要检查该格。
	 * 每步至少有一个轴向终格靠近，最坏步数为两端的曼哈顿格距，无临时分配。
	 */
	static bool IsPointTerrainCorridorClear(
		const FWSFBattleField25D& Field,
		const FWSFNavTerrainCostProfile& Costs,
		FVector2f Start,
		FVector2f End)
	{
		// 与 IsFree 保持一致，允许零半径探针恰好落在战场最外侧的网格线上。
		auto ToCell = [&Field](FVector2f Pos)
		{
			const FIntPoint Cell = Field.WorldToCell(Pos);
			return FIntPoint(FMath::Clamp(Cell.X, 0, Field.GridWidth - 1), FMath::Clamp(Cell.Y, 0, Field.GridHeight - 1));
		};
		FIntPoint Cell = ToCell(Start);
		const FIntPoint Goal = ToCell(End);
		const int32 StepX = Cell.X < Goal.X ? 1 : -1;
		const int32 StepY = Cell.Y < Goal.Y ? 1 : -1;
		const double AbsDX = FMath::Abs(static_cast<double>(End.X) - Start.X);
		const double AbsDY = FMath::Abs(static_cast<double>(End.Y) - Start.Y);

		while (Cell != Goal)
		{
			bool bStepX = Cell.X != Goal.X;
			bool bStepY = Cell.Y != Goal.Y;
			if (bStepX && bStepY)
			{
				// 直接从格线编号计算交点，交叉相乘比较两个轴的到达时间，避免长距离反复累加误差。
				const double NextX = Field.Origin2D.X + static_cast<double>(Cell.X + (StepX > 0 ? 1 : 0)) * Field.CellSize;
				const double NextY = Field.Origin2D.Y + static_cast<double>(Cell.Y + (StepY > 0 ? 1 : 0)) * Field.CellSize;
				const double TimeX = FMath::Abs(NextX - Start.X) * AbsDY;
				const double TimeY = FMath::Abs(NextY - Start.Y) * AbsDX;
				bStepX = TimeX <= TimeY;
				bStepY = TimeY <= TimeX;
				// 精确穿越公共顶点时，与战术 A* 的对角步进一致，禁止从任一侧的禁行格切角。
				if (bStepX && bStepY
					&& (!Costs.IsCellPassable(Field, Field.GetCellIndex(Cell.X + StepX, Cell.Y))
						|| !Costs.IsCellPassable(Field, Field.GetCellIndex(Cell.X, Cell.Y + StepY))))
				{
					return false;
				}
			}
			Cell.X += bStepX ? StepX : 0;
			Cell.Y += bStepY ? StepY : 0;
			if (!Costs.IsCellPassable(Field, Field.GetCellIndex(Cell)))
			{
				return false;
			}
		}
		return true;
	}

	FORCEINLINE FVector2f NormalizeSafe2D(FVector2f Vec, FVector2f Fallback = FVector2f(1.0f, 0.0f))
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= 1.0e-8f)
		{
			return Fallback;
		}
		return Vec * (1.0f / FMath::Sqrt(LenSq));
	}

	FORCEINLINE FVector3f NormalizeSafe3D(const FVector3f& Vec, const FVector3f& Fallback = FVector3f(0.0f, 0.0f, 1.0f))
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= 1.0e-8f)
		{
			return Fallback;
		}
		return Vec * (1.0f / FMath::Sqrt(LenSq));
	}

	FORCEINLINE float Cross2D(FVector2f A, FVector2f B, FVector2f C)
	{
		return (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
	}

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

	FORCEINLINE float PointToCenteredBoxDistSq2D(FVector2f LocalP, FVector2f HalfExtents)
	{
		const FVector2f Clamped(
			FMath::Clamp(LocalP.X, -HalfExtents.X, HalfExtents.X),
			FMath::Clamp(LocalP.Y, -HalfExtents.Y, HalfExtents.Y));
		return (LocalP - Clamped).SizeSquared();
	}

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
	FVector2f CoreHalf;
	float CoreR = 0.0f;
	GetEffectiveCoreBoxAndRadius(CoreHalf, CoreR);

	const float ExtentX = FMath::Abs(CachedAxisX.X) * CoreHalf.X + FMath::Abs(CachedAxisY.X) * CoreHalf.Y + CoreR;
	const float ExtentY = FMath::Abs(CachedAxisX.Y) * CoreHalf.X + FMath::Abs(CachedAxisY.Y) * CoreHalf.Y + CoreR;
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
	uint8 InCollisionLayerMask)
{
	const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(InCenter2D) : 0.0f;
	FWSFObstacleShape25D Shape;
	Shape.Kind = EWSFObstacleShapeKind::Circle;
	Shape.Center2D = InCenter2D;
	Shape.Radius = FMath::Max(0.0f, InRadius);
	Shape.HalfExtents2D = FVector2f::ZeroVector;
	Shape.YawRadians = 0.0f;
	Shape.BottomZ = GroundZ + LocalBottomOffsetCm;
	Shape.TopZ = GroundZ + LocalTopOffsetCm;
	Shape.CollisionLayerMask = InCollisionLayerMask;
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
	uint8 InCollisionLayerMask)
{
	const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(InCenter2D) : 0.0f;
	FWSFObstacleShape25D Shape;
	Shape.Kind = EWSFObstacleShapeKind::Box;
	Shape.Center2D = InCenter2D;
	Shape.Radius = 0.0f;
	Shape.HalfExtents2D = FVector2f(FMath::Max(0.0f, InHalfExtents2D.X), FMath::Max(0.0f, InHalfExtents2D.Y));
	Shape.YawRadians = InYawRadians;
	Shape.BottomZ = GroundZ + LocalBottomOffsetCm;
	Shape.TopZ = GroundZ + LocalTopOffsetCm;
	Shape.CollisionLayerMask = InCollisionLayerMask;
	Shape.RefreshDerivedGeometry();
	return Shape;
}

FWSFObstacleShape25D FWSFObstacleShape25D::MakeGroundRelativeRoundedBox(
	const FWSFBattleField25D& Field,
	FVector2f InCenter2D,
	FVector2f InOuterHalfExtents2D,
	float InCornerRadius,
	float InYawRadians,
	float LocalBottomOffsetCm,
	float LocalTopOffsetCm,
	uint8 InCollisionLayerMask)
{
	const float OuterX = FMath::Max(0.0f, InOuterHalfExtents2D.X);
	const float OuterY = FMath::Max(0.0f, InOuterHalfExtents2D.Y);
	const float ClampedCornerR = FMath::Clamp(InCornerRadius, 0.0f, FMath::Min(OuterX, OuterY));

	const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(InCenter2D) : 0.0f;
	FWSFObstacleShape25D Shape;
	Shape.Kind = EWSFObstacleShapeKind::Box;
	Shape.Center2D = InCenter2D;
	Shape.Radius = ClampedCornerR;
	Shape.HalfExtents2D = FVector2f(FMath::Max(0.0f, OuterX - ClampedCornerR), FMath::Max(0.0f, OuterY - ClampedCornerR));
	Shape.YawRadians = InYawRadians;
	Shape.BottomZ = GroundZ + LocalBottomOffsetCm;
	Shape.TopZ = GroundZ + LocalTopOffsetCm;
	Shape.CollisionLayerMask = InCollisionLayerMask;
	Shape.RefreshDerivedGeometry();
	return Shape;
}

FWSFObstacleShape25D FWSFObstacleShape25D::MakeGroundRelativeCapsule(
	const FWSFBattleField25D& Field,
	FVector2f EndpointA,
	FVector2f EndpointB,
	float InRadius,
	float LocalBottomOffsetCm,
	float LocalTopOffsetCm,
	uint8 InCollisionLayerMask)
{
	const FVector2f Center2D = (EndpointA + EndpointB) * 0.5f;
	const FVector2f Delta = EndpointB - EndpointA;
	const float LengthSq = Delta.SizeSquared();
	const float Length = (LengthSq > 1.0e-10f) ? FMath::Sqrt(LengthSq) : 0.0f;
	const float YawRad = (Length > 1.0e-5f) ? WSFFloatMath::Atan2Rad(Delta.Y, Delta.X) : 0.0f;

	const float GroundZ = Field.IsValidGrid() ? Field.SampleGroundHeight(Center2D) : 0.0f;
	FWSFObstacleShape25D Shape;
	Shape.Kind = EWSFObstacleShapeKind::Capsule;
	Shape.Center2D = Center2D;
	Shape.Radius = FMath::Max(0.0f, InRadius);
	Shape.HalfExtents2D = FVector2f(0.5f * Length, 0.0f);
	Shape.YawRadians = YawRad;
	Shape.BottomZ = GroundZ + LocalBottomOffsetCm;
	Shape.TopZ = GroundZ + LocalTopOffsetCm;
	Shape.CollisionLayerMask = InCollisionLayerMask;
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
	Checksum.AddUInt8(CollisionLayerMask);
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

bool FWSFObstacleField25D::DoesShapeBlockDisc25D(
	const FWSFObstacleShape25D& Shape,
	FVector2f WorldPos2D,
	float Radius,
	float AgentBottomZ,
	float AgentTopZ,
	bool bInfiniteAgentHeight,
	uint8 BlockingLayerMask)
{
	if (!Shape.bEnabled || (Shape.CollisionLayerMask & BlockingLayerMask) == 0)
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

	FVector2f CoreHalf;
	float CoreR = 0.0f;
	Shape.GetEffectiveCoreBoxAndRadius(CoreHalf, CoreR);

	const FVector2f Rel = WorldPos2D - Shape.Center2D;
	const FVector2f LocalP(
		FVector2f::DotProduct(Rel, Shape.CachedAxisX),
		FVector2f::DotProduct(Rel, Shape.CachedAxisY));

	if (FMath::Abs(LocalP.X) <= CoreHalf.X && FMath::Abs(LocalP.Y) <= CoreHalf.Y)
	{
		return true;
	}

	const float CombinedR = CoreR + SafeRadius;
	if (CombinedR <= 0.0f)
	{
		return false;
	}

	const float DistSq = WSFObstacleGeometryInternal::PointToCenteredBoxDistSq2D(LocalP, CoreHalf);
	return (SafeRadius > 0.0f) ? (DistSq < CombinedR * CombinedR) : (DistSq <= CoreR * CoreR);
}

bool FWSFObstacleField25D::DoesShapeBlockCapsule25D(
	const FWSFObstacleShape25D& Shape,
	FVector2f Start2D,
	FVector2f End2D,
	float Radius,
	float SegmentMinBottomZ,
	float SegmentMaxTopZ,
	bool bInfiniteAgentHeight,
	uint8 BlockingLayerMask)
{
	if (!Shape.bEnabled || (Shape.CollisionLayerMask & BlockingLayerMask) == 0)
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

	FVector2f CoreHalf;
	float CoreR = 0.0f;
	Shape.GetEffectiveCoreBoxAndRadius(CoreHalf, CoreR);
	const float CombinedR = CoreR + SafeRadius;

	const FVector2f RelA = Start2D - Shape.Center2D;
	const FVector2f RelB = End2D - Shape.Center2D;
	const FVector2f LocalA(
		FVector2f::DotProduct(RelA, Shape.CachedAxisX),
		FVector2f::DotProduct(RelA, Shape.CachedAxisY));
	const FVector2f LocalB(
		FVector2f::DotProduct(RelB, Shape.CachedAxisX),
		FVector2f::DotProduct(RelB, Shape.CachedAxisY));

	const FVector2f ExpandedHalf = CoreHalf + FVector2f(CombinedR, CombinedR);
	if (FMath::Max(LocalA.X, LocalB.X) < -ExpandedHalf.X || FMath::Min(LocalA.X, LocalB.X) > ExpandedHalf.X
		|| FMath::Max(LocalA.Y, LocalB.Y) < -ExpandedHalf.Y || FMath::Min(LocalA.Y, LocalB.Y) > ExpandedHalf.Y)
	{
		return false;
	}

	if (WSFObstacleGeometryInternal::SegmentHitsCenteredBox2D(LocalA, LocalB, CoreHalf))
	{
		return true;
	}

	if (CombinedR <= 0.0f)
	{
		return false;
	}

	const float HX = CoreHalf.X;
	const float HY = CoreHalf.Y;
	const float D0 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(-HX, -HY), LocalA, LocalB);
	const float D1 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(HX, -HY), LocalA, LocalB);
	const float D2 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(HX, HY), LocalA, LocalB);
	const float D3 = WSFObstacleGeometryInternal::PointToSegmentDistSq2D(FVector2f(-HX, HY), LocalA, LocalB);
	const float DA = WSFObstacleGeometryInternal::PointToCenteredBoxDistSq2D(LocalA, CoreHalf);
	const float DB = WSFObstacleGeometryInternal::PointToCenteredBoxDistSq2D(LocalB, CoreHalf);

	const float MinCornerDistSq = FMath::Min(FMath::Min(D0, D1), FMath::Min(D2, D3));
	const float MinDistSq = FMath::Min(MinCornerDistSq, FMath::Min(DA, DB));
	return (SafeRadius > 0.0f) ? (MinDistSq < CombinedR * CombinedR) : (MinDistSq <= CoreR * CoreR);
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

	if (WorldPos2D.X < GridMin.X + SafeRadius || WorldPos2D.Y < GridMin.Y + SafeRadius
		|| WorldPos2D.X > GridMax.X - SafeRadius || WorldPos2D.Y > GridMax.Y - SafeRadius)
	{
		return false;
	}

	const float InvCell = 1.0f / Field.CellSize;
	const int32 CenterX = FMath::Clamp(FMath::FloorToInt((WorldPos2D.X - GridMin.X) * InvCell), 0, Field.GridWidth - 1);
	const int32 CenterY = FMath::Clamp(FMath::FloorToInt((WorldPos2D.Y - GridMin.Y) * InvCell), 0, Field.GridHeight - 1);

	if (BodySpec.TerrainCostProfile && !BodySpec.TerrainCostProfile->IsCellPassable(Field, CenterY * Field.GridWidth + CenterX))
	{
		return false;
	}

	// 高程仅参与三维形状检测。空桶、坡边和禁行地表只需二维判定，
	// 同一圆盘首次遇到形状时才采样，并复用结果。临时预放的形状也走相同路径。
	bool bSampled = false;
	float GroundZ = 0;
	auto HitsShape = [&](const FWSFObstacleShape25D& Shape)
	{
		if (!bSampled)
		{
			GroundZ = Field.SampleGroundHeight(WorldPos2D);
			bSampled = true;
		}
		return DoesShapeBlockDisc25D(Shape, WorldPos2D, SafeRadius, GroundZ + BodySpec.BottomClearance,
			GroundZ + FMath::Max(BodySpec.BottomClearance, BodySpec.BodyHeight), BodySpec.BodyHeight <= 0.f, BodySpec.BlockingLayerMask);
	};
	if (ExtraCandidateShape && HitsShape(*ExtraCandidateShape)) { return false; }

	if (!IsSynchronizedWithField(Field))
	{
		return true;
	}

	const int32 X0 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.X - SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.X + SafeRadius - Origin2D.X) * InvCell), 0, GridWidth - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.Y - SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt((WorldPos2D.Y + SafeRadius - Origin2D.Y) * InvCell), 0, GridHeight - 1);
	const float RadiusSq = SafeRadius * SafeRadius;

	if (SafeRadius > 0.0f)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;

				// 若绑定了外部/静动态禁行代价契约，精确校验圆盘是否实质侵入禁行格（相切放行）
				if (BodySpec.TerrainCostProfile && !BodySpec.TerrainCostProfile->IsCellPassable(Field, CellIdx))
				{
					const FVector2f CellMin(Origin2D.X + static_cast<float>(X) * CellSize, Origin2D.Y + static_cast<float>(Y) * CellSize);
					const FVector2f CellMax = CellMin + FVector2f(CellSize, CellSize);
					const FVector2f Nearest(FMath::Clamp(WorldPos2D.X, CellMin.X, CellMax.X), FMath::Clamp(WorldPos2D.Y, CellMin.Y, CellMax.Y));
					if ((WorldPos2D - Nearest).SizeSquared() < RadiusSq)
					{
						return false;
					}
				}

				for (int32 Cursor = BarrierCellOffsets[CellIdx]; Cursor < BarrierCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFBarrierSegment25D& Seg = Barriers[BarrierCellIndices[Cursor]];
					if (!Seg.DoesBlockBodySpec(BodySpec))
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

	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			const int32 CellIdx = RowOff + X;
			for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
				if (ShapePtr && HitsShape(*ShapePtr))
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

	// 极短线段也可能跨过格角，点探针须先检查禁行格，再按几何容差处理近零位移。
	const float SafeRadius = FMath::Max(0.0f, BodySpec.Radius);
	if (SafeRadius == 0.0f && BodySpec.TerrainCostProfile
		&& !WSFObstacleGeometryInternal::IsPointTerrainCorridorClear(Field, *BodySpec.TerrainCostProfile, Start2D, End2D))
	{
		return false;
	}

	const FVector2f Delta = End2D - Start2D;
	const float DistSq = Delta.SizeSquared();
	if (DistSq <= 1.0e-8f)
	{
		return true;
	}

	const float InvCell = 1.0f / Field.CellSize;

	// 与下方窄相检测使用相同的桶区间。只有走局部桶且矩形无形状时才能跳过高度采样。
	// 全表回退、未提交的候选障碍和不同步的空间索引不得根据局部桶排除碰撞。
	const bool bIndexed = IsSynchronizedWithField(Field);
	const int32 X0 = FMath::Clamp(FMath::FloorToInt((FMath::Min(Start2D.X, End2D.X) - SafeRadius - Origin2D.X) * InvCell), 0, Field.GridWidth - 1);
	const int32 X1 = FMath::Clamp(FMath::FloorToInt((FMath::Max(Start2D.X, End2D.X) + SafeRadius - Origin2D.X) * InvCell), 0, Field.GridWidth - 1);
	const int32 Y0 = FMath::Clamp(FMath::FloorToInt((FMath::Min(Start2D.Y, End2D.Y) - SafeRadius - Origin2D.Y) * InvCell), 0, Field.GridHeight - 1);
	const int32 Y1 = FMath::Clamp(FMath::FloorToInt((FMath::Max(Start2D.Y, End2D.Y) + SafeRadius - Origin2D.Y) * InvCell), 0, Field.GridHeight - 1);

	const int64 BoxCells = static_cast<int64>(X1 - X0 + 1) * static_cast<int64>(Y1 - Y0 + 1);

	const bool bUseBins = BoxCells < static_cast<int64>(FMath::Max(1, Obstacles.NumAlive()) * 4);
	bool bNeedHeight = ExtraCandidateShape != nullptr || (bIndexed && !bUseBins && Obstacles.NumAlive() > 0);
	if (bIndexed && bUseBins && !bNeedHeight)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 Row = Y * GridWidth;
			if (ShapeCellOffsets[Row + X0] != ShapeCellOffsets[Row + X1 + 1]) { bNeedHeight = true; break; }
		}
	}
	const float StartHeight = bNeedHeight ? Field.SampleGroundHeight(Start2D) : 0.f;
	const float EndHeight = bNeedHeight ? Field.SampleGroundHeight(End2D) : 0.f;
	float MinGroundZ = FMath::Min(StartHeight, EndHeight);
	float MaxGroundZ = FMath::Max(StartHeight, EndHeight);

	const float TotalDist = FMath::Sqrt(DistSq);
	const int32 NumSamples = FMath::Max(1, FMath::CeilToInt(TotalDist / (0.5f * Field.CellSize)));
	FIntPoint PrevCell(
		FMath::Clamp(FMath::FloorToInt((Start2D.X - Field.Origin2D.X) * InvCell), 0, Field.GridWidth - 1),
		FMath::Clamp(FMath::FloorToInt((Start2D.Y - Field.Origin2D.Y) * InvCell), 0, Field.GridHeight - 1));

	for (int32 Step = 1; Step <= NumSamples; ++Step)
	{
		const float Alpha = static_cast<float>(Step) / static_cast<float>(NumSamples);
		const FVector2f ProbePos = Start2D + Delta * Alpha;
		const float ProbeGroundZ = bNeedHeight ? Field.SampleGroundHeight(ProbePos) : 0.f;
		MinGroundZ = FMath::Min(MinGroundZ, ProbeGroundZ);
		MaxGroundZ = FMath::Max(MaxGroundZ, ProbeGroundZ);

		const FIntPoint CurrCell(
			FMath::Clamp(FMath::FloorToInt((ProbePos.X - Field.Origin2D.X) * InvCell), 0, Field.GridWidth - 1),
			FMath::Clamp(FMath::FloorToInt((ProbePos.Y - Field.Origin2D.Y) * InvCell), 0, Field.GridHeight - 1));

		if (SafeRadius > 0.0f && BodySpec.TerrainCostProfile && !BodySpec.TerrainCostProfile->IsCellPassable(Field, Field.GetCellIndex(CurrCell)))
		{
			return false;
		}

		if (CurrCell != PrevCell)
		{
			const int32 StepDX = FMath::Abs(CurrCell.X - PrevCell.X);
			const int32 StepDY = FMath::Abs(CurrCell.Y - PrevCell.Y);
			if (StepDX <= 1 && StepDY <= 1)
			{
				const bool bStepTraversable = BodySpec.TerrainCostProfile
					? BodySpec.TerrainCostProfile->CanTraverseSlopeBetweenCells(Field, PrevCell.X, PrevCell.Y, CurrCell.X, CurrCell.Y, BodySpec.MaxClimbHeightDelta)
					: Field.CanTraverseBetweenAdjacentCells(PrevCell.X, PrevCell.Y, CurrCell.X, CurrCell.Y, BodySpec.MaxClimbHeightDelta);
				if (!bStepTraversable)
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
		&& DoesShapeBlockCapsule25D(*ExtraCandidateShape, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ, bInfiniteHeight, BodySpec.BlockingLayerMask))
	{
		return false;
	}

	if (!bIndexed) { return true; }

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
					if (!Seg.DoesBlockBodySpec(BodySpec))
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
			if (!Seg.DoesBlockBodySpec(BodySpec))
			{
				continue;
			}
			if (WSFObstacleGeometryInternal::CapsuleHitsBarrierSegment2D(Start2D, End2D, SafeRadius, Seg.PointA, Seg.PointB))
			{
				return false;
			}
		}
	}

	// 若绑定了外部/静动态禁行代价契约，检查扫掠胶囊体侧翼是否擦入任何禁行格
	if (BodySpec.TerrainCostProfile && SafeRadius > 0.0f)
	{
		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				if (!BodySpec.TerrainCostProfile->IsCellPassable(Field, RowOff + X))
				{
					FWSFObstacleShape25D ImpassableCellBox;
					ImpassableCellBox.Kind = EWSFObstacleShapeKind::Box;
					ImpassableCellBox.Center2D = Field.CellToWorldCenter(X, Y);
					ImpassableCellBox.Radius = 0.0f;
					ImpassableCellBox.HalfExtents2D = FVector2f(0.5f * CellSize, 0.5f * CellSize);
					ImpassableCellBox.CachedAxisX = FVector2f(1.0f, 0.0f);
					ImpassableCellBox.CachedAxisY = FVector2f(0.0f, 1.0f);
					ImpassableCellBox.CollisionLayerMask = 0xFFu;
					ImpassableCellBox.bEnabled = true;
					if (DoesShapeBlockCapsule25D(ImpassableCellBox, Start2D, End2D, SafeRadius, 0.0f, 0.0f, /*bInfiniteAgentHeight=*/true, 0xFFu))
					{
						return false;
					}
				}
			}
		}
	}

	if (!bNeedHeight) { return true; }
	if (bUseBins)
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
					if (ShapePtr && DoesShapeBlockCapsule25D(*ShapePtr, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ, bInfiniteHeight, BodySpec.BlockingLayerMask))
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
				&& DoesShapeBlockCapsule25D(Shape, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ, bInfiniteHeight, BodySpec.BlockingLayerMask))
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

	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			const int32 CellIdx = RowOff + X;
			for (int32 Cursor = BarrierCellOffsets[CellIdx]; Cursor < BarrierCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFBarrierSegment25D& Seg = Barriers[BarrierCellIndices[Cursor]];
				if (!Seg.DoesBlockBodySpec(BodySpec))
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
					OutNormal2D = (Dist > 1.0e-4f) ? ((ProbePos2D - ClosestPt) * (1.0f / Dist)) : Perp;
					BestPenetrationScore = Penetration;
					bFound = true;
				}
			}
		}
	}

	for (int32 Y = Y0; Y <= Y1; ++Y)
	{
		const int32 RowOff = Y * GridWidth;
		for (int32 X = X0; X <= X1; ++X)
		{
			const int32 CellIdx = RowOff + X;
			for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
			{
				const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
				if (!ShapePtr || !ShapePtr->bEnabled || (ShapePtr->CollisionLayerMask & BodySpec.BlockingLayerMask) == 0)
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
					FVector2f CoreHalf;
					float CoreR = 0.0f;
					ShapePtr->GetEffectiveCoreBoxAndRadius(CoreHalf, CoreR);

					const FVector2f Rel = ProbePos2D - ShapePtr->Center2D;
					const FVector2f LocalP(
						FVector2f::DotProduct(Rel, ShapePtr->CachedAxisX),
						FVector2f::DotProduct(Rel, ShapePtr->CachedAxisY));
					const FVector2f Clamped(
						FMath::Clamp(LocalP.X, -CoreHalf.X, CoreHalf.X),
						FMath::Clamp(LocalP.Y, -CoreHalf.Y, CoreHalf.Y));

					const FVector2f LocalOut = LocalP - Clamped;
					const float OutLenSq = LocalOut.SizeSquared();
					if (OutLenSq > 1.0e-8f)
					{
						const float Dist = FMath::Sqrt(OutLenSq);
						const float Penetration = (CoreR + SafeRadius) - Dist;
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
						const float RemX = CoreHalf.X - FMath::Abs(LocalP.X);
						const float RemY = CoreHalf.Y - FMath::Abs(LocalP.Y);
						const float Penetration = CoreR + SafeRadius + FMath::Min(RemX, RemY);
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
			ConsiderSlideCandidate(TangentSlide * 0.75f);
		}
	}

	if (BestSlideLenSq > 0.0f)
	{
		return BestSlide;
	}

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

	// 推进至精确接触点后，在接触点局部表面法线切平面上执行剩余位移滑移（对胶囊端帽、圆角矩形角弧、圆柱均严格贴外切线不回切）
	const FVector2f ContactDelta = DesiredMotion2D * LowAlpha;
	const FVector2f ContactPos = Position2D + ContactDelta;
	const FVector2f RemainingMotion = DesiredMotion2D - ContactDelta;
	if (RemainingMotion.SizeSquared() > 1.0e-8f)
	{
		FVector2f ContactNormal;
		const FVector2f ProbeJustInside = Position2D + DesiredMotion2D * HighAlpha;
		if (FindClosestBlockingNormalAtPosition(Field, ProbeJustInside, BodySpec, ContactNormal))
		{
			const float IntoContactDot = FVector2f::DotProduct(RemainingMotion, ContactNormal);
			if (IntoContactDot < 0.0f)
			{
				const FVector2f ContactTangent = RemainingMotion - (ContactNormal * IntoContactDot);
				if (ContactTangent.SizeSquared() > 1.0e-8f)
				{
					if (IsCorridorClear(Field, ContactPos, ContactPos + ContactTangent, BodySpec))
					{
						return ContactDelta + ContactTangent;
					}
					const FVector2f HalfTangent = ContactTangent * 0.5f;
					if (IsCorridorClear(Field, ContactPos, ContactPos + HalfTangent, BodySpec))
					{
						return ContactDelta + HalfTangent;
					}
				}
			}
		}
	}

	return ContactDelta;
}

bool FWSFObstacleField25D::HasUnobstructedInteractionRect(FVector2f PosA, FVector2f PosB, FIntRect* OutBounds) const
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
	if (OutBounds)
	{
		*OutBounds = FIntRect(X0, Y0, X1, Y1);
	}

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
	uint8 BlockingLayerMask,
	float MaxInteractClimbHeightDelta) const
{
	if (!Field.IsValidGrid())
	{
		return false;
	}

	// 未入桶的缓坡仍可能超过查询方的高差上限。对角步进最多跨两条正交边。
	const bool bAllBlockingSlopesIndexed = MaxInteractClimbHeightDelta < 0.0f
		|| (CachedMinSlopeBarrierHeightStep >= 0.0f && MaxInteractClimbHeightDelta >= 2.0f * CachedMinSlopeBarrierHeightStep);
	if (bAllBlockingSlopesIndexed && IsSynchronizedWithField(Field) && HasUnobstructedInteractionRect(PosA, PosB))
	{
		return true;
	}

	FWSFMovementBodySpec ZeroRadiusProbe;
	ZeroRadiusProbe.Radius = 0.0f;
	ZeroRadiusProbe.BodyHeight = VerticalProbeHeightCm;
	ZeroRadiusProbe.BottomClearance = 0.0f;
	ZeroRadiusProbe.BlockingLayerMask = BlockingLayerMask;
	ZeroRadiusProbe.MaxClimbHeightDelta = MaxInteractClimbHeightDelta;

	return IsCorridorClear(Field, PosA, PosB, ZeroRadiusProbe);
}

bool FWSFObstacleField25D::IsCellCenterBlockedByShapes(
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY,
	float ProbeRadiusCm,
	float UnitBottomClearanceCm,
	float UnitBodyHeightCm,
	uint8 BlockingLayerMask) const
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
					if (ShapePtr && DoesShapeBlockDisc25D(*ShapePtr, CenterPos, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BlockingLayerMask))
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
		if (!bBlocked && DoesShapeBlockDisc25D(Shape, CenterPos, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BlockingLayerMask))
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
	uint8 BlockingLayerMask) const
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
		// 两端格心均可站立时，宽体单位的扫掠侧翼仍可能擦到相邻桶中的短墙。
		// 格心到本格边界已有半格净空，相切放行，仅为超出部分扩张查询范围。
		const int32 ExtraCells = SafeRadius <= 0.5f * CellSize ? 0 : FMath::CeilToInt(SafeRadius / CellSize - 0.5f);
		const int32 X0 = FMath::Max(0, FMath::Min(FromX, ToX) - ExtraCells);
		const int32 X1 = FMath::Min(GridWidth - 1, FMath::Max(FromX, ToX) + ExtraCells);
		const int32 Y0 = FMath::Max(0, FMath::Min(FromY, ToY) - ExtraCells);
		const int32 Y1 = FMath::Min(GridHeight - 1, FMath::Max(FromY, ToY) + ExtraCells);

		for (int32 Y = Y0; Y <= Y1; ++Y)
		{
			const int32 RowOff = Y * GridWidth;
			for (int32 X = X0; X <= X1; ++X)
			{
				const int32 CellIdx = RowOff + X;
				for (int32 Cursor = ShapeCellOffsets[CellIdx]; Cursor < ShapeCellOffsets[CellIdx + 1]; ++Cursor)
				{
					const FWSFObstacleShape25D* ShapePtr = Obstacles.TryGet(ShapeCellHandles[Cursor]);
					if (ShapePtr && DoesShapeBlockCapsule25D(*ShapePtr, StartPos, EndPos, SafeRadius, SegMinBottomZ, SegMaxTopZ, bInfiniteHeight, BlockingLayerMask))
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
		if (!bBlocked && DoesShapeBlockCapsule25D(Shape, StartPos, EndPos, SafeRadius, SegMinBottomZ, SegMaxTopZ, bInfiniteHeight, BlockingLayerMask))
		{
			bBlocked = true;
		}
	});
	return bBlocked;
}

bool FWSFObstacleField25D::RaycastShapes3D(
	const FVector3f& Start3D,
	const FVector3f& End3D,
	uint8 BlockingLayerMask,
	FWSFSpatialRayHit3D& OutHit) const
{
	OutHit = FWSFSpatialRayHit3D();

	const FVector3f RayDelta = End3D - Start3D;
	FIntRect Bounds(0, 0, 0, 0);
	if (!HasActiveShapeLayers(BlockingLayerMask) || RayDelta.SizeSquared() <= 1.0e-10f
		|| HasUnobstructedInteractionRect({Start3D.X, Start3D.Y}, {End3D.X, End3D.Y}, &Bounds))
	{
		return false;
	}

	float BestHitT = 2.0f;

	auto TestSingleShape3D = [&](FWSFObstacleId Handle, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled || (Shape.CollisionLayerMask & BlockingLayerMask) == 0)
		{
			return;
		}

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

		// 分桶顺序与对象池顺序不同。命中距离相等时仍选槽位较小者，形状内部沿用原分解顺序。
		const auto IsEarlier = [&](float T)
		{
			return T < BestHitT || (T == BestHitT && Handle.Value < OutHit.HitObstacleId.Value);
		};
		if (!IsEarlier(TZMin))
		{
			return;
		}

		if (Shape.Kind == EWSFObstacleShapeKind::Circle)
		{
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

			if (TEnter <= TExit && IsEarlier(TEnter))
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
			FVector2f CoreHalf;
			float CoreR = 0.0f;
			Shape.GetEffectiveCoreBoxAndRadius(CoreHalf, CoreR);

			const FVector2f RelStart(Start3D.X - Shape.Center2D.X, Start3D.Y - Shape.Center2D.Y);
			const FVector2f Delta2D(RayDelta.X, RayDelta.Y);

			const float LocalStartX = FVector2f::DotProduct(RelStart, Shape.CachedAxisX);
			const float LocalStartY = FVector2f::DotProduct(RelStart, Shape.CachedAxisY);
			const float LocalDirX = FVector2f::DotProduct(Delta2D, Shape.CachedAxisX);
			const float LocalDirY = FVector2f::DotProduct(Delta2D, Shape.CachedAxisY);

			auto TestLocalRectPrism = [&](float HalfX, float HalfY)
			{
				float TEnter = TZMin;
				float TExit = TZMax;
				FVector3f EnterNormal = (ZEnterNormalSign != 0.0f)
					? FVector3f(0.0f, 0.0f, ZEnterNormalSign)
					: WSFObstacleGeometryInternal::NormalizeSafe3D(-RayDelta);

				auto ClipAxis = [&](float StartVal, float DirVal, float HalfExtent, FVector2f WorldAxis) -> bool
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

				if (!ClipAxis(LocalStartX, LocalDirX, HalfX, Shape.CachedAxisX)
					|| !ClipAxis(LocalStartY, LocalDirY, HalfY, Shape.CachedAxisY))
				{
					return;
				}

				if (TEnter <= TExit && IsEarlier(TEnter))
				{
					BestHitT = TEnter;
					OutHit.bBlocked = true;
					OutHit.HitFraction = TEnter;
					OutHit.HitLocation = Start3D + RayDelta * TEnter;
					OutHit.HitNormal = EnterNormal;
					OutHit.HitObstacleId = Handle;
				}
			};

			auto TestLocalCylinder = [&](float LocalCenterX, float LocalCenterY, float CylRadius)
			{
				const FVector2f O(LocalStartX - LocalCenterX, LocalStartY - LocalCenterY);
				const FVector2f D(LocalDirX, LocalDirY);
				const float A = D.SizeSquared();
				const float C = O.SizeSquared() - (CylRadius * CylRadius);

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

				if (TEnter <= TExit && IsEarlier(TEnter))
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
						const FVector2f LocalHit(LocalStartX + LocalDirX * TEnter - LocalCenterX, LocalStartY + LocalDirY * TEnter - LocalCenterY);
						const FVector2f LocalRadial = WSFObstacleGeometryInternal::NormalizeSafe2D(LocalHit);
						const FVector2f WorldRadial = Shape.CachedAxisX * LocalRadial.X + Shape.CachedAxisY * LocalRadial.Y;
						OutHit.HitNormal = FVector3f(WorldRadial.X, WorldRadial.Y, 0.0f);
					}
				}
			};

			if (CoreR <= 1.0e-5f)
			{
				// 标准直角 Box（AABB / OBB）
				TestLocalRectPrism(CoreHalf.X, CoreHalf.Y);
			}
			else
			{
				// 圆角矩形（Box + Radius > 0）或胶囊体（Capsule）：精确分解为 1~2 个轴向矩形柱 + 1~4 个角/端帽圆柱之并集，取最早命中 TEnter
				const bool bHasX = (CoreHalf.X > 1.0e-5f);
				const bool bHasY = (CoreHalf.Y > 1.0e-5f);
				if (bHasX)
				{
					TestLocalRectPrism(CoreHalf.X, CoreHalf.Y + CoreR);
				}
				if (bHasY)
				{
					TestLocalRectPrism(CoreHalf.X + CoreR, CoreHalf.Y);
				}
				if (bHasX && bHasY)
				{
					TestLocalCylinder(CoreHalf.X, CoreHalf.Y, CoreR);
					TestLocalCylinder(CoreHalf.X, -CoreHalf.Y, CoreR);
					TestLocalCylinder(-CoreHalf.X, CoreHalf.Y, CoreR);
					TestLocalCylinder(-CoreHalf.X, -CoreHalf.Y, CoreR);
				}
				else if (bHasX)
				{
					TestLocalCylinder(-CoreHalf.X, 0.0f, CoreR);
					TestLocalCylinder(CoreHalf.X, 0.0f, CoreR);
				}
				else if (bHasY)
				{
					TestLocalCylinder(0.0f, -CoreHalf.Y, CoreR);
					TestLocalCylinder(0.0f, CoreHalf.Y, CoreR);
				}
				else
				{
					TestLocalCylinder(0.0f, 0.0f, CoreR);
				}
			}
		}
	};

	// 形状桶按行连续。短射线只读其包围盒覆盖的各段，无需分配候选数组。
	// 对场外射线、形状很少或跨格重复过多的场地回退一次有序扫描，限制最坏开销。
	// 长墙会在多个相邻格反复出现。读取桶下标和跳过重复句柄的成本低于一次三维求交，
	// 分别限制读桶数与精判次数，既能处理门洞两侧长墙，也避免在巨大重复区域扫描整张图。
	int32 ShapeBudget = AliveObstacleHandles.Num();
	int32 ReadBudget = 4 * ShapeBudget;
	if (ShapeBudget > 1 && Bounds.Height() > 0 && Bounds.Height() < ReadBudget)
	{
		FWSFObstacleId Previous;
		for (int32 Y = Bounds.Min.Y; Y < Bounds.Max.Y; ++Y)
		{
			const int32 Start = ShapeCellOffsets[Y * GridWidth + Bounds.Min.X];
			const int32 End = ShapeCellOffsets[Y * GridWidth + Bounds.Max.X];
			ReadBudget -= End - Start;
			if (ReadBudget < 0)
			{
				ShapeBudget = 0;
				break;
			}
			for (int32 I = Start; I < End; ++I)
			{
				const FWSFObstacleId Handle = ShapeCellHandles[I];
				if (Handle != Previous)
				{
					TestSingleShape3D(Handle, *Obstacles.TryGet(Handle));
					Previous = Handle;
					if (--ShapeBudget == 0)
					{
						break;
					}
				}
			}
			if (ShapeBudget == 0)
			{
				break;
			}
		}
	}
	else
	{
		ShapeBudget = 0;
	}
	if (ShapeBudget == 0)
	{
		ForEachObstacle(TestSingleShape3D);
	}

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
	uint8 ShapeBlockingLayerMask,
	FWSFSpatialRayHit3D& OutHit) const
{
	OutHit = FWSFSpatialRayHit3D();

	float TerrainHitFraction = 1.0f;
	FIntPoint TerrainBlockedCell(INDEX_NONE, INDEX_NONE);
	const bool bHitTerrain = Field.RaycastHeightField25D(
		Start3D,
		End3D,
		TerrainRidgeClearanceCm,
		TerrainHitFraction,
		TerrainBlockedCell);

	FWSFSpatialRayHit3D ShapeHit;
	const bool bHitShape = RaycastShapes3D(Start3D, End3D, ShapeBlockingLayerMask, ShapeHit);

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
	Checksum.AddFloat(CachedMinSlopeBarrierHeightStep);
	Checksum.AddVector2f(Origin2D);
	Checksum.AddUInt64(GeometryRevision);
	Obstacles.AppendChecksum(Checksum, [](FWSFChecksum& Cs, FWSFObstacleId /*Handle*/, const FWSFObstacleShape25D& Shape)
	{
		Shape.AppendChecksum(Cs);
	});
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

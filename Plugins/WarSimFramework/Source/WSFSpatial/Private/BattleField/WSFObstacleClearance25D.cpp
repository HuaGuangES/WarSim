// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "BattleField/WSFObstacleGeometryInternal.h"
#include "Determinism/WSFFloatDeterminism.h"

/** 净空、扫掠走廊与局部交互查询。先用场的索引排除无关格，再按体型、通道和地表规则精确判定。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleGeometryInternal
{
	/** 宿主可以直接预放尚未入池的贴地形状。只在这种查询中复制并采高，不改写输入或已发布的场。 */
	template <typename TTest>
	static bool TestCandidate(const FWSFBattleField25D& Field, const FWSFObstacleShape25D& Shape, TTest&& Test)
	{
		if (Shape.GroundHeightCm <= 0.f) { return Test(Shape); }
		auto Aligned = Shape;
		Aligned.RefreshForField(Field);
		return Test(Aligned);
	}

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

	FORCEINLINE float Cross2D(FVector2f A, FVector2f B, FVector2f C)
	{
		return (B.X - A.X) * (C.Y - A.Y) - (B.Y - A.Y) * (C.X - A.X);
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
	if (ExtraCandidateShape && WSFObstacleGeometryInternal::TestCandidate(Field, *ExtraCandidateShape, HitsShape)) { return false; }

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

	if (ExtraCandidateShape)
	{
		const auto HitsSegment = [&](const FWSFObstacleShape25D& Shape)
		{
			return DoesShapeBlockCapsule25D(Shape, Start2D, End2D, SafeRadius, SegmentMinBottomZ, SegmentMaxTopZ,
				bInfiniteHeight, BodySpec.BlockingLayerMask);
		};
		if (WSFObstacleGeometryInternal::TestCandidate(Field, *ExtraCandidateShape, HitsSegment)) { return false; }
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

// 前缀和只证明所查矩形为空。存在候选或缺少同步索引时，调用方仍需走精确检测。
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

// 流场已经完成足迹代价和坡度校验，这两个入口只负责形状，避免重复查询整套地表规则。
bool FWSFObstacleField25D::IsCellCenterBlockedByShapes(
	const FWSFBattleField25D& Field,
	int32 CellX,
	int32 CellY,
	float ProbeRadiusCm,
	float UnitBottomClearanceCm,
	float UnitBodyHeightCm,
	uint8 BlockingLayerMask,
	bool bSkipOwnVisual) const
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
	const auto Blocks = [&](const FWSFObstacleShape25D& Shape)
	{
		return !(bSkipOwnVisual && Shape.bHasOwnVisual)
			&& DoesShapeBlockDisc25D(Shape, CenterPos, SafeRadius, AgentBottomZ, AgentTopZ, bInfiniteHeight, BlockingLayerMask);
	};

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
					if (ShapePtr && Blocks(*ShapePtr))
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
		if (!bBlocked && Blocks(Shape))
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

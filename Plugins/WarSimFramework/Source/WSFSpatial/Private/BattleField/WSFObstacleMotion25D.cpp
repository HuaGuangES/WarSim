// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "BattleField/WSFObstacleGeometryInternal.h"
#include "Determinism/WSFFloatDeterminism.h"

/** 连续位移裁剪。法线只用于生成候选方向，最终可达性仍由障碍场的走廊查询决定。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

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

	// 同长时保留先检查的方向。先试两轴，再试障碍切线，避免平局时因遍历顺序变化而抖动。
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

	// 没有可用的直接滑移时，固定二分次数。LowAlpha 留在可达侧，HighAlpha 留在阻挡侧。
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

	// 用阻挡侧的探针求法线，从可达侧依次试探完整及半长切线，均失败则只提交二分得到的位移。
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

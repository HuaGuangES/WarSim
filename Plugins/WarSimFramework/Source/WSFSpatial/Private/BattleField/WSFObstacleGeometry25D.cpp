// Copyright WarSim Team. All Rights Reserved.

#include "BattleField/WSFObstacleField25D.h"

#include "BattleField/WSFObstacleGeometryInternal.h"
#include "Determinism/WSFFloatDeterminism.h"

/** 形状的构造、派生几何和单形状相交判定。查询范围、候选顺序和地表高程由障碍场提供。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleGeometryInternal
{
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
}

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
	// 旧形状保持原有字节序列。只有跟随高度场的形状需要记录会影响后续形变的参数。
	if (GroundHeightCm > 0.f) { Checksum.AddFloat(GroundHeightCm); }
}

// 先按物理通道和垂直区间剔除形状，再检测水平投影。正半径的外切允许通行，点探针把边界算作命中。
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

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

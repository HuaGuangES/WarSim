// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

#include "Determinism/WSFFloatDeterminism.h"

/** 圆盘净空、滑移和射线法线共用的无状态几何计算。调用方分别决定边界相切和零向量的处理方式。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFObstacleGeometryInternal
{
	FORCEINLINE FVector2f NormalizeSafe2D(FVector2f Vec, FVector2f Fallback = FVector2f(1.0f, 0.0f))
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= 1.0e-8f)
		{
			return Fallback;
		}
		return Vec * (1.0f / FMath::Sqrt(LenSq));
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
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

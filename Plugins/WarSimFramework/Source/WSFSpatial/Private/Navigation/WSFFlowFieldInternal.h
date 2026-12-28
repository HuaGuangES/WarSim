// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Navigation/WSFFlowField25D.h"
#include "Determinism/WSFFloatDeterminism.h"

/** 净空预检、流场生成与连续采样共用同一体型和向量归一化算法。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFFlowFieldInternal
{
	/** 格心净空和转向扫掠共用同一套体型，代价视图仅在本次流场生成期间有效。 */
	FORCEINLINE FWSFMovementBodySpec MakeFlowProbe(const FWSFFlowFieldCostParams& Params)
	{
		FWSFMovementBodySpec Probe;
		Probe.Radius = FMath::Max(0.0f, Params.ObstacleProbeRadius);
		Probe.BottomClearance = Params.UnitBottomClearance;
		Probe.BodyHeight = Params.UnitBodyHeight;
		Probe.BlockingLayerMask = Params.ObstacleBlockingLayerMask;
		Probe.MaxClimbHeightDelta = Params.MaxClimbHeightDelta;
		Probe.TerrainCostProfile = &Params.TerrainCosts;
		return Probe;
	}

	/** 严格 IEEE-754 确定性二维向量归一化（禁用依赖平台近似指令的 FMath::InvSqrt）。 */
	FORCEINLINE FVector2f NormalizeDeterministic2D(FVector2f Vec)
	{
		const float LenSq = Vec.SizeSquared();
		if (LenSq <= KINDA_SMALL_NUMBER)
		{
			return FVector2f::ZeroVector;
		}
		const float InvLen = 1.0f / FMath::Sqrt(LenSq);
		return Vec * InvLen;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

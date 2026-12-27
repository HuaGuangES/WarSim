// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Determinism/WSFFloatDeterminism.h"

/**
 * @file WSFChargeThreat.h
 * @brief 军团采样时用当前冲锋速度预判迎击顺序。实际碰撞仍由运动系统结算。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFChargeThreat
{
	/** Delta 从防守者指向骑兵。求速度射线首次进入两者半径之和的时间，掠过或远离时返回最大值。 */
	inline float TimeToContact(const FVector2f& Delta, const FVector2f& Velocity, float Radius)
	{
		const float Approach = -FVector2f::DotProduct(Velocity, Delta);
		const float SpeedSq = Velocity.SizeSquared();
		if (Approach <= 0.0f || SpeedSq <= SMALL_NUMBER)
		{
			return MAX_flt;
		}

		const float Discriminant = SpeedSq * Radius * Radius - FMath::Square(FVector2f::CrossProduct(Velocity, Delta));
		return Discriminant < 0.0f ? MAX_flt : FMath::Max(0.0f, (Approach - FMath::Sqrt(Discriminant)) / SpeedSq);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

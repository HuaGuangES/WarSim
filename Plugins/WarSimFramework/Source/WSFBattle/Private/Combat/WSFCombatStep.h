// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 单步内的规则和风场快照。只在攻击阶段的栈上创建，跨步调参在下一步生效。 */
struct FWSFBattleSimulation::FCombatStep
{
	explicit FCombatStep(const FWSFBattleSimulation& Sim, float InFixedDt);

	float HighGroundRangePerCliff;
	float HighGroundDmgPerCliff;
	float LowToHighAccPenalty;
	float FlankDamage;
	float RearDamage;
	float FlankShock;
	float RearShock;
	float SurroundStaggerMax;
	float DownwindArcBonus;
	FVector2f WindVector;
	FVector2f WindDirNorm;
	float MaxReach;
	float FixedDt;
};

/** 当前攻击者的出手条件。Mode 借用本局武器配置，只在本次出手期间有效。 */
struct FWSFBattleSimulation::FAttackSource
{
	int32 UnitIdx;
	int32 SqIdx;
	int32 Preferred;
	FVector2f Position;
	FIntPoint CellCoord;
	FWSFBattleCell Cell;
	const FWSFAttackMode* Mode;
	EWSFProjectileTrajectory Trajectory;
	FWSFFactionId Faction;
	bool bWatching;

	// 距离和遮挡检查通过后才求朝向。同次近战的不同候选复用调用方持有的 Forward。
	bool InAttackArc(const FWSFUnitSoA& Units, FVector2f& Forward, FVector2f Direction) const
	{
		if (Forward.IsNearlyZero())
		{
			WSFFloatMath::SinCosRad(Units.FacingRad[UnitIdx], Forward.Y, Forward.X);
		}
		return FVector2f::DotProduct(Forward, Direction) + 0.000001f >= Units.AttackArcCos[UnitIdx];
	}
};

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

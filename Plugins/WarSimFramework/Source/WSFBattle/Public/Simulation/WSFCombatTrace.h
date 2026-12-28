// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "BattleField/WSFObstacleField25D.h"
#include "Data/WSFTroopTypes.h"
#include "Data/WSFUnitHandleTypes.h"

// 在途弹体与普通攻击的观测快照。观测序号只在当前战局中有效。

/**
 * 在途投射物的独立状态。平射与抛射共用空间坐标和命中记录，发射者离场后仍能追溯来源。
 */
struct WSFBATTLE_API FWSFProjectileInstance
{
	/** 上一步的空间位置（厘米），与当前位置共同确定本步扫掠线段。 */
	FVector3f PrevPos3D = FVector3f::ZeroVector;

	/** 当前空间位置（厘米）。 */
	FVector3f Pos3D = FVector3f::ZeroVector;

	/** 当前空间速度（厘米/秒）。 */
	FVector3f Vel3D = FVector3f::ZeroVector;

	/** 发射时记录的阵营，用于命中时判断敌我。 */
	FWSFFactionId SourceFactionId;

	/** 发射者的单位索引，用于伤害归属。 */
	int32 SourceUnitIndex = INDEX_NONE;

	/** 决定每个逻辑步的位置与速度更新方式。 */
	EWSFProjectileTrajectory TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;

	/** 命中时结算的基础伤害。 */
	float Damage = 15.0f;

	/** 命中时施加的击退冲量。 */
	float KnockbackImpulse = 0.0f;

	/** 落点范围效果半径（厘米）。 */
	float SplashRadius = 0.0f;

	/** 落点附加的内置地表元素索引，零表示不附加。 */
	uint8 ApplyElementIndex = 0;

	/** 本次命中是否具有破冰效果。 */
	bool bBreaksFrozenIce = false;

	/** 剩余飞行时间（秒），耗尽后停止更新。 */
	float RemainingLifetime = 4.0f;

	/** 是否仍参与本帧飞行与命中判定。 */
	bool bActive = true;

	/** 非零时关联单个观察样本。与伤害、目标选择、随机数及回放校验无关。 */
	uint32 Observation = 0;
};

/** 观察最近一次普通攻击。路径为每个实际逻辑步末端，末点在碰撞时截断，不按瞄准点预测。
 *  直接接触的对象、溅射的首个受害者与原始目标分开记录，避免把擦地后的范围伤害解释为直击。 */
struct WSFBATTLE_API FWSFCombatTrace
{
	enum class ESide : uint8 { Unknown, Front, Flank, Rear };
	/** 本步普通攻击停在哪个检查点。与最近一次出手的在途、命中结果分开保留。 */
	enum class ECheck : uint8
	{
		Pending, Inactive, Routing, Unarmed, Switching, Orders, WithoutGrant, Stationary, Stagger,
		Cooling, NoTarget, Space, Turning, Preparing, Released
	};
	ECheck Check = ECheck::Pending;
	int32 Source = INDEX_NONE;
	int32 Target = INDEX_NONE;
	int32 HitUnit = INDEX_NONE;
	int32 Victim = INDEX_NONE;
	FWSFObstacleId Obstacle;
	uint32 Serial = 0;
	int64 Launch = -1;
	int64 End = -1;
	EWSFProjectileTrajectory Trajectory = EWSFProjectileTrajectory::None;
	ESide Direction = ESide::Unknown;
	float Multiplier = 1;
	float Damage = 0;
	float MoraleLoss = 0;
	bool bExpired = false;
	TArray<FVector3f> Path;

	void Begin(int32 InTarget, int64 Frame, uint32 InSerial)
	{
		const int32 Index = Source;
		auto Reuse = MoveTemp(Path);
		*this = {};
		Path = MoveTemp(Reuse);
		Path.Reset(160);
		Source = Index;
		Target = InTarget;
		Launch = Frame;
		Serial = InSerial;
	}
};

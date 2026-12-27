// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Skills/WSFSkillDataAsset.h"

/** 在局部预览场地中施法者位于原点，朝向 +X，右侧为 +Y。所有空间单位均为厘米。 */
struct FWSFPreviewArea
{
	EWSFSkillShape25D Shape = EWSFSkillShape25D::Circle;
	FVector2f Center = FVector2f::ZeroVector;
	FVector2f Extents = FVector2f::ZeroVector;
	bool bEnvironment = false;
};

/** 当前游标的只读样本。从任意时间重建，不依赖上一次播放方向。 */
struct FWSFSkillPreview
{
	float TargetX = 0.0f;
	int32 Animation = INDEX_NONE;
	int32 Feel = INDEX_NONE;
	TArray<FWSFPreviewArea> Areas;

	/** 瞬时范围短暂保留以便观察，显示时间不参与实际命中。 */
	void Sample(const UWSFSkillDataAsset& Skill, float Seconds, float Distance);

	/** 播放与单帧步进共用的闭区间推进，抵达末帧时停留在端点。 */
	static float Advance(float Current, float Delta, float Duration, bool bLoop);
};

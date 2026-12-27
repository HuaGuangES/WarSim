// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class UWSFFormationProfile;

/**
 * @file WSFFormationAuthoring.h
 * @brief 预览直接使用战局槽位生成器。人数、领袖序号和朝向只影响预览，点击编辑才改变阵型资产。
 */

namespace WSFFormationAuthoring
{
	enum class EEdit : uint8
	{
		Bake,
		Add,
		Remove,
		MoveLeader
	};

	/** 面板使用局部厘米坐标。领袖始终位于原点，移动领袖相当于将其余槽位向相反方向平移。 */
	struct FPreview
	{
		int32 Count = 6;
		int32 Leader = 0;
		int32 Yaw = 0;

		/** 预览中允许减员，无领袖时按全部槽位生成。 */
		bool Build(const UWSFFormationProfile& Asset, TArray<FVector2f>& Out) const;
		bool Apply(UWSFFormationProfile& Asset, EEdit Edit, FVector2D Point, double HitRadius);
	};

	void Register();
	void Unregister();
}

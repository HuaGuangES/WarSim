// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Skills/WSFSkillDataAsset.h"

/**
 * @file WSFSandboxPreview.h
 * @brief 技能范围预览与武将名牌可见性查询。
 */

class FWSFBattleSimulation;
struct FWSFHeroBattleRuntime;

/** HUD 只预览施放瞬间的主判定。持续技能之后的位移与动态地形由仿真决定。 */
namespace WSFSandboxPreview
{
	struct FReticle
	{
		/** 判定中心的战场平面坐标（厘米）。 */
		FVector2f Center = FVector2f::ZeroVector;

		/** 施放朝向，零距离施放时回退到武将朝向。 */
		FVector2f Forward = FVector2f(1.0f, 0.0f);

		/** 按判定类型保存半径与半角，或有向矩形的两个半长。 */
		FVector2f Extents = FVector2f::ZeroVector;

		/** 决定地面轮廓的绘制方式。 */
		EWSFSkillShape25D Shape = EWSFSkillShape25D::Circle;
	};

	/** 先裁剪施法距离，再应用局部偏移。没有有效范围关键帧时返回 false。 */
	bool BuildReticle(const UWSFSkillDataAsset& Skill, FVector2f Origin, float FacingRad,
		FVector2f Cursor, float CellSize, FReticle& Out);

	/** 普通名牌遵循战场视野，不受开发透视层开关影响。 */
	bool CanShowHeroPlate(const FWSFBattleSimulation& Sim, const FWSFHeroBattleRuntime& Hero);
}

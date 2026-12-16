// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Data/WSFUnitHandleTypes.h"

/**
 * @file WSFBattleAIDirector.h
 * @brief 战术决策接口与默认对手策略。
 */

class FWSFBattleSimulation;

/**
 * 阵营级战术决策接口。宿主可以替换策略，也可以在仿真中关闭自动指挥。
 * 策略通过与玩家共用的军令和施法入口提交决策，单位移动与接战仍由固定步长仿真推进。
 */
class WSFBATTLE_API IWSFBattleAIDirector
{
public:
	virtual ~IWSFBattleAIDirector() = default;

	/** 在交战阶段为指定阵营评估战况。FixedDt 为本次逻辑步长（秒）。 */
	virtual void EvaluateAndIssueOrders(
		FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		float FixedDt) = 0;
};

/**
 * 默认对手策略。开战预热与同阵营施法间隔分别计时，避免多名武将在同一帧连续施放。
 */
class WSFBATTLE_API FWSFDefaultBattleAIDirector final : public IWSFBattleAIDirector
{
public:
	/** 从正式开战到首次允许施法的最短时间（秒）。 */
	float InitialSkillWarmupSeconds = 12.0f;

	/** 同一阵营相邻两次施法之间的最短间隔（秒）。 */
	float MinSecondsBetweenAISkills = 8.0f;

	virtual void EvaluateAndIssueOrders(
		FWSFBattleSimulation& Simulation,
		FWSFFactionId ControlledFaction,
		float FixedDt) override;

private:
	/** 距上次成功施法的累计时间（秒）。初值避免首轮决策额外等待一轮冷却。 */
	float TimeSinceLastAISkill = 999.0f;
};

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Containers/StaticArray.h"
#include "Simulation/WSFSkillExecution.h"

class FWSFBattleSimulation;

/**
 * 固定容量的技能事件记录。只在事件发生时写入值，命中人数来自仿真键结算，
 * 不从生命差反推，不在显示帧扫描士兵。拥有者须在战局销毁前解除绑定。
 */
class FWSFSkillHistory
{
public:
	static constexpr int32 Capacity = 64;

	/** 仅初次绑定时清空记录。更换战局前先从原仿真解除绑定。 */
	void Bind(FWSFBattleSimulation& Sim);
	void Unbind(FWSFBattleSimulation& Sim);

	bool IsRecording() const { return Handle.IsValid(); }
	void Reset()
	{
		Write = 0;
		Count = 0;
	}
	int32 Num() const { return Count; }

	/** 最近一条的序号为零。读取只用于 HUD 和验证，不能用于战斗决策。 */
	const FWSFSkillMoment& Recent(int32 Offset) const
	{
		check(Offset >= 0 && Offset < Count);
		return Records[(Write + Capacity - 1 - Offset) % Capacity];
	}

private:
	void Append(const FWSFSkillMoment& Moment)
	{
		Records[Write] = Moment;
		Write = (Write + 1) % Capacity;
		Count = FMath::Min(Count + 1, Capacity);
	}

	FDelegateHandle Handle;
	TStaticArray<FWSFSkillMoment, Capacity> Records;
	int32 Count = 0;
	int32 Write = 0;
};

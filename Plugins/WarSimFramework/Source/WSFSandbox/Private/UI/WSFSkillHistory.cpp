// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFSkillHistory.h"

#include "Simulation/WSFBattleSimulation.h"

// 仅订阅与解除订阅需要访问仿真，历史记录本身只保存事件快照。
void FWSFSkillHistory::Bind(FWSFBattleSimulation& Sim)
{
	if (!Handle.IsValid())
	{
		Reset();
		Handle = Sim.OnSkillMoment.AddRaw(this, &FWSFSkillHistory::Append);
	}
}

void FWSFSkillHistory::Unbind(FWSFBattleSimulation& Sim)
{
	if (Handle.IsValid())
	{
		Sim.OnSkillMoment.Remove(Handle);
		Handle.Reset();
	}
}

// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "Templates/UniquePtr.h"

class FWSFBattleSimulation;
class UWSFSkillDataAsset;

/**
 * @file WSFSkillRehearsal.h
 * @brief 战场技能的隔离试演。通过正式入战和施法接口驱动，不连接 PIE 世界或宿主战局。
 */

class FWSFSkillRehearsal
{
public:
	/** 试演独占临时战局。构造与释放放在实现文件，视口只需要知道战局的存在。 */
	FWSFSkillRehearsal();
	~FWSFSkillRehearsal();
	FWSFSkillRehearsal(FWSFSkillRehearsal&&);
	FWSFSkillRehearsal& operator=(FWSFSkillRehearsal&&);

	/** 每次重建使用相同种子和阵容。只对试演副本免除资源消耗，保留技能的阶段限制。 */
	bool Start(UWSFSkillDataAsset& Source, float Distance);

	/** 只向前推进，每次限制逻辑帧数。倒拖由调用方重建，避免直接回写仿真内部状态。 */
	void AdvanceTo(int32 TargetFrame, int32 Budget);
	/** 游标只展示已经过去的完整帧。到达技能终点时额外执行覆盖末尾键的末帧。 */
	static int32 FrameAt(float Seconds, bool bEnd = false);

	const FWSFBattleSimulation* GetBattle() const { return Battle.Get(); }
	const FString& GetMessage() const { return Message; }
	int32 GetFrame() const { return Frame; }
	FVector2f GetOrigin() const { return Origin; }

private:
	TUniquePtr<FWSFBattleSimulation> Battle;
	FVector2f Origin = FVector2f::ZeroVector;
	FString Message;
	int32 Frame = 0;
};

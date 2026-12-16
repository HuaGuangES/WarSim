// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"

class AActor;
class FWSFBattleSimulation;
struct FWSFHeroId;
struct FWSFSkillAnimTrackKey;

/**
 * 士兵、主将、弹道与军旗的可替换表现接口。
 * 默认实现使用实例化静态网格，也可以接入顶点动画和骨骼角色。
 * 后端负责自身资源生命周期，仿真层无需持有渲染对象。
 */
class WSFBATTLEVIEW_API IWSFSoldierRenderBackend
{
public:
	virtual ~IWSFSoldierRenderBackend() = default;

	/** 在所属表现对象上初始化组件。 */
	virtual void InitializeBackend(AActor* OwnerActor) = 0;

	/** 按插值系数同步战局，传入的帧间隔为表现时间，战斗动作应读取逻辑时钟。 */
	virtual void SyncBattleFrame(const FWSFBattleSimulation& Sim, float InterpAlpha, float DeltaSeconds) = 0;

	/** 按逻辑帧顺序接收动画段落与速率，骨骼后端可按 SectionOrSlotName 选择动画。 */
	virtual void PlayHeroSkillAnimation(const FWSFHeroId& HeroId, const FWSFSkillAnimTrackKey& Key) {}

	/** 战局重开或后端退场时释放活动实例，可重复调用。 */
	virtual void ResetBackend() = 0;
};

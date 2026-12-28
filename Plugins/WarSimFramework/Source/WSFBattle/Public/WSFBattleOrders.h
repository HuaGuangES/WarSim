// Copyright WarSim Team. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "WSFBattleOrders.generated.h"

// 供命令、摆放与 UI 共享的枚举。蓝图与已保存资产使用现有枚举名和编号。

/**
 * 战局生命周期。布阵与正式交战分别控制技能权限，追击结束后进入结算。
 */
UENUM(BlueprintType)
enum class EWSFBattlePhase : uint8
{
	None                UMETA(DisplayName = "None"),
	EnvironmentSetup    UMETA(DisplayName = "Environment Setup"),
	PreBattleDeployment UMETA(DisplayName = "Pre-Battle Deployment"),
	CombatActive        UMETA(DisplayName = "Combat Active"),
	Pursuit             UMETA(DisplayName = "Pursuit"),
	Settlement          UMETA(DisplayName = "Settlement")
};

/**
 * 阵营级军令。同一阵营共用下令冷却，各军团根据当前军令自行选择移动目标。
 */
UENUM(BlueprintType)
enum class EWSFMacroCommandType : uint8
{
	HoldAndBrace     UMETA(DisplayName = "Hold and Brace (驻定死守)"),
	AdvanceAndEngage UMETA(DisplayName = "Advance and Engage (全军推进)"),
	AllOutCharge     UMETA(DisplayName = "All-Out Charge (击鼓猛进)"),
	FlankManeuver    UMETA(DisplayName = "Flank Maneuver (两翼迂回)"),
	HeroSoloAssault  UMETA(DisplayName = "Hero Solo Assault (武将出击)"),
	SoundRetreat     UMETA(DisplayName = "Sound Retreat (鸣金收兵)")
};

/** 军团入场和战中变阵使用同一组阵型及槽位生成规则。 */
UENUM(BlueprintType)
enum class EWSFFormationType : uint8
{
	CloseLine     UMETA(DisplayName = "Close Phalanx Line (严整方阵)"),
	ChargeWedge   UMETA(DisplayName = "Assault Wedge (锋矢冲阵)"),
	LooseSkirmish UMETA(DisplayName = "Loose Skirmish (散开疏阵)")
};

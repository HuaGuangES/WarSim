// Copyright WarSim Team. All Rights Reserved.

// 各来源先计算伤害和归属，再从这里按发生顺序入账。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::GrantCombatRage(FWSFFactionId Faction, float RageAmount)
{
	if (RageAmount <= 0.0f)
	{
		return;
	}

	// 同一步内也可能有武将阵亡。逐次按当前名单入账并封顶，不能在步末合并各次伤害。
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.FactionId == Faction && Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) && Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageAmount);
		}
	}
}

void FWSFBattleSimulation::ResolveUnitDeath(int32 UnitIdx, float MoraleShockMult, int32 CreditedSquadIndex)
{
	// 技能扣血后还可能触发即时地表反应。若反应已提交这名单位的阵亡，外层不得再次扣减编制和士气。
	if (!Units.bAlive[UnitIdx])
	{
		return;
	}

	// 保留原索引供弹道和战报追溯。主动撤出另有结算规则，不能作为阵亡处理。
	const int32 SqIdx = Units.SquadIndex[UnitIdx];
	Units.Health[UnitIdx] = 0.0f;
	Units.bAlive[UnitIdx] = 0;
	Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
	Units.AnimState[UnitIdx] = EWSFUnitAnimState::Dead;
	Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;

	if (Squads.IsValidIndex(CreditedSquadIndex))
	{
		++Squads[CreditedSquadIndex].KillCount;
	}

	if (Squads.IsValidIndex(SqIdx))
	{
		const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[SqIdx].InitialCount));
		Squads[SqIdx].AliveCount = FMath::Max(0, Squads[SqIdx].AliveCount - 1);
		Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - 58.0f * MoraleShockMult * InvInitialSize);
	}
	else if (Units.bIsHero[UnitIdx] != 0)
	{
		const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;
		const FWSFFactionId FallenFaction = Units.FactionId[UnitIdx];
		for (FWSFSquadRuntime& AlliedSquad : Squads)
		{
			if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
			{
				AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
			}
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

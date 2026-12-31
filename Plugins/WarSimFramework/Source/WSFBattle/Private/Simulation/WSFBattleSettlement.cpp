// Copyright WarSim Team. All Rights Reserved.

// 战斗、追击与结算阶段切换。统计时区分在场、撤离与阵亡。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Internationalization/Internationalization.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::EvaluatePhaseTransitions(float FixedDt)
{
	(void)FixedDt;

	int32 LeftTotalAlive = 0;
	int32 LeftFightingAlive = 0;
	int32 RightTotalAlive = 0;
	int32 RightFightingAlive = 0;

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float ExitDepth = FMath::Min(260.0f, WorldWidth * 0.25f);
	bool bLeftWithdrew = false;
	bool bRightWithdrew = false;
	bool bChanged = false;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		const bool bLeft = Units.FactionId[UnitIdx] == LeftFactionId;
		bool& bWithdrew = bLeft ? bLeftWithdrew : bRightWithdrew;
		if (!Units.bAlive[UnitIdx])
		{
			bWithdrew |= Units.bWithdrawn[UnitIdx] != 0;
			continue;
		}

		const int32 SqIdx = Units.SquadIndex[UnitIdx];
		const float Distance = bLeft ? Units.Pos2D[UnitIdx].X - BattleField.Origin2D.X
			: BattleField.Origin2D.X + WorldWidth - Units.Pos2D[UnitIdx].X;
		// 指定出口时鸣金与溃逃均须逐人抵达可通行的出口。未配置时保留原本仅交战鸣金越线的规则。
		const bool bLeave = ExitFor(bLeft).IsSet()
			? UsesRetreatExit(UnitIdx) && ReachedRetreatExit(UnitIdx)
			: CurrentPhase == EWSFBattlePhase::CombatActive && Distance <= ExitDepth
				&& (bLeft ? LeftMacroCommand : RightMacroCommand) == EWSFMacroCommandType::SoundRetreat;
		if (bLeave)
		{
			Units.bWithdrawn[UnitIdx] = 1;
			Units.bAlive[UnitIdx] = 0;
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
			Units.LastTargetUnitIndex[UnitIdx] = INDEX_NONE;
			if (Squads.IsValidIndex(SqIdx))
			{
				--Squads[SqIdx].AliveCount;
			}
			bWithdrew = true;
			bChanged = true;
			continue;
		}
		++(bLeft ? LeftTotalAlive : RightTotalAlive);
		if (!Squads.IsValidIndex(SqIdx) || !Squads[SqIdx].bIsRouting)
		{
			++(bLeft ? LeftFightingAlive : RightFightingAlive);
		}
	}
	if (bChanged)
	{
		RefreshVisibility();
	}

	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		const bool bLeftDefeated = (LeftTotalAlive == 0) || (LeftFightingAlive == 0);
		const bool bRightDefeated = (RightTotalAlive == 0) || (RightFightingAlive == 0);

		// 同一步内双方都失去战力时直接判为两败俱伤，避免遍历顺序决定胜方。
		if (bLeftDefeated && bRightDefeated)
		{
			BuildSettlementResult(FWSFFactionId::Invalid(), EWSFBattleEndReason::MutualDefeat);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "MutualExhaustionBanner", "两军俱败，平局"), 3.0f);
			return;
		}

		if (bLeftDefeated || bRightDefeated)
		{
			const FWSFFactionId Winner = bLeftDefeated ? RightFactionId : LeftFactionId;
			const int32 LoserRemainingUnits = bLeftDefeated ? LeftTotalAlive : RightTotalAlive;
			const float PursuitDuration = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;

			FinalResult.WinnerFactionId = Winner;
			for (FWSFSquadRuntime& Squad : Squads)
			{
				if (Squad.FactionId != Winner && Squad.AliveCount > 0)
				{
					Squad.bIsRouting = true;
					Squad.bIsBracing = false;
				}
			}

			// 只有败方仍有人在场且规则开放追击时才延后结算，胜方在进入追击前已经确定。
			if (LoserRemainingUnits > 0 && PursuitDuration > KINDA_SMALL_NUMBER)
			{
				CurrentPhase = EWSFBattlePhase::Pursuit;
				PursuitElapsedSeconds = 0.0f;
				AnnounceBanner(NSLOCTEXT("WSFBattle", "PursuitPhaseBanner", "一方溃败，进入追击"), 2.8f);
			}
			else
			{
				const bool bEliminated = LoserRemainingUnits == 0 && !(bLeftDefeated ? bLeftWithdrew : bRightWithdrew);
				BuildSettlementResult(Winner, bEliminated ? EWSFBattleEndReason::Elimination : EWSFBattleEndReason::Rout);
				CurrentPhase = EWSFBattlePhase::Settlement;
				AnnounceBanner(NSLOCTEXT("WSFBattle", "DecisiveVictoryBanner", "胜负已分"), 3.0f);
			}
			return;
		}

		// 先处理本步胜负，再检查时限，避免最后一个逻辑步产生的胜负被超时覆盖。
		const float MaxBattleDuration = ActiveRuleConfig ? ActiveRuleConfig->MaxBattleDurationSeconds : 90.0f;
		if (!bUnlimitedCombat && ElapsedCombatSeconds >= MaxBattleDuration)
		{
			BuildSettlementResult(FWSFFactionId::Invalid(), EWSFBattleEndReason::Timeout);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleTimeoutBanner", "时限已至，平局"), 3.0f);
		}
	}
	else if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		const FWSFFactionId Winner = FinalResult.WinnerFactionId;
		const int32 LoserAlive = (Winner == LeftFactionId) ? RightTotalAlive : LeftTotalAlive;
		const float PursuitDuration = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;

		if (LoserAlive == 0 || PursuitElapsedSeconds >= PursuitDuration)
		{
			BuildSettlementResult(Winner, EWSFBattleEndReason::PursuitEnded);
			CurrentPhase = EWSFBattlePhase::Settlement;
			AnnounceBanner(NSLOCTEXT("WSFBattle", "BattleSettledBanner", "追击结束，鸣金收兵"), 3.0f);
		}
	}
}

void FWSFBattleSimulation::BuildSettlementResult(FWSFFactionId WinnerId, EWSFBattleEndReason Reason)
{
	FinalResult = FWSFBattleResult();
	FinalResult.EndReason = Reason;
	FinalResult.WinnerFactionId = WinnerId;
	FinalResult.bIsDrawTimeout = Reason == EWSFBattleEndReason::Timeout;
	FinalResult.ElapsedBattleSeconds = GetElapsedCombatSeconds();
	FinalResult.SquadOutcomes.Reserve(Squads.Num());

	for (const FWSFSquadRuntime& Squad : Squads)
	{
		int32 LiveSoldiers = 0;
		int32 OverrunCaptives = 0;
		const bool bIsDefeatedSide = (WinnerId.IsValid() && Squad.FactionId != WinnerId);

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (Units.bWithdrawn[UnitIdx])
			{
				++LiveSoldiers;
				continue;
			}
			if (Units.bAlive[UnitIdx])
			{
				++LiveSoldiers;
				if (bIsDefeatedSide && Squad.bIsRouting)
				{
					QueryNeighborScratch.Reset();
					// 同一名溃兵只计俘一次，附近存在多名胜方单位也不重复扣减。
					SpatialHash.QueryRadius(Units.Pos2D[UnitIdx], 280.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
					for (int32 NeighborIdx : QueryNeighborScratch)
					{
						if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] == WinnerId
							&& ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[UnitIdx], Units.Pos2D[NeighborIdx]))
						{
							++OverrunCaptives;
							break;
						}
					}
				}
			}
		}

		FWSFSquadBattleOutcome Outcome;
		Outcome.SquadId = Squad.SquadId;
		Outcome.CapturedCount = FMath::Clamp(OverrunCaptives, 0, LiveSoldiers);
		Outcome.SurvivingCount = FMath::Max(0, LiveSoldiers - Outcome.CapturedCount);
		Outcome.KilledCount = FMath::Max(0, Squad.InitialCount - LiveSoldiers);
		Outcome.bRouted = Squad.bIsRouting;
		FinalResult.SquadOutcomes.Add(Outcome);
	}

	if (WinnerId.IsValid())
	{
		for (const FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == WinnerId
				|| (Units.bWithdrawn.IsValidIndex(Hero.UnitSoAIndex) && Units.bWithdrawn[Hero.UnitSoAIndex]))
			{
				continue;
			}

			const bool bHeroFallen = !Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex];
			const bool bHeroEncircled = !bHeroFallen && CountSurroundingEnemies(Hero.UnitSoAIndex) >= 4;
			if (bHeroFallen || bHeroEncircled)
			{
				FinalResult.CapturedHeroCandidates.AddUnique(Hero.HeroId);
			}
		}
	}
}

float FWSFBattleSimulation::GetRemainingCombatSeconds() const
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return 0.0f;
	}
	if (CurrentPhase == EWSFBattlePhase::Pursuit)
	{
		const float PursuitCap = ActiveRuleConfig ? ActiveRuleConfig->PursuitPhaseDurationSeconds : 10.0f;
		return FMath::Max(0.0f, PursuitCap - static_cast<float>(PursuitElapsedSeconds));
	}
	if (bUnlimitedCombat)
	{
		return -1.0f;
	}
	const float MaxDuration = ActiveRuleConfig ? ActiveRuleConfig->MaxBattleDurationSeconds : 90.0f;
	return FMath::Max(0.0f, MaxDuration - GetElapsedCombatSeconds());
}

int32 FWSFBattleSimulation::GetTotalAliveSoldiers(FWSFFactionId FactionId) const
{
	// 这里统计战后存活口径。安全撤出的士兵仍然存活，但不再参与战场上的近邻查询。
	int32 Total = 0;
	for (int32 Idx = 0; Idx < Units.NumUnits; ++Idx)
	{
		if ((Units.bAlive[Idx] || Units.bWithdrawn[Idx]) && Units.bIsHero[Idx] == 0 && Units.FactionId[Idx] == FactionId)
		{
			++Total;
		}
	}
	return Total;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

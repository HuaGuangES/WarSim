// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

/** 运动决策只写速度、动作和转向。全员决策完成后，由运动管线统一扫掠坐标和处理接触。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFBattleKinematicsInternal
{
	/**
	 * 单步转向只消耗一次角速度预算。由剩余夹角反推从本步开始逐步刹停时允许的最大角速度。
	 * 若还需 N 步，速度依次为 V、V-A·dt、…，总转角为 N·V·dt - N·(N-1)·A·dt²/2。
	 * 按三角数选择 N，最后一步恰好能停稳。途中换目标也只按加速度减速，不直接翻转速度符号。
	 */
	static void TurnTowards(FWSFUnitSoA& Units, int32 Index, float Target, float Dt)
	{
		auto& Facing = Units.FacingRad[Index];
		auto& Speed = Units.AngularVelocity[Index];
		const float Delta = WSFFloatMath::WrapAnglePi(Target - Facing);
		if (Speed == 0.0f && FMath::Abs(Delta) < 0.00001f)
		{
			return;
		}

		const float Step = Units.AngularAcceleration[Index] * Dt;
		const float Distance = FMath::Abs(Delta);
		const float Steps = FMath::Max(1.0f, FMath::CeilToFloat(0.5f * (FMath::Sqrt(1.0f + 8.0f * Distance / (Step * Dt)) - 1.0f)));
		const float Limit = Distance / (Steps * Dt) + (Steps - 1.0f) * Step * 0.5f;
		const float Desired = FMath::Min(Limit, Units.MaxAngularSpeed[Index]) * (Delta < 0.0f ? -1.0f : 1.0f);
		Speed = FMath::Clamp(Desired, Speed - Step, Speed + Step);
		Units.TurnDeltaRad[Index] = Speed * Dt;
		Facing = WSFFloatMath::WrapAnglePi(Facing + Units.TurnDeltaRad[Index]);
	}
}

/** 栈上保存本步的边界和军团槽位基准，定点行军的剩余位移由调用方持有。 */
struct FWSFBattleSimulation::FMovementStep
{
	float FixedDt;
	bool bDeployment;
	FVector2f FieldMin;
	FVector2f FieldMax;
	TConstArrayView<FVector2f> MarchOffsets;
	TArray<FVector2f, TInlineAllocator<64>> SquadCosSin;
	TArray<FVector2f, TInlineAllocator<64>> SlotCenters;
};

/** 单兵本步的运动输入和待提交意图。转向可以被瞄准覆盖，不反向改写已经求出的速度。 */
struct FWSFBattleSimulation::FUnitMotion
{
	FVector2f CurPos;
	FWSFFactionId UnitFaction;
	EWSFMacroCommandType FactionCmd;
	int32 SqIdx;
	bool bIsLeft;
	bool bIsHeroUnit;
	bool bMarch;
	bool bExit = false;

	float DesiredFacing;
	FVector2f DesiredDir = FVector2f::ZeroVector;
	float DesiredSpeedRatio = 1.0f;
	bool bWantsBrace = false;
	bool bUnitRouting = false;
	bool bIsCavalry = false;
	FGameplayTag MoveTypeTag;
};

void FWSFBattleSimulation::UpdateUnitVelocities(float FixedDt, bool bDeployment, TConstArrayView<FVector2f> MarchOffsets)
{
	FMovementStep Step;
	Step.FixedDt = FixedDt;
	Step.bDeployment = bDeployment;
	Step.MarchOffsets = MarchOffsets;
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	Step.FieldMin = BattleField.Origin2D;
	Step.FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	if (!bDeployment)
	{
		PrepareCombatMovement(Step);
	}

	// 增援只追加单位索引。保留前一逻辑步的冲锋进度，接敌点则按本步的目标和位置重新分配。
	ChargeRuns.SetNum(Units.NumUnits);
	if (!bDeployment && !TacticalGroups.IsEmpty())
	{
		PrepareMeleeContacts();
	}

	// 保持单位索引顺序。后续成员的接敌决策可以读到前面成员本步已提交的朝向和动作。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx] || !BeginUnitMovement(UnitIdx, FixedDt, bDeployment))
		{
			continue;
		}

		FUnitMotion Motion;
		Motion.CurPos = Units.Pos2D[UnitIdx];
		Motion.DesiredFacing = Units.FacingRad[UnitIdx];
		Motion.UnitFaction = Units.FactionId[UnitIdx];
		Motion.bIsLeft = Motion.UnitFaction == LeftFactionId;
		Motion.FactionCmd = Motion.bIsLeft ? LeftMacroCommand : RightMacroCommand;
		Motion.bIsHeroUnit = Units.bIsHero[UnitIdx] != 0;
		Motion.SqIdx = Units.SquadIndex[UnitIdx];
		Motion.bMarch = bDeployment || IsCombatMarching(UnitIdx);
		Motion.bExit = !Motion.bMarch && UsesRetreatExit(UnitIdx);
		if (Motion.bMarch || Motion.bExit)
		{
			if (Squads.IsValidIndex(Motion.SqIdx))
			{
				Motion.MoveTypeTag = Squads[Motion.SqIdx].MovementTypeTag;
				Motion.bIsCavalry = WSFBattleSimInternal::IsCavalrySquad(Squads[Motion.SqIdx]);
			}
			if (Motion.bMarch)
			{
				Motion.DesiredDir = Step.MarchOffsets[UnitIdx].GetSafeNormal();
			}
			else
			{
				// 武将和士兵沿同一出口撤出，各通行组按自身半径、坡度与水深绕障。
				Motion.bUnitRouting = Motion.bIsHeroUnit ? CurrentPhase == EWSFBattlePhase::Pursuit
					: Squads[Motion.SqIdx].bIsRouting;
				Motion.DesiredDir = RetreatDirection(UnitIdx);
				Motion.DesiredSpeedRatio = Motion.bIsHeroUnit ? 1.f : (Motion.bUnitRouting ? 1.08f : .95f);
			}
		}
		else if (Motion.bIsHeroUnit)
		{
			SelectHeroMovement(UnitIdx, Step, Motion);
		}
		else if (Squads.IsValidIndex(Motion.SqIdx))
		{
			SelectSoldierMovement(UnitIdx, Step, Motion);
		}

		ApplyMovementOrders(UnitIdx, Motion);
		CommitUnitVelocity(UnitIdx, Step, Motion);
		UpdateUnitFacing(UnitIdx, Step, Motion);
	}
}

void FWSFBattleSimulation::PrepareCombatMovement(FMovementStep& Step)
{
	// 交战时计算武将被围的减速。
	const float MinSurroundSpeedRatio = ActiveRuleConfig ? ActiveRuleConfig->SurroundMoveSpeedMinRatio : 0.35f;
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (!Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.SurroundingEnemyCount = 0;
			Hero.CurrentSurroundSpeedRatio = 1.0f;
			continue;
		}

		const int32 SurroundingEnemies = CountSurroundingEnemies(Hero.UnitSoAIndex);
		Hero.SurroundingEnemyCount = SurroundingEnemies;
		const float TargetSpeedRatio = (SurroundingEnemies >= Hero.SurroundPenaltyThreshold) ? MinSurroundSpeedRatio : 1.0f;
		Hero.CurrentSurroundSpeedRatio = FMath::FInterpTo(Hero.CurrentSurroundSpeedRatio, TargetSpeedRatio, Step.FixedDt, 5.0f);
	}

	// 每个军团只计算一次朝向的正弦与余弦，同阵型成员复用旋转参数。
	Step.SquadCosSin.SetNumUninitialized(Squads.Num());
	Step.SlotCenters.SetNumZeroed(Squads.Num());
	for (int32 SqIdx = 0; SqIdx < Squads.Num(); ++SqIdx)
	{
		float SinVal = 0.0f;
		float CosVal = 1.0f;
		WSFFloatMath::SinCosRad(Squads[SqIdx].FacingRad, SinVal, CosVal);
		Step.SquadCosSin[SqIdx] = FVector2f(CosVal, SinVal);
		// 独立军团的锚点跟随幸存者重心，阵型也必须使用同一原点。只剩后排时，
		// 旧槽位均值可能超过整个前导距离，令全军越推进越后退。保持成员间距和次序，
		// 每个减员军团只计算一次平移量。战术编组另有领袖和战斗锚点。
		const auto& Squad = Squads[SqIdx];
		if (Squad.TacticalGroup == INDEX_NONE && !Squad.bIsRouting && !Squad.LocalSlotOffsets.IsEmpty()
			&& Squad.AliveCount > 0 && Squad.AliveCount < Squad.MemberUnitIndices.Num())
		{
			FVector2f Sum = FVector2f::ZeroVector;
			int32 Count = 0;
			for (const int32 Member : Squad.MemberUnitIndices)
			{
				if (Units.bAlive[Member])
				{
					Sum += Squad.LocalSlotOffsets[FMath::Clamp(Units.SlotIndexInSquad[Member], 0, Squad.LocalSlotOffsets.Num() - 1)];
					++Count;
				}
			}
			if (Count) { Step.SlotCenters[SqIdx] = Sum / float(Count); }
		}
	}
}

/** 硬直仍消耗本步计时和受击制动，随后跳过主动移动与转向。 */
bool FWSFBattleSimulation::BeginUnitMovement(int32 UnitIdx, float FixedDt, bool bDeployment)
{
	if (!bDeployment && Units.AttackCooldown[UnitIdx] > 0.0f)
	{
		UnitCountdowns[UnitIdx].Attack.Advance(Units.AttackCooldown[UnitIdx], FixedDt);
	}

	Units.TurnDeltaRad[UnitIdx] = 0.0f;
	auto& Run = ChargeRuns[UnitIdx];
	if (Run.Phase == FChargeRun::EPhase::Melee)
	{
		// 以实际撞上的敌人为准。须脱离近战范围并多留一个身位，才能重新开始助跑。
		const int32 Other = Run.Opponent;
		const float Separation = Units.Radius[Other] + 3.0f * Units.Radius[UnitIdx] + Units.AttackRange[UnitIdx];
		if (!Units.bAlive[Other] || FVector2f::DistSquared(Units.Pos2D[UnitIdx], Units.Pos2D[Other]) > FMath::Square(Separation))
		{
			Run = {};
		}
	}
	if (!bDeployment && Units.StaggerTimer[UnitIdx] > 0.0f)
	{
		if (Run.Phase != FChargeRun::EPhase::Melee)
		{
			Run = {};
		}
		if (IsTacticalUnit(UnitIdx))
		{
			auto& Execution = TacticalUnits[UnitIdx].Execution;
			Execution.bStaggered = true;
			Execution.Move = EWSFBehaviorMove::Hold;
		}
		// 先执行这一帧受击制动，再结算硬直时间。避免提前恢复移动或扣除布阵期间的时长。
		UnitCountdowns[UnitIdx].Stagger.Advance(Units.StaggerTimer[UnitIdx], FixedDt);
		Units.Vel2D[UnitIdx] *= WSFFloatMath::ExpDecayFactor(3.0f, FixedDt);
		Units.AnimState[UnitIdx] = EWSFUnitAnimState::Stagger;
		Units.AngularVelocity[UnitIdx] = 0.0f;
		return false;
	}
	return true;
}

void FWSFBattleSimulation::SelectHeroMovement(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion) const
{
	if (CurrentPhase == EWSFBattlePhase::Pursuit
		&& FinalResult.WinnerFactionId.IsValid() && Motion.UnitFaction != FinalResult.WinnerFactionId)
	{
		Motion.bUnitRouting = true;
		const float RetreatX = Motion.bIsLeft ? (Step.FieldMin.X + 140.0f) : (Step.FieldMax.X - 140.0f);
		Motion.DesiredDir = (FVector2f(RetreatX, Motion.CurPos.Y) - Motion.CurPos).GetSafeNormal();
	}
	else if (Motion.FactionCmd == EWSFMacroCommandType::HoldAndBrace)
	{
		Motion.bWantsBrace = true;
		Motion.DesiredSpeedRatio = 0.0f;
	}
	else if (Motion.FactionCmd == EWSFMacroCommandType::SoundRetreat)
	{
		Motion.DesiredDir = FVector2f(Motion.bIsLeft ? -1.0f : 1.0f, 0.0f);
	}
	else
	{
		// 武将从敌将与敌方前线中选择接近目标。
		FVector2f BestTargetPos = Motion.CurPos;
		float BestTargetDistSq = MAX_FLT;

		for (const FWSFHeroBattleRuntime& OtherHero : Heroes)
		{
			if (OtherHero.bVisibleToEnemy && OtherHero.FactionId != Motion.UnitFaction
				&& Units.bAlive.IsValidIndex(OtherHero.UnitSoAIndex)
				&& Units.bAlive[OtherHero.UnitSoAIndex])
			{
				const float DistSq = FVector2f::DistSquared(Motion.CurPos, Units.Pos2D[OtherHero.UnitSoAIndex]);
				if (DistSq < BestTargetDistSq)
				{
					BestTargetDistSq = DistSq;
					BestTargetPos = Units.Pos2D[OtherHero.UnitSoAIndex];
				}
			}
		}

		for (const FWSFSquadRuntime& EnemySquad : Squads)
		{
			if (EnemySquad.FactionId != Motion.UnitFaction && EnemySquad.AliveCount > 0 && EnemySquad.bVisibleToEnemy)
			{
				const float DistSq = FVector2f::DistSquared(Motion.CurPos, EnemySquad.AnchorPos2D);
				if (DistSq < BestTargetDistSq)
				{
					BestTargetDistSq = DistSq;
					BestTargetPos = EnemySquad.AnchorPos2D;
				}
			}
		}

		// 失去接触时沿本方进军方向搜索，仍服从主将随军纪律。
		if (BestTargetDistSq == MAX_FLT)
		{
			const auto& Exit = ExitFor(Motion.bIsLeft);
			if (Exit.IsSet())
			{
				BestTargetPos = Exit.Inward == ExitFor(!Motion.bIsLeft).Inward
					? BattleField.Origin2D + FVector2f(BattleField.GridWidth, BattleField.GridHeight) * (.5f * BattleField.CellSize)
					: Exit.AdvanceGoal(BattleField, Motion.CurPos, 80.f);
			}
			else
			{
				BestTargetPos.X = Motion.bIsLeft ? Step.FieldMax.X - 80.0f : Step.FieldMin.X + 80.0f;
			}
			BestTargetDistSq = FVector2f::DistSquared(Motion.CurPos, BestTargetPos);
		}
		if (BestTargetDistSq > 0.0f)
		{
			// 除武将出击和全军冲锋外，以友军前锋位置限制武将独自深入的距离。
			bool bHoldWithVanguard = false;
			if (Motion.FactionCmd != EWSFMacroCommandType::HeroSoloAssault && Motion.FactionCmd != EWSFMacroCommandType::AllOutCharge
				&& !TacticalGroups.ContainsByPredicate([UnitIdx](const auto& Group) { return Group.Leader == UnitIdx; }))
			{
				const auto Forward = AdvanceAxis(Motion.bIsLeft);
				float FriendlyVanguard = -MAX_FLT;
				bool bHasFriendlyInfantryLine = false;
				for (const FWSFSquadRuntime& AlliedSq : Squads)
				{
					if (AlliedSq.FactionId == Motion.UnitFaction && AlliedSq.AliveCount > 0 && !AlliedSq.bIsRouting)
					{
						bHasFriendlyInfantryLine = true;
						FriendlyVanguard = FMath::Max(FriendlyVanguard, FVector2f::DotProduct(Forward, AlliedSq.AnchorPos2D));
					}
				}
				if (bHasFriendlyInfantryLine)
				{
					const float LeadMargin = 95.0f;
					const float HeroDepth = FVector2f::DotProduct(Forward, Motion.CurPos);
					bHoldWithVanguard = HeroDepth > FriendlyVanguard + LeadMargin
						&& FVector2f::DotProduct(Forward, BestTargetPos) > HeroDepth;
				}
			}

			const float StopDist = Units.AttackRange[UnitIdx] * 0.72f;
			if (!bHoldWithVanguard && BestTargetDistSq > (StopDist * StopDist))
			{
				const int32 HeroIdx = Units.HeroRuntimeIndex[UnitIdx];
				const int32 GroupIdx = Heroes.IsValidIndex(HeroIdx) ? Heroes[HeroIdx].NavigationGroup : 0;
				const FWSFFlowField25D& Flow = NavigationGroups[GroupIdx].Flow(Motion.bIsLeft);
				const FVector2f FlowVec = Flow.IsValidForField(BattleField)
					? Flow.SampleFlowVector(BattleField, Motion.CurPos)
					: FVector2f::ZeroVector;
				const FVector2f DirectVec = (BestTargetPos - Motion.CurPos).GetSafeNormal();
				Motion.DesiredDir = (!FlowVec.IsNearlyZero() && BestTargetDistSq > 160000.0f)
					? (FlowVec * 0.65f + DirectVec * 0.35f).GetSafeNormal()
					: DirectVec;

				if (Motion.FactionCmd == EWSFMacroCommandType::HeroSoloAssault || Motion.FactionCmd == EWSFMacroCommandType::AllOutCharge)
				{
					Motion.DesiredSpeedRatio = 1.18f;
				}
			}
		}
	}
}

void FWSFBattleSimulation::SelectSoldierMovement(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion)
{
	const FWSFSquadRuntime& Squad = Squads[Motion.SqIdx];
	Motion.MoveTypeTag = Squad.MovementTypeTag;
	Motion.bIsCavalry = WSFBattleSimInternal::IsCavalrySquad(Squad);
	Motion.bUnitRouting = Squad.bIsRouting;
	Motion.bWantsBrace = Squad.bIsBracing && !Squad.bIsRouting;

	if (Motion.FactionCmd == EWSFMacroCommandType::SoundRetreat && CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		// 鸣金后各自向己方边界撤离。继续追随原阵型会让大编制的后排永远停在撤离线外。
		Motion.DesiredDir = FVector2f(Motion.bIsLeft ? -1.0f : 1.0f, 0.0f);
		Motion.DesiredSpeedRatio = 0.95f;
	}
	else if (Motion.bUnitRouting)
	{
		const float RetreatX = Motion.bIsLeft ? (Step.FieldMin.X + 120.0f) : (Step.FieldMax.X - 120.0f);
		const FVector2f FleeVec = FVector2f(RetreatX, Motion.CurPos.Y) - Motion.CurPos;
		if (FleeVec.SizeSquared() > 900.0f)
		{
			Motion.DesiredDir = FleeVec.GetSafeNormal();
			Motion.DesiredSpeedRatio = 1.08f;
		}
	}
	else if (!IsTacticalUnit(UnitIdx) || TacticalUnits[UnitIdx].Intent.Move == EWSFBehaviorMove::Default)
	{
		const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, Squad.LocalSlotOffsets.Num() - 1);
		const FVector2f CosSin = Step.SquadCosSin[Motion.SqIdx];
		const FVector2f WorldSlotPos = Squad.TargetAnchorPos2D
			+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx] - Step.SlotCenters[Motion.SqIdx], CosSin.X, CosSin.Y);

		const FVector2f ToSlot = WorldSlotPos - Motion.CurPos;
		const float DistToSlotSq = ToSlot.SizeSquared();

		// 近战单位未架阵时检查身边的敌人，允许局部接战改变原有槽位方向。
		bool bEngagingLocalEnemy = false;
		if (!Motion.bWantsBrace && (!IsTacticalUnit(UnitIdx) || UnitCapabilities(UnitIdx).CanUseAll(EWSFCapability::Target))
			&& !Squad.bUnarmed && UnitTrajectory(UnitIdx) == EWSFProjectileTrajectory::None
			&& Motion.FactionCmd != EWSFMacroCommandType::SoundRetreat)
		{
			QueryNeighborScratch.Reset();
			SpatialHash.QueryRadius(Motion.CurPos, 240.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
			int32 ClosestEnemy = INDEX_NONE;
			float ClosestEnemyDistSq = MAX_FLT;
			for (int32 NeighborIdx : QueryNeighborScratch)
			{
				if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] != Motion.UnitFaction)
				{
					const int32 EnemySquad = Units.SquadIndex[NeighborIdx];
					if (Squads.IsValidIndex(EnemySquad) ? !Squads[EnemySquad].bVisibleToEnemy
						: !Heroes[Units.HeroRuntimeIndex[NeighborIdx]].bVisibleToEnemy)
					{
						continue;
					}
					const float EDistSq = FVector2f::DistSquared(Motion.CurPos, Units.Pos2D[NeighborIdx]);
					if (EDistSq < ClosestEnemyDistSq
						&& ObstacleField.CanInteractLocally(BattleField, Motion.CurPos, Units.Pos2D[NeighborIdx]))
					{
						ClosestEnemyDistSq = EDistSq;
						ClosestEnemy = NeighborIdx;
					}
				}
			}

			if (ClosestEnemy != INDEX_NONE)
			{
				bEngagingLocalEnemy = true;
				// 已形成速度的全军冲锋要冲至接触面，若按普通近战距离刹车，
				// 会在两个圆盘相碰前耗尽速度，无法触发冲击与驻定反制。
				const bool bCharging = Motion.bIsCavalry && Motion.FactionCmd == EWSFMacroCommandType::AllOutCharge
					&& ChargeRuns[UnitIdx].Phase == FChargeRun::EPhase::Charging
					&& Units.Vel2D[UnitIdx].SizeSquared() > FMath::Square(WSFBattleSimInternal::MinImpactSpeed);
				const float DesiredContact = Units.Radius[UnitIdx] + Units.Radius[ClosestEnemy]
					+ (bCharging ? 0.0f : Units.AttackRange[UnitIdx] * 0.85f);
				if (ClosestEnemyDistSq > (DesiredContact * DesiredContact))
				{
					Motion.DesiredDir = (Units.Pos2D[ClosestEnemy] - Motion.CurPos).GetSafeNormal();
				}
				else
				{
					Motion.DesiredDir = FVector2f::ZeroVector;
					Motion.DesiredFacing = WSFFloatMath::Atan2Rad(
						Units.Pos2D[ClosestEnemy].Y - Motion.CurPos.Y,
						Units.Pos2D[ClosestEnemy].X - Motion.CurPos.X);
				}
			}
		}

		if (!bEngagingLocalEnemy)
		{
			if (DistToSlotSq > 144.0f)
			{
				const float DistToSlot = FMath::Sqrt(DistToSlotSq);
				const FVector2f SlotDir = ToSlot / DistToSlot;
				const FWSFFlowField25D& Flow = NavigationGroups[Squad.NavigationGroup].Flow(Motion.bIsLeft);

				// 直达槽位或锚点受阻时，引入所属通行组的流场方向。
				if (DistToSlot > 260.0f && Flow.IsValidForField(BattleField) && Motion.FactionCmd != EWSFMacroCommandType::SoundRetreat)
				{
					const FVector2f FlowVec = Flow.SampleFlowVector(BattleField, Motion.CurPos);
					Motion.DesiredDir = FlowVec.IsNearlyZero() ? SlotDir : (SlotDir * 0.6f + FlowVec * 0.4f).GetSafeNormal();
				}
				else
				{
					Motion.DesiredDir = SlotDir;
				}

				Motion.DesiredSpeedRatio = FMath::Clamp(DistToSlot / 90.0f, 0.35f, 1.0f);
				if (Motion.FactionCmd == EWSFMacroCommandType::AllOutCharge
					|| (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == Motion.UnitFaction))
				{
					Motion.DesiredSpeedRatio *= 1.15f;
				}
			}
			else
			{
				Motion.DesiredDir = FVector2f::ZeroVector;
				Motion.DesiredSpeedRatio = 0.0f;
				Motion.DesiredFacing = Squad.FacingRad;
			}
		}
	}
}

void FWSFBattleSimulation::ApplyMovementOrders(int32 UnitIdx, FUnitMotion& Motion)
{
	auto& Run = ChargeRuns[UnitIdx];
	if (IsTacticalUnit(UnitIdx))
	{
		if (Motion.bMarch)
		{
			Motion.DesiredSpeedRatio = TacticalUnits[UnitIdx].Pace;
		}
		else
		{
			ApplyTacticalMovement(UnitIdx, Motion.DesiredDir, Motion.DesiredSpeedRatio, Motion.bWantsBrace);
			// 仍由战术层检查移动授权，撤离期间不再用追击半径把成员拉回旧槽位。
			if (!Motion.bExit && !Motion.bWantsBrace && Motion.FactionCmd != EWSFMacroCommandType::HoldAndBrace)
			{
				ConstrainTacticalMovement(UnitIdx, Motion.DesiredDir, Motion.DesiredSpeedRatio);
			}
		}

		// 记录最终采用的主动动作。受挤后发生位移不等于主动行进，命中进攻规则也不代表已经出手。
		auto& Agent = TacticalUnits[UnitIdx];
		if (Motion.DesiredDir.IsNearlyZero() || Motion.DesiredSpeedRatio <= 0.0f || Units.MoveSpeed[UnitIdx] <= 0.0f)
		{
			Agent.Execution.Move = EWSFBehaviorMove::Hold;
		}
		else if (!Motion.bMarch)
		{
			Agent.Execution.Move = Motion.bUnitRouting || Motion.FactionCmd == EWSFMacroCommandType::SoundRetreat
				? EWSFBehaviorMove::Withdraw : Agent.bRegrouping ? EWSFBehaviorMove::Slot : Agent.Intent.Move;
		}
		if (Agent.Execution.Move == EWSFBehaviorMove::Charge && Run.Phase == FChargeRun::EPhase::Melee)
		{
			Agent.Execution.Move = EWSFBehaviorMove::Approach;
		}
		if (!Motion.bMarch && Motion.bWantsBrace)
		{
			Agent.Execution.Attack = IsUnitShielding(UnitIdx) ? EWSFBehaviorAttack::Shield : EWSFBehaviorAttack::Brace;
		}
	}
	else if (Motion.bMarch && Motion.bIsHeroUnit && TacticalUnits.IsValidIndex(UnitIdx))
	{
		Motion.DesiredSpeedRatio = TacticalUnits[UnitIdx].Pace;
	}

	// 硬直、断路、改令或失去授权都会打断助跑。已经接战的单位仍须先脱离，不能靠重复下令起冲。
	if (Run.Phase != FChargeRun::EPhase::Melee)
	{
		if (Motion.bMarch || Motion.bUnitRouting || Motion.bWantsBrace || Motion.FactionCmd == EWSFMacroCommandType::SoundRetreat
			|| Motion.DesiredDir.IsNearlyZero() || Motion.DesiredSpeedRatio <= 0.0f || !CanCharge(UnitIdx))
		{
			Run = {};
		}
		else if (Run.Phase == FChargeRun::EPhase::Ready)
		{
			Run.Phase = FChargeRun::EPhase::RunUp;
		}
	}
}

void FWSFBattleSimulation::CommitUnitVelocity(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion)
{
	// 沿期望移动方向采样地形与地表状态，合并武将受围时的减速。
	float EnvironmentSpeedMult = 1.0f;
	const FIntPoint CurCellCoord = BattleField.WorldToCell(Motion.CurPos);
	if (BattleField.IsValidCell(CurCellCoord))
	{
		const FWSFBattleCell& Cell = BattleField.GetCell(CurCellCoord);
		if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
		{
			const float TraversalCost = TerrainPalette[Cell.TerrainPaletteIndex]->GetTraversalCostForMoveType(Motion.MoveTypeTag, 1.0f);
			// 已被洪水或热更新地表包围的单位可自行退出，进入禁行区由最终几何裁剪拦截。
			if (TraversalCost > 0.0f)
			{
				EnvironmentSpeedMult *= 1.0f / TraversalCost;
			}
		}

		const FWSFCellElementState& CellElem = GetCellElement(CurCellCoord);
		if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog))
		{
			EnvironmentSpeedMult *= Motion.bIsCavalry ? 0.40f : 0.68f;
		}

		if (EnvironmentSimulator.HasLiquidWater(BattleField.GetCellIndex(CurCellCoord)))
		{
			EnvironmentSpeedMult *= Motion.bIsCavalry ? 0.48f : 0.65f;
		}
		else if (CellElem.bFrozenSurface)
		{
			EnvironmentSpeedMult *= 0.92f;
		}
	}

	if (!Motion.DesiredDir.IsNearlyZero())
	{
		const FVector2f SlopeGrad = BattleField.SampleSlopeGradient(Motion.CurPos);
		const float SlopeAlongMove = FVector2f::DotProduct(Motion.DesiredDir, SlopeGrad);
		if (SlopeAlongMove > 0.0f)
		{
			// 上坡时按高差降低移动速度。
			EnvironmentSpeedMult *= FMath::Clamp(1.0f - SlopeAlongMove * 0.85f, 0.45f, 1.0f);
		}
		else if (SlopeAlongMove < 0.0f)
		{
			// 下坡时对速度加成设置上限。
			EnvironmentSpeedMult *= FMath::Clamp(1.0f + (-SlopeAlongMove) * 0.65f, 1.0f, 1.20f);
		}
	}

	if (!Step.bDeployment && Motion.bIsHeroUnit && Heroes.IsValidIndex(Units.HeroRuntimeIndex[UnitIdx]))
	{
		EnvironmentSpeedMult *= Heroes[Units.HeroRuntimeIndex[UnitIdx]].CurrentSurroundSpeedRatio;
	}

	const float FinalTargetSpeed = Units.MoveSpeed[UnitIdx] * Motion.DesiredSpeedRatio
		* FMath::Clamp(EnvironmentSpeedMult, 0.15f, 1.6f);
	const FVector2f TargetVel = Motion.DesiredDir * FinalTargetSpeed;
	Units.Vel2D[UnitIdx] = FMath::Lerp(Units.Vel2D[UnitIdx], TargetVel, FMath::Clamp(Step.FixedDt * 10.0f, 0.0f, 1.0f));
	if (Motion.bMarch)
	{
		// 固定路点是本步位移上限。断路时立即停止主动移动，仍允许其他单位将其推开。
		const FVector2f Remaining = Step.MarchOffsets[UnitIdx];
		if (Remaining.SizeSquared() <= Units.Vel2D[UnitIdx].SizeSquared() * Step.FixedDt * Step.FixedDt)
		{
			Units.Vel2D[UnitIdx] = Remaining / Step.FixedDt;
		}
	}

	if (Units.Vel2D[UnitIdx].SizeSquared() > 400.0f)
	{
		Motion.DesiredFacing = WSFFloatMath::Atan2Rad(Units.Vel2D[UnitIdx].Y, Units.Vel2D[UnitIdx].X);

		if (Motion.bUnitRouting)
		{
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Routing;
		}
		else if (!Motion.bMarch && ChargeRuns[UnitIdx].Phase != FChargeRun::EPhase::Melee
			&& (Motion.FactionCmd == EWSFMacroCommandType::AllOutCharge || Motion.DesiredSpeedRatio > 1.05f))
		{
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Charge;
		}
		else
		{
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::March;
		}
	}
	else if (Units.AttackCooldown[UnitIdx] <= Units.AttackInterval[UnitIdx] * 0.55f)
	{
		Units.AnimState[UnitIdx] = Motion.bWantsBrace ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
	}
}

void FWSFBattleSimulation::UpdateUnitFacing(int32 UnitIdx, const FMovementStep& Step, FUnitMotion& Motion)
{
	// 战斗只选择目标，不直接改写身体朝向。先决定行军或归位参考，再由有效的接敌意图覆盖。
	// 保留位移求解结果，允许边退边射。失去转向能力或硬直相当于锁定身体，不积攒恢复时的转速。
	const bool bTactical = IsTacticalUnit(UnitIdx);
	if ((bTactical || (Squads.IsValidIndex(Motion.SqIdx) && Squads[Motion.SqIdx].bExplicitCapabilities))
		&& !UnitCapabilities(UnitIdx).CanUseAll(EWSFCapability::Turn))
	{
		Units.AngularVelocity[UnitIdx] = 0.0f;
		return;
	}
	if (bTactical && !Motion.bUnitRouting)
	{
		const auto& Agent = TacticalUnits[UnitIdx];
		// 最后几厘米是归槽微调，不能因为横移或被同伴挤开而整个人转身。
		if (Units.Vel2D[UnitIdx].SizeSquared() <= 400.0f
			|| (!Agent.bCompressed && !Agent.Execution.bOrdered && Motion.DesiredDir.IsNearlyZero())
			|| (!Agent.bCompressed && !Agent.Execution.bStaggered && !Motion.bMarch && Motion.bWantsBrace))
		{
			Motion.DesiredFacing = Agent.SlotFacing;
		}
		if (!Motion.bMarch && Agent.Intent.bFaceTarget && Agent.Target != INDEX_NONE && Units.bAlive[Agent.Target])
		{
			const FVector2f Aim = Units.Pos2D[Agent.Target] - Motion.CurPos;
			if (!Aim.IsNearlyZero())
			{
				Motion.DesiredFacing = WSFFloatMath::Atan2Rad(Aim.Y, Aim.X);
			}
		}
	}
	else if (Motion.bMarch && Squads.IsValidIndex(Motion.SqIdx) && Units.Vel2D[UnitIdx].SizeSquared() <= 400.0f)
	{
		Motion.DesiredFacing = Squads[Motion.SqIdx].FacingRad;
	}

	// 结算阶段已复核距离、遮挡和行为许可。即使尚未进入攻击扇区，也朝该目标转身准备出手。
	const int32 Tracked = Units.LastTargetUnitIndex[UnitIdx];
	// 换主敌之后旧瞄准不得覆盖本次转向。已经贴身自卫或明确派援时不锁定主攻军团。
	if (!Step.bDeployment && !Motion.bUnitRouting && Tracked != INDEX_NONE && Units.bAlive[Tracked] && CanUnitAttack(UnitIdx)
		&& (!bTactical || !TacticalUnits[UnitIdx].AssignedEnemy.IsSet()
			|| TacticalEnemyKey(Tracked) == TacticalUnits[UnitIdx].AssignedEnemy))
	{
		const FVector2f Aim = Units.Pos2D[Tracked] - Motion.CurPos;
		if (!Aim.IsNearlyZero())
		{
			Motion.DesiredFacing = WSFFloatMath::Atan2Rad(Aim.Y, Aim.X);
		}
	}
	WSFBattleKinematicsInternal::TurnTowards(Units, UnitIdx, Motion.DesiredFacing, Step.FixedDt);
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

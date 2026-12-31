// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

/** 军团先汇总幸存者位置和士气，再从同一轮视野确定进军目标。单兵在后续运动步骤跟随目标锚点。 */
WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/** 按军团原有次序汇总双方中心。包抄翼侧选择同时依赖本方中心和在场军团数。 */
struct FWSFBattleSimulation::FSquadMovementStep
{
	float FixedDt;
	FVector2f WorldSize;
	FVector2f FieldMin;
	FVector2f FieldMax;
	FVector2f FieldCenter;
	int32 LeftArmySquads = 0;
	int32 RightArmySquads = 0;
	FVector2f LeftMean;
	FVector2f RightMean;
};

void FWSFBattleSimulation::StepSquadTacticsAndMorale(float FixedDt)
{
	const float RoutingThreshold = ActiveRuleConfig ? ActiveRuleConfig->RoutingMoraleThreshold : 15.0f;
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	FSquadMovementStep Step;
	Step.FixedDt = FixedDt;
	Step.WorldSize = FVector2f(WorldWidth, static_cast<float>(BattleField.GridHeight) * BattleField.CellSize);
	Step.FieldMin = BattleField.Origin2D;
	Step.FieldMax = BattleField.Origin2D + Step.WorldSize;
	Step.FieldCenter = (Step.FieldMin + Step.FieldMax) * 0.5f;

	// 两军来路可能分属不同世界轴，分别汇总在场军团的二维中心。
	FVector2f LeftArmySum = FVector2f::ZeroVector;
	FVector2f RightArmySum = FVector2f::ZeroVector;

	for (FWSFSquadRuntime& Squad : Squads)
	{
		FVector2f SumPos = FVector2f::ZeroVector;
		int32 LiveMembers = 0;

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[UnitIdx])
			{
				SumPos += Units.Pos2D[UnitIdx];
				++LiveMembers;
			}
		}

		Squad.AliveCount = LiveMembers;
		if (LiveMembers == 0)
		{
			Squad.bVisibleToEnemy = false;
			continue;
		}

		const FVector2f LiveCentroid = SumPos / static_cast<float>(LiveMembers);
		Squad.AnchorPos2D = FMath::Lerp(Squad.AnchorPos2D, LiveCentroid, FMath::Clamp(Step.FixedDt * 6.0f, 0.0f, 1.0f));

		if (Squad.FactionId == LeftFactionId)
		{
			LeftArmySum += Squad.AnchorPos2D;
			++Step.LeftArmySquads;
		}
		else
		{
			RightArmySum += Squad.AnchorPos2D;
			++Step.RightArmySquads;
		}

		// 追击阶段强制败方溃逃，常规交战则按军团士气阈值判定。
		if (CurrentPhase == EWSFBattlePhase::Pursuit
			&& FinalResult.WinnerFactionId.IsValid() && Squad.FactionId != FinalResult.WinnerFactionId)
		{
			Squad.bIsRouting = true;
			Squad.bIsBracing = false;
		}
		else if (!Squad.bIsRouting && Squad.CurrentMorale <= RoutingThreshold)
		{
			Squad.bIsRouting = true;
			Squad.bIsBracing = false;
		}
		else if (Squad.bIsRouting && CurrentPhase == EWSFBattlePhase::CombatActive)
		{
			// 溃逃与重整使用不同阈值。士气回升后还要检查剩余人数，避免在临界值附近反复切换。
			// 自行重整只能恢复幸存编制所能支撑的士气。否则少量残兵到达己方边缘后，
			// 靠等待就能反复恢复到满编战力阈值，牵引整支敌军来回折返。
			// 只限制自然恢复，不扣除已有士气，也不封锁外部鼓舞和增援。
			const float RallyLimit = Squad.MaxMorale * FMath::Min(1.f, float(LiveMembers) / FMath::Max(1, Squad.InitialCount));
			Squad.CurrentMorale = FMath::Max(Squad.CurrentMorale, FMath::Min(RallyLimit, Squad.CurrentMorale + 1.2f * Step.FixedDt));
			if (Squad.CurrentMorale >= (RoutingThreshold + 22.0f) && LiveMembers >= FMath::Max(3, Squad.InitialCount / 5))
			{
				Squad.bIsRouting = false;
			}
		}
		else if (!Squad.bIsRouting)
		{
			float SteadyRecoveryPerSec = Squad.bIsBracing ? 1.0f : 0.0f;

			// 附近只要有在场友军主将即可稳定士气，多名主将不重复加成。
			for (const FWSFHeroBattleRuntime& Hero : Heroes)
			{
				if (Hero.FactionId == Squad.FactionId
					&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
					&& Units.bAlive[Hero.UnitSoAIndex]
					&& FVector2f::DistSquared(Squad.AnchorPos2D, Units.Pos2D[Hero.UnitSoAIndex]) <= (1150.0f * 1150.0f))
				{
					SteadyRecoveryPerSec += 1.25f;
					break;
				}
			}

			if (SteadyRecoveryPerSec > 0.0f)
			{
				Squad.CurrentMorale = FMath::Min(Squad.MaxMorale, Squad.CurrentMorale + SteadyRecoveryPerSec * Step.FixedDt);
			}
		}
	}

	// 沿用标量除法，避免向量除法先取倒数再乘造成旧横轴战局的翼侧判定发生舍入变化。
	for (int32 Axis = 0; Axis < 2; ++Axis)
	{
		Step.LeftMean[Axis] = Step.LeftArmySquads > 0 ? LeftArmySum[Axis] / float(Step.LeftArmySquads) : Step.FieldCenter[Axis];
		Step.RightMean[Axis] = Step.RightArmySquads > 0 ? RightArmySum[Axis] / float(Step.RightArmySquads) : Step.FieldCenter[Axis];
	}

	// 基于本轮视野和军令更新目标锚点，单兵在后续步骤追随各自的槽位。
	for (int32 SquadIdx = 0; SquadIdx < Squads.Num(); ++SquadIdx)
	{
		UpdateSquadAnchor(SquadIdx, Step);
	}
}

void FWSFBattleSimulation::UpdateSquadAnchor(int32 SquadIdx, const FSquadMovementStep& Step)
{
	FWSFSquadRuntime& Squad = Squads[SquadIdx];
	if (Squad.AliveCount <= 0)
	{
		return;
	}

	const bool bIsLeft = (Squad.FactionId == LeftFactionId);
	const float FriendlyRetreatX = bIsLeft ? (Step.FieldMin.X + 160.0f) : (Step.FieldMax.X - 160.0f);
	const auto& Exit = ExitFor(bIsLeft);

	// 自定义出口的鸣金与溃逃共用阵心朝向，单兵在移动阶段按各自净空选路。
	if (Squad.bIsRouting || (Exit.IsSet() && CurrentPhase == EWSFBattlePhase::CombatActive
		&& GetFactionMacroCommand(Squad.FactionId) == EWSFMacroCommandType::SoundRetreat))
	{
		Squad.bIsBracing = false;
		Squad.TargetEnemySquadIndex = INDEX_NONE;
		const FVector2f RetreatGoal = Exit.IsSet() ? Exit.Point : FVector2f(FriendlyRetreatX, Squad.AnchorPos2D.Y);
		const FVector2f FleeDir = (RetreatGoal - Squad.AnchorPos2D).GetSafeNormal();
		if (!FleeDir.IsNearlyZero())
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D + FleeDir * 240.0f;
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(FleeDir.Y, FleeDir.X), Step.FixedDt, 5.0f);
		}
		return;
	}

	// 军令受理时已按军团朝向校验全队终点。移动中允许单兵转身，但不让索敌旋转整套终点槽位。
	if (!MarchOrders.IsEmpty() && GetSquadMarch(Squad.SquadId))
	{
		Squad.bIsBracing = false;
		Squad.TargetEnemySquadIndex = INDEX_NONE;
		return;
	}

	// 优先搜索可见的敌方军团，没有合适军团时再考虑独立武将。
	int32 BestEnemySquadIdx = INDEX_NONE;
	float BestDistSq = MAX_FLT;
	FVector2f EnemyGoalPos = Exit.IsSet() ? Exit.AdvanceGoal(BattleField, Squad.AnchorPos2D, 300.f)
		: FVector2f(bIsLeft ? (Step.FieldMax.X - 300.0f) : (Step.FieldMin.X + 300.0f), Squad.AnchorPos2D.Y);
	// 两路军队由同一侧进城又没有敌情时向公共城心搜索，避免保持横向间距平行穿城。
	if (Exit.IsSet() && Exit.Inward == ExitFor(!bIsLeft).Inward)
	{
		EnemyGoalPos = (Step.FieldMin + Step.FieldMax) * .5f;
	}

	// 先服从上一轮整队目视结果。没有本队目视时仍允许按阵营情报行军，
	// 但不得把全局最近阵心当作已达射击线的证据。只读上次观察位置，不读取视野外敌人的新坐标。
	const auto* Commanded = Squad.TacticalGroup == INDEX_NONE ? nullptr
		: TacticalGroups[Squad.TacticalGroup].Members.FindByPredicate(
			[SquadIdx](const FTacticalSquad& Item) { return Item.Index == SquadIdx; });
	const auto* Sight = Commanded ? &Commanded->Tactic.Facts.Situation : nullptr;
	// 正常交战时，溃逃队伍只保留就近自卫机会。仍有可见的有组织敌军时，不能把它们留给别的军团。
	const bool bFront = Commanded && !Squad.BehaviorProfile->Tactics.IsEmpty() && CurrentPhase == EWSFBattlePhase::CombatActive;
	const bool bConfirmed = Sight && !(bFront && Squads.IsValidIndex(Sight->EnemySquad) && Squads[Sight->EnemySquad].bIsRouting)
		&& Units.bAlive.IsValidIndex(Sight->ObservedUnit) && Units.bAlive[Sight->ObservedUnit]
		&& (Sight->EnemySquad != INDEX_NONE ? Squads[Sight->EnemySquad].bVisibleToEnemy
			: Heroes[Units.HeroRuntimeIndex[Sight->ObservedUnit]].bVisibleToEnemy);
	if (bConfirmed)
	{
		BestEnemySquadIdx = Sight->EnemySquad;
		EnemyGoalPos = Sight->Position;
		BestDistSq = FVector2f::DistSquared(Squad.AnchorPos2D, EnemyGoalPos);
	}
	for (int32 OtherIdx = 0; !bConfirmed && OtherIdx < Squads.Num(); ++OtherIdx)
	{
		const FWSFSquadRuntime& Other = Squads[OtherIdx];
		if (Other.FactionId == Squad.FactionId || Other.AliveCount <= 0 || !Other.bVisibleToEnemy)
		{
			continue;
		}

		// 白昼浓雾限制远程方阵自身的观察距离，夜间仍允许友军和光源提供视野。
		const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, Other.AnchorPos2D);
		if (Squad.TrajectoryType != EWSFProjectileTrajectory::None && IsDayVisionLimited()
			&& DistSq > FMath::Square(GetDayVisionRadius()))
		{
			continue;
		}
		const bool bWasRouting = BestEnemySquadIdx != INDEX_NONE && Squads[BestEnemySquadIdx].bIsRouting;
		if (CurrentPhase == EWSFBattlePhase::CombatActive && BestEnemySquadIdx != INDEX_NONE && bWasRouting != Other.bIsRouting
			? bWasRouting : DistSq < BestDistSq)
		{
			BestDistSq = DistSq;
			BestEnemySquadIdx = OtherIdx;
			EnemyGoalPos = Other.AnchorPos2D;
		}
	}

	// 只有视野内没有敌方军团时才考虑独立武将，沿用相同的可见性快照。
	if (!bConfirmed && BestEnemySquadIdx == INDEX_NONE)
	{
		for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
		{
			if (EnemyHero.bVisibleToEnemy && EnemyHero.FactionId != Squad.FactionId
				&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
				&& Units.bAlive[EnemyHero.UnitSoAIndex])
			{
				const FVector2f HeroPos = Units.Pos2D[EnemyHero.UnitSoAIndex];
				const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, HeroPos);
				if (DistSq < BestDistSq)
				{
					BestDistSq = DistSq;
					EnemyGoalPos = HeroPos;
				}
			}
		}
	}

	Squad.TargetEnemySquadIndex = BestEnemySquadIdx;
	ApplySquadManeuver(SquadIdx, Step, FriendlyRetreatX, EnemyGoalPos, BestDistSq, bConfirmed, Commanded);
}

void FWSFBattleSimulation::ApplySquadManeuver(int32 SquadIdx, const FSquadMovementStep& Step, float FriendlyRetreatX,
	FVector2f EnemyGoalPos, float BestDistSq, bool bConfirmed, const FTacticalSquad* Commanded)
{
	auto& Squad = Squads[SquadIdx];
	const bool bIsLeft = Squad.FactionId == LeftFactionId;
	const auto* Sight = Commanded ? &Commanded->Tactic.Facts.Situation : nullptr;
	const float DistToEnemy = (BestDistSq < MAX_FLT) ? FMath::Sqrt(BestDistSq) : 0.0f;
	const FVector2f DirectToEnemy = (EnemyGoalPos - Squad.AnchorPos2D).GetSafeNormal();

	EWSFMacroCommandType ActiveCmd = bIsLeft ? LeftMacroCommand : RightMacroCommand;
	if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == Squad.FactionId)
	{
		ActiveCmd = EWSFMacroCommandType::AllOutCharge;
	}

	const FWSFFlowField25D& ActiveFlowField = NavigationGroups[Squad.NavigationGroup].Flow(bIsLeft);
	FVector2f FlowSteer = ActiveFlowField.IsValidForField(BattleField)
		? ActiveFlowField.SampleFlowVector(BattleField, Squad.AnchorPos2D)
		: FVector2f::ZeroVector;
	if (FlowSteer.IsNearlyZero())
	{
		FlowSteer = DirectToEnemy;
	}
	else if (!DirectToEnemy.IsNearlyZero() && DistToEnemy < 420.0f)
	{
		FlowSteer = (FlowSteer * 0.45f + DirectToEnemy * 0.55f).GetSafeNormal();
	}

	float RepresentativeSpeed = 300.0f;
	float RepresentativeRange = 120.0f;
	for (int32 MemberIdx : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[MemberIdx])
		{
			RepresentativeSpeed = Units.MoveSpeed[MemberIdx];
			RepresentativeRange = Units.AttackRange[MemberIdx];
			break;
		}
	}

	const bool bIsRangedSquad = (Squad.TrajectoryType != EWSFProjectileTrajectory::None);
	// 新策略不再用某一位存活者的单次换装替全队决定射击线。旧模式仍保留原军令停距。
	const bool bHasLine = Commanded && !Squad.BehaviorProfile->Tactics.IsEmpty() && !Commanded->bSuspended;
	const auto StopForFire = [&](float LegacyRatio)
	{
		return bHasLine ? bConfirmed && Sight->bFireLine && Sight->Ranged > 0 && Sight->Action == EWSFSquadAction::Engage
			: bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= RepresentativeRange * LegacyRatio;
	};

	switch (ActiveCmd)
	{
	case EWSFMacroCommandType::HoldAndBrace:
	{
		Squad.bIsBracing = true;
		// 架阵时保留原目标点，避免受推挤后新的成员重心带动整队漂移。
		if (!DirectToEnemy.IsNearlyZero())
		{
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), Step.FixedDt, 3.0f);
		}
		break;
	}

	case EWSFMacroCommandType::AdvanceAndEngage:
	{
		Squad.bIsBracing = false;
		if (StopForFire(0.85f))
		{
			// 保持射击线的位置，后排的推挤不应转化为新的推进命令。
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
					Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), Step.FixedDt, 4.5f);
			}
		}
		else if (!FlowSteer.IsNearlyZero())
		{
			Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * Step.FixedDt);
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(FlowSteer.Y, FlowSteer.X), Step.FixedDt, 4.0f);
		}
		break;
	}

	case EWSFMacroCommandType::AllOutCharge:
	{
		Squad.bIsBracing = false;
		if (StopForFire(0.65f))
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
		}
		else if (!FlowSteer.IsNearlyZero())
		{
			Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * 1.15f * Step.FixedDt);
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(FlowSteer.Y, FlowSteer.X), Step.FixedDt, 5.5f);
		}
		break;
	}

	case EWSFMacroCommandType::FlankManeuver:
	{
		Squad.bIsBracing = false;
		const int32 SideAxis = AdvanceAxis(bIsLeft).Y != 0.f ? 0 : 1;
		const float AlliedCenter = (bIsLeft ? Step.LeftMean : Step.RightMean)[SideAxis];
		const float OffsetFromCenter = Squad.AnchorPos2D[SideAxis] - AlliedCenter;
		const bool bIsOuterWing = (FMath::Abs(OffsetFromCenter) > 120.0f)
			|| ((SquadIdx & 1) == 0 && (bIsLeft ? Step.LeftArmySquads : Step.RightArmySquads) >= 2);

		FVector2f ManeuverDir = FlowSteer;
		if (bIsOuterWing && FMath::Abs(Squad.AnchorPos2D[1 - SideAxis] - EnemyGoalPos[1 - SideAxis]) > 420.0f)
		{
			const float FlankSign = (OffsetFromCenter >= 0.0f) ? 1.0f : -1.0f;
			FVector2f Waypoint = EnemyGoalPos;
			Waypoint[SideAxis] = FMath::Clamp(Step.FieldCenter[SideAxis] + FlankSign * (Step.WorldSize[SideAxis] * .36f),
				Step.FieldMin[SideAxis] + 180.f, Step.FieldMax[SideAxis] - 180.f);
			ManeuverDir = ((Waypoint - Squad.AnchorPos2D).GetSafeNormal() * 0.65f + FlowSteer * 0.35f).GetSafeNormal();
		}

		if (StopForFire(0.80f))
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
		}
		else if (!ManeuverDir.IsNearlyZero())
		{
			Squad.TargetAnchorPos2D += ManeuverDir * (RepresentativeSpeed * 1.08f * Step.FixedDt);
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(ManeuverDir.Y, ManeuverDir.X), Step.FixedDt, 4.5f);
		}
		break;
	}

	case EWSFMacroCommandType::HeroSoloAssault:
	{
		// 武将独自出击时，军团留在支援位置。
		Squad.bIsBracing = (!bIsRangedSquad && DistToEnemy > 260.0f);
		Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
		if (!DirectToEnemy.IsNearlyZero())
		{
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), Step.FixedDt, 3.5f);
		}
		break;
	}

	case EWSFMacroCommandType::SoundRetreat:
	{
		Squad.bIsBracing = false;
		const FVector2f RetreatTarget(FriendlyRetreatX, Squad.AnchorPos2D.Y);
		const FVector2f RetreatVec = RetreatTarget - Squad.AnchorPos2D;
		if (RetreatVec.SizeSquared() > 2500.0f)
		{
			const FVector2f RetreatDir = RetreatVec.GetSafeNormal();
			Squad.TargetAnchorPos2D += RetreatDir * (RepresentativeSpeed * 0.95f * Step.FixedDt);
			Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(
				Squad.FacingRad, WSFFloatMath::Atan2Rad(RetreatDir.Y, RetreatDir.X), Step.FixedDt, 4.5f);
		}
		break;
	}
	}

	// 限制目标锚点与真实重心的距离，防止前排接战受阻时槽位仍在不断前移。
	const FVector2f AnchorLead = Squad.TargetAnchorPos2D - Squad.AnchorPos2D;
	constexpr float MaxAnchorLead = 260.0f;
	if (AnchorLead.SizeSquared() > (MaxAnchorLead * MaxAnchorLead))
	{
		Squad.TargetAnchorPos2D = Squad.AnchorPos2D + AnchorLead.GetSafeNormal() * MaxAnchorLead;
	}

	Squad.TargetAnchorPos2D.X = FMath::Clamp(Squad.TargetAnchorPos2D.X, Step.FieldMin.X + 80.0f, Step.FieldMax.X - 80.0f);
	Squad.TargetAnchorPos2D.Y = FMath::Clamp(Squad.TargetAnchorPos2D.Y, Step.FieldMin.Y + 80.0f, Step.FieldMax.Y - 80.0f);
}

int32 FWSFBattleSimulation::CountSurroundingEnemies(int32 HeroUnitIndex)
{
	const FVector2f Origin = Units.Pos2D[HeroUnitIndex];
	const float SearchRadius = Units.Radius[HeroUnitIndex] + 95.0f;
	QueryNeighborScratch.Reset();
	SpatialHash.QueryRadius(Origin, SearchRadius, Units.Pos2D, QueryNeighborScratch, HeroUnitIndex);

	// 距离只负责粗筛。隔墙或跨越不可接触高差的单位不构成包围，也不能据此俘获武将。
	int32 Count = 0;
	for (int32 Other : QueryNeighborScratch)
	{
		if (Units.bAlive[Other] && Units.FactionId[Other] != Units.FactionId[HeroUnitIndex]
			&& ObstacleField.CanInteractLocally(BattleField, Origin, Units.Pos2D[Other]))
		{
			++Count;
		}
	}
	return Count;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

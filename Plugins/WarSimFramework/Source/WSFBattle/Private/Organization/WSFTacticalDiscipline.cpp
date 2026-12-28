// Copyright WarSim Team. All Rights Reserved.

// 约束阵心、单位位移和出手授权。只修改意图和方向，物理位置由运动学提交。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

// 只读取上一步已执行的近战意图。过半编制在同一方向追击，且前排离开自由圈后，允许阵心有限跟进。
// 个人追击不能刷新额度。推进令下独立军团重整后仍受射击，才按可见敌情重新组织有限推进。
void FWSFBattleSimulation::AdvanceCombatAnchor(FTacticalSquad& Member, const FWSFCombatDiscipline& Rules,
	const FWSFMovementBodySpec& Body, float FixedDt, bool bActiveLeader)
{
	const auto& Squad = Squads[Member.Index];
	const bool bConfigured = !Squad.BehaviorProfile->Tactics.IsEmpty();
	const auto& Facts = Member.Tactic.Facts;
	const auto& Sight = Facts.Situation;
	const float Budget = bConfigured && Squad.BehaviorProfile->PursuitDistance > 0
		? Squad.BehaviorProfile->PursuitDistance : Rules.Limit;
	if (bConfigured && Sight.Action == EWSFSquadAction::Pursue && Facts.Alive > 0 && !Facts.Contacts && !Facts.Avoiding
		&& Sight.Observers * 2 >= Facts.Alive && !Facts.Incoming && Sight.ObservedUnit != INDEX_NONE
		// 单军团的领袖也跟随本队阵心。共享领袖时不允许任一随队军团自行拉走整个编组。
		&& (!bActiveLeader || TacticalGroups[Squad.TacticalGroup].Members.Num() == 1)
		&& Units.bAlive[Sight.ObservedUnit])
	{
		Member.ReformTarget = INDEX_NONE;
		// 按上一份共同确认的位置跟进。不沿着丢失视野的目标实时坐标追击。
		const float Speed = FMath::Max(0.0f, Squad.SoldierDefaults.MoveSpeed) * 0.75f;
		const float Travel = FMath::Min3(Budget - Member.Advanced, Sight.Distance - Sight.FarDistance, Speed * FixedDt);
		if (Travel <= 0 || Facts.Outside * 2 > Facts.Alive)
		{
			return;
		}
		int32 Mobile = 0;
		for (const int32 Unit : Squad.MemberUnitIndices)
		{
			Mobile += Units.bAlive[Unit] && Units.StaggerTimer[Unit] <= 0
				&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move | EWSFCapability::Follow);
		}
		const auto Direction = (Sight.Position - Member.CombatAnchor).GetSafeNormal();
		const auto Next = Member.CombatAnchor + Direction * Travel;
		if (Mobile * 2 > Facts.Alive && !Direction.IsNearlyZero()
			&& ObstacleField.IsCorridorClear(BattleField, Member.CombatAnchor, Next, Body))
		{
			Member.CombatAnchor = Next;
			Member.Advanced += Travel;
		}
		return;
	}
	if ((bConfigured ? Sight.bFireLine : Squad.TrajectoryType != EWSFProjectileTrajectory::None)
		|| !Squad.BaseCapabilities.CanUseAll(EWSFCapability::Move))
	{
		Member.ReformTarget = INDEX_NONE;
		return;
	}
	FVector2f Heading = FVector2f::ZeroVector;
	int32 Engaged = 0;
	int32 Formed = 0;
	int32 Eligible = 0;
	const bool bUnderFire =
		Squad.LastFireFrame >= Member.LastReformFrame && TacticalFrame - Squad.LastFireFrame <= 90
		&& !bActiveLeader && Squads.IsValidIndex(Squad.TargetEnemySquadIndex)
		&& Squads[Squad.TargetEnemySquadIndex].AliveCount > 0
		&& Squads[Squad.TargetEnemySquadIndex].bVisibleToEnemy;
	bool bStretch = false;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		const auto& Agent = TacticalUnits[Unit];
		// 只给当前真正能用近战武器的成员投票。副远射射程、换装中的武器都不算近战触及。
		if (!Units.bAlive[Unit] || Units.StaggerTimer[Unit] > 0
			|| !UnitCapabilities(Unit).CanUseAll(EWSFCapability::Move))
		{
			continue;
		}
		const float Reach = MeleeReach(Unit);
		if (Reach <= 0)
		{
			continue;
		}
		// 仍看得见阵线外的敌人时，耗尽追击额度的成员可能已在槽位旁停住。
		// 这些成员也算完成重整，否则持续受击反而要等目标完全脱离视野后才能再推进。
		const bool bCheckedByLine = Agent.bPursuitSpent && Agent.bLimited
			&& Agent.Intent.Move == EWSFBehaviorMove::Approach && Agent.TargetDistance > Agent.AttackRange;
		if (bUnderFire && UnitCapabilities(Unit).CanUseAll(EWSFCapability::Follow))
		{
			++Eligible;
			Formed += (Agent.Target == INDEX_NONE || bCheckedByLine)
				&& FVector2f::DistSquared(Units.Pos2D[Unit], Agent.Slot) <= FMath::Square(Rules.FreeRadius);
		}
		if (Agent.Target == INDEX_NONE || !Units.bAlive[Agent.Target]
			|| Agent.Intent.Move != EWSFBehaviorMove::Approach || Agent.bRegrouping)
		{
			continue;
		}
		const auto Delta = Units.Pos2D[Agent.Target] - Units.Pos2D[Unit];
		if (Delta.SizeSquared() <= FMath::Square(Units.Radius[Unit] + Units.Radius[Agent.Target] + Reach))
		{
			Engaged += InMeleeRange(Unit, Agent.Target, Delta.SizeSquared(), Reach)
				&& ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[Unit], Units.Pos2D[Agent.Target]);
			continue;
		}
		Heading += Delta.GetSafeNormal();
		bStretch |= FVector2f::DistSquared(Units.Pos2D[Unit], Agent.Slot) > FMath::Square(Rules.FreeRadius);
	}
	// 重整时按归槽人数表决。随后前排先索到敌人不应取消全队刚开始的推进。
	// 接敌、火力中止、换目标、失去多数行动能力或走完本段，均需重新表决。
	if (!bUnderFire || Engaged > 0 || Eligible * 2 <= Squad.AliveCount || Member.Advanced >= Budget
		|| Member.ReformTarget != Squad.TargetEnemySquadIndex)
	{
		Member.ReformTarget = INDEX_NONE;
	}
	if (Engaged * 2 > Squad.AliveCount && (!bConfigured || Squad.BehaviorProfile->PursuitDistance == 0))
	{
		Member.Advanced = 0.0f;
		return;
	}
	if (bUnderFire && Engaged == 0 && Formed * 4 >= Squad.AliveCount * 3 && Formed > 0)
	{
		if ((!bConfigured || Squad.BehaviorProfile->PursuitDistance == 0) && Member.Advanced >= Budget && Squad.LastFireFrame > Member.LastReformFrame)
		{
			Member.Advanced = 0;
			Member.LastReformFrame = Squad.LastFireFrame;
		}
		if (Member.Advanced < Budget)
		{
			Member.ReformTarget = Squad.TargetEnemySquadIndex;
		}
	}
	if (Member.ReformTarget != INDEX_NONE)
	{
		Heading = (Squads[Member.ReformTarget].AnchorPos2D - Member.CombatAnchor).GetSafeNormal() * Eligible;
		bStretch = true;
	}
	if (Member.Advanced >= Budget || !bStretch || Heading.SizeSquared() <= FMath::Square(0.5f * Squad.AliveCount))
	{
		return;
	}
	const float Step = FMath::Min(Budget - Member.Advanced, FMath::Max(0.0f, Squad.SoldierDefaults.MoveSpeed) * FixedDt * 0.75f);
	const auto Next = Member.CombatAnchor + Heading.GetSafeNormal() * Step;
	if (ObstacleField.IsCorridorClear(BattleField, Member.CombatAnchor, Next, Body))
	{
		Member.CombatAnchor = Next;
		Member.Advanced += Step;
	}
}

// 先保留行为产生的攻击与朝向，再约束主动位移。只衰减背离槽位的分量，
// 绕行和横向让位仍然可用。被推到圈外时走正常寻路，不把单位瞬移回槽。
void FWSFBattleSimulation::ConstrainTacticalMovement(int32 Index, FVector2f& Direction, float& Speed)
{
	auto& Agent = TacticalUnits[Index];
	const auto& Rules = Agent.Discipline;
	if (!UnitCapabilities(Index).CanUseAll(EWSFCapability::Move))
	{
		return;
	}
	// 选择退路不依赖离阵限制。未启用纪律时仍可从侧面脱离。
	const bool bWithdraw = Agent.Intent.Move == EWSFBehaviorMove::Withdraw;
	if (bWithdraw && Agent.bAvoiding)
	{
		Direction = Agent.EscapeDirection;
	}
	if (Rules.Limit <= 0)
	{
		return;
	}

	const auto Position = Units.Pos2D[Index];
	const auto Offset = Position - Agent.Slot;
	const float Distance = Offset.Size();
	const bool bThreat = Agent.Target != INDEX_NONE && Units.bAlive[Agent.Target];
	const auto ToEnemy = bThreat ? Units.Pos2D[Agent.Target] - Position : FVector2f::ZeroVector;
	const bool bUnsafe = bThreat && FVector2f::DotProduct(ToEnemy, Offset) < 0
		&& (Agent.bAvoiding || ToEnemy.SizeSquared() < FMath::Square(
			FMath::Max(300.0f, Units.Radius[Index] + Units.Radius[Agent.Target] + 100.0f)));

	// 仍被贴身压迫时不迎敌折返。安全成员在整体撤退期间跟随移动阵心。
	const bool bFollow = UnitCapabilities(Index).CanUseAll(EWSFCapability::Follow);
	// 超出本人的可接敌范围时保留对敌观察，停止向外追赶。重新进入范围前不能因归队而再次扑出。
	const bool bPursue = Agent.Intent.Move == EWSFBehaviorMove::Approach || Agent.Intent.Move == EWSFBehaviorMove::Charge;
	const bool bBeyond = bThreat && bPursue
		&& Agent.LineDirection.IsNearlyZero() && (Agent.Leader != EWSFLeaderState::Unassigned || Agent.bPursuitSpent)
		&& Agent.TargetDistance > Agent.AttackRange
		&& FVector2f::DistSquared(Units.Pos2D[Agent.Target], Agent.Slot)
			> FMath::Square(Rules.Limit + Agent.AttackRange + Units.Radius[Index] + Units.Radius[Agent.Target]);
	// 敌人已离开个人追击圈，成员可能恰停在自由圈与归队释放圈之间。
	// 连续半秒无法推进后消化这段偏移，沿既有归队路径收拢。目标仍可观察，
	// 不增加全队追击距离。贴身交战、无法跟随或退路不安全仍由下方的保护条件裁决。
	const bool bStranded = bBeyond && Agent.StalledFrames >= 15 && Distance > Rules.ReleaseRadius;
	const bool bRecover = bStranded || (Distance >= Rules.Limit && !bPursue) || (Distance > Rules.FreeRadius
		&& (bBeyond || (Agent.bFallingBack && !Agent.bAvoiding) || !bThreat));
	const bool bInMelee = bThreat && bPursue && Agent.Intent.Attack == EWSFBehaviorAttack::Melee
		&& ToEnemy.SizeSquared() <= FMath::Square(Units.Radius[Index] + Units.Radius[Agent.Target] + Agent.AttackRange)
		&& ObstacleField.CanInteractLocally(BattleField, Position, Units.Pos2D[Agent.Target]);
	Agent.bRegrouping = bFollow && !bUnsafe && !bInMelee && (Agent.bRegrouping
		? Distance > Rules.ReleaseRadius && (!bThreat || !bPursue || bBeyond) : bRecover);
	if (Agent.bRegrouping)
	{
		Direction = FollowWaypoint(Index, Agent.Slot, FVector2f::ZeroVector).GetSafeNormal();
		Speed = FMath::Clamp(Distance / 100.0f, 0.25f, 1.0f);
		return;
	}

	if (bBeyond)
	{
		Agent.bLimited = true;
		Direction = FVector2f::ZeroVector;
		Speed = 0.0f;
		return;
	}
	if (Distance <= Rules.FreeRadius)
	{
		return;
	}
	const auto Normal = Offset / Distance;
	const float Outward = FVector2f::DotProduct(Direction, Normal);
	if (Outward > 0)
	{
		Agent.bLimited = true;
		const float Fade = FMath::Clamp((Distance - Rules.FreeRadius) / (Rules.Limit - Rules.FreeRadius), 0.0f, 1.0f);
		Direction -= Normal * (Outward * Fade);
		Speed *= Direction.Size();
		Direction = Direction.GetSafeNormal();
	}
}

void FWSFBattleSimulation::ApplyTacticalMovement(int32 Index, FVector2f& Direction, float& Speed, bool& bBrace)
{
	const auto& Squad = Squads[Units.SquadIndex[Index]];
	const auto& Agent = TacticalUnits[Index];
	const auto& Intent = Agent.Intent;
	const auto Command = GetFactionMacroCommand(Squad.FactionId);
	// 鸣金、溃逃只决定期望方向，不能解除禁行。被动冲量和推挤由运动学另行处理。
	if (!UnitCapabilities(Index).CanUseAll(EWSFCapability::Move))
	{
		Direction = FVector2f::ZeroVector;
		Speed = 0.0f;
		bBrace = IsUnitBracing(Index) || IsUnitShielding(Index);
		return;
	}
	if (Squad.bIsRouting || Command == EWSFMacroCommandType::SoundRetreat)
	{
		return;
	}
	bBrace = IsUnitBracing(Index) || IsUnitShielding(Index);
	if (Command == EWSFMacroCommandType::HoldAndBrace
		|| Intent.Move == EWSFBehaviorMove::Hold || bBrace)
	{
		Direction = FVector2f::ZeroVector;
		Speed = 0.0f;
		return;
	}
	if (Intent.Move == EWSFBehaviorMove::Default)
	{
		return;
	}

	// 归队不能沿冲向敌方的流场前进。直达或共享寻路的下一路点仍要经最终圆盘扫掠。
	const FVector2f Position = Units.Pos2D[Index];
	Speed = 1.0f;
	if (Intent.Move == EWSFBehaviorMove::Slot)
	{
		const FVector2f Delta = FollowWaypoint(Index, Agent.Slot, FVector2f::ZeroVector);
		Direction = Delta.SizeSquared() > 144.0f ? Delta.GetSafeNormal() : FVector2f::ZeroVector;
		Speed = FMath::Clamp(Delta.Size() / 90.0f, 0.3f, 1.0f);
		return;
	}
	if (!Agent.LineDirection.IsNearlyZero() && Intent.Move == EWSFBehaviorMove::Approach)
	{
		Direction = Agent.LineDirection;
		if (Agent.StalledFrames >= 6 && Agent.Target != INDEX_NONE && Units.bAlive[Agent.Target])
		{
			Direction = FollowWaypoint(Index, Units.Pos2D[Agent.Target], Direction).GetSafeNormal();
		}
		return;
	}
	if (Agent.Target == INDEX_NONE || !Units.bAlive[Agent.Target])
	{
		Direction = FVector2f::ZeroVector;
		return;
	}

	const FVector2f Target = Units.Pos2D[Agent.Target];
	const FVector2f Delta = Target - Position;
	const float Distance = Delta.Size();
	const bool bRanged = UnitTrajectory(Index) != EWSFProjectileTrajectory::None;
	const auto Phase = ChargeRuns[Index].Phase;
	const bool bCharge = Intent.Move == EWSFBehaviorMove::Charge && Phase != FChargeRun::EPhase::Melee;
	const float Contact = bRanged ? 0.0f : Units.Radius[Index] + Units.Radius[Agent.Target];
	const auto* Weapon = ActiveWeapon(Index);
	const float Minimum = Weapon ? Weapon->MinimumRange : 0.0f;
	const float Range = GetAttackRangeAgainst(Index, Agent.Target);
	const bool bUseBand = !Squad.BehaviorProfile->Tactics.IsEmpty() && Intent.Distance <= 0.0f;
	const float Desired = Contact + (Intent.Distance > 0.0f ? Intent.Distance
		: bUseBand ? FMath::Lerp(Minimum, Range, Squad.BehaviorProfile->FarRatio)
		: FMath::Max(Range * 0.85f, (Minimum + Range) * 0.5f));
	const float NearEdge = bUseBand ? Contact + FMath::Lerp(Minimum, Range, Squad.BehaviorProfile->NearRatio) : Desired * 0.85f;

	// 冲击只认朝向目标的闭合速度，口径与碰撞结算一致。贴身后被挤开数厘米时，
	// 已失去冲势的单位按普通近战距离驻留，避免在推挤的每一步重新起冲。
	const bool bClosing = bCharge && Phase == FChargeRun::EPhase::Charging
		&& FVector2f::DotProduct(Units.Vel2D[Index], Delta) > WSFBattleSimInternal::MinImpactSpeed * Distance;
	if (Intent.Move == EWSFBehaviorMove::Withdraw
		|| (!bCharge && Minimum > 0 && Distance < Contact + Minimum)
		|| (Intent.Move == EWSFBehaviorMove::KeepDistance && Distance < NearEdge))
	{
		Direction = -Delta.GetSafeNormal();
	}
	else if (Distance > (bClosing ? Contact : Desired)
		|| (!bRanged && !ObstacleField.CanInteractLocally(BattleField, Position, Target)))
	{
		// 冲锋要带速撞上接触面，不能按普通近战射程提前刹车。相碰后交给推挤和冲击结算。
		Direction = FollowWaypoint(Index, Target, Direction, Contact).GetSafeNormal();
		Speed = bCharge ? 1.2f : 1.0f;
	}
	else
	{
		Direction = FVector2f::ZeroVector;
	}
}

bool FWSFBattleSimulation::IsUnitBracing(int32 Index) const
{
	const int32 Squad = Units.SquadIndex[Index];
	if (!Squads.IsValidIndex(Squad) || Squads[Squad].bIsRouting || IsCombatMarching(Index))
	{
		return false;
	}
	if (!IsTacticalUnit(Index))
	{
		return Squads[Squad].bIsBracing && (!Squads[Squad].bExplicitCapabilities
			|| Squads[Squad].BaseCapabilities.CanUseAll(EWSFCapability::Brace));
	}
	const auto Attack = TacticalUnits[Index].Intent.Attack;
	return (Attack == EWSFBehaviorAttack::Brace
		|| (Squads[Squad].bIsBracing && UnitCapabilities(Index).CanUseAll(EWSFCapability::Brace)))
		&& Units.StaggerTimer[Index] <= 0.0f;
}

bool FWSFBattleSimulation::IsUnitShielding(int32 Index) const
{
	return IsTacticalUnit(Index) && !IsCombatMarching(Index) && !Squads[Units.SquadIndex[Index]].bIsRouting && Units.StaggerTimer[Index] <= 0.0f
		&& TacticalUnits[Index].Intent.Attack == EWSFBehaviorAttack::Shield;
}

bool FWSFBattleSimulation::CanCharge(int32 Index) const
{
	if (IsCombatMarching(Index))
	{
		return false;
	}
	const int32 Squad = Units.SquadIndex[Index];
	if (!IsTacticalUnit(Index))
	{
		return !Squads.IsValidIndex(Squad) || !Squads[Squad].bExplicitCapabilities
			|| Squads[Squad].BaseCapabilities.CanUseAll(EWSFCapability::Charge);
	}
	return !TacticalUnits[Index].bRegrouping && !Squads[Squad].bIsRouting && UnitCapabilities(Index).CanUseAll(EWSFCapability::Charge)
		&& (TacticalUnits[Index].Intent.Move == EWSFBehaviorMove::Charge
			|| GetFactionMacroCommand(Units.FactionId[Index]) == EWSFMacroCommandType::AllOutCharge);
}

bool FWSFBattleSimulation::CanUnitAttack(int32 Index, FWSFCombatTrace::ECheck* Reason) const
{
	using ECheck = FWSFCombatTrace::ECheck;
	const auto Reject = [Reason](ECheck Cause)
	{
		if (Reason)
		{
			*Reason = Cause;
		}
		return false;
	};
	const int32 Squad = Units.SquadIndex[Index];
	const bool bTactical = IsTacticalUnit(Index);
	if (!bTactical && (!Squads.IsValidIndex(Squad) || !Squads[Squad].bExplicitCapabilities))
	{
		return true;
	}
	const auto Attack = bTactical ? TacticalUnits[Index].Intent.Attack : EWSFBehaviorAttack::Auto;
	const auto* Mode = ActiveWeapon(Index);
	if (Squads[Squad].bUnarmed)
	{
		return Reject(ECheck::Unarmed);
	}
	if (Mode && (!WeaponClocks.IsValidIndex(Index) || WeaponClocks[Index].ReadyAt > WeaponFrame))
	{
		return Reject(ECheck::Switching);
	}
	if (Mode && Mode->bStationary && Units.Vel2D[Index].SizeSquared() > 400.0f)
	{
		return Reject(ECheck::Stationary);
	}
	const bool bRanged = UnitTrajectory(Index) != EWSFProjectileTrajectory::None;
	if (Attack != EWSFBehaviorAttack::Auto && Attack != (bRanged ? EWSFBehaviorAttack::Ranged : EWSFBehaviorAttack::Melee))
	{
		return Reject(ECheck::Orders);
	}
	// 行军、退避和推挤均可能留下速度。只有获得移动射击授权的单位才可在移动中发射。
	EWSFCapability Required = EWSFCapability::Target | (bRanged ? EWSFCapability::Ranged : EWSFCapability::Melee);
	if (bRanged && Units.Vel2D[Index].SizeSquared() > 400.0f)
	{
		Required |= EWSFCapability::MovingFire;
	}
	if (!UnitCapabilities(Index).CanUseAll(Required))
	{
		return Reject(bRanged && UnitCapabilities(Index).CanUseAll(EWSFCapability::Target | EWSFCapability::Ranged)
			? ECheck::Stationary : ECheck::WithoutGrant);
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

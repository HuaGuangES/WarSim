// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

const FWSFAttackMode* FWSFBattleSimulation::ActiveWeapon(int32 Unit) const
{
	const int32 Owner = Units.SquadIndex[Unit];
	if (!Squads.IsValidIndex(Owner) || Squads[Owner].AttackModes.IsEmpty())
	{
		return nullptr;
	}
	const int32 Mode = WeaponClocks.IsValidIndex(Unit) ? WeaponClocks[Unit].Mode : 0;
	return &Squads[Owner].AttackModes[Mode];
}

EWSFProjectileTrajectory FWSFBattleSimulation::UnitTrajectory(int32 Unit) const
{
	const int32 Owner = Units.SquadIndex[Unit];
	if (const auto* Mode = ActiveWeapon(Unit))
	{
		return Mode->Trajectory;
	}
	return Squads.IsValidIndex(Owner) ? Squads[Owner].TrajectoryType : EWSFProjectileTrajectory::None;
}

// 使用上一步已知目标。切换只改动本人的武器参数，军团在本轮战术采样重新计算主要接战方式。
// 武器就绪与否不改变个人能力来源，禁用期间也不能通过换装刷新普通攻击间隔。
void FWSFBattleSimulation::UpdateWeapons()
{
	++WeaponFrame;
	PendingSwitches.Reset();
	float MaxReach = -1.0f;
	for (const auto& Squad : Squads)
	{
		if (Squad.AttackModes.IsEmpty())
		{
			continue;
		}
		if (WeaponClocks.Num() < Units.NumUnits)
		{
			WeaponClocks.SetNum(Units.NumUnits);
		}
		if (Squad.AttackModes.Num() == 1)
		{
			continue;
		}
		const bool bHasRanged = Squad.AttackModes.ContainsByPredicate([](const FWSFAttackMode& Mode)
			{ return Mode.Trajectory != EWSFProjectileTrajectory::None; });
		for (const int32 Unit : Squad.MemberUnitIndices)
		{
			auto& Clock = WeaponClocks[Unit];
			if (!Units.bAlive[Unit] || Clock.ReadyAt > WeaponFrame || Units.StaggerTimer[Unit] > 0)
			{
				continue;
			}
			const bool bTactical = IsTacticalUnit(Unit);
			int32 Target = bTactical ? TacticalUnits[Unit].Target : Units.LastTargetUnitIndex[Unit];
			// 未编组者没有共享目标。主武器打不到时错峰查询，避免副武器再也无法参与选择。
			if (!bTactical && Squad.AttackModes.Num() > 1 && Target == INDEX_NONE && (WeaponFrame + Unit) % 3 == 0
				&& UnitCapabilities(Unit).CanUseAll(EWSFCapability::Target))
			{
				Target = FindTacticalTarget(Unit, Units.Pos2D[Unit], FMath::Max(1250.0f, Squad.MaxWeaponRange * 1.25f), INDEX_NONE, false);
			}
			if (!Units.bAlive.IsValidIndex(Target) || !Units.bAlive[Target])
			{
				continue;
			}
			const int32 Enemy = Units.SquadIndex[Target];
			if (Squads.IsValidIndex(Enemy) ? !Squads[Enemy].bVisibleToEnemy : !Heroes[Units.HeroRuntimeIndex[Target]].bVisibleToEnemy)
			{
				continue;
			}
			const auto& Grants = UnitCapabilities(Unit);
			const float Distance = (Units.Pos2D[Unit] - Units.Pos2D[Target]).Size();
			int32 Selected = INDEX_NONE;
			float BestGap = MAX_flt;
			float CurrentGap = MAX_flt;
			bool bBestWait = false;
			const bool bMoving = Units.Vel2D[Unit].SizeSquared() > 400.0f;
			bool bCheckedSpace = false;
			bool bSpace = true;
			// 所有远射方式共用观察者和目标。失去视线时，仍可切入具有近身接触条件的方式。
			const bool bSight = !bHasRanged || HasUnitSight(Unit, Target);
			for (int32 I = 0; I < Squad.AttackModes.Num(); ++I)
			{
				const auto& Mode = Squad.AttackModes[I];
				const bool bMelee = Mode.Trajectory == EWSFProjectileTrajectory::None;
				if ((!bMelee && !bSight)
					|| !Grants.CanUseAll(EWSFCapability::Target | (bMelee ? EWSFCapability::Melee : EWSFCapability::Ranged)))
				{
					continue;
				}
				const float Gap = bMelee ? FMath::Max(0.0f, Distance - Units.Radius[Unit] - Units.Radius[Target]) : Distance;
				const float Range = EffectiveWeaponRange(Unit, Target, Mode.Range, Mode.Trajectory);
				const float Cost = FMath::Max(0.0f, FMath::Max(Mode.MinimumRange - Gap, Gap - Range));
				if (!bSight && (Cost > 0 || !ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[Unit], Units.Pos2D[Target])))
				{
					continue;
				}
				if (!bMelee && Mode.bNeedsFiringSpace)
				{
					if (!bCheckedSpace)
					{
						MaxReach = MaxReach < 0 ? MaxMeleeReach() : MaxReach;
						bSpace = MaxReach <= 0 || HasFiringSpace(Unit, MaxReach, &Mode);
						bCheckedSpace = true;
					}
					if (!bSpace)
					{
						continue;
					}
				}
				// 行进中只在另有当下即可用的手段时替换驻定武器，避免远处尚未接敌就切成短兵器。
				const bool bWait = bMoving && (Mode.bStationary || (!bMelee && !Grants.CanUseAll(EWSFCapability::MovingFire)));
				if (I == Clock.Mode)
				{
					CurrentGap = Cost;
				}
				// 两种方式同时够得到时，优先可立即出手者，同等可用则保持当前方式。
				// 仅在原方式失效时用配置次序打破平局，避免目标反复跨过射程交叠区就换装。
				const bool bPreferNow = bBestWait != bWait ? !bWait : I == Clock.Mode;
				if (Cost < BestGap || (Cost == 0 && BestGap == 0 && bPreferNow))
				{
					BestGap = Cost;
					bBestWait = bWait;
					Selected = I;
				}
			}
			if (Selected == INDEX_NONE || Selected == Clock.Mode)
			{
				continue;
			}
			// 目标在两种射程边缘抖动时，换装必须有足够收益。
			if (BestGap > 0 && BestGap + Units.Radius[Unit] >= CurrentGap)
			{
				continue;
			}
			PendingSwitches.Emplace(Unit, Selected);
		}
	}
	int32 Refreshed = INDEX_NONE;
	for (const auto& Switch : PendingSwitches)
	{
		const int32 Unit = Switch.Key;
		const auto& Next = Squads[Units.SquadIndex[Unit]].AttackModes[Switch.Value];
		auto& Clock = WeaponClocks[Unit];
		Clock = {};
		Clock.Mode = Switch.Value;
		Clock.ReadyAt = WeaponFrame + Next.SwitchFrames;
		Units.AttackRange[Unit] = Next.Range;
		Units.AttackDamage[Unit] = Next.Damage;
		Units.AttackInterval[Unit] = Next.Interval;
		Units.AttackArcCos[Unit] = WSFFloatMath::CosRad(FMath::DegreesToRadians(Next.ArcDegrees * 0.5f));
		if (IsTacticalUnit(Unit))
		{
			TacticalUnits[Unit].bDirty = true;
			TacticalUnits[Unit].Memory = {};
			// 切换请求按军团连续写入。整批换装只让对应军团提前采样一次，保留阶段、追击与退避进度。
			const int32 Owner = Units.SquadIndex[Unit];
			if (Refreshed != Owner)
			{
				Refreshed = Owner;
				auto& Group = TacticalGroups[Squads[Owner].TacticalGroup];
				for (auto& Member : Group.Members)
				{
					if (Member.Index == Owner)
					{
						Member.LastDecisionFrame = TacticalFrame - 3;
						break;
					}
				}
			}
		}
	}
}

// 在射程、通道与朝向通过后才开始准备。连续帧断开即重新起算，不允许暂停推进。
bool FWSFBattleSimulation::FinishPreparation(int32 Unit, int32 Target, const FWSFAttackMode* Mode)
{
	if (!Mode || Mode->PrepareFrames == 0)
	{
		return true;
	}
	auto& Clock = WeaponClocks[Unit];
	if (Clock.LastAttempt + 1 != WeaponFrame || Clock.PreparingFor != Target)
	{
		Clock.Prepared = 0;
	}
	Clock.LastAttempt = WeaponFrame;
	Clock.PreparingFor = Target;
	if (Clock.Prepared < Mode->PrepareFrames)
	{
		++Clock.Prepared;
		return false;
	}
	Clock.Prepared = 0;
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

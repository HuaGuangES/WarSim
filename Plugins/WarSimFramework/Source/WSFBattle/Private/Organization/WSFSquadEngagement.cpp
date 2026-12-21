// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

/**
 * 阵营情报只提供行军线索。每名成员用本轮已确认的近敌或接触对象提交一票，
 * 先汇总全队，再写入主敌。既不按邻居数量重复投票，也不把局部掩护目标当成主攻方向。
 */
void FWSFBattleSimulation::ResolveSquadSight(FTacticalSquad& Member, FVector2f Forward,
	const FWSFSquadSituation& Previous)
{
	const auto& Squad = Squads[Member.Index];
	auto& Sight = Member.Tactic.Facts.Situation;
	const int32 Count = Squads.Num() + Heroes.Num();
	if (ObservationScratch.Num() < Count)
	{
		ObservationScratch.SetNum(Count);
		ObservedEnemies.Reserve(Count);
	}
	ObservedEnemies.Reset();
	const auto KeyOf = [&](int32 Unit)
	{
		return Units.SquadIndex[Unit] != INDEX_NONE ? Units.SquadIndex[Unit] : Squads.Num() + Units.HeroRuntimeIndex[Unit];
	};
	const int32 Last = Previous.ObservedUnit == INDEX_NONE ? INDEX_NONE : KeyOf(Previous.ObservedUnit);
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		const auto& Agent = TacticalUnits[Unit];
		const int32 Target = Agent.LocalTarget;
		if (!Units.bAlive[Unit] || Target == INDEX_NONE || !Units.bAlive[Target])
		{
			continue;
		}
		const float DistSq = FVector2f::DistSquared(Units.Pos2D[Target], Units.Pos2D[Unit]);
		// 接触能揭示身边敌人，但不能让远程出手越过视野检查。
		if (DistSq > FMath::Square(Sight.DetectionDistance) || (!Agent.bContact && !HasUnitSight(Unit, Target)))
		{
			continue;
		}
		const int32 Key = KeyOf(Target);
		auto& Row = ObservationScratch[Key];
		if (Row.Witnesses++ == 0)
		{
			ObservedEnemies.Add(Key);
		}
		Row.Contacts += Agent.bContact || Agent.bIncoming;
		const auto Delta = Units.Pos2D[Target] - Squad.AnchorPos2D;
		const float Along = FVector2f::DotProduct(Forward, Delta);
		const float Across = FVector2f::CrossProduct(Forward, Delta);
		if (FMath::Abs(Along) >= FMath::Abs(Across))
		{
			Row.Front += Along >= 0;
			Sight.Front += Along >= 0;
			Sight.Rear += Along < 0;
		}
		else
		{
			Sight.Left += Across < 0;
			Sight.Right += Across > 0;
		}
		if (DistSq < Row.DistanceSq || (DistSq == Row.DistanceSq && Target < Row.Unit))
		{
			Row.DistanceSq = DistSq;
			Row.Unit = Target;
		}
	}

	// 比较观测广度、直接威胁和正面投入。相近时保持原敌，至少维持两个采样周期。
	// 新出现的大范围直接接触可以打断。原目标丢失或阵亡立即重新裁决。
	int32 Best = INDEX_NONE;
	int32 BestScore = -1;
	for (const int32 Key : ObservedEnemies)
	{
		const auto& Row = ObservationScratch[Key];
		const int32 Score = 3 * Row.Witnesses + Row.Front + 2 * Row.Contacts;
		if (Score > BestScore || (Score == BestScore && (Row.DistanceSq < ObservationScratch[Best].DistanceSq
			|| (Row.DistanceSq == ObservationScratch[Best].DistanceSq && Key < Best))))
		{
			Best = Key;
			BestScore = Score;
		}
	}
	if (Best != INDEX_NONE && Last != INDEX_NONE && Best != Last)
	{
		const auto& Old = ObservationScratch[Last];
		if (Old.Witnesses > 0 && ObservationScratch[Best].Contacts * 2 <= Squad.AliveCount
			&& (TacticalFrame - Member.PrimarySince < 6
				|| BestScore <= 3 * Old.Witnesses + Old.Front + 2 * Old.Contacts + FMath::Max(1, Squad.AliveCount / 4)))
		{
			Best = Last;
		}
	}
	if (Best != Last)
	{
		Member.PrimarySince = TacticalFrame;
	}
	if (Best != INDEX_NONE)
	{
		const auto& Row = ObservationScratch[Best];
		Sight.ObservedUnit = Row.Unit;
		Sight.EnemySquad = Units.SquadIndex[Row.Unit];
		Sight.Observers = Row.Witnesses;
		Sight.Distance = FMath::Sqrt(Row.DistanceSq);
		Sight.Position = Units.Pos2D[Row.Unit];
	}
	for (const int32 Key : ObservedEnemies)
	{
		ObservationScratch[Key] = {};
	}
}

/** 站位只取决于可持续攻击的空间条件。朝向、硬直、准备与冷却仍由即时可射统计和出手层复核。
 *  混合武器只用当前占多数的手段确定理想距离，避免把近战净距和远程中心距相加。
 */
void FWSFBattleSimulation::ResolveEngagement(FTacticalSquad& Member, const FWSFSquadSituation& Previous)
{
	const auto& Squad = Squads[Member.Index];
	const auto& Profile = *Squad.BehaviorProfile;
	auto& Facts = Member.Tactic.Facts;
	auto& Sight = Facts.Situation;
	const bool bKnown = Sight.ObservedUnit != INDEX_NONE;
	const bool bSame = bKnown && (Sight.EnemySquad != INDEX_NONE
		? Sight.EnemySquad == Previous.EnemySquad : Sight.ObservedUnit == Previous.ObservedUnit);
	struct FBand
	{
		int32 Available = 0, Samples = 0, Covered = 0, Formed = 0, Inside = 0;
		float Near = 0, Far = 0;
	};
	FBand Melee, Fire;
	for (const int32 Unit : Squad.MemberUnitIndices)
	{
		if (!Units.bAlive[Unit])
		{
			continue;
		}
		const bool bRanged = UnitTrajectory(Unit) != EWSFProjectileTrajectory::None;
		const auto& Grants = UnitCapabilities(Unit);
		auto& Agent = TacticalUnits[Unit];
		const bool bLocal = Agent.bContact || Agent.bIncoming || Agent.bAvoiding || Agent.CoverTarget != INDEX_NONE;
		const bool bLimited = Profile.DetectionDistance > 0 || Profile.EngagementDistance > 0;
		const bool bTeam = !bLocal && (Profile.Discipline.Limit > 0 || bLimited)
			&& CurrentPhase == EWSFBattlePhase::CombatActive;
		const auto Origin = Units.Pos2D[Unit];
		// 观察票不能被派靶反向污染。只有个人看得见且在本队感知圈内，才采用同伴报告的具体对象。
		int32 Target = Agent.CoverTarget == INDEX_NONE ? Agent.LocalTarget : Agent.CoverTarget;
		if (bTeam && bKnown && Grants.CanUseAll(EWSFCapability::Target)
			&& (Target == INDEX_NONE || TacticalEnemyKey(Target) != TacticalEnemyKey(Sight.ObservedUnit)))
		{
			Target = FVector2f::DistSquared(Origin, Sight.Position) <= FMath::Square(Sight.DetectionDistance)
				&& HasUnitSight(Unit, Sight.ObservedUnit) ? Sight.ObservedUnit : INDEX_NONE;
		}
		if (bTeam && bLimited && (!bKnown || Sight.Distance > Sight.EngagementDistance))
		{
			Target = INDEX_NONE;
		}
		Agent.LineTarget = Target;
		Facts.Targets += Target != INDEX_NONE;
		if (Squad.bUnarmed || !Grants.CanUseAll(EWSFCapability::Target | (bRanged
			? EWSFCapability::Ranged : EWSFCapability::Melee)))
		{
			continue;
		}
		auto& Band = bRanged ? Fire : Melee;
		++Band.Available;
		const auto* Mode = ActiveWeapon(Unit);
		const bool bNeedsSpace = Mode ? Mode->bNeedsFiringSpace : Profile.bNeedsFiringSpace && Profile.AvoidDistance > 0;
		// 同一次静态采样中，射击窗口和阵位覆盖可以复用同一条射线。掩护换靶与移动后的实际出手仍分别复核。
		int32 Checked = INDEX_NONE;
		bool bVisible = false;
		const auto ConfirmSight = [&]()
		{
			if (Checked != Target)
			{
				Checked = Target;
				bVisible = HasUnitSight(Unit, Target);
			}
			return bVisible;
		};
		if (Target != INDEX_NONE && bRanged && Units.StaggerTimer[Unit] <= 0.0f
			&& !(bNeedsSpace && Agent.PressingEnemy != INDEX_NONE)
			&& (!Mode || ((!WeaponClocks.IsValidIndex(Unit) || WeaponClocks[Unit].ReadyAt <= WeaponFrame)
				&& (!Mode->bStationary || Units.Vel2D[Unit].SizeSquared() <= 400.0f)))
			&& Units.AttackCooldown[Unit] <= 0.0f && Grants.CanUseAll(EWSFCapability::Ranged | EWSFCapability::Turn)
			&& (Units.Vel2D[Unit].SizeSquared() <= 400.0f || Grants.CanUseAll(EWSFCapability::MovingFire)))
		{
			const auto Aim = Units.Pos2D[Target] - Origin;
			if (Aim.SizeSquared() <= FMath::Square(GetAttackRangeAgainst(Unit, Target))
				&& (!Mode || Aim.SizeSquared() >= FMath::Square(Mode->MinimumRange)) && ConfirmSight())
			{
				FVector2f Facing;
				WSFFloatMath::SinCosRad(Units.FacingRad[Unit], Facing.Y, Facing.X);
				Facts.Shooters += FVector2f::DotProduct(Facing, Aim.GetSafeNormal()) + 0.000001f >= Units.AttackArcCos[Unit];
			}
		}
		// 掩护占用本人的实射机会，但不改变当前位置对正面主敌的几何覆盖。
		if (Agent.CoverTarget != INDEX_NONE)
		{
			Target = Agent.LocalTarget;
		}
		if (!bKnown || Target == INDEX_NONE || (Target != Sight.ObservedUnit
			&& (Sight.EnemySquad == INDEX_NONE || Units.SquadIndex[Target] != Sight.EnemySquad)))
		{
			continue;
		}
		const float Min = Mode ? Mode->MinimumRange : 0.0f;
		const float Max = GetAttackRangeAgainst(Unit, Target);
		const float Center = FVector2f::Distance(Units.Pos2D[Unit], Units.Pos2D[Target]);
		if (Max <= 0 || Max < Min || Center > Sight.DetectionDistance)
		{
			continue;
		}
		const float Range = bRanged ? Center : FMath::Max(0.0f, Center - Units.Radius[Unit] - Units.Radius[Target]);
		const float Far = FMath::Lerp(Min, Max, Profile.FarRatio);
		++Band.Samples;
		Band.Near += FMath::Lerp(Min, Max, Profile.NearRatio);
		Band.Far += Far;
		Band.Inside += Range < Min;
		if (Range < Min || Range > Max)
		{
			continue;
		}
		// 远射允许隔拒马。可见、能架设武器不保证命中，最终轨迹仍可能被挡。
		if (bRanged)
		{
			if ((bNeedsSpace && Agent.PressingEnemy != INDEX_NONE) || !Grants.CanUseAll(EWSFCapability::Turn)
				|| !ConfirmSight())
			{
				continue;
			}
		}
		else if (!ObstacleField.CanInteractLocally(BattleField, Units.Pos2D[Unit], Units.Pos2D[Target]))
		{
			continue;
		}
		++Band.Covered;
		Band.Formed += Range <= Far;
	}
	Sight.Ranged = Fire.Covered;
	Sight.Melee = Melee.Covered;
	const bool bFire = Fire.Available > Melee.Available
		|| (Fire.Available == Melee.Available && Squad.TrajectoryType != EWSFProjectileTrajectory::None);
	Sight.bFireLine = bFire;
	const auto& Band = bFire ? Fire : Melee;
	Sight.Available = Band.Available;
	Sight.Coverage = Band.Covered;
	Sight.InBand = Band.Formed;
	Sight.InsideMinimum = Band.Inside;
	if (Band.Samples)
	{
		Sight.NearDistance = Band.Near / Band.Samples;
		Sight.FarDistance = Band.Far / Band.Samples;
	}
	// 进入射击阵位看理想远端，站住后只看有效射程并降低退出门槛。齐射冷却不会把全队重新推向敌人。
	const bool bSustain = bSame && Previous.bFireLine == bFire && Previous.Action == EWSFSquadAction::Engage;
	// 局部自卫不构成对远处主敌提前开战的授权。
	const bool bDefend = Sight.Melee > 0;
	const auto* Strategy = Profile.Tactics.IsValidIndex(Member.Tactic.StrategyIndex)
		? Profile.Tactics[Member.Tactic.StrategyIndex].Get() : nullptr;
	const float Limit = Strategy && Strategy->Discipline.Limit > 0 ? Strategy->Discipline.Limit : Profile.Discipline.Limit;
	Sight.Advanced = Member.Advanced;
	Sight.PursuitLimit = Profile.PursuitDistance > 0 ? Profile.PursuitDistance : Limit;
	const bool bSpent = Sight.PursuitLimit > 0 && Member.Advanced >= Sight.PursuitLimit;
	const bool bCanEngage = bKnown && Sight.Distance <= Sight.EngagementDistance;
	const int32 Ready = bSustain ? Band.Covered : Band.Formed;
	const float Required = Band.Available * Profile.FormedFireRatio * (bSustain ? 0.65f : 1.0f);
	const bool bLine = bFire ? Ready > 0 && Ready >= Required
		: Band.Covered > 0 && (Band.Covered * 3 >= Band.Available || Band.Covered >= 2);
	if (Member.bFallingBack || (bCanEngage && Band.Available && Band.Inside * 2 > Band.Available && !Member.Tactic.bStationary))
	{
		Sight.Action = EWSFSquadAction::Withdraw;
	}
	else if (!bKnown)
	{
		Sight.Action = Member.bEngaged ? EWSFSquadAction::Regroup : EWSFSquadAction::March;
	}
	else if (Member.bEngaged && !Member.Tactic.bStationary && (!bCanEngage || (bSpent && !Band.Covered)))
	{
		// 追击仅限可投入作战的距离。仍能目视也不代表可把已经脱离的敌人当作新的追击起点。
		Sight.Action = EWSFSquadAction::Regroup;
	}
	else if (!bCanEngage || Band.Available == 0)
	{
		Sight.Action = EWSFSquadAction::Watch;
	}
	else if (bLine || (Member.Tactic.bStationary && Band.Covered > 0))
	{
		Sight.Action = EWSFSquadAction::Engage;
	}
	else if (Member.Tactic.bStationary)
	{
		Sight.Action = EWSFSquadAction::Watch;
	}
	else if (Band.Covered || bDefend)
	{
		Sight.Action = EWSFSquadAction::Deploy;
	}
	else
	{
		Sight.Action = !Member.bEngaged ? EWSFSquadAction::Close
			: Member.EngagedSquad == TacticalEnemyKey(Sight.ObservedUnit)
				? EWSFSquadAction::Pursue : EWSFSquadAction::Regroup;
	}
	if (Profile.Discipline.Limit > 0 && CurrentPhase != EWSFBattlePhase::Pursuit
		&& (Sight.Action == EWSFSquadAction::Engage || (bCanEngage && bDefend && Sight.Melee * 2 >= Facts.Alive)))
	{
		Member.bEngaged = true;
		Member.EngagedSquad = TacticalEnemyKey(Sight.ObservedUnit);
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

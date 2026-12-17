// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

/**
 * @file WSFTacticalGroup.cpp
 * @brief 战术编组的装配、交接与能力来源管理。修改只发生在两个固定步之间。
 *        原始编制下标、存活者槽号和战局单位索引各自独立，任何公开命令都先核对完整军团句柄。
 */

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::ResetTactics()
{
	TacticalGroups.Reset();
	TacticalUnits.Reset();
	ChargeRuns.Reset();
	MeleeContacts.Reset();
	CapabilityOverrides.Reset();
	TacticalFrame = 0;
}

bool FWSFBattleSimulation::CanChangeTactics() const
{
	return !bInFixedTick && !bDispatchingSkill && (CurrentPhase == EWSFBattlePhase::PreBattleDeployment
		|| CurrentPhase == EWSFBattlePhase::CombatActive);
}

int32 FWSFBattleSimulation::FindTacticalSquad(FWSFSquadId Id) const
{
	return Squads.IndexOfByPredicate([Id](const auto& Squad)
	{
		return Squad.SquadId == Id && Squad.TacticalGroup != INDEX_NONE;
	});
}

const FWSFBattleSimulation::FTacticalSquad* FWSFBattleSimulation::FindGroupMember(FWSFSquadId Id) const
{
	const int32 Index = FindTacticalSquad(Id);
	return Index == INDEX_NONE ? nullptr : TacticalGroups[Squads[Index].TacticalGroup].Members.FindByPredicate(
		[Index](const FTacticalSquad& Item) { return Item.Index == Index; });
}

bool FWSFBattleSimulation::IsTacticalUnit(int32 Index) const
{
	return TacticalUnits.IsValidIndex(Index) && Squads.IsValidIndex(Units.SquadIndex[Index])
		&& Squads[Units.SquadIndex[Index]].TacticalGroup != INDEX_NONE;
}

bool FWSFBattleSimulation::ConfigureGroup(const UWSFGroupDefinition& Definition, FString& OutError)
{
	if (!CanChangeTactics() || CurrentPhase != EWSFBattlePhase::PreBattleDeployment)
	{
		OutError = TEXT("编组只能在布阵阶段的逻辑步之间装配");
		return false;
	}
	if (!Definition.Validate(OutError))
	{
		return false;
	}

	FTacticalGroup Candidate;
	Candidate.SeparationDistance = Definition.SeparationDistance;
	Candidate.RegroupDistance = Definition.RegroupDistance;
	Candidate.GuardRadius = Definition.GuardRadius;
	Candidate.bWait = Definition.bWaitForFollowers;
	FWSFFactionId Faction;
	for (const auto& Binding : Definition.Squads)
	{
		int32 Index = INDEX_NONE;
		for (int32 I = 0; I < Squads.Num(); ++I)
		{
			if (Squads[I].SquadId.Value == Binding.SquadNumber)
			{
				if (Index != INDEX_NONE)
				{
					OutError = TEXT("军团编号对应多个世代，无法仅按摆放编号确定编组");
					return false;
				}
				Index = I;
			}
		}
		if (Index == INDEX_NONE || Squads[Index].TacticalGroup != INDEX_NONE || !Squads[Index].AliveCount
			|| (Faction.IsValid() && Faction != Squads[Index].FactionId))
		{
			OutError = FString::Printf(TEXT("军团 %d 不存在、已入组、无存活成员或阵营不同"), Binding.SquadNumber);
			return false;
		}

		const auto& Squad = Squads[Index];
		if (!IsValid(Squad.BehaviorProfile))
		{
			OutError = FString::Printf(TEXT("军团 %d 的兵种 %s 未配置战术行为"), Binding.SquadNumber, *Squad.TroopRowName.ToString());
			return false;
		}
		Faction = Squad.FactionId;
		if (Binding.SquadNumber == Definition.LeaderSquadNumber)
		{
			if (!Squad.MemberUnitIndices.IsValidIndex(Definition.LeaderMember))
			{
				OutError = TEXT("领袖成员编号超出原编制");
				return false;
			}
			Candidate.Leader = Squad.MemberUnitIndices[Definition.LeaderMember];
		}
		Candidate.Members.Add({ Index, FVector2f(Binding.Offset), Binding.Formation });
	}
	if (Definition.LeaderHero.IsValid())
	{
		const auto* Hero = Heroes.FindByPredicate([&](const auto& Item) { return Item.HeroId == Definition.LeaderHero; });
		if (!Hero || Hero->FactionId != Faction)
		{
			OutError = TEXT("指定的领袖武将不在本阵营");
			return false;
		}
		Candidate.Leader = Hero->UnitSoAIndex;
	}
	Candidate.Heading = Candidate.Leader == INDEX_NONE ? Squads[Candidate.Members[0].Index].FacingRad
		: Units.FacingRad[Candidate.Leader];
	return ApplyGroup(MoveTemp(Candidate), INDEX_NONE, OutError);
}

bool FWSFBattleSimulation::ApplyGroup(FTacticalGroup Candidate, int32 GroupIndex, FString& OutError)
{
	const int32 Leader = Candidate.Leader;
	const bool bActiveLeader = Units.bAlive.IsValidIndex(Leader) && Units.bAlive[Leader];
	if (Leader != INDEX_NONE)
	{
		int32 Orders = 0;
		for (const auto& Member : Candidate.Members)
		{
			if (GetSquadMarch(Squads[Member.Index].SquadId) && ++Orders > 1)
			{
				OutError = TEXT("编组存在多个行军目标，请先统一军令");
				return false;
			}
		}
		for (int32 I = 0; I < TacticalGroups.Num(); ++I)
		{
			if (I != GroupIndex && TacticalGroups[I].Leader == Leader)
			{
				OutError = TEXT("同一领袖不能同时带领两个战术编组");
				return false;
			}
		}
		if (!bActiveLeader && (GroupIndex == INDEX_NONE || TacticalGroups[GroupIndex].Leader != Leader))
		{
			OutError = TEXT("领袖已离场");
			return false;
		}
	}

	// 将各军团圆盘投影到同一领袖坐标系，统一检查内外两层槽位。领袖是普通成员时只计一次。
	struct FDisc
	{
		FVector2f Pos;
		float Radius;
	};
	TArray<FDisc> Discs;
	float MaxRadius = 0.0f;
	if (bActiveLeader && Units.bIsHero[Leader])
	{
		MaxRadius = Units.Radius[Leader];
		Discs.Add({FVector2f::ZeroVector, MaxRadius});
	}
	TArray<TArray<FVector2f>> Pending;
	for (const auto& Member : Candidate.Members)
	{
		const auto& Squad = Squads[Member.Index];
		int32 Alive = 0;
		int32 LeaderSlot = INDEX_NONE;
		for (int32 Unit : Squad.MemberUnitIndices)
		{
			if (Units.bAlive[Unit])
			{
				if (Leader == Unit)
				{
					LeaderSlot = Alive;
				}
				++Alive;
			}
		}
		auto& Slots = Pending.AddDefaulted_GetRef();
		if (Alive == 0)
		{
			continue;
		}
		const float Radius = Units.Radius[Squad.MemberUnitIndices[0]];
		if (!Member.Formation->BuildSlots(Alive, LeaderSlot, Slots)
			|| (!bActiveLeader && HasSlotOverlap(Slots, Radius)))
		{
			OutError = FString::Printf(TEXT("军团 %d 缺少合法槽位或阵型间距不足"), Squad.SquadId.Value);
			return false;
		}

		const auto* March = GetSquadMarch(Squad.SquadId);
		FWSFNavTerrainCostProfile Costs;
		const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
		float Sin, Cos;
		WSFFloatMath::SinCosRad(Squad.FacingRad, Sin, Cos);
		MaxRadius = FMath::Max(MaxRadius, Radius);
		for (const FVector2f& Slot : Slots)
		{
			if (bActiveLeader)
			{
				const FVector2f Position = LeaderSlot != INDEX_NONE ? Slot : Member.Offset + Slot;
				if (Position.ContainsNaN())
				{
					OutError = TEXT("上层阵型偏移超出范围");
					return false;
				}
				Discs.Add({Position, Radius});
			}
			if (March && !ObstacleField.IsFree(BattleField, March->GetGoal()
				+ WSFBattleSimInternal::RotateVector2D(Slot, Cos, Sin), Body))
			{
				OutError = TEXT("原行军目标无法容纳新阵型，请先更改目标");
				return false;
			}
		}
	}
	Discs.Sort([](const FDisc& A, const FDisc& B) { return A.Pos.X < B.Pos.X; });
	for (int32 I = 0; I < Discs.Num(); ++I)
	{
		const auto& A = Discs[I];
		for (int32 J = I + 1; J < Discs.Num() && Discs[J].Pos.X - A.Pos.X < A.Radius + MaxRadius; ++J)
		{
			const auto& B = Discs[J];
			if (FVector2f::DistSquared(A.Pos, B.Pos) < FMath::Square(A.Radius + B.Radius - KINDA_SMALL_NUMBER))
			{
				OutError = TEXT("战术编组的槽位相交，请检查领袖留空、军团偏移和成员间距");
				return false;
			}
		}
	}

	// 前面的检查全部通过后才替换，布阵中的行军令按部署版本重算，原单位坐标不动。
	if (GroupIndex == INDEX_NONE)
	{
		GroupIndex = TacticalGroups.AddDefaulted();
	}
	FTacticalGroup& Group = TacticalGroups[GroupIndex];
	Group = MoveTemp(Candidate);
	TacticalUnits.SetNum(Units.NumUnits);
	for (int32 I = 0; I < Group.Members.Num(); ++I)
	{
		const auto& Member = Group.Members[I];
		auto& Squad = Squads[Member.Index];
		Squad.TacticalGroup = GroupIndex;
		Squad.LocalSlotOffsets = MoveTemp(Pending[I]);
		Squad.AliveCount = Squad.LocalSlotOffsets.Num();
		++Squad.DeploymentRevision;
		int32 Slot = 0;
		for (int32 Unit : Squad.MemberUnitIndices)
		{
			Units.SlotIndexInSquad[Unit] = Units.bAlive[Unit] ? Slot++ : INDEX_NONE;
			TacticalUnits[Unit] = FTacticalUnit();
		}
	}
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment && !MarchOrders.IsEmpty())
	{
		RefreshDeploymentMarches();
	}
	UpdateTacticalOrders(0.0f, CurrentPhase == EWSFBattlePhase::CombatActive, MarchOrders);
	return true;
}

bool FWSFBattleSimulation::SetGroupLeader(FWSFSquadId Id, int32 Member)
{
	const int32 Index = FindTacticalSquad(Id);
	if (!CanChangeTactics() || Index == INDEX_NONE
		|| (Member != INDEX_NONE && (!Squads[Index].MemberUnitIndices.IsValidIndex(Member)
			|| !Units.bAlive[Squads[Index].MemberUnitIndices[Member]])))
	{
		return false;
	}
	const int32 GroupIndex = Squads[Index].TacticalGroup;
	FTacticalGroup Candidate = TacticalGroups[GroupIndex];
	const int32 OldSquad = Candidate.Leader == INDEX_NONE ? INDEX_NONE : Units.SquadIndex[Candidate.Leader];
	if (Member != INDEX_NONE && OldSquad != INDEX_NONE && OldSquad != Index)
	{
		// 跨军团交接时，原领袖所属军团让出原点、接收新领袖原先的外层槽位。
		const auto* Next = FindGroupMember(Id);
		for (auto& Item : Candidate.Members)
		{
			if (Item.Index == OldSquad)
			{
				Item.Offset = Next->Offset;
			}
		}
	}
	Candidate.Leader = Member == INDEX_NONE ? INDEX_NONE : Squads[Index].MemberUnitIndices[Member];
	FString Error;
	return ApplyGroup(MoveTemp(Candidate), GroupIndex, Error);
}

bool FWSFBattleSimulation::SetGroupHero(FWSFSquadId Id, FWSFHeroId HeroId)
{
	const int32 Index = FindTacticalSquad(Id);
	const auto* Hero = Heroes.FindByPredicate([HeroId](const auto& Item) { return Item.HeroId == HeroId; });
	if (!CanChangeTactics() || Index == INDEX_NONE || !Hero || Hero->FactionId != Squads[Index].FactionId
		|| !Units.bAlive[Hero->UnitSoAIndex])
	{
		return false;
	}
	const int32 GroupIndex = Squads[Index].TacticalGroup;
	FTacticalGroup Candidate = TacticalGroups[GroupIndex];
	Candidate.Leader = Hero->UnitSoAIndex;
	FString Error;
	return ApplyGroup(MoveTemp(Candidate), GroupIndex, Error);
}

UWSFBehaviorProfile* FWSFBattleSimulation::GetSquadBehavior(FWSFSquadId Id) const
{
	const auto* Item = FindGroupMember(Id);
	return Item ? Squads[Item->Index].BehaviorProfile.Get() : nullptr;
}

UWSFFormationProfile* FWSFBattleSimulation::GetSquadLayout(FWSFSquadId Id) const
{
	const auto* Item = FindGroupMember(Id);
	return Item ? Item->Formation.Get() : nullptr;
}

bool FWSFBattleSimulation::SetSquadLayout(FWSFSquadId Id, UWSFFormationProfile* Formation)
{
	const int32 Index = FindTacticalSquad(Id);
	if (!CanChangeTactics() || Index == INDEX_NONE || !IsValid(Formation) || !Squads[Index].AliveCount)
	{
		return false;
	}
	const int32 GroupIndex = Squads[Index].TacticalGroup;
	FTacticalGroup Candidate = TacticalGroups[GroupIndex];
	Candidate.Members.FindByPredicate([Index](const auto& Item) { return Item.Index == Index; })->Formation = Formation;
	FString Error;
	return ApplyGroup(MoveTemp(Candidate), GroupIndex, Error);
}

const FWSFCapabilitySet& FWSFBattleSimulation::UnitCapabilities(int32 Index) const
{
	if (const auto* Override = CapabilityOverrides.Find(Index))
	{
		return *Override;
	}
	return Squads[Units.SquadIndex[Index]].BaseCapabilities;
}

bool FWSFBattleSimulation::ChangeCapability(FWSFSquadId Id, int32 Member, FGameplayTag Capability, EWSFCapabilityChange Change)
{
	const int32 Index = FindTacticalSquad(Id);
	if (Index == INDEX_NONE || !CanChangeTactics() || !Capability.IsValid())
	{
		return false;
	}
	const auto& Members = Squads[Index].MemberUnitIndices;
	if (Member != INDEX_NONE && !Members.IsValidIndex(Member))
	{
		return false;
	}

	const int32 First = Member == INDEX_NONE ? 0 : Member;
	const int32 Last = Member == INDEX_NONE ? Members.Num() : Member + 1;
	TArray<FWSFCapabilitySet, TInlineAllocator<1>> Pending;
	for (int32 I = First; I < Last; ++I)
	{
		auto& Set = Pending.Add_GetRef(UnitCapabilities(Members[I]));
		bool bChanged = false;
		switch (Change)
		{
		case EWSFCapabilityChange::Grant:   bChanged = Set.Grant(Capability); break;
		case EWSFCapabilityChange::Revoke:  bChanged = Set.Revoke(Capability); break;
		case EWSFCapabilityChange::Disable: bChanged = Set.Disable(Capability); break;
		case EWSFCapabilityChange::Enable:  bChanged = Set.Enable(Capability); break;
		default: break;
		}
		if (!bChanged)
		{
			return false;
		}
	}
	for (int32 I = First; I < Last; ++I)
	{
		const int32 Unit = Members[I];
		CapabilityOverrides.Add(Unit, MoveTemp(Pending[I - First]));
		TacticalUnits[Unit].bDirty = true;
	}
	UpdateTacticalOrders(0.0f, CurrentPhase == EWSFBattlePhase::CombatActive, MarchOrders);
	return true;
}

bool FWSFBattleSimulation::IsCapabilityEnabled(FWSFSquadId Id, int32 Member, FGameplayTag Capability) const
{
	const int32 Index = FindTacticalSquad(Id);
	return Index != INDEX_NONE && Squads[Index].MemberUnitIndices.IsValidIndex(Member)
		&& UnitCapabilities(Squads[Index].MemberUnitIndices[Member]).IsEnabled(Capability);
}

bool FWSFBattleSimulation::HasCapability(FWSFSquadId Id, int32 Member, FGameplayTag Capability) const
{
	const int32 Index = FindTacticalSquad(Id);
	return Index != INDEX_NONE && Squads[Index].MemberUnitIndices.IsValidIndex(Member)
		&& UnitCapabilities(Squads[Index].MemberUnitIndices[Member]).Has(Capability);
}

bool FWSFBattleSimulation::GetTacticalStatus(FWSFSquadId Id, int32 Member, FWSFTacticalStatus& Out) const
{
	Out = {};
	const int32 Index = FindTacticalSquad(Id);
	if (Index == INDEX_NONE || !Squads[Index].MemberUnitIndices.IsValidIndex(Member))
	{
		return false;
	}
	const int32 Unit = Squads[Index].MemberUnitIndices[Member];
	const int32 Leader = TacticalGroups[Squads[Index].TacticalGroup].Leader;
	const auto& State = TacticalUnits[Unit];
	Out.Squad = Id;
	Out.Member = Member;
	Out.bAlive = Units.bAlive[Unit] != 0;
	Out.bLeaderSelf = Leader == Unit && Out.bAlive;
	Out.Leader = Leader == INDEX_NONE ? EWSFLeaderState::Unassigned
		: !Units.bAlive[Leader] ? EWSFLeaderState::Fallen
		: Out.bAlive && State.Leader == EWSFLeaderState::Separated ? EWSFLeaderState::Separated : EWSFLeaderState::Active;
	Out.LeaderPosition = Leader == INDEX_NONE ? FVector2D::ZeroVector : FVector2D(Units.Pos2D[Leader]);
	if (Out.bAlive)
	{
		Out.Slot = FVector2D(State.Slot);
		Out.TargetUnit = State.Target != INDEX_NONE && Units.bAlive[State.Target] ? State.Target : INDEX_NONE;
		Out.Rule = State.Intent.Rule;
		Out.Move = State.Intent.Move;
		Out.Attack = State.Intent.Attack;
		Out.bReturning = Out.Move == EWSFBehaviorMove::Slot && FVector2f::DistSquared(State.Slot, Units.Pos2D[Unit]) > 144.0f;
		Out.bCompressed = State.bCompressed;

		// 逻辑条件保留求值时的快照。实际执行结果取本步运动学与战斗写入的记录，绝不在查询时重新选敌。
		Out.RuleIndex = State.Memory.RuleIndex;
		Out.MatchedAny = State.Memory.MatchedAny;
		Out.bUsedSustain = State.Memory.bUsedSustain;
		Out.DecisionFrame = State.DecisionFrame;
		Out.SinceFrame = State.Memory.SinceFrame;
		Out.bFaceTarget = State.Intent.bFaceTarget;
		Out.bPreferThreat = State.Intent.bPreferThreat;
		Out.TargetDistance = State.TargetDistance;
		Out.AttackRange = State.AttackRange;
		Out.SlotDistance = State.SlotDistance;
		Out.AttackCooldown = Units.AttackCooldown[Unit];
		Out.bRouting = Squads[Index].bIsRouting;
		Out.bMarchOrdered = State.Execution.bOrdered;
		Out.bStaggered = State.Execution.bStaggered || Units.StaggerTimer[Unit] > 0.0f;
		Out.bMoving = !Units.Pos2D[Unit].Equals(Units.PrevPos2D[Unit], 0.01f);
		Out.ExecutedMove = State.Execution.Move;
		Out.ExecutedAttack = State.Execution.Attack;
		Out.ExecutedTarget = State.Execution.Target;
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

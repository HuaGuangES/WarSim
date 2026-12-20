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
#if WITH_DEV_AUTOMATION_TESTS
	// 测试可在装配前指定执行模式，初始化重置计数时保留该选项。
	const bool bForceSerial = TestProbe.bForceSerialFlow;
	TestProbe = {};
	TestProbe.bForceSerialFlow = bForceSerial;
#endif
	TacticalGroups.Reset();
	TacticalUnits.Reset();
	ChargeRuns.Reset();
	MeleeContacts.Reset();
	CapabilityOverrides.Reset();
	TacticalFrame = 0;
	WeaponFrame = 0;
	WeaponClocks.Reset();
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

bool FWSFBattleSimulation::BuildGroupSlots(const FTacticalGroup& Candidate, TArray<TArray<FVector2f>>& Pending,
	FString& OutError, int32 ReinforcedSquad, int32 ExtraCount, bool bRefit) const
{
	const int32 Leader = Candidate.Leader;
	const bool bActiveLeader = Units.bAlive.IsValidIndex(Leader) && Units.bAlive[Leader];

	// 军令可能下给编组中的另一军团。先按受令军团的朝向和偏移反推领袖落点，
	// 补员或变阵时再用各军团自己的体型检查终点，避免只验证直接受令的那一队。
	TOptional<FVector2f> GroupGoal;
	float GroupSin = 0.0f;
	float GroupCos = 1.0f;
	if (bActiveLeader)
	{
		for (const auto& Member : Candidate.Members)
		{
			const auto& Owner = Squads[Member.Index];
			if (const auto* Order = GetSquadMarch(Owner.SquadId))
			{
				WSFFloatMath::SinCosRad(Owner.FacingRad, GroupSin, GroupCos);
				GroupGoal = Member.Index == Units.SquadIndex[Leader] ? Order->GetGoal()
					: Order->GetGoal() - WSFBattleSimInternal::RotateVector2D(Member.Offset, GroupCos, GroupSin);
				break;
			}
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
		// 增援只在编制末尾追加，原领袖的存活槽号不变。先用候选人数试排，不修改任何单位。
		if (Member.Index == ReinforcedSquad)
		{
			Alive += ExtraCount;
		}
		auto& Slots = Pending.AddDefaulted_GetRef();
		if (Alive == 0)
		{
			continue;
		}
		const float Radius = Units.Radius[Squad.MemberUnitIndices[0]];
		if (!Member.Formation->BuildSlots(Alive, LeaderSlot, Slots, Radius)
			|| (!bActiveLeader && HasSlotOverlap(Slots, Radius)))
		{
			OutError = FString::Printf(TEXT("军团 %d 缺少合法槽位或阵型间距不足"), Squad.SquadId.Value);
			return false;
		}

		TOptional<FVector2f> Goal = GroupGoal;
		float Sin = GroupSin;
		float Cos = GroupCos;
		if (!bActiveLeader)
		{
			if (const auto* Order = GetSquadMarch(Squad.SquadId))
			{
				Goal = Order->GetGoal();
				WSFFloatMath::SinCosRad(Squad.FacingRad, Sin, Cos);
			}
		}
		FWSFNavTerrainCostProfile Costs;
		const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
		MaxRadius = FMath::Max(MaxRadius, Radius);
		for (const FVector2f& Slot : Slots)
		{
			const FVector2f Position = bActiveLeader && LeaderSlot == INDEX_NONE ? Member.Offset + Slot : Slot;
			if (bActiveLeader)
			{
				if (Position.ContainsNaN())
				{
					OutError = TEXT("上层阵型偏移超出范围");
					return false;
				}
				Discs.Add({Position, Radius});
			}
			if (!bRefit && Goal.IsSet() && !ObstacleField.IsFree(BattleField, *Goal
				+ WSFBattleSimInternal::RotateVector2D(Position, Cos, Sin), Body))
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

	return true;
}

bool FWSFBattleSimulation::ApplyGroup(FTacticalGroup Candidate, int32 GroupIndex, FString& OutError, bool bChangeLayout)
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

	TArray<TArray<FVector2f>> Pending;
	const bool bRefit = bChangeLayout && Candidate.Members.Num() == 1;
	if (!BuildGroupSlots(Candidate, Pending, OutError, INDEX_NONE, 0, bRefit))
	{
		return false;
	}

	// 单军团切阵也允许和交互改令相同的就近集结。先用候选阵型试算，失败时不替换原军令。
	FWSFSquadMarch* Active = nullptr;
	FWSFSquadMarch Replacement;
	if (bRefit)
	{
		const auto& Squad = Squads[Candidate.Members[0].Index];
		Active = MarchOrders.FindByPredicate([&](const auto& Order) { return Order.SquadId == Squad.SquadId; });
		if (Active)
		{
			PrepareMarchNavigation();
			auto Preview = Squad;
			Preview.LocalSlotOffsets = Pending[0];
			++Preview.DeploymentRevision;
			FVector2f Goal = Active->Goal;
			const float Scale = AdjustMarchGoal(Preview, Goal);
			if (!BuildSquadMarch(Preview, Goal, Replacement, true, &OutError, Scale))
			{
				return false;
			}
			Replacement.bJoint = Active->bJoint;
			Replacement.bFixedFacing = Active->bFixedFacing;
			Replacement.bStopOnContact = Active->bStopOnContact;
		}
	}

	// 前面的检查全部通过后才替换，布阵中的行军令按部署版本重算，原单位坐标不动。
	const bool bExisting = GroupIndex != INDEX_NONE;
	const int32 Former = bExisting ? TacticalGroups[GroupIndex].Leader : INDEX_NONE;
	const bool bSameSquad = !bChangeLayout && bActiveLeader && Units.bAlive.IsValidIndex(Former)
		&& Units.bAlive[Former] && Units.SquadIndex[Leader] != INDEX_NONE && Units.SquadIndex[Former] == Units.SquadIndex[Leader];
	if (GroupIndex == INDEX_NONE)
	{
		GroupIndex = TacticalGroups.AddDefaulted();
	}
	FTacticalGroup& Group = TacticalGroups[GroupIndex];
	Group = MoveTemp(Candidate);
	Group.LastSlotHeading = Group.Heading;
	Group.bTurning = false;
	Group.bMatchSlots = bChangeLayout || (bExisting && !bSameSquad && Former != Leader);
	TacticalUnits.SetNum(Units.NumUnits);
	for (int32 I = 0; I < Group.Members.Num(); ++I)
	{
		const auto& Member = Group.Members[I];
		auto& Squad = Squads[Member.Index];
		Squad.TacticalGroup = GroupIndex;
		// 同军团换帅只交换两人职责。BuildSlots 按名册顺序插入领袖原点，其他位置按随员次序生成。
		// 将旧槽号去掉原点后再插入新原点，保留抵达或转向时的就近补位，避免整队横穿。
		const bool bPreserve = bSameSquad && Squad.LocalSlotOffsets.Num() == Pending[I].Num();
		const bool bExchange = bPreserve && Member.Index == Units.SquadIndex[Leader] && Former != Leader;
		int32 NewCenter = 0;
		if (bExchange)
		{
			const int32 OldCenter = Units.SlotIndexInSquad[Former];
			for (const int32 Unit : Squad.MemberUnitIndices)
			{
				if (Unit == Leader)
				{
					break;
				}
				NewCenter += Units.bAlive[Unit] != 0;
			}
			Swap(Units.SlotIndexInSquad[Former], Units.SlotIndexInSquad[Leader]);
			for (const int32 Unit : Squad.MemberUnitIndices)
			{
				if (!Units.bAlive[Unit] || Unit == Leader)
				{
					continue;
				}
				int32& Previous = Units.SlotIndexInSquad[Unit];
				const int32 Rank = Previous - int32(Previous > OldCenter);
				Previous = Rank + int32(Rank >= NewCenter);
			}
			Units.SlotIndexInSquad[Leader] = NewCenter;
		}
		Squad.LocalSlotOffsets = MoveTemp(Pending[I]);
		Squad.AliveCount = Squad.LocalSlotOffsets.Num();
		++Squad.DeploymentRevision;
		int32 Slot = 0;
		for (int32 Unit : Squad.MemberUnitIndices)
		{
			if (!bPreserve)
			{
				Units.SlotIndexInSquad[Unit] = Units.bAlive[Unit] ? Slot++ : INDEX_NONE;
			}
			TacticalUnits[Unit] = FTacticalUnit();
		}
	}
	if (Active)
	{
		*Active = MoveTemp(Replacement);
		Squads[Group.Members[0].Index].TargetAnchorPos2D = Active->Goal;
	}
	if (!MarchOrders.IsEmpty())
	{
		UpdateOwnedMarches();
		if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
		{
			RefreshVisibility();
		}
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

bool FWSFBattleSimulation::SetSquadLayout(FWSFSquadId Id, UWSFFormationProfile* Formation, FString* OutError)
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
	const bool bApplied = ApplyGroup(MoveTemp(Candidate), GroupIndex, Error, true);
	if (OutError)
	{
		*OutError = MoveTemp(Error);
	}
	return bApplied;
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

	const auto Apply = [Capability, Change](FWSFCapabilitySet& Set)
	{
		switch (Change)
		{
		case EWSFCapabilityChange::Grant:   return Set.Grant(Capability);
		case EWSFCapabilityChange::Revoke:  return Set.Revoke(Capability);
		case EWSFCapabilityChange::Disable: return Set.Disable(Capability);
		case EWSFCapabilityChange::Enable:  return Set.Enable(Capability);
		default: return false;
		}
	};

	// 全队指令同时更新共享授权和已有的个人副本。新兵继承全队状态，个人临时修饰不传给后来者。
	auto& Shared = Squads[Index].BaseCapabilities;
	if (Member != INDEX_NONE && (Change == EWSFCapabilityChange::Enable || Change == EWSFCapabilityChange::Revoke)
		&& !UnitCapabilities(Members[Member]).CanRemovePersonal(Shared, Capability, Change == EWSFCapabilityChange::Revoke))
	{
		return false;
	}
	auto PendingShared = Shared;
	if (Member == INDEX_NONE && !Apply(PendingShared))
	{
		return false;
	}
	const int32 First = Member == INDEX_NONE ? 0 : Member;
	const int32 Last = Member == INDEX_NONE ? Members.Num() : Member + 1;
	TArray<TPair<int32, FWSFCapabilitySet>, TInlineAllocator<1>> Pending;
	for (int32 I = First; I < Last; ++I)
	{
		const int32 Unit = Members[I];
		if (Member == INDEX_NONE && (!Units.bAlive[Unit] || !CapabilityOverrides.Contains(Unit)))
		{
			continue;
		}
		auto& Item = Pending.Emplace_GetRef(Unit, UnitCapabilities(Unit));
		if (!Units.bAlive[Unit] || !Apply(Item.Value))
		{
			return false;
		}
	}
	if (Member == INDEX_NONE)
	{
		Shared = MoveTemp(PendingShared);
	}
	for (auto& Item : Pending)
	{
		CapabilityOverrides.Add(Item.Key, MoveTemp(Item.Value));
	}
	for (int32 I = First; I < Last; ++I)
	{
		TacticalUnits[Members[I]].bDirty = true;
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

bool FWSFBattleSimulation::GetSquadTactic(FWSFSquadId Id, FWSFTacticStatus& Out) const
{
	const auto* Member = FindGroupMember(Id);
	Out = Member ? Member->Tactic : FWSFTacticStatus{};
	return Member != nullptr;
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
	Out.bSupporting = Units.bAlive[Unit] && State.bSupporting;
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
		Out.Discipline = State.Discipline;
		Out.bLimited = State.bLimited;
		Out.bRegrouping = State.bRegrouping;
		Out.bFallingBack = State.bFallingBack;
		if (State.Discipline.Limit > 0)
		{
			Out.CombatAnchor = FVector2D(FindGroupMember(Id)->CombatAnchor);
		}
		Out.SlotFacingDegrees = FMath::RadiansToDegrees(State.SlotFacing);
		Out.FacingDegrees = FMath::RadiansToDegrees(Units.FacingRad[Unit]);
		Out.AngularSpeedDegrees = FMath::RadiansToDegrees(Units.AngularVelocity[Unit]);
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
		if (ActiveWeapon(Unit) && WeaponClocks.IsValidIndex(Unit))
		{
			const auto& Clock = WeaponClocks[Unit];
			Out.AttackMode = Clock.Mode;
			Out.SwitchRemaining = int32(FMath::Max<int64>(0, Clock.ReadyAt - WeaponFrame));
			Out.PreparingFrames = Clock.LastAttempt == WeaponFrame ? Clock.Prepared : 0;
		}
		Out.AttacksExecuted = State.AttacksExecuted;
		Out.StalledFrames = State.StalledFrames;
		Out.LimitedFrames = State.LimitedFrames;
		Out.bUnderMeleePressure = State.PressingEnemy != INDEX_NONE && Units.bAlive[State.PressingEnemy];
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

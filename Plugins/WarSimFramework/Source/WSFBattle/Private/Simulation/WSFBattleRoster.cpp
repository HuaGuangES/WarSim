// Copyright WarSim Team. All Rights Reserved.

// 单位列的生命周期、军团生成与编制调整。所有索引都属于当前会话。
#include "Simulation/WSFBattleRoster.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Terrain/WSFSurfaceBlend.h"
#include "WSFBattleModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleRoster)

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFUnitSoA::Reset(int32 ExpectedCapacity)
{
	// 清空时保留各列容量，下一局仍按相同的单位索引同步写入。
	NumUnits = 0;
	const int32 Cap = FMath::Max(64, ExpectedCapacity);

	PrevPos2D.Reset(Cap);
	Pos2D.Reset(Cap);
	Vel2D.Reset(Cap);
	FacingRad.Reset(Cap);
	TurnDeltaRad.Reset(Cap);
	AngularVelocity.Reset(Cap);
	MaxAngularSpeed.Reset(Cap);
	AngularAcceleration.Reset(Cap);
	AttackArcCos.Reset(Cap);
	Radius.Reset(Cap);
	BaseMass.Reset(Cap);
	BracingMassMult.Reset(Cap);
	ChargeBonusMult.Reset(Cap);
	MoveSpeed.Reset(Cap);

	Health.Reset(Cap);
	MaxHealth.Reset(Cap);
	AttackDamage.Reset(Cap);
	Armor.Reset(Cap);
	AttackRange.Reset(Cap);
	AttackInterval.Reset(Cap);
	AttackCooldown.Reset(Cap);

	HitFlashTimer.Reset(Cap);
	StaggerTimer.Reset(Cap);

	SquadIndex.Reset(Cap);
	SlotIndexInSquad.Reset(Cap);
	HeroRuntimeIndex.Reset(Cap);
	LastTargetUnitIndex.Reset(Cap);
	FactionId.Reset(Cap);
	AnimState.Reset(Cap);
	bAlive.Reset(Cap);
	bWithdrawn.Reset(Cap);
	bIsHero.Reset(Cap);
	bCarriesTorch.Reset(Cap);
}

int32 FWSFUnitSoA::AllocateUnit()
{
	// 同一单位在所有列中的下标必须一致。新增列时，重置与分配逻辑也要一并更新。
	const int32 NewIndex = NumUnits++;

	PrevPos2D.Add(FVector2f::ZeroVector);
	Pos2D.Add(FVector2f::ZeroVector);
	Vel2D.Add(FVector2f::ZeroVector);
	FacingRad.Add(0.0f);
	TurnDeltaRad.Add(0.0f);
	AngularVelocity.Add(0.0f);
	MaxAngularSpeed.Add(UE_TWO_PI);
	AngularAcceleration.Add(4.0f * UE_TWO_PI);
	AttackArcCos.Add(0.5f);
	Radius.Add(40.0f);
	BaseMass.Add(80.0f);
	BracingMassMult.Add(3.0f);
	ChargeBonusMult.Add(1.2f);
	MoveSpeed.Add(350.0f);

	Health.Add(100.0f);
	MaxHealth.Add(100.0f);
	AttackDamage.Add(15.0f);
	Armor.Add(5.0f);
	AttackRange.Add(120.0f);
	AttackInterval.Add(1.2f);
	AttackCooldown.Add(0.0f);

	HitFlashTimer.Add(0.0f);
	StaggerTimer.Add(0.0f);

	SquadIndex.Add(INDEX_NONE);
	SlotIndexInSquad.Add(INDEX_NONE);
	HeroRuntimeIndex.Add(INDEX_NONE);
	LastTargetUnitIndex.Add(INDEX_NONE);
	FactionId.Add(FWSFFactionId::Invalid());
	AnimState.Add(EWSFUnitAnimState::Idle);
	bAlive.Add(1);
	bWithdrawn.Add(0);
	bIsHero.Add(0);
	bCarriesTorch.Add(0);

	return NewIndex;
}

FWSFSquadId FWSFBattleSimulation::SpawnSquad(const FWSFSquadSpawnSnapshot& Snapshot, const FWSFTroopTableRow& InTroopRow)
{
	if (!WSFBattleSimInternal::ValidateTroopBehavior(InTroopRow))
	{
		return FWSFSquadId::Invalid();
	}
	// 同局增援不能用同一行名传入另一份行为。无行名的匿名增援按各自的兵种配置校验。
	if (!Snapshot.TroopRowName.IsNone() && Squads.ContainsByPredicate([&](const FWSFSquadRuntime& Existing)
	{
		return Existing.TroopRowName == Snapshot.TroopRowName
			&& Existing.BehaviorProfile.Get() != InTroopRow.BehaviorProfile.Get();
	}))
	{
		return FWSFSquadId::Invalid();
	}
	return SpawnPreparedSquad(Snapshot, InTroopRow, {});
}

FWSFSquadId FWSFBattleSimulation::SpawnPreparedSquad(const FWSFSquadSpawnSnapshot& Snapshot,
	const FWSFTroopTableRow& InTroopRow, TArray<FVector2f> PreparedOffsets)
{
	const bool bInitial = CurrentPhase == EWSFBattlePhase::EnvironmentSetup;
	if ((!bInitial && CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::CombatActive)
		|| !Snapshot.FactionId.IsValid() || (Snapshot.FactionId != LeftFactionId && Snapshot.FactionId != RightFactionId)
		|| Snapshot.InitialSoldierCount < 1 || Snapshot.InitialSoldierCount > MAX_int32 - Units.NumUnits
		|| Snapshot.DeployOffset2D.ContainsNaN() || !FMath::IsFinite(Snapshot.InitialFacingYaw))
	{
		return FWSFSquadId::Invalid();
	}

	// 初始化已经预留全部显式编号。增援失败时既不占用编号，也不推进战局随机流。
	const auto IsTaken = [this](FWSFSquadId Id)
	{
		return Squads.ContainsByPredicate([Id](const FWSFSquadRuntime& Existing)
		{
			return Existing.SquadId == Id;
		});
	};
	FWSFSquadId AssignedId = Snapshot.SquadId;
	if (!AssignedId.IsValid())
	{
		int32 Serial = NextDynamicSquadSerial;
		while (IsTaken(FWSFSquadId(Serial)))
		{
			++Serial;
		}
		AssignedId = FWSFSquadId(Serial);
	}
	else if (!bInitial && IsTaken(AssignedId))
	{
		return FWSFSquadId::Invalid();
	}

	FWSFTroopTableRow TroopRow = InTroopRow;
	TroopRow.NormalizeParameters();
	FWSFSquadRuntime Candidate;
	Candidate.SquadId = AssignedId;
	Candidate.FactionId = Snapshot.FactionId;
	Candidate.TroopRowName = Snapshot.TroopRowName;
	Candidate.DisplayName = TroopRow.DisplayName.IsEmpty()
		? FText::FromName(Snapshot.TroopRowName.IsNone() ? FName(TEXT("Squad")) : Snapshot.TroopRowName)
		: TroopRow.DisplayName;
	Candidate.BehaviorProfile = Cast<UWSFBehaviorProfile>(TroopRow.BehaviorProfile.Get());
	Candidate.BaseCapabilities.Initialize(TroopRow);
	Candidate.bExplicitCapabilities = TroopRow.bOverrideCapabilities || TroopRow.bUseAttackModes;
	if (TroopRow.bUseAttackModes)
	{
		Candidate.AttackModes = TroopRow.AttackModes;
		for (const auto& Mode : Candidate.AttackModes)
		{
			Candidate.MaxWeaponRange = FMath::Max(Candidate.MaxWeaponRange, Mode.Range);
		}
		Candidate.bUnarmed = Candidate.AttackModes.IsEmpty();
	}
	Candidate.TroopCategoryTag = TroopRow.TroopCategoryTag;
	Candidate.MovementTypeTag = TroopRow.MovementTypeTag;
	Candidate.Formation = Snapshot.InitialFormation;
	Candidate.TrajectoryType = TroopRow.TrajectoryType;
	Candidate.ProjectileSpeed = TroopRow.ProjectileSpeed;
	// 同时保留移动介质和兵种标签，供代价查询与克制匹配。通行组和成员不再自行猜测物理类型。
	using EPhysics = WSFBattleSimInternal::ETroopPhysicsTag;
	const auto MovePhysics = WSFBattleSimInternal::ClassifyTroopPhysics(TroopRow.MovementTypeTag, true);
	const auto CategoryPhysics = WSFBattleSimInternal::ClassifyTroopPhysics(TroopRow.TroopCategoryTag, false);
	Candidate.bIsMountedCavalry = TroopRow.bIsMountedCavalry
		|| MovePhysics == EPhysics::Mounted || CategoryPhysics == EPhysics::Mounted;
	Candidate.bIsHeavySiege = TroopRow.bIsHeavySiege
		|| MovePhysics == EPhysics::Siege || CategoryPhysics == EPhysics::Siege;
	if (MovePhysics == EPhysics::Unmapped || CategoryPhysics == EPhysics::Unmapped)
	{
		// 自定义标签允许只表达地表代价或克制关系。用详细日志排查旧项目，避免正常局反复告警。
		UE_LOG(LogWSFBattle, Verbose, TEXT("兵种 %s 含未映射的物理标签，移动 %s，类别 %s。最终骑乘 %d，重型攻城 %d，特殊类型请显式配表"),
			*Candidate.TroopRowName.ToString(), *TroopRow.MovementTypeTag.ToString(), *TroopRow.TroopCategoryTag.ToString(),
			Candidate.bIsMountedCavalry, Candidate.bIsHeavySiege);
	}
	Candidate.AnchorPos2D = Snapshot.DeployOffset2D;
	Candidate.TargetAnchorPos2D = Snapshot.DeployOffset2D;
	Candidate.FacingRad = FMath::DegreesToRadians(Snapshot.InitialFacingYaw);
	Candidate.MaxMorale = TroopRow.BaseMorale;
	Candidate.CurrentMorale = Candidate.MaxMorale;
	Candidate.bIsRouting = false;
	Candidate.bIsBracing = false;
	Candidate.bVisibleToEnemy = true;
	Candidate.InitialCount = Snapshot.InitialSoldierCount;
	Candidate.AliveCount = Candidate.InitialCount;
	Candidate.KillCount = 0;
	Candidate.TargetEnemySquadIndex = INDEX_NONE;
	Candidate.BaseSlotSpacing = TroopRow.FormationSlotSpacing;
	Candidate.NightVisionRadius = TroopRow.NightVisionRadius;
	Candidate.CounterBonusTargets = TroopRow.CounterBonusTargets;

	auto& Defaults = Candidate.SoldierDefaults;
	Defaults.Radius = TroopRow.CollisionRadius;
	Defaults.Mass = TroopRow.UnitMass;
	Defaults.BraceMultiplier = TroopRow.BracingMassMultiplier;
	Defaults.ChargeMultiplier = TroopRow.ChargeBonusMultiplier;
	Defaults.MoveSpeed = TroopRow.MoveSpeed;
	Defaults.MaxAngularSpeed = FMath::DegreesToRadians(TroopRow.MaxAngularSpeed);
	Defaults.AngularAcceleration = FMath::DegreesToRadians(TroopRow.AngularAcceleration);
	Defaults.AttackArcCos = WSFFloatMath::CosRad(FMath::DegreesToRadians(TroopRow.AttackArcDegrees * 0.5f));
	Defaults.MaxHealth = TroopRow.MaxHealth;
	Defaults.AttackDamage = TroopRow.AttackDamage;
	Defaults.Armor = TroopRow.Armor;
	// 同一军团只在建制时展开一次防区。零度禁用，整圆覆盖所有有效来向。
	const auto DefenseCos = [](float Arc)
	{
		if (Arc <= 0.0f)
		{
			return 2.0f;
		}
		return Arc >= 360.0f ? -1.0f : WSFFloatMath::CosRad(FMath::DegreesToRadians(Arc * 0.5f));
	};
	Defaults.FrontDefenseCos = DefenseCos(TroopRow.FrontDefenseArcDegrees);
	Defaults.RearDefenseCos = DefenseCos(TroopRow.RearDefenseArcDegrees);
	Defaults.FlankDamageMultiplier = TroopRow.FlankDamageMultiplier;
	Defaults.RearDamageMultiplier = TroopRow.RearDamageMultiplier;
	Defaults.FlankMoraleShockMultiplier = TroopRow.FlankMoraleShockMultiplier;
	Defaults.RearMoraleShockMultiplier = TroopRow.RearMoraleShockMultiplier;
	Defaults.AttackRange = TroopRow.AttackRange;
	Defaults.AttackInterval = TroopRow.AttackInterval;
	Defaults.bCarriesTorch = TroopRow.bCarriesTorchAtNight;

	Candidate.MemberUnitIndices.Reserve(Candidate.InitialCount);
	const bool bVerified = !PreparedOffsets.IsEmpty();
	if (bVerified)
	{
		Candidate.LocalSlotOffsets = MoveTemp(PreparedOffsets);
	}
	else
	{
		Candidate.RebuildFormationSlots();
	}

	// 首帧即满足边界净空，避免大体积单位以非法起点进入连续运动裁剪而卡死。
	const float UnitRadius = TroopRow.CollisionRadius;
	const float MaxClimb = TroopRow.MaxWalkableSlopeDegrees < 0.0f
		? WSFBattleSimInternal::DefaultMaxClimbDelta
		: FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(TroopRow.MaxWalkableSlopeDegrees, BattleField.CellSize);
	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	WSFFloatMath::SinCosRad(Candidate.FacingRad, SinFacing, CosFacing);
	const auto SlotPosition = [&Candidate, CosFacing, SinFacing](int32 Slot)
	{
		return Candidate.AnchorPos2D
			+ WSFBattleSimInternal::RotateVector2D(Candidate.LocalSlotOffsets[Slot], CosFacing, SinFacing);
	};

	// 增援按请求位置逐槽检查，不将越界成员挤到同一个边界点。先用临时代价视图，
	// 全队通过后再注册导航组，避免失败请求分配持久流场或留下半支部队。
	TArray<FVector2f> ValidatedPositions;
	if (!bInitial)
	{
		EnvironmentSimulator.RefreshHazardCosts(BattleField);
		TArray<float> TraversalCosts;
		TArray<float> ClimbScales;
		TraversalCosts.Reserve(BattleField.SurfaceTableSize(TerrainPalette.Num()));
		ClimbScales.Reserve(BattleField.SurfaceTableSize(TerrainPalette.Num()));
		for (const UWSFTerrainProfile* Profile : TerrainPalette)
		{
			TraversalCosts.Add(Profile ? Profile->GetTraversalCostForMoveType(TroopRow.MovementTypeTag) : 1.0f);
			ClimbScales.Add(Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f);
		}
		WSFSurfaceBlend::ExtendNavigation(BattleField, TraversalCosts, ClimbScales);
		FWSFNavTerrainCostProfile Costs;
		Costs.PaletteTraversalCosts = TraversalCosts;
		Costs.PaletteMaxClimbScales = ClimbScales;
		Costs.ExternalCellCostPenalties = EnvironmentSimulator.GetCellHazardCosts();
		FWSFMovementBodySpec Body;
		Body.Radius = UnitRadius;
		Body.MaxClimbHeightDelta = MaxClimb;
		Body.TerrainCostProfile = &Costs;
		ValidatedPositions.Reserve(Candidate.InitialCount);
		for (int32 Slot = 0; Slot < Candidate.InitialCount; ++Slot)
		{
			const FVector2f Pos = SlotPosition(Slot);
			if (!CanOccupySlot(Pos, Body))
			{
				return FWSFSquadId::Invalid();
			}
			ValidatedPositions.Add(Pos);
		}
		if (HasSlotOverlap(ValidatedPositions, UnitRadius))
		{
			return FWSFSquadId::Invalid();
		}
		if (!Snapshot.SquadId.IsValid())
		{
			NextDynamicSquadSerial = AssignedId.Value + 1;
		}
	}

	const float Margin = FMath::Max(45.0f, UnitRadius);
	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(Margin, Margin);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(
		FMath::Max(Margin, BattleField.GridWidth * BattleField.CellSize - Margin),
		FMath::Max(Margin, BattleField.GridHeight * BattleField.CellSize - Margin));
	const int32 NewSquadIndex = Squads.Add(MoveTemp(Candidate));
	FWSFSquadRuntime& Squad = Squads[NewSquadIndex];
	Squad.NavigationGroup = RegisterNavigationGroup(TroopRow.MovementTypeTag, MaxClimb, UnitRadius);

	for (int32 SlotIdx = 0; SlotIdx < Squad.InitialCount; ++SlotIdx)
	{
		FVector2f SpawnPos;
		if (bInitial)
		{
			// 严格部署已按实际半径检查整队边界。只有兼容旧宿主快照时才逐兵内缩。
			SpawnPos = Squad.AnchorPos2D
				+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx], CosFacing, SinFacing);
			if (!bVerified)
			{
				SpawnPos.X = FMath::Clamp(SpawnPos.X, FieldMin.X, FieldMax.X);
				SpawnPos.Y = FMath::Clamp(SpawnPos.Y, FieldMin.Y, FieldMax.Y);
			}
		}
		else
		{
			SpawnPos = ValidatedPositions[SlotIdx];
		}

		SpawnSoldier(NewSquadIndex, SlotIdx, SpawnPos);
	}

	if (!bInitial && SpatialHash.IsInitialized())
	{
		SpatialHash.ReserveAgents(Units.NumUnits + 128, Units.NumUnits + 128);
		SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	}
	bFlowFieldsDirty = true;

	if (CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		RefreshVisibility();
	}
	return AssignedId;
}

void FWSFBattleSimulation::SpawnSoldier(int32 SquadIndex, int32 Slot, FVector2f Position)
{
	auto& Squad = Squads[SquadIndex];
	const auto& Defaults = Squad.SoldierDefaults;
	const int32 Unit = Units.AllocateUnit();
	UnitCountdowns.AddDefaulted();
	Squad.MemberUnitIndices.Add(Unit);
	Units.PrevPos2D[Unit] = Position;
	Units.Pos2D[Unit] = Position;
	Units.FacingRad[Unit] = Squad.FacingRad;
	Units.Radius[Unit] = Defaults.Radius;
	Units.BaseMass[Unit] = Defaults.Mass;
	Units.BracingMassMult[Unit] = Defaults.BraceMultiplier;
	Units.ChargeBonusMult[Unit] = Defaults.ChargeMultiplier;
	Units.MoveSpeed[Unit] = Defaults.MoveSpeed;
	Units.MaxAngularSpeed[Unit] = Defaults.MaxAngularSpeed;
	Units.AngularAcceleration[Unit] = Defaults.AngularAcceleration;
	Units.AttackArcCos[Unit] = Defaults.AttackArcCos;

	Units.MaxHealth[Unit] = Defaults.MaxHealth;
	Units.Health[Unit] = Defaults.MaxHealth;
	Units.AttackDamage[Unit] = Defaults.AttackDamage;
	Units.Armor[Unit] = Defaults.Armor;
	Units.AttackRange[Unit] = Defaults.AttackRange;
	Units.AttackInterval[Unit] = Defaults.AttackInterval;
	Units.AttackCooldown[Unit] = RandomStream.RandRangeFloat(0.0f, Defaults.AttackInterval * 0.35f);

	Units.SquadIndex[Unit] = SquadIndex;
	Units.SlotIndexInSquad[Unit] = Slot;
	Units.FactionId[Unit] = Squad.FactionId;
	Units.bCarriesTorch[Unit] = Defaults.bCarriesTorch ? 1 : 0;
}

bool FWSFBattleSimulation::FindReinforcementPositions(const FWSFSquadRuntime& Squad, int32 Count, TArray<FVector2f>& Positions)
{
	FWSFNavTerrainCostProfile Costs;
	const auto Body = GetSquadMovementBody(Squad.SquadId, Costs);
	const float Diameter = Body.Radius * 2.0f;
	const float Step = Diameter + 1.0f;

	// 先向队尾展开，再检查两侧和前方。只沿本兵种可以直接走通的短段扩展，不能隔墙或跨崖召入。
	// 同一批已预留的点也可作为下一层起点，单人队因此能一次接收多名援兵。
	float Sin, Cos;
	WSFFloatMath::SinCosRad(Squad.FacingRad, Sin, Cos);
	const FVector2f Back(-Cos, -Sin);
	const FVector2f Side(-Sin, Cos);
	const float Diagonal = Step / FMath::Sqrt(2.0f);
	const FVector2f Offsets[] = {
		Back * Step, (Back + Side) * Diagonal, (Back - Side) * Diagonal, Side * Step,
		-Side * Step, (Side - Back) * Diagonal, -(Side + Back) * Diagonal, -Back * Step
	};
	const auto Expand = [&](FVector2f Origin)
	{
		for (const auto& Offset : Offsets)
		{
			const FVector2f Point = Origin + Offset;
			if (Positions.ContainsByPredicate([&](FVector2f Other)
				{
					return FVector2f::DistSquared(Other, Point) < FMath::Square(Diameter);
				})
				|| !CanOccupySlot(Point, Body)
				|| !ObstacleField.IsCorridorClear(BattleField, Origin, Point, Body))
			{
				continue;
			}
			Positions.Add(Point);
			if (Positions.Num() == Count)
			{
				return true;
			}
		}
		return false;
	};

	for (int32 Unit : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[Unit] && Expand(Units.Pos2D[Unit]))
		{
			return true;
		}
	}
	for (int32 I = 0; I < Positions.Num(); ++I)
	{
		if (Expand(Positions[I]))
		{
			return true;
		}
	}
	return false;
}

bool FWSFBattleSimulation::ChangeSquadStrength(FWSFSquadId Id, int32 Delta, FString& OutError)
{
	OutError.Reset();
	const int32 Index = Squads.IndexOfByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
	if (!CanChangeTactics() || Index == INDEX_NONE || Delta == 0 || Delta > MAX_int32 - 256 - Units.NumUnits)
	{
		OutError = TEXT("当前阶段、军团或增减人数无效");
		return false;
	}

	auto& Squad = Squads[Index];
	if (Squad.AliveCount <= 0 || Delta <= -Squad.AliveCount)
	{
		OutError = TEXT("须保留至少一名在场成员");
		return false;
	}
	const int32 GroupIndex = Squad.TacticalGroup;
	if (Delta > 0)
	{
		// 先按场地总面积排除不可能容纳的请求，再为当前编制试排。整个预检阶段不分配单位、不消耗随机数。
		const double Radius = Squad.SoldierDefaults.Radius;
		const double Area = static_cast<double>(BattleField.GetNumCells()) * FMath::Square(static_cast<double>(BattleField.CellSize));
		if ((Squad.AliveCount + Delta) * UE_DOUBLE_PI * Radius * Radius > Area)
		{
			OutError = TEXT("场地无法容纳请求的增援人数");
			return false;
		}
		PrepareMarchNavigation();
		if (GroupIndex != INDEX_NONE)
		{
			TArray<TArray<FVector2f>> Slots;
			if (!BuildGroupSlots(TacticalGroups[GroupIndex], Slots, OutError, Index, Delta))
			{
				return false;
			}
		}
		else if (const auto* Order = GetSquadMarch(Id))
		{
			auto Candidate = Squad;
			Candidate.AliveCount += Delta;
			Candidate.RebuildFormationSlots();
			FWSFSquadMarch Preview;
			if (!BuildSquadMarch(Candidate, Order->GetGoal(), Preview, true, &OutError))
			{
				return false;
			}
		}

		TArray<FVector2f> Positions;
		if (!FindReinforcementPositions(Squad, Delta, Positions))
		{
			OutError = TEXT("队伍附近没有足够的可达空位");
			return false;
		}
		for (const FVector2f& Position : Positions)
		{
			SpawnSoldier(Index, Squad.AliveCount, Position);
			++Squad.AliveCount;
		}
		Squad.InitialCount += Delta;
		if (GroupIndex != INDEX_NONE)
		{
			TacticalUnits.SetNum(Units.NumUnits);
		}
		SpatialHash.ReserveAgents(Units.NumUnits + 128, Units.NumUnits + 128);
		SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	}
	else
	{
		// 不移除编制记录，也不复用阵亡者的单位索引。即使最后一名队员刚被任为领袖也要跳过。
		const int32 Leader = GroupIndex == INDEX_NONE ? INDEX_NONE : TacticalGroups[GroupIndex].Leader;
		int32 Remaining = -Delta;
		for (int32 I = Squad.MemberUnitIndices.Num() - 1; I >= 0 && Remaining > 0; --I)
		{
			const int32 Unit = Squad.MemberUnitIndices[I];
			if (Units.bAlive[Unit] && Unit != Leader)
			{
				ResolveUnitDeath(Unit, 1.0f);
				--Remaining;
			}
		}
	}

	// 自然减员后可能恰好补回原人数。即使数量相同，也须把原路径上的死者换成新成员。
	const FVector2f Target = Squad.TargetAnchorPos2D;
	Squad.LocalSlotOffsets.Reset();
	RefreshDeploymentSlots(Squad);
	if (CurrentPhase == EWSFBattlePhase::CombatActive)
	{
		// 战中即使没有定点行军令，也不能把架阵或追击锚点改到新重心。
		Squad.TargetAnchorPos2D = Target;
	}
	UpdateOwnedMarches();
	bFlowFieldsDirty = true;
	RefreshVisibility();
	UpdateTacticalOrders(0.0f, CurrentPhase == EWSFBattlePhase::CombatActive, MarchOrders);
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

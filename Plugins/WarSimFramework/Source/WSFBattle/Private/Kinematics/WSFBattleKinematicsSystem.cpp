// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


int32 FWSFBattleSimulation::RegisterNavigationGroup(const FWSFTroopTableRow& TroopRow)
{
	const float MaxClimb = TroopRow.MaxWalkableSlopeDegrees < 0.0f
		? WSFBattleSimInternal::DefaultMaxClimbDelta
		: FWSFNavTerrainCostProfile::SlopeDegreesToMaxClimbHeight(TroopRow.MaxWalkableSlopeDegrees, BattleField.CellSize);
	for (int32 Idx = 0; Idx < NavigationGroups.Num(); ++Idx)
	{
		const FNavigationGroup& Group = NavigationGroups[Idx];
		if (Group.MoveType == TroopRow.MovementTypeTag && Group.MaxClimb == MaxClimb)
		{
			return Idx;
		}
	}
	const int32 Index = NavigationGroups.AddDefaulted();
	NavigationGroups[Index].MoveType = TroopRow.MovementTypeTag;
	NavigationGroups[Index].MaxClimb = MaxClimb;
	RefreshNavigationCosts();
	return Index;
}

void FWSFBattleSimulation::RefreshNavigationCosts()
{
	PaletteClimbScales.Reset(TerrainPalette.Num());
	for (const UWSFTerrainProfile* Profile : TerrainPalette)
	{
		PaletteClimbScales.Add(Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f);
	}
	for (FNavigationGroup& Group : NavigationGroups)
	{
		Group.ToRight.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
		Group.ToLeft.ReserveForGrid(BattleField.GridWidth, BattleField.GridHeight);
		Group.PaletteCosts.Reset(TerrainPalette.Num());
		for (const UWSFTerrainProfile* Profile : TerrainPalette)
		{
			// 保留非正代价的禁行语义，不能用其他兵种的正代价平均覆盖。
			Group.PaletteCosts.Add(Profile ? Profile->GetTraversalCostForMoveType(Group.MoveType) : 1.0f);
		}
	}
}

FWSFNavTerrainCostProfile FWSFBattleSimulation::GetNavigationCosts(int32 GroupIndex) const
{
	FWSFNavTerrainCostProfile Costs;
	Costs.PaletteTraversalCosts = NavigationGroups[GroupIndex].PaletteCosts;
	Costs.PaletteMaxClimbScales = PaletteClimbScales;
	Costs.ExternalCellCostPenalties = EnvironmentSimulator.GetCellHazardCosts();
	return Costs;
}

FWSFMovementBodySpec FWSFBattleSimulation::GetMovementBody(int32 UnitIdx, FWSFNavTerrainCostProfile& Costs) const
{
	const int32 SquadIdx = Units.SquadIndex[UnitIdx];
	const int32 GroupIdx = Squads.IsValidIndex(SquadIdx) ? Squads[SquadIdx].NavigationGroup : 0;
	Costs = GetNavigationCosts(GroupIdx);
	FWSFMovementBodySpec Body;
	Body.Radius = Units.Radius[UnitIdx];
	Body.MaxClimbHeightDelta = NavigationGroups[GroupIdx].MaxClimb;
	Body.TerrainCostProfile = &Costs;
	return Body;
}

const FWSFFlowField25D& FWSFBattleSimulation::GetSquadFlowField(FWSFSquadId Id) const
{
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == Id)
		{
			return NavigationGroups[Squad.NavigationGroup].Flow(Squad.FactionId == LeftFactionId);
		}
	}
	return GetLeftToRightFlowField();
}

void FWSFBattleSimulation::RebuildSideFlowFields()
{
	if (!BattleField.IsValidGrid())
	{
		return;
	}

	RefreshNavigationCosts();
	EnvironmentSimulator.RefreshHazardCosts(BattleField, WSFBattleSimInternal::DeepWaterImpassableDepth, 1.0f, false);

	TArray<FIntPoint, TInlineAllocator<128>> RightSideGoals;
	TArray<FIntPoint, TInlineAllocator<128>> LeftSideGoals;

	// Seed squad anchors + frontline member samples as Dijkstra goal cells
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		TArray<FIntPoint, TInlineAllocator<128>>& TargetGoals = (Squad.FactionId == RightFactionId)
			? RightSideGoals
			: LeftSideGoals;

		const FIntPoint AnchorCell = BattleField.WorldToCell(Squad.AnchorPos2D);
		if (BattleField.IsValidCell(AnchorCell) && !IsCellBlockedForGround(AnchorCell.X, AnchorCell.Y))
		{
			TargetGoals.AddUnique(AnchorCell);
		}

		const int32 Stride = FMath::Max(1, Squad.MemberUnitIndices.Num() / 6);
		for (int32 MemberOrdinal = 0; MemberOrdinal < Squad.MemberUnitIndices.Num(); MemberOrdinal += Stride)
		{
			const int32 UnitIdx = Squad.MemberUnitIndices[MemberOrdinal];
			if (Units.bAlive[UnitIdx])
			{
				const FIntPoint UnitCell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
				if (BattleField.IsValidCell(UnitCell) && !IsCellBlockedForGround(UnitCell.X, UnitCell.Y))
				{
					TargetGoals.AddUnique(UnitCell);
				}
			}
		}
	}

	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (!Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
		{
			continue;
		}
		const FIntPoint HeroCell = BattleField.WorldToCell(Units.Pos2D[Hero.UnitSoAIndex]);
		if (BattleField.IsValidCell(HeroCell) && !IsCellBlockedForGround(HeroCell.X, HeroCell.Y))
		{
			if (Hero.FactionId == RightFactionId)
			{
				RightSideGoals.AddUnique(HeroCell);
			}
			else
			{
				LeftSideGoals.AddUnique(HeroCell);
			}
		}
	}

	// 两军目标共享，通行代价按能力分组。目标清空时也刷新，防止继承上一帧的方向。
	for (int32 Idx = 0; Idx < NavigationGroups.Num(); ++Idx)
	{
		FNavigationGroup& Group = NavigationGroups[Idx];
		FWSFFlowFieldCostParams Params;
		Params.TerrainCosts = GetNavigationCosts(Idx);
		Params.MaxClimbHeightDelta = Group.MaxClimb;
		Params.ObstacleField = &ObstacleField;
		Group.ToRight.GenerateFlowField(BattleField, RightSideGoals, Params);
		Group.ToLeft.GenerateFlowField(BattleField, LeftSideGoals, Params);
	}
}

void FWSFBattleSimulation::StepSquadTacticsAndMorale(float FixedDt)
{
	const float RoutingThreshold = ActiveRuleConfig ? ActiveRuleConfig->RoutingMoraleThreshold : 15.0f;
	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);
	const float FieldCenterY = (FieldMin.Y + FieldMax.Y) * 0.5f;

	// 1. Recompute live member counts, squad centroids, morale routing triggers, and army Y-centers
	float LeftArmySumY = 0.0f;
	int32 LeftArmySquads = 0;
	float RightArmySumY = 0.0f;
	int32 RightArmySquads = 0;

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
		Squad.AnchorPos2D = FMath::Lerp(Squad.AnchorPos2D, LiveCentroid, FMath::Clamp(FixedDt * 6.0f, 0.0f, 1.0f));

		if (Squad.FactionId == LeftFactionId)
		{
			LeftArmySumY += Squad.AnchorPos2D.Y;
			++LeftArmySquads;
		}
		else
		{
			RightArmySumY += Squad.AnchorPos2D.Y;
			++RightArmySquads;
		}

		// Check routing threshold & Pursuit phase forced rout on defeated side
		if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId.IsValid() && Squad.FactionId != FinalResult.WinnerFactionId)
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
			// Slight morale recovery when routing; rally if above threshold + 22 with sufficient survivors
			Squad.CurrentMorale = FMath::Min(Squad.MaxMorale, Squad.CurrentMorale + 1.2f * FixedDt);
			if (Squad.CurrentMorale >= (RoutingThreshold + 22.0f) && LiveMembers >= FMath::Max(3, Squad.InitialCount / 5))
			{
				Squad.bIsRouting = false;
			}
		}
		else if (!Squad.bIsRouting)
		{
			float SteadyRecoveryPerSec = Squad.bIsBracing ? 1.0f : 0.0f;

			// Nearby alive friendly Hero commander steadies squad morale ("主将压阵稳军心")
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
				Squad.CurrentMorale = FMath::Min(Squad.MaxMorale, Squad.CurrentMorale + SteadyRecoveryPerSec * FixedDt);
			}
		}
	}

	const float LeftMeanY = (LeftArmySquads > 0) ? (LeftArmySumY / static_cast<float>(LeftArmySquads)) : FieldCenterY;
	const float RightMeanY = (RightArmySquads > 0) ? (RightArmySumY / static_cast<float>(RightArmySquads)) : FieldCenterY;

	// 2. Night visibility & Squad macro movement orders
	for (int32 SquadIdx = 0; SquadIdx < Squads.Num(); ++SquadIdx)
	{
		FWSFSquadRuntime& Squad = Squads[SquadIdx];
		if (Squad.AliveCount <= 0)
		{
			continue;
		}

		const bool bIsLeft = (Squad.FactionId == LeftFactionId);
		const float FriendlyRetreatX = bIsLeft ? (FieldMin.X + 160.0f) : (FieldMax.X - 160.0f);

		// Routing squads flee toward friendly X boundary
		if (Squad.bIsRouting)
		{
			Squad.bIsBracing = false;
			Squad.TargetEnemySquadIndex = INDEX_NONE;
			const FVector2f RetreatGoal(FriendlyRetreatX, Squad.AnchorPos2D.Y);
			const FVector2f FleeDir = (RetreatGoal - Squad.AnchorPos2D).GetSafeNormal();
			if (!FleeDir.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D + FleeDir * 240.0f;
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(FleeDir.Y, FleeDir.X), FixedDt, 5.0f);
			}
			continue;
		}

		// Find nearest alive enemy squad (or enemy hero fallback)
		int32 BestEnemySquadIdx = INDEX_NONE;
		float BestDistSq = MAX_FLT;
		FVector2f EnemyGoalPos = FVector2f(bIsLeft ? (FieldMax.X - 300.0f) : (FieldMin.X + 300.0f), Squad.AnchorPos2D.Y);

		for (int32 OtherIdx = 0; OtherIdx < Squads.Num(); ++OtherIdx)
		{
			const FWSFSquadRuntime& Other = Squads[OtherIdx];
			if (Other.FactionId == Squad.FactionId || Other.AliveCount <= 0)
			{
				continue;
			}

			// In night battles, ranged squads do not lock onto unilluminated distant enemies
			const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, Other.AnchorPos2D);
			if (Environment.IsNightBattle() && Squad.TrajectoryType != EWSFProjectileTrajectory::None && !Other.bVisibleToEnemy)
			{
				const float EffectiveVision = GetNightVisionRadius(Squad);
				if (DistSq > EffectiveVision * EffectiveVision)
				{
					continue;
				}
			}

			if (DistSq < BestDistSq)
			{
				BestDistSq = DistSq;
				BestEnemySquadIdx = OtherIdx;
				EnemyGoalPos = Other.AnchorPos2D;
			}
		}

		if (BestEnemySquadIdx == INDEX_NONE)
		{
			for (const FWSFHeroBattleRuntime& EnemyHero : Heroes)
			{
				if (EnemyHero.FactionId != Squad.FactionId
					&& Units.bAlive.IsValidIndex(EnemyHero.UnitSoAIndex)
					&& Units.bAlive[EnemyHero.UnitSoAIndex])
				{
					const FVector2f HeroPos = Units.Pos2D[EnemyHero.UnitSoAIndex];
					if (Squad.TrajectoryType != EWSFProjectileTrajectory::None
						&& !IsPositionVisibleToFaction(HeroPos, Squad.FactionId))
					{
						continue;
					}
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

		switch (ActiveCmd)
		{
		case EWSFMacroCommandType::HoldAndBrace:
		{
			Squad.bIsBracing = true;
			// Keep Squad.TargetAnchorPos2D locked so braced phalanxes hold ground without centroid drift
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 3.0f);
			}
			break;
		}

		case EWSFMacroCommandType::AdvanceAndEngage:
		{
			Squad.bIsBracing = false;
			const float HoldFireRange = bIsRangedSquad ? (RepresentativeRange * 0.85f) : 0.0f;
			if (bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= HoldFireRange)
			{
				// Hold current firing line anchor rather than drifting forward when pushed from behind
				if (!DirectToEnemy.IsNearlyZero())
				{
					Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 4.5f);
				}
			}
			else if (!FlowSteer.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(FlowSteer.Y, FlowSteer.X), FixedDt, 4.0f);
			}
			break;
		}

		case EWSFMacroCommandType::AllOutCharge:
		{
			Squad.bIsBracing = false;
			const float ChargeStopRange = bIsRangedSquad ? (RepresentativeRange * 0.65f) : 0.0f;
			if (bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= ChargeStopRange)
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
			else if (!FlowSteer.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += FlowSteer * (RepresentativeSpeed * 1.15f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(FlowSteer.Y, FlowSteer.X), FixedDt, 5.5f);
			}
			break;
		}

		case EWSFMacroCommandType::FlankManeuver:
		{
			Squad.bIsBracing = false;
			const float AlliedCenterY = bIsLeft ? LeftMeanY : RightMeanY;
			const float OffsetFromCenterY = Squad.AnchorPos2D.Y - AlliedCenterY;
			const bool bIsOuterWing = (FMath::Abs(OffsetFromCenterY) > 120.0f)
				|| ((SquadIdx & 1) == 0 && (bIsLeft ? LeftArmySquads : RightArmySquads) >= 2);

			FVector2f ManeuverDir = FlowSteer;
			if (bIsOuterWing && FMath::Abs(Squad.AnchorPos2D.X - EnemyGoalPos.X) > 420.0f)
			{
				const float FlankSign = (OffsetFromCenterY >= 0.0f) ? 1.0f : -1.0f;
				const float WingLaneY = FMath::Clamp(FieldCenterY + FlankSign * (WorldHeight * 0.36f), FieldMin.Y + 180.0f, FieldMax.Y - 180.0f);
				const FVector2f Waypoint(EnemyGoalPos.X, WingLaneY);
				ManeuverDir = ((Waypoint - Squad.AnchorPos2D).GetSafeNormal() * 0.65f + FlowSteer * 0.35f).GetSafeNormal();
			}

			if (bIsRangedSquad && BestDistSq < MAX_FLT && DistToEnemy <= RepresentativeRange * 0.80f)
			{
				Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			}
			else if (!ManeuverDir.IsNearlyZero())
			{
				Squad.TargetAnchorPos2D += ManeuverDir * (RepresentativeSpeed * 1.08f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(ManeuverDir.Y, ManeuverDir.X), FixedDt, 4.5f);
			}
			break;
		}

		case EWSFMacroCommandType::HeroSoloAssault:
		{
			// Squads hold supporting line while Hero commanders surge ahead
			Squad.bIsBracing = (!bIsRangedSquad && DistToEnemy > 260.0f);
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
			if (!DirectToEnemy.IsNearlyZero())
			{
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(DirectToEnemy.Y, DirectToEnemy.X), FixedDt, 3.5f);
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
				Squad.TargetAnchorPos2D += RetreatDir * (RepresentativeSpeed * 0.95f * FixedDt);
				Squad.FacingRad = WSFBattleSimInternal::InterpAngleRad(Squad.FacingRad, WSFFloatMath::Atan2Rad(RetreatDir.Y, RetreatDir.X), FixedDt, 4.5f);
			}
			break;
		}
		}

		// Leash TargetAnchorPos2D to live AnchorPos2D so engaged frontlines never drift infinitely ahead
		const FVector2f AnchorLead = Squad.TargetAnchorPos2D - Squad.AnchorPos2D;
		constexpr float MaxAnchorLead = 260.0f;
		if (AnchorLead.SizeSquared() > (MaxAnchorLead * MaxAnchorLead))
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D + AnchorLead.GetSafeNormal() * MaxAnchorLead;
		}

		Squad.TargetAnchorPos2D.X = FMath::Clamp(Squad.TargetAnchorPos2D.X, FieldMin.X + 80.0f, FieldMax.X - 80.0f);
		Squad.TargetAnchorPos2D.Y = FMath::Clamp(Squad.TargetAnchorPos2D.Y, FieldMin.Y + 80.0f, FieldMax.Y - 80.0f);
	}
}

void FWSFBattleSimulation::StepUnitMovementAndSC2Collision(float FixedDt)
{
	if (Units.NumUnits <= 0)
	{
		return;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D;
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth, WorldHeight);

	// 1. Evaluate Hero Surround Penalty ("人海围将")
	const float MinSurroundSpeedRatio = ActiveRuleConfig ? ActiveRuleConfig->SurroundMoveSpeedMinRatio : 0.35f;
	for (FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (!Units.bAlive.IsValidIndex(Hero.UnitSoAIndex) || !Units.bAlive[Hero.UnitSoAIndex])
		{
			Hero.SurroundingEnemyCount = 0;
			Hero.CurrentSurroundSpeedRatio = 1.0f;
			continue;
		}

		const int32 HeroUnitIdx = Hero.UnitSoAIndex;
		const float SearchRadius = Units.Radius[HeroUnitIdx] + 95.0f;

		QueryNeighborScratch.Reset();
		SpatialHash.QueryRadius(Units.Pos2D[HeroUnitIdx], SearchRadius, Units.Pos2D, QueryNeighborScratch, HeroUnitIdx);

		int32 SurroundingEnemies = 0;
		for (int32 NeighborIdx : QueryNeighborScratch)
		{
			if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] != Hero.FactionId)
			{
				++SurroundingEnemies;
			}
		}

		Hero.SurroundingEnemyCount = SurroundingEnemies;
		const float TargetSpeedRatio = (SurroundingEnemies >= Hero.SurroundPenaltyThreshold) ? MinSurroundSpeedRatio : 1.0f;
		Hero.CurrentSurroundSpeedRatio = FMath::FInterpTo(Hero.CurrentSurroundSpeedRatio, TargetSpeedRatio, FixedDt, 5.0f);
	}

	// Precompute SinCos per squad for fast formation slot projection
	TArray<FVector2f, TInlineAllocator<64>> SquadCosSin;
	SquadCosSin.SetNumUninitialized(Squads.Num());
	for (int32 SqIdx = 0; SqIdx < Squads.Num(); ++SqIdx)
	{
		float SinVal = 0.0f;
		float CosVal = 1.0f;
		WSFFloatMath::SinCosRad(Squads[SqIdx].FacingRad, SinVal, CosVal);
		SquadCosSin[SqIdx] = FVector2f(CosVal, SinVal);
	}

	// 2. Per-unit steering + Terrain/Mud/Water/Slope/Surround speed modifiers
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		Units.AttackCooldown[UnitIdx] = FMath::Max(0.0f, Units.AttackCooldown[UnitIdx] - FixedDt);

		if (Units.StaggerTimer[UnitIdx] > 0.0f)
		{
			Units.StaggerTimer[UnitIdx] = FMath::Max(0.0f, Units.StaggerTimer[UnitIdx] - FixedDt);
			Units.Vel2D[UnitIdx] *= WSFFloatMath::ExpDecayFactor(3.0f, FixedDt);
			Units.AnimState[UnitIdx] = EWSFUnitAnimState::Stagger;
			continue;
		}

		const FVector2f CurPos = Units.Pos2D[UnitIdx];
		const FWSFFactionId UnitFaction = Units.FactionId[UnitIdx];
		const bool bIsLeft = (UnitFaction == LeftFactionId);
		const EWSFMacroCommandType FactionCmd = bIsLeft ? LeftMacroCommand : RightMacroCommand;
		const bool bIsHeroUnit = (Units.bIsHero[UnitIdx] != 0);
		const int32 SqIdx = Units.SquadIndex[UnitIdx];

		FVector2f DesiredDir = FVector2f::ZeroVector;
		float DesiredSpeedRatio = 1.0f;
		bool bWantsBrace = false;
		bool bUnitRouting = false;
		bool bIsCavalry = false;
		FGameplayTag MoveTypeTag;

		if (bIsHeroUnit)
		{
			if (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId.IsValid() && UnitFaction != FinalResult.WinnerFactionId)
			{
				bUnitRouting = true;
				const float RetreatX = bIsLeft ? (FieldMin.X + 140.0f) : (FieldMax.X - 140.0f);
				DesiredDir = (FVector2f(RetreatX, CurPos.Y) - CurPos).GetSafeNormal();
			}
			else if (FactionCmd == EWSFMacroCommandType::HoldAndBrace)
			{
				bWantsBrace = true;
				DesiredSpeedRatio = 0.0f;
			}
			else if (FactionCmd == EWSFMacroCommandType::SoundRetreat)
			{
				const float RetreatX = bIsLeft ? (FieldMin.X + 200.0f) : (FieldMax.X - 200.0f);
				const FVector2f ToEdge = FVector2f(RetreatX, CurPos.Y) - CurPos;
				if (ToEdge.SizeSquared() > 1600.0f)
				{
					DesiredDir = ToEdge.GetSafeNormal();
				}
			}
			else
			{
				// Hero seeks nearest enemy hero or frontline enemy cluster
				FVector2f BestTargetPos = CurPos;
				float BestTargetDistSq = MAX_FLT;

				for (const FWSFHeroBattleRuntime& OtherHero : Heroes)
				{
					if (OtherHero.FactionId != UnitFaction
						&& Units.bAlive.IsValidIndex(OtherHero.UnitSoAIndex)
						&& Units.bAlive[OtherHero.UnitSoAIndex])
					{
						const float DistSq = FVector2f::DistSquared(CurPos, Units.Pos2D[OtherHero.UnitSoAIndex]);
						if (DistSq < BestTargetDistSq)
						{
							BestTargetDistSq = DistSq;
							BestTargetPos = Units.Pos2D[OtherHero.UnitSoAIndex];
						}
					}
				}

				for (const FWSFSquadRuntime& EnemySquad : Squads)
				{
					if (EnemySquad.FactionId != UnitFaction && EnemySquad.AliveCount > 0)
					{
						const float DistSq = FVector2f::DistSquared(CurPos, EnemySquad.AnchorPos2D);
						if (DistSq < BestTargetDistSq)
						{
							BestTargetDistSq = DistSq;
							BestTargetPos = EnemySquad.AnchorPos2D;
						}
					}
				}

				if (BestTargetDistSq < MAX_FLT)
				{
					// Unless explicitly ordered to HeroSoloAssault or AllOutCharge, keep commander disciplined with friendly vanguard line
					bool bHoldWithVanguard = false;
					if (FactionCmd != EWSFMacroCommandType::HeroSoloAssault && FactionCmd != EWSFMacroCommandType::AllOutCharge)
					{
						float FriendlyVanguardX = bIsLeft ? -MAX_FLT : MAX_FLT;
						bool bHasFriendlyInfantryLine = false;
						for (const FWSFSquadRuntime& AlliedSq : Squads)
						{
							if (AlliedSq.FactionId == UnitFaction && AlliedSq.AliveCount > 0 && !AlliedSq.bIsRouting)
							{
								bHasFriendlyInfantryLine = true;
								FriendlyVanguardX = bIsLeft
									? FMath::Max(FriendlyVanguardX, AlliedSq.AnchorPos2D.X)
									: FMath::Min(FriendlyVanguardX, AlliedSq.AnchorPos2D.X);
							}
						}
						if (bHasFriendlyInfantryLine)
						{
							const float LeadMargin = 95.0f;
							if ((bIsLeft && CurPos.X > FriendlyVanguardX + LeadMargin && BestTargetPos.X > CurPos.X)
								|| (!bIsLeft && CurPos.X < FriendlyVanguardX - LeadMargin && BestTargetPos.X < CurPos.X))
							{
								bHoldWithVanguard = true;
							}
						}
					}

					const float StopDist = Units.AttackRange[UnitIdx] * 0.72f;
					if (!bHoldWithVanguard && BestTargetDistSq > (StopDist * StopDist))
					{
						const FWSFFlowField25D& Flow = NavigationGroups[0].Flow(bIsLeft);
						const FVector2f FlowVec = Flow.IsValidForField(BattleField) ? Flow.SampleFlowVector(BattleField, CurPos) : FVector2f::ZeroVector;
						const FVector2f DirectVec = (BestTargetPos - CurPos).GetSafeNormal();
						DesiredDir = (!FlowVec.IsNearlyZero() && BestTargetDistSq > 160000.0f)
							? (FlowVec * 0.65f + DirectVec * 0.35f).GetSafeNormal()
							: DirectVec;

						if (FactionCmd == EWSFMacroCommandType::HeroSoloAssault || FactionCmd == EWSFMacroCommandType::AllOutCharge)
						{
							DesiredSpeedRatio = 1.18f;
						}
					}
				}
			}
		}
		else if (Squads.IsValidIndex(SqIdx))
		{
			const FWSFSquadRuntime& Squad = Squads[SqIdx];
			MoveTypeTag = Squad.MovementTypeTag;
			bIsCavalry = WSFBattleSimInternal::IsCavalrySquad(Squad);
			bUnitRouting = Squad.bIsRouting;
			bWantsBrace = Squad.bIsBracing && !Squad.bIsRouting;

			if (bUnitRouting)
			{
				const float RetreatX = bIsLeft ? (FieldMin.X + 120.0f) : (FieldMax.X - 120.0f);
				const FVector2f FleeVec = FVector2f(RetreatX, CurPos.Y) - CurPos;
				if (FleeVec.SizeSquared() > 900.0f)
				{
					DesiredDir = FleeVec.GetSafeNormal();
					DesiredSpeedRatio = 1.08f;
				}
			}
			else
			{
				const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, Squad.LocalSlotOffsets.Num() - 1);
				const FVector2f CosSin = SquadCosSin[SqIdx];
				const FVector2f WorldSlotPos = Squad.TargetAnchorPos2D
					+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx], CosSin.X, CosSin.Y);

				const FVector2f ToSlot = WorldSlotPos - CurPos;
				const float DistToSlotSq = ToSlot.SizeSquared();

				// Check immediate local melee engagement when non-bracing melee unit is close to enemies
				bool bEngagingLocalEnemy = false;
				if (!bWantsBrace
					&& Squad.TrajectoryType == EWSFProjectileTrajectory::None
					&& FactionCmd != EWSFMacroCommandType::SoundRetreat)
				{
					QueryNeighborScratch.Reset();
					SpatialHash.QueryRadius(CurPos, 240.0f, Units.Pos2D, QueryNeighborScratch, UnitIdx);
					int32 ClosestEnemy = INDEX_NONE;
					float ClosestEnemyDistSq = MAX_FLT;
					for (int32 NeighborIdx : QueryNeighborScratch)
					{
						if (Units.bAlive[NeighborIdx] && Units.FactionId[NeighborIdx] != UnitFaction)
						{
							const float EDistSq = FVector2f::DistSquared(CurPos, Units.Pos2D[NeighborIdx]);
							if (EDistSq < ClosestEnemyDistSq && ObstacleField.CanInteractLocally(BattleField, CurPos, Units.Pos2D[NeighborIdx]))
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
						const bool bCharging = bIsCavalry && FactionCmd == EWSFMacroCommandType::AllOutCharge
							&& Units.Vel2D[UnitIdx].SizeSquared() > FMath::Square(85.0f);
						const float DesiredContact = Units.Radius[UnitIdx] + Units.Radius[ClosestEnemy]
							+ (bCharging ? 0.0f : Units.AttackRange[UnitIdx] * 0.55f);
						if (ClosestEnemyDistSq > (DesiredContact * DesiredContact))
						{
							DesiredDir = (Units.Pos2D[ClosestEnemy] - CurPos).GetSafeNormal();
						}
						else
						{
							DesiredDir = FVector2f::ZeroVector;
							Units.FacingRad[UnitIdx] = WSFFloatMath::Atan2Rad(
								Units.Pos2D[ClosestEnemy].Y - CurPos.Y,
								Units.Pos2D[ClosestEnemy].X - CurPos.X);
						}
					}
				}

				if (!bEngagingLocalEnemy)
				{
					if (DistToSlotSq > 144.0f)
					{
						const float DistToSlot = FMath::Sqrt(DistToSlotSq);
						const FVector2f SlotDir = ToSlot / DistToSlot;
						const FWSFFlowField25D& Flow = NavigationGroups[Squad.NavigationGroup].Flow(bIsLeft);

						// Blend flow-field navigation when slot or squad anchor crosses terrain obstacles
						if (DistToSlot > 260.0f && Flow.IsValidForField(BattleField) && FactionCmd != EWSFMacroCommandType::SoundRetreat)
						{
							const FVector2f FlowVec = Flow.SampleFlowVector(BattleField, CurPos);
							DesiredDir = FlowVec.IsNearlyZero() ? SlotDir : (SlotDir * 0.6f + FlowVec * 0.4f).GetSafeNormal();
						}
						else
						{
							DesiredDir = SlotDir;
						}

						DesiredSpeedRatio = FMath::Clamp(DistToSlot / 90.0f, 0.35f, 1.0f);
						if (FactionCmd == EWSFMacroCommandType::AllOutCharge
							|| (CurrentPhase == EWSFBattlePhase::Pursuit && FinalResult.WinnerFactionId == UnitFaction))
						{
							DesiredSpeedRatio *= 1.15f;
						}
					}
					else
					{
						DesiredDir = FVector2f::ZeroVector;
						DesiredSpeedRatio = 0.0f;
						Units.FacingRad[UnitIdx] = WSFBattleSimInternal::InterpAngleRad(Units.FacingRad[UnitIdx], Squad.FacingRad, FixedDt, 6.0f);
					}
				}
			}
		}

		// Sample terrain, surface hazard, 2.5D slope, and Hero surround speed multipliers
		float EnvironmentSpeedMult = 1.0f;
		const FIntPoint CurCellCoord = BattleField.WorldToCell(CurPos);
		if (BattleField.IsValidCell(CurCellCoord))
		{
			const FWSFBattleCell& Cell = BattleField.GetCell(CurCellCoord);
			if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
			{
				const float TraversalCost = TerrainPalette[Cell.TerrainPaletteIndex]->GetTraversalCostForMoveType(MoveTypeTag, 1.0f);
				// 已被洪水或热更新地表包围的单位可自行退出，进入禁行区由最终几何裁剪拦截。
				if (TraversalCost > 0.0f)
				{
					EnvironmentSpeedMult *= 1.0f / TraversalCost;
				}
			}

			const FWSFCellElementState& CellElem = GetCellElement(CurCellCoord);
			if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog))
			{
				EnvironmentSpeedMult *= bIsCavalry ? 0.40f : 0.68f;
			}

			if (EnvironmentSimulator.HasLiquidWater(BattleField.GetCellIndex(CurCellCoord)))
			{
				EnvironmentSpeedMult *= bIsCavalry ? 0.48f : 0.65f;
			}
			else if (CellElem.bFrozenSurface)
			{
				EnvironmentSpeedMult *= 0.92f;
			}
		}

		if (!DesiredDir.IsNearlyZero())
		{
			const FVector2f SlopeGrad = BattleField.SampleSlopeGradient(CurPos);
			const float SlopeAlongMove = FVector2f::DotProduct(DesiredDir, SlopeGrad);
			if (SlopeAlongMove > 0.0f)
			{
				// Uphill climb penalty
				EnvironmentSpeedMult *= FMath::Clamp(1.0f - SlopeAlongMove * 0.85f, 0.45f, 1.0f);
			}
			else if (SlopeAlongMove < 0.0f)
			{
				// Downhill charge boost up to +20%
				EnvironmentSpeedMult *= FMath::Clamp(1.0f + (-SlopeAlongMove) * 0.65f, 1.0f, 1.20f);
			}
		}

		if (bIsHeroUnit && Heroes.IsValidIndex(Units.HeroRuntimeIndex[UnitIdx]))
		{
			EnvironmentSpeedMult *= Heroes[Units.HeroRuntimeIndex[UnitIdx]].CurrentSurroundSpeedRatio;
		}

		const float FinalTargetSpeed = Units.MoveSpeed[UnitIdx] * DesiredSpeedRatio * FMath::Clamp(EnvironmentSpeedMult, 0.15f, 1.6f);
		const FVector2f TargetVel = DesiredDir * FinalTargetSpeed;
		Units.Vel2D[UnitIdx] = FMath::Lerp(Units.Vel2D[UnitIdx], TargetVel, FMath::Clamp(FixedDt * 10.0f, 0.0f, 1.0f));

		if (Units.Vel2D[UnitIdx].SizeSquared() > 400.0f)
		{
			Units.FacingRad[UnitIdx] = WSFBattleSimInternal::InterpAngleRad(
				Units.FacingRad[UnitIdx],
				WSFFloatMath::Atan2Rad(Units.Vel2D[UnitIdx].Y, Units.Vel2D[UnitIdx].X),
				FixedDt,
				9.0f);

			if (bUnitRouting)
			{
				Units.AnimState[UnitIdx] = EWSFUnitAnimState::Routing;
			}
			else if (FactionCmd == EWSFMacroCommandType::AllOutCharge || DesiredSpeedRatio > 1.05f)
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
			Units.AnimState[UnitIdx] = bWantsBrace ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
		}
	}

	// 3. Integrate tentative positions & rebuild spatial hash for collision sweeps
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (Units.bAlive[UnitIdx])
		{
			Units.Pos2D[UnitIdx] += Units.Vel2D[UnitIdx] * FixedDt;
		}
	}

	SpatialHash.RebuildWithRadii(Units.Pos2D, Units.Radius);

	// 4. Pairwise Circle Collision & StarCraft II Push Rules + Charge Momentum vs Bracing
	const float HeroFallenShock = ActiveRuleConfig ? ActiveRuleConfig->HeroFallenArmyMoraleShock : 24.0f;
	const float GlobalBracingScale = ActiveRuleConfig ? FMath::Max(0.25f, ActiveRuleConfig->GlobalBracingMassScale) : 1.0f;

	auto ComputeUnitEffectiveMass = [this, GlobalBracingScale](int32 Idx, bool& bOutBracing, float& OutEffectiveChargeMult) -> float
	{
		bOutBracing = false;
		OutEffectiveChargeMult = Units.ChargeBonusMult[Idx];
		float FormationMult = 1.0f;

		const int32 SqIdx = Units.SquadIndex[Idx];
		if (Squads.IsValidIndex(SqIdx))
		{
			const FWSFSquadRuntime& Squad = Squads[SqIdx];
			bOutBracing = Squad.bIsBracing && !Squad.bIsRouting;
			if (Squad.Formation == EWSFFormationType::CloseLine)
			{
				FormationMult = 1.2f;
			}
			else if (Squad.Formation == EWSFFormationType::LooseSkirmish)
			{
				FormationMult = 0.8f;
			}

			// MudBog & Terrain cavalry charge momentum dampening
			if (WSFBattleSimInternal::IsCavalrySquad(Squad))
			{
				const FIntPoint CellCoord = BattleField.WorldToCell(Units.Pos2D[Idx]);
				if (BattleField.IsValidCell(CellCoord))
				{
					const FWSFBattleCell& Cell = BattleField.GetCell(CellCoord);
					if (TerrainPalette.IsValidIndex(Cell.TerrainPaletteIndex) && TerrainPalette[Cell.TerrainPaletteIndex] != nullptr)
					{
						OutEffectiveChargeMult *= TerrainPalette[Cell.TerrainPaletteIndex]->CavalryChargeMomentumMultiplier;
					}
					const FWSFCellElementState& CellElem = GetCellElement(CellCoord);
					if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::MudBog)
						|| EnvironmentSimulator.HasLiquidWater(BattleField.GetCellIndex(CellCoord)))
					{
						OutEffectiveChargeMult *= 0.45f;
					}
				}
			}
		}
		else if (Units.bIsHero[Idx] != 0)
		{
			const EWSFMacroCommandType Cmd = (Units.FactionId[Idx] == LeftFactionId) ? LeftMacroCommand : RightMacroCommand;
			bOutBracing = (Cmd == EWSFMacroCommandType::HoldAndBrace);
		}

		const float BracingMult = bOutBracing ? (Units.BracingMassMult[Idx] * GlobalBracingScale) : 1.0f;
		return Units.BaseMass[Idx] * BracingMult * FormationMult;
	};

	auto GrantRageToSide = [this](FWSFFactionId SideFaction, float RageDelta)
	{
		if (RageDelta <= 0.0f)
		{
			return;
		}
		for (FWSFHeroBattleRuntime& Hero : Heroes)
		{
			if (Hero.FactionId == SideFaction
				&& Units.bAlive.IsValidIndex(Hero.UnitSoAIndex)
				&& Units.bAlive[Hero.UnitSoAIndex])
			{
				Hero.CurrentRage = FMath::Min(Hero.MaxRage, Hero.CurrentRage + RageDelta);
			}
		}
	};

	auto ApplyCollisionImpactDamage = [this, HeroFallenShock, &GrantRageToSide](int32 AttackerIdx, int32 VictimIdx, float RawDamage)
	{
		if (!Units.bAlive[VictimIdx] || RawDamage <= 0.0f)
		{
			return;
		}

		const float ArmorMit = 100.0f / (100.0f + FMath::Max(0.0f, Units.Armor[VictimIdx]) * 1.8f);
		const float FinalDmg = RawDamage * ArmorMit;
		Units.Health[VictimIdx] -= FinalDmg;
		Units.HitFlashTimer[VictimIdx] = 0.16f;

		GrantRageToSide(Units.FactionId[AttackerIdx], FinalDmg * 0.03f);
		GrantRageToSide(Units.FactionId[VictimIdx], FinalDmg * 0.035f);

		if (Units.Health[VictimIdx] <= 0.0f)
		{
			Units.Health[VictimIdx] = 0.0f;
			Units.bAlive[VictimIdx] = 0;
			Units.Vel2D[VictimIdx] = FVector2f::ZeroVector;
			Units.AnimState[VictimIdx] = EWSFUnitAnimState::Dead;
			Units.LastTargetUnitIndex[VictimIdx] = INDEX_NONE;

			const int32 AttackerSq = Units.SquadIndex[AttackerIdx];
			if (Squads.IsValidIndex(AttackerSq))
			{
				Squads[AttackerSq].KillCount += 1;
			}

			const int32 VictimSq = Units.SquadIndex[VictimIdx];
			if (Squads.IsValidIndex(VictimSq))
			{
				const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[VictimSq].InitialCount));
				Squads[VictimSq].AliveCount = FMath::Max(0, Squads[VictimSq].AliveCount - 1);
				Squads[VictimSq].CurrentMorale = FMath::Max(0.0f, Squads[VictimSq].CurrentMorale - 58.0f * InvInitialSize);
			}
			else if (Units.bIsHero[VictimIdx] != 0)
			{
				const FWSFFactionId FallenFaction = Units.FactionId[VictimIdx];
				for (FWSFSquadRuntime& AlliedSquad : Squads)
				{
					if (AlliedSquad.FactionId == FallenFaction && AlliedSquad.AliveCount > 0)
					{
						AlliedSquad.CurrentMorale = FMath::Max(0.0f, AlliedSquad.CurrentMorale - HeroFallenShock);
					}
				}
			}
		}
	};

	for (int32 Iter = 0; Iter < 2; ++Iter)
	{
		if (Iter > 0)
		{
			SpatialHash.RebuildWithRadii(Units.Pos2D, Units.Radius);
		}

		for (int32 UnitI = 0; UnitI < Units.NumUnits; ++UnitI)
		{
			if (!Units.bAlive[UnitI])
			{
				continue;
			}

			const float RadiusI = Units.Radius[UnitI];
			// 按双方真实半径查询，不能假定后生成单位的半径不超过某个常量。

			QueryNeighborScratch.Reset();
			SpatialHash.QueryOverlappingDiscs(Units.Pos2D[UnitI], RadiusI, Units.Pos2D, Units.Radius, QueryNeighborScratch, UnitI);

			for (int32 UnitJ : QueryNeighborScratch)
			{
				if (UnitJ <= UnitI || !Units.bAlive[UnitJ] || !Units.bAlive[UnitI])
				{
					continue;
				}

				const FVector2f PosI = Units.Pos2D[UnitI];
				const FVector2f PosJ = Units.Pos2D[UnitJ];
				const FVector2f Delta = PosJ - PosI;
				const float MinDist = RadiusI + Units.Radius[UnitJ];
				const float DistSq = Delta.SizeSquared();

				if (DistSq >= (MinDist * MinDist) || !ObstacleField.CanInteractLocally(BattleField, PosI, PosJ))
				{
					continue;
				}

				float Dist = 0.0f;
				FVector2f Normal(1.0f, 0.0f);
				if (DistSq > 1.0e-4f)
				{
					Dist = FMath::Sqrt(DistSq);
					Normal = Delta / Dist;
				}
				else
				{
					const float FallbackAngle = static_cast<float>((UnitI * 73 + UnitJ * 37) % 360) * (UE_PI / 180.0f);
					Normal = FVector2f(WSFFloatMath::CosRad(FallbackAngle), WSFFloatMath::SinRad(FallbackAngle));
				}

				const float Overlap = MinDist - Dist;

				bool bBracingI = false;
				bool bBracingJ = false;
				float ChargeMultI = 1.0f;
				float ChargeMultJ = 1.0f;
				const float EffMassI = ComputeUnitEffectiveMass(UnitI, bBracingI, ChargeMultI);
				const float EffMassJ = ComputeUnitEffectiveMass(UnitJ, bBracingJ, ChargeMultJ);

				if (Units.FactionId[UnitI] == Units.FactionId[UnitJ])
				{
					// --- StarCraft II Friendly Push Rules ---
					const bool bHeroI = (Units.bIsHero[UnitI] != 0);
					const bool bHeroJ = (Units.bIsHero[UnitJ] != 0);
					const bool bMovingI = bHeroI || (Units.Vel2D[UnitI].SizeSquared() > 2500.0f);
					const bool bMovingJ = bHeroJ || (Units.Vel2D[UnitJ].SizeSquared() > 2500.0f);

					float WeightI = 0.5f;
					float WeightJ = 0.5f;
					FVector2f LateralSlideJ = FVector2f::ZeroVector;
					FVector2f LateralSlideI = FVector2f::ZeroVector;

					if (bBracingI && !bBracingJ)
					{
						// Bracing friendlies resist 90%
						WeightI = 0.10f;
						WeightJ = 0.90f;
					}
					else if (bBracingJ && !bBracingI)
					{
						WeightI = 0.90f;
						WeightJ = 0.10f;
					}
					else if (bMovingI && !bMovingJ && !bBracingJ)
					{
						// Idle non-bracing friendly yields 80% + lateral slide to part ranks for Hero / charging cavalry
						WeightI = 0.20f;
						WeightJ = 0.80f;
						const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Normal : Units.Vel2D[UnitI].GetSafeNormal();
						FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
						if (FVector2f::DotProduct(Perp, Delta) < 0.0f)
						{
							Perp = -Perp;
						}
						LateralSlideJ = Perp * (Overlap * 0.35f);
					}
					else if (bMovingJ && !bMovingI && !bBracingI)
					{
						WeightI = 0.80f;
						WeightJ = 0.20f;
						const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
						FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
						if (FVector2f::DotProduct(Perp, -Delta) < 0.0f)
						{
							Perp = -Perp;
						}
						LateralSlideI = Perp * (Overlap * 0.35f);
					}
					else
					{
						const float InvI = 1.0f / FMath::Max(1.0f, EffMassI);
						const float InvJ = 1.0f / FMath::Max(1.0f, EffMassJ);
						const float InvSum = InvI + InvJ;
						WeightI = InvI / InvSum;
						WeightJ = InvJ / InvSum;

						// Hero or heavier faster friendly (e.g. charging cavalry passing infantry) parts friendly ranks laterally
						const bool bIHeavyCharger = (bHeroI && !bHeroJ)
							|| (!bBracingJ && EffMassI > EffMassJ * 1.35f && Units.Vel2D[UnitI].SizeSquared() > Units.Vel2D[UnitJ].SizeSquared() + 6400.0f);
						const bool bJHeavyCharger = (bHeroJ && !bHeroI)
							|| (!bBracingI && EffMassJ > EffMassI * 1.35f && Units.Vel2D[UnitJ].SizeSquared() > Units.Vel2D[UnitI].SizeSquared() + 6400.0f);

						if (bIHeavyCharger && !bBracingJ)
						{
							WeightI = 0.15f;
							WeightJ = 0.85f;
							const FVector2f MoveDirI = Units.Vel2D[UnitI].IsNearlyZero() ? Normal : Units.Vel2D[UnitI].GetSafeNormal();
							FVector2f Perp(-MoveDirI.Y, MoveDirI.X);
							if (FVector2f::DotProduct(Perp, Delta) < 0.0f)
							{
								Perp = -Perp;
							}
							LateralSlideJ = Perp * (Overlap * 0.45f);
						}
						else if (bJHeavyCharger && !bBracingI)
						{
							WeightI = 0.85f;
							WeightJ = 0.15f;
							const FVector2f MoveDirJ = Units.Vel2D[UnitJ].IsNearlyZero() ? (-Normal) : Units.Vel2D[UnitJ].GetSafeNormal();
							FVector2f Perp(-MoveDirJ.Y, MoveDirJ.X);
							if (FVector2f::DotProduct(Perp, -Delta) < 0.0f)
							{
								Perp = -Perp;
							}
							LateralSlideI = Perp * (Overlap * 0.45f);
						}
					}

					Units.Pos2D[UnitI] -= Normal * (Overlap * WeightI) - LateralSlideI;
					Units.Pos2D[UnitJ] += Normal * (Overlap * WeightJ) + LateralSlideJ;
				}
				else
				{
					// --- Enemy vs Enemy: Hard Frontline Block + Charge Momentum Override ---
					float EnemyYieldI = 0.5f;
					float EnemyYieldJ = 0.5f;
					if (bBracingI && !bBracingJ && EffMassI > EffMassJ * 1.25f)
					{
						// Ground-anchored braced phalanx yields almost zero ground against unbraced attacker
						EnemyYieldI = 0.05f;
						EnemyYieldJ = 0.95f;
					}
					else if (bBracingJ && !bBracingI && EffMassJ > EffMassI * 1.25f)
					{
						EnemyYieldI = 0.95f;
						EnemyYieldJ = 0.05f;
					}
					else
					{
						const float InvMassI = 1.0f / FMath::Max(1.0f, EffMassI);
						const float InvMassJ = 1.0f / FMath::Max(1.0f, EffMassJ);
						const float InvMassSum = InvMassI + InvMassJ;
						EnemyYieldI = InvMassI / InvMassSum;
						EnemyYieldJ = InvMassJ / InvMassSum;
					}

					Units.Pos2D[UnitI] -= Normal * (Overlap * EnemyYieldI);
					Units.Pos2D[UnitJ] += Normal * (Overlap * EnemyYieldJ);

					if (Iter == 0)
					{
						const float ClosingSpeed = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Normal);
						if (ClosingSpeed > 85.0f)
						{
							const float InwardSpeedI = FVector2f::DotProduct(Units.Vel2D[UnitI], Normal);
							const float InwardSpeedJ = FVector2f::DotProduct(Units.Vel2D[UnitJ], -Normal);

							const bool bIAttacker = (InwardSpeedI >= InwardSpeedJ);
							const int32 Attacker = bIAttacker ? UnitI : UnitJ;
							const int32 Defender = bIAttacker ? UnitJ : UnitI;
							const FVector2f AttackNormal = bIAttacker ? Normal : (-Normal);
							const float EffMassAttacker = bIAttacker ? EffMassI : EffMassJ;
							const float EffMassDefender = bIAttacker ? EffMassJ : EffMassI;
							const float AttackerChargeMult = bIAttacker ? ChargeMultI : ChargeMultJ;
							const bool bDefenderBracing = bIAttacker ? bBracingJ : bBracingI;

							bool bDefenderCountersAttacker = false;
							const int32 AttackerSq = Units.SquadIndex[Attacker];
							const int32 DefenderSq = Units.SquadIndex[Defender];
							if (Squads.IsValidIndex(DefenderSq) && Squads.IsValidIndex(AttackerSq))
							{
								const FGameplayTag& AttackerCat = Squads[AttackerSq].TroopCategoryTag;
								if (AttackerCat.IsValid())
								{
									bDefenderCountersAttacker = Squads[DefenderSq].CounterBonusTargets.HasTag(AttackerCat);
								}
							}

							if (bDefenderBracing && (EffMassDefender > EffMassAttacker * 1.25f || bDefenderCountersAttacker))
							{
								// 1. Braced Spear Counter-Stop
								const float InwardVel = FVector2f::DotProduct(Units.Vel2D[Attacker], AttackNormal);
								if (InwardVel > 0.0f)
								{
									Units.Vel2D[Attacker] -= AttackNormal * InwardVel;
								}

								if (Units.StaggerTimer[Attacker] <= 0.05f)
								{
									Units.StaggerTimer[Attacker] = 0.30f;
									const float CounterMult = bDefenderCountersAttacker ? 1.35f : 0.85f;
									const float SpeedFactor = FMath::Clamp(ClosingSpeed / 260.0f, 0.8f, 1.8f);
									ApplyCollisionImpactDamage(Defender, Attacker, Units.AttackDamage[Defender] * CounterMult * SpeedFactor);
								}
							}
							else if ((EffMassAttacker * AttackerChargeMult) > (EffMassDefender * 1.45f))
							{
								// 2. Heavy Cavalry Trample / Knockback
								if (Units.StaggerTimer[Defender] <= 0.05f)
								{
									const float ImpulseSpeed = FMath::Clamp(ClosingSpeed * 1.35f, 300.0f, 620.0f);
									Units.Pos2D[Defender] += AttackNormal * FMath::Min(28.0f, Overlap * 0.65f + 10.0f);
									Units.Vel2D[Defender] = AttackNormal * ImpulseSpeed;
									Units.Vel2D[Attacker] *= 0.86f;
									Units.StaggerTimer[Defender] = 0.55f;

									const float TrampleDamage = Units.AttackDamage[Attacker] * 0.85f * AttackerChargeMult;
									ApplyCollisionImpactDamage(Attacker, Defender, TrampleDamage);

									if (Squads.IsValidIndex(DefenderSq))
									{
										const float InvInitialSize = 1.0f / static_cast<float>(FMath::Max(10, Squads[DefenderSq].InitialCount));
										Squads[DefenderSq].CurrentMorale = FMath::Max(0.0f, Squads[DefenderSq].CurrentMorale - 16.0f * InvInitialSize);
										// Buckling frontline shock pushes unbraced squad's formation anchor back slightly
										const float InvSquadSize = 1.0f / static_cast<float>(FMath::Max(1, Squads[DefenderSq].AliveCount));
										Squads[DefenderSq].TargetAnchorPos2D += AttackNormal * (95.0f * InvSquadSize * 6.0f);
									}
								}
							}
							else
							{
								// Standard hard frontline momentum stop proportional to yield weights
								const float RelVelAlongNormal = FVector2f::DotProduct(Units.Vel2D[UnitI] - Units.Vel2D[UnitJ], Normal);
								if (RelVelAlongNormal > 0.0f)
								{
									Units.Vel2D[UnitI] -= Normal * (RelVelAlongNormal * EnemyYieldI);
									Units.Vel2D[UnitJ] += Normal * (RelVelAlongNormal * EnemyYieldJ);
								}
							}
						}
					}
				}
			}
		}
	}

	// 5. 将主动移动、击退与双向推挤的总位移一次性扫掠，禁止跳过薄墙或禁行格。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}
		FWSFNavTerrainCostProfile Costs;
		FWSFMovementBodySpec Body = GetMovementBody(UnitIdx, Costs);
		const FVector2f Start = Units.PrevPos2D[UnitIdx];
		const FVector2f Delta = Units.Pos2D[UnitIdx] - Start;
		if (!ObstacleField.IsFree(BattleField, Start, Body))
		{
			// 洪水、破冰或热改配表可能令原地失效。退出时仍保留边界、形状和坡度约束。
			Costs.ExternalCellCostPenalties = {};
			if (!ObstacleField.IsFree(BattleField, Start, Body))
			{
				Costs.PaletteTraversalCosts = {};
			}
		}
		const FVector2f Allowed = ObstacleField.ClipMotion(BattleField, Start, Delta, Body);
		Units.Pos2D[UnitIdx] = Start + Allowed;
		if (Allowed != Delta)
		{
			// 只消除指向障碍的速度分量，保留沿墙运动和下一帧的主动转向。
			const FVector2f Blocked = Delta - Allowed;
			const float LenSq = Blocked.SizeSquared();
			if (LenSq > SMALL_NUMBER)
			{
				Units.Vel2D[UnitIdx] -= Blocked * (FMath::Max(0.0f, FVector2f::DotProduct(Units.Vel2D[UnitIdx], Blocked)) / LenSq);
			}
		}
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

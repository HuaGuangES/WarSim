// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


namespace WSFBattleFormationInternal
{
	/** Builds compact rectangular phalanx ranks with Local +X as front rank and Local +Y as right flank. */
	static void BuildCloseLineSlots(int32 TotalSlotsNeeded, float BaseSpacing, TArray<FVector2f>& OutOffsets)
	{
		const float Spacing = 1.0f * BaseSpacing;
		const int32 Cols = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<float>(TotalSlotsNeeded) * 1.8f)));
		const int32 Rows = FMath::DivideAndRoundUp(TotalSlotsNeeded, Cols);
		const float HalfRows = static_cast<float>(Rows - 1) * 0.5f;

		for (int32 SlotIdx = 0; SlotIdx < TotalSlotsNeeded; ++SlotIdx)
		{
			const int32 Row = SlotIdx / Cols;
			const int32 Col = SlotIdx % Cols;
			const int32 ColsInRow = FMath::Min(Cols, TotalSlotsNeeded - Row * Cols);
			const float HalfCols = static_cast<float>(ColsInRow - 1) * 0.5f;

			const float LocalX = (HalfRows - static_cast<float>(Row)) * Spacing;
			const float LocalY = (static_cast<float>(Col) - HalfCols) * Spacing;
			OutOffsets.Add(FVector2f(LocalX, LocalY));
		}
	}

	/** Builds a V-shaped assault chevron tapering backward from the front spearhead (+X) with zeroed X centroid. */
	static void BuildChargeWedgeSlots(int32 TotalSlotsNeeded, float BaseSpacing, TArray<FVector2f>& OutOffsets)
	{
		const float Spacing = 0.95f * BaseSpacing;
		int32 Remaining = TotalSlotsNeeded;
		int32 Row = 0;
		float SumX = 0.0f;

		while (Remaining > 0)
		{
			const int32 RowCapacity = 2 * Row + 1;
			const int32 ColsInRow = FMath::Min(RowCapacity, Remaining);
			const float HalfCols = static_cast<float>(ColsInRow - 1) * 0.5f;

			for (int32 Col = 0; Col < ColsInRow; ++Col)
			{
				const float LateralIndex = static_cast<float>(Col) - HalfCols;
				const float ChevronSweepBack = FMath::Abs(LateralIndex) * 0.32f * Spacing;
				const float RawX = -static_cast<float>(Row) * Spacing - ChevronSweepBack;
				const float LocalY = LateralIndex * Spacing;
				OutOffsets.Add(FVector2f(RawX, LocalY));
				SumX += RawX;
			}

			Remaining -= ColsInRow;
			++Row;
		}

		if (!OutOffsets.IsEmpty())
		{
			// Center X centroid around 0 so formation switches preserve the squad's world anchor position
			const float MeanX = SumX / static_cast<float>(OutOffsets.Num());
			for (FVector2f& Offset : OutOffsets)
			{
				Offset.X -= MeanX;
			}
		}
	}

	/** Builds dispersed, staggered skirmish ranks minimizing AoE & parabolic volley casualties. */
	static void BuildLooseSkirmishSlots(int32 TotalSlotsNeeded, float BaseSpacing, TArray<FVector2f>& OutOffsets)
	{
		const float Spacing = 1.45f * BaseSpacing;
		const int32 Cols = FMath::Max(1, FMath::CeilToInt(FMath::Sqrt(static_cast<float>(TotalSlotsNeeded) * 2.1f)));
		const int32 Rows = FMath::DivideAndRoundUp(TotalSlotsNeeded, Cols);
		const float HalfRows = static_cast<float>(Rows - 1) * 0.5f;

		for (int32 SlotIdx = 0; SlotIdx < TotalSlotsNeeded; ++SlotIdx)
		{
			const int32 Row = SlotIdx / Cols;
			const int32 Col = SlotIdx % Cols;
			const int32 ColsInRow = FMath::Min(Cols, TotalSlotsNeeded - Row * Cols);
			const float HalfCols = static_cast<float>(ColsInRow - 1) * 0.5f;
			const float StaggerY = ((Row & 1) != 0) ? (0.45f * Spacing) : (-0.15f * Spacing);

			const float LocalX = (HalfRows - static_cast<float>(Row)) * (Spacing * 0.92f);
			const float LocalY = (static_cast<float>(Col) - HalfCols) * Spacing + StaggerY;
			OutOffsets.Add(FVector2f(LocalX, LocalY));
		}
	}

	/** Snaps alive squad members directly to their rotated world-space formation slots around AnchorPos. */
	static void SnapAliveMembersToFormationAnchor(
		const FWSFSquadRuntime& Squad,
		FVector2f AnchorPos,
		FVector2f ClampMin,
		FVector2f ClampMax,
		FWSFUnitSoA& Units)
	{
		if (Squad.LocalSlotOffsets.IsEmpty())
		{
			return;
		}

		float SinFacing = 0.0f;
		float CosFacing = 1.0f;
		WSFFloatMath::SinCosRad(Squad.FacingRad, SinFacing, CosFacing);

		const float SafeMaxX = FMath::Max(ClampMin.X, ClampMax.X);
		const float SafeMaxY = FMath::Max(ClampMin.Y, ClampMax.Y);

		for (int32 UnitIdx : Squad.MemberUnitIndices)
		{
			if (!Units.bAlive[UnitIdx])
			{
				continue;
			}

			const int32 SlotIdx = FMath::Clamp(Units.SlotIndexInSquad[UnitIdx], 0, Squad.LocalSlotOffsets.Num() - 1);
			FVector2f MemberPos = AnchorPos
				+ WSFBattleSimInternal::RotateVector2D(Squad.LocalSlotOffsets[SlotIdx], CosFacing, SinFacing);
			// 部署区已留出 80cm，超出部分再按单位实际半径内缩。
			const float Extra = FMath::Max(0.0f, Units.Radius[UnitIdx] - 80.0f);
			const float PadX = FMath::Min(Extra, (SafeMaxX - ClampMin.X) * 0.5f);
			const float PadY = FMath::Min(Extra, (SafeMaxY - ClampMin.Y) * 0.5f);
			MemberPos.X = FMath::Clamp(MemberPos.X, ClampMin.X + PadX, SafeMaxX - PadX);
			MemberPos.Y = FMath::Clamp(MemberPos.Y, ClampMin.Y + PadY, SafeMaxY - PadY);

			Units.Pos2D[UnitIdx] = MemberPos;
			Units.PrevPos2D[UnitIdx] = MemberPos;
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
		}
	}
}

// ============================================================================
// FWSFSquadRuntime Formation Geometry
// ============================================================================

void FWSFSquadRuntime::RebuildFormationSlots()
{
	const int32 ActiveSlots = FMath::Max3(1, AliveCount, InitialCount);
	const int32 TotalSlotsNeeded = FMath::Max(ActiveSlots, MemberUnitIndices.Num());
	LocalSlotOffsets.Reset(TotalSlotsNeeded);

	const float ClampedBaseSpacing = FMath::Max(25.0f, BaseSlotSpacing);

	switch (Formation)
	{
	case EWSFFormationType::CloseLine:
		WSFBattleFormationInternal::BuildCloseLineSlots(TotalSlotsNeeded, ClampedBaseSpacing, LocalSlotOffsets);
		break;

	case EWSFFormationType::ChargeWedge:
		WSFBattleFormationInternal::BuildChargeWedgeSlots(TotalSlotsNeeded, ClampedBaseSpacing, LocalSlotOffsets);
		break;

	case EWSFFormationType::LooseSkirmish:
	default:
		WSFBattleFormationInternal::BuildLooseSkirmishSlots(TotalSlotsNeeded, ClampedBaseSpacing, LocalSlotOffsets);
		break;
	}
}

// ============================================================================
// FWSFBattleSimulation Pre-Battle Deployment & Formation Commands
// ============================================================================

bool FWSFBattleSimulation::SetSquadDeploymentPosition(FWSFSquadId SquadId, FVector2f NewWorldPos2D)
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::EnvironmentSetup)
	{
		return false;
	}

	FWSFSquadRuntime* TargetSquad = nullptr;
	for (FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == SquadId)
		{
			TargetSquad = &Squad;
			break;
		}
	}
	if (TargetSquad == nullptr)
	{
		return false;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(80.0f, 80.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth - 80.0f, WorldHeight - 80.0f);

	// Enforce faction deployment zones (Left: 0..42% width; Right: 58..100% width) so clicking enemy territory is rejected.
	float ZoneMinX = FieldMin.X;
	float ZoneMaxX = FMath::Max(FieldMin.X, FieldMax.X);
	if (TargetSquad->FactionId == LeftFactionId)
	{
		const float LeftBoundaryX = BattleField.Origin2D.X + WorldWidth * 0.42f;
		if (NewWorldPos2D.X > LeftBoundaryX + BattleField.CellSize * 0.5f)
		{
			return false;
		}
		ZoneMaxX = FMath::Clamp(LeftBoundaryX, FieldMin.X, ZoneMaxX);
	}
	else if (TargetSquad->FactionId == RightFactionId)
	{
		const float RightBoundaryX = BattleField.Origin2D.X + WorldWidth * 0.58f;
		if (NewWorldPos2D.X < RightBoundaryX - BattleField.CellSize * 0.5f)
		{
			return false;
		}
		ZoneMinX = FMath::Clamp(RightBoundaryX, FieldMin.X, ZoneMaxX);
	}

	const FVector2f ClampedAnchor(
		FMath::Clamp(NewWorldPos2D.X, ZoneMinX, ZoneMaxX),
		FMath::Clamp(NewWorldPos2D.Y, FieldMin.Y, FMath::Max(FieldMin.Y, FieldMax.Y)));

	if (BattleField.IsValidGrid())
	{
		const FIntPoint TargetCellCoord = BattleField.WorldToCell(ClampedAnchor);
		if (BattleField.IsValidCell(TargetCellCoord) && IsCellBlockedForGround(TargetCellCoord.X, TargetCellCoord.Y))
		{
			return false;
		}
	}

	TargetSquad->AnchorPos2D = ClampedAnchor;
	TargetSquad->TargetAnchorPos2D = ClampedAnchor;
	TargetSquad->RebuildFormationSlots();

	WSFBattleFormationInternal::SnapAliveMembersToFormationAnchor(
		*TargetSquad,
		ClampedAnchor,
		FieldMin,
		FieldMax,
		Units);

	SpatialHash.Rebuild(Units.Pos2D);
	return true;
}

bool FWSFBattleSimulation::SetSquadFormation(FWSFSquadId SquadId, EWSFFormationType NewFormation)
{
	if (CurrentPhase == EWSFBattlePhase::None || CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return false;
	}

	FWSFSquadRuntime* TargetSquad = nullptr;
	for (FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.SquadId == SquadId)
		{
			TargetSquad = &Squad;
			break;
		}
	}
	if (TargetSquad == nullptr || TargetSquad->bIsRouting || TargetSquad->AliveCount <= 0)
	{
		return false;
	}

	TargetSquad->Formation = NewFormation;

	// Compact alive member slot indices so ranks stay contiguous after casualties
	int32 CompactSlot = 0;
	for (int32 UnitIdx : TargetSquad->MemberUnitIndices)
	{
		if (Units.bAlive[UnitIdx])
		{
			Units.SlotIndexInSquad[UnitIdx] = CompactSlot++;
		}
	}
	TargetSquad->AliveCount = CompactSlot;
	TargetSquad->RebuildFormationSlots();

	// Snap immediately in-place around current AnchorPos2D during PreBattleDeployment without rejecting custom scenario coordinates
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment || CurrentPhase == EWSFBattlePhase::EnvironmentSetup)
	{
		const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
		const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
		const FVector2f FieldMin = BattleField.Origin2D + FVector2f(80.0f, 80.0f);
		const FVector2f FieldMax = BattleField.Origin2D + FVector2f(
			FMath::Max(80.0f, WorldWidth - 80.0f),
			FMath::Max(80.0f, WorldHeight - 80.0f));

		WSFBattleFormationInternal::SnapAliveMembersToFormationAnchor(
			*TargetSquad,
			TargetSquad->AnchorPos2D,
			FieldMin,
			FieldMax,
			Units);

		SpatialHash.Rebuild(Units.Pos2D);
	}

	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

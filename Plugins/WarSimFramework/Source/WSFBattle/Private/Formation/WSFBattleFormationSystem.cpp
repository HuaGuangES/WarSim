// Copyright WarSim Team. All Rights Reserved.

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT


namespace WSFBattleFormationInternal
{
	/** 紧密方阵，以局部 +X 为前方，+Y 为右翼。 */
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

	/** 锋矢阵从 +X 方向的尖端逐排展开，沿纵轴校正重心。 */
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
			// 令纵向偏移均值为零，确保变阵时军团锚点保持不动。
			const float MeanX = SumX / static_cast<float>(OutOffsets.Num());
			for (FVector2f& Offset : OutOffsets)
			{
				Offset.X -= MeanX;
			}
		}
	}

	/** 疏阵交错展开，降低范围攻击及抛射齐射的覆盖率。 */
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

}

// ============================================================================
// 军团阵型几何
// ============================================================================

void FWSFSquadRuntime::RebuildFormationSlots()
{
	const int32 ActiveSlots = FMath::Max3(1, AliveCount, InitialCount);
	const int32 TotalSlotsNeeded = FMath::Max(ActiveSlots, MemberUnitIndices.Num());
	LocalSlotOffsets.Reset(TotalSlotsNeeded);

	const float ClampedBaseSpacing = FMath::Max(10.0f, BaseSlotSpacing);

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
// 战前部署与战中变阵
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

	// 按阵营限制锚点部署区，左方为战场宽度的 0 至 42%，右方为 58% 至 100%。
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

	return TryDeploySquad(*TargetSquad, ClampedAnchor, TargetSquad->Formation);
}

bool FWSFBattleSimulation::TryDeploySquad(FWSFSquadRuntime& Squad, FVector2f Anchor, EWSFFormationType Formation)
{
	if (!BattleField.IsValidGrid())
	{
		return false;
	}

	// 战前指令频率低，先在副本中生成完整候选阵型。即使末位成员受阻，也不能留下已移动的前排。
	FWSFSquadRuntime Candidate = Squad;
	Candidate.Formation = Formation;
	Candidate.AnchorPos2D = Anchor;
	Candidate.TargetAnchorPos2D = Anchor;
	Candidate.RebuildFormationSlots();

	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	WSFFloatMath::SinCosRad(Candidate.FacingRad, SinFacing, CosFacing);
	const FVector2f WorldSize(BattleField.GridWidth * BattleField.CellSize, BattleField.GridHeight * BattleField.CellSize);
	TArray<FVector2f> Positions;
	Positions.Reserve(Candidate.MemberUnitIndices.Num());

	// 战前允许修改地形和水深，不能依赖开战后才刷新的流场。按移动阶段的同一规格检查圆盘、坡度和禁行格。
	RefreshNavigationCosts();
	EnvironmentSimulator.RefreshHazardCosts(BattleField);
	for (int32 UnitIdx : Candidate.MemberUnitIndices)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		FWSFNavTerrainCostProfile Costs;
		const FWSFMovementBodySpec Body = GetMovementBody(UnitIdx, Costs);
		const FVector2f Offset = Candidate.LocalSlotOffsets[Positions.Num()];
		FVector2f Pos = Anchor + WSFBattleSimInternal::RotateVector2D(Offset, CosFacing, SinFacing);
		// 保留原有的 80 厘米部署边距，大体型单位额外内缩。战场过小时由 IsFree 拒绝越界圆盘。
		const float Margin = FMath::Max(80.0f, Body.Radius);
		const FVector2f MinPos = BattleField.Origin2D + FVector2f(Margin, Margin);
		const FVector2f MaxPos = BattleField.Origin2D + WorldSize - FVector2f(Margin, Margin);
		Pos.X = FMath::Clamp(Pos.X, MinPos.X, FMath::Max(MinPos.X, MaxPos.X));
		Pos.Y = FMath::Clamp(Pos.Y, MinPos.Y, FMath::Max(MinPos.Y, MaxPos.Y));
		if (!ObstacleField.IsFree(BattleField, Pos, Body))
		{
			return false;
		}
		Positions.Add(Pos);
	}

	// 通过校验后按同一成员顺序一次提交，前后帧位置同步，避免布阵瞬移产生虚假速度。
	Candidate.AliveCount = Positions.Num();
	Squad = MoveTemp(Candidate);
	int32 Slot = 0;
	for (int32 UnitIdx : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[UnitIdx])
		{
			Units.SlotIndexInSquad[UnitIdx] = Slot;
			Units.Pos2D[UnitIdx] = Positions[Slot];
			Units.PrevPos2D[UnitIdx] = Positions[Slot];
			Units.Vel2D[UnitIdx] = FVector2f::ZeroVector;
			++Slot;
		}
	}
	SpatialHash.RebuildWithRadii(Units.Pos2D, Units.Radius);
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

	// 战前变阵沿用场景锚点，不重复套用玩家拖动时的阵营部署区限制。
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment || CurrentPhase == EWSFBattlePhase::EnvironmentSetup)
	{
		return TryDeploySquad(*TargetSquad, TargetSquad->AnchorPos2D, NewFormation);
	}

	TargetSquad->Formation = NewFormation;

	// 战中仅压紧存活成员的槽位编号，由移动系统逐步归位。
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
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

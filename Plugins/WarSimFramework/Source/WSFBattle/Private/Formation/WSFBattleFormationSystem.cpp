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
			}

			Remaining -= ColsInRow;
			++Row;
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

void FWSFSquadRuntime::RebuildFormationSlots()
{
	const int32 TotalSlotsNeeded = FMath::Max(0, AliveCount);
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

	// 末排未满及疏阵交错都会偏移实际重心。以存活槽位的均值为原点，单兵始终落在锚点。
	if (!LocalSlotOffsets.IsEmpty())
	{
		FVector2f Sum = FVector2f::ZeroVector;
		for (const FVector2f& Offset : LocalSlotOffsets)
		{
			Sum += Offset;
		}
		const FVector2f Mean = Sum / static_cast<float>(LocalSlotOffsets.Num());
		for (FVector2f& Offset : LocalSlotOffsets)
		{
			Offset -= Mean;
		}
	}
}

bool FWSFBattleSimulation::PrepareInitialSlots(const FWSFBattleField25D& Field, const FWSFSquadSpawnSnapshot& Snapshot,
	const FWSFTroopTableRow& Row, TArray<FVector2f>& OutOffsets)
{
	if (!Field.IsValidGrid() || Field.Origin2D.ContainsNaN() || !FMath::IsFinite(Field.CellSize)
		|| Snapshot.InitialFormation > EWSFFormationType::LooseSkirmish)
	{
		return false;
	}

	// 兵种参数与正式入场使用同一套导表修正。先排除场地面积连所有圆盘都容不下的编制，再分配槽位。
	auto Troop = Row;
	Troop.NormalizeParameters();
	const float Radius = Troop.CollisionRadius;
	const FVector2f Size(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize);
	if (Size.ContainsNaN() || static_cast<double>(Radius) * Radius * UE_DOUBLE_PI * Snapshot.InitialSoldierCount
		> static_cast<double>(Size.X) * Size.Y)
	{
		return false;
	}
	const FVector2f Min = Field.Origin2D + FVector2f(Radius, Radius);
	const FVector2f Max = Field.Origin2D + Size - FVector2f(Radius, Radius);
	float Sin, Cos;
	WSFFloatMath::SinCosRad(FMath::DegreesToRadians(Snapshot.InitialFacingYaw), Sin, Cos);
	FWSFSquadRuntime Candidate;
	Candidate.AliveCount = Snapshot.InitialSoldierCount;
	Candidate.Formation = Snapshot.InitialFormation;
	Candidate.BaseSlotSpacing = Troop.FormationSlotSpacing;
	Candidate.RebuildFormationSlots();
	for (const FVector2f& Offset : Candidate.LocalSlotOffsets)
	{
		const FVector2f Pos = Snapshot.DeployOffset2D + WSFBattleSimInternal::RotateVector2D(Offset, Cos, Sin);
		if (Pos.ContainsNaN() || Pos.X < Min.X || Pos.Y < Min.Y || Pos.X > Max.X || Pos.Y > Max.Y)
		{
			return false;
		}
	}
	OutOffsets = MoveTemp(Candidate.LocalSlotOffsets);
	return true;
}

void FWSFBattleSimulation::RefreshDeploymentSlots(FWSFSquadRuntime& Squad)
{
	if (Squad.LocalSlotOffsets.Num() == Squad.AliveCount)
	{
		return;
	}

	// 编制索引供结算追溯，不能移除死者。战前减员只更新存活者的连续槽号、重心和目标阵型。
	FVector2f Sum = FVector2f::ZeroVector;
	int32 Slot = 0;
	for (int32 Index : Squad.MemberUnitIndices)
	{
		if (Units.bAlive[Index])
		{
			// 战术编组由 RebuildTacticalSlots 依据旧槽号补缺，提前按名册编号会抹掉已经匹配好的队形。
			if (Squad.TacticalGroup == INDEX_NONE)
			{
				Units.SlotIndexInSquad[Index] = Slot;
			}
			++Slot;
			Sum += Units.Pos2D[Index];
		}
		else if (Squad.TacticalGroup == INDEX_NONE)
		{
			Units.SlotIndexInSquad[Index] = INDEX_NONE;
		}
	}
	if (Slot > 0)
	{
		Squad.AnchorPos2D = Sum / static_cast<float>(Slot);
		if (!GetSquadMarch(Squad.SquadId))
		{
			Squad.TargetAnchorPos2D = Squad.AnchorPos2D;
		}
	}
	Squad.AliveCount = Slot;
	if (Squad.TacticalGroup != INDEX_NONE)
	{
		RebuildTacticalSlots(Squad);
	}
	else
	{
		Squad.RebuildFormationSlots();
	}
	++Squad.DeploymentRevision;
}

bool FWSFBattleSimulation::SetSquadDeploymentPosition(FWSFSquadId SquadId, FVector2f NewWorldPos2D)
{
	if (NewWorldPos2D.ContainsNaN()
		|| (CurrentPhase != EWSFBattlePhase::PreBattleDeployment && CurrentPhase != EWSFBattlePhase::EnvironmentSetup))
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
	if (TargetSquad == nullptr || TargetSquad->TacticalGroup != INDEX_NONE)
	{
		return false;
	}

	const float WorldWidth = static_cast<float>(BattleField.GridWidth) * BattleField.CellSize;
	const float WorldHeight = static_cast<float>(BattleField.GridHeight) * BattleField.CellSize;
	const FVector2f FieldMin = BattleField.Origin2D + FVector2f(80.0f, 80.0f);
	const FVector2f FieldMax = BattleField.Origin2D + FVector2f(WorldWidth - 80.0f, WorldHeight - 80.0f);

	// 以本阵营来路所在边为基准，允许布阵到场地纵深的 42%。未配置时按原来的左右边。
	const auto Forward = AdvanceAxis(TargetSquad->FactionId == LeftFactionId);
	const int32 Axis = Forward.Y != 0.f ? 1 : 0;
	const float Span = Axis ? WorldHeight : WorldWidth;
	const float Limit = BattleField.Origin2D[Axis] + Span * (Forward[Axis] > 0.f ? .42f : .58f);
	if (Forward[Axis] > 0.f ? NewWorldPos2D[Axis] > Limit + BattleField.CellSize * .5f
		: NewWorldPos2D[Axis] < Limit - BattleField.CellSize * .5f)
	{
		return false;
	}
	FVector2f ZoneMin = FieldMin;
	FVector2f ZoneMax(FMath::Max(FieldMin.X, FieldMax.X), FMath::Max(FieldMin.Y, FieldMax.Y));
	if (Forward[Axis] > 0.f)
	{
		ZoneMax[Axis] = FMath::Clamp(Limit, FieldMin[Axis], ZoneMax[Axis]);
	}
	else
	{
		ZoneMin[Axis] = FMath::Clamp(Limit, FieldMin[Axis], ZoneMax[Axis]);
	}

	const FVector2f ClampedAnchor(
		FMath::Clamp(NewWorldPos2D.X, ZoneMin.X, ZoneMax.X),
		FMath::Clamp(NewWorldPos2D.Y, ZoneMin.Y, ZoneMax.Y));

	if (BattleField.IsValidGrid())
	{
		const FIntPoint TargetCellCoord = BattleField.WorldToCell(ClampedAnchor);
		if (BattleField.IsValidCell(TargetCellCoord) && IsCellBlockedForGround(TargetCellCoord.X, TargetCellCoord.Y))
		{
			return false;
		}
	}

	if (!TryDeploySquad(*TargetSquad, ClampedAnchor, TargetSquad->Formation))
	{
		return false;
	}
	// 只有整队部署成功才撤销原令，避免一次无效拖拽打断行军。
	CancelSquadMarch(SquadId);
	return true;
}

bool FWSFBattleSimulation::HasSlotOverlap(const TArray<FVector2f>& Positions, float Radius)
{
	// 仅在增援和变阵时扫描候选槽位。按横坐标排序后，只需比较横向间隔不足一个直径的邻位。
	if (Positions.Num() < 2)
	{
		return false;
	}
	TArray<FVector2f> Sorted = Positions;
	Sorted.Sort([](const FVector2f& A, const FVector2f& B)
	{
		return A.X < B.X;
	});
	const float Diameter = Radius * 2.0f;
	for (int32 I = 0; I < Sorted.Num(); ++I)
	{
		for (int32 J = I + 1; J < Sorted.Num() && Sorted[J].X - Sorted[I].X < Diameter; ++J)
		{
			if (FVector2f::DistSquared(Sorted[I], Sorted[J]) < FMath::Square(Diameter))
			{
				return true;
			}
		}
	}
	return false;
}

bool FWSFBattleSimulation::CanOccupySlot(FVector2f Position, const FWSFMovementBodySpec& Body, int32 MovingSquad)
{
	if (Position.ContainsNaN() || !ObstacleField.IsFree(BattleField, Position, Body))
	{
		return false;
	}

	// 原队员将整体迁走。增援没有旧队伍，不能将同为 INDEX_NONE 的武将一并忽略。
	QueryNeighborScratch.Reset();
	SpatialHash.QueryOverlappingDiscs(Position, Body.Radius, Units.Pos2D, Units.Radius, QueryNeighborScratch);
	for (int32 Other : QueryNeighborScratch)
	{
		if (Units.bAlive[Other] && (MovingSquad == INDEX_NONE || Units.SquadIndex[Other] != MovingSquad)
			&& FVector2f::DistSquared(Position, Units.Pos2D[Other]) < FMath::Square(Body.Radius + Units.Radius[Other]))
		{
			return false;
		}
	}
	return true;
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
	Candidate.AliveCount = 0;
	for (int32 UnitIdx : Squad.MemberUnitIndices)
	{
		Candidate.AliveCount += Units.bAlive[UnitIdx] ? 1 : 0;
	}
	if (Candidate.AliveCount == 0)
	{
		return false;
	}
	Candidate.RebuildFormationSlots();

	// 将每名成员允许的锚点矩形取交集，再整体平移。逐人钳制会使贴边的槽位重叠。
	float SinFacing = 0.0f;
	float CosFacing = 1.0f;
	WSFFloatMath::SinCosRad(Candidate.FacingRad, SinFacing, CosFacing);
	const FVector2f WorldSize(BattleField.GridWidth * BattleField.CellSize, BattleField.GridHeight * BattleField.CellSize);
	FVector2f Lower = BattleField.Origin2D;
	FVector2f Upper = Lower + WorldSize;
	TArray<FVector2f> Positions;
	Positions.Reserve(Candidate.AliveCount);
	int32 MovingSquad = INDEX_NONE;
	for (int32 UnitIdx : Candidate.MemberUnitIndices)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}
		MovingSquad = Units.SquadIndex[UnitIdx];
		const auto Offset = WSFBattleSimInternal::RotateVector2D(
			Candidate.LocalSlotOffsets[Positions.Num()], CosFacing, SinFacing);
		const float Margin = FMath::Max(80.0f, Units.Radius[UnitIdx]);
		const FVector2f MinPos = BattleField.Origin2D + FVector2f(Margin, Margin) - Offset;
		const FVector2f MaxPos = BattleField.Origin2D + WorldSize - FVector2f(Margin, Margin) - Offset;
		Lower.X = FMath::Max(Lower.X, MinPos.X);
		Lower.Y = FMath::Max(Lower.Y, MinPos.Y);
		Upper.X = FMath::Min(Upper.X, MaxPos.X);
		Upper.Y = FMath::Min(Upper.Y, MaxPos.Y);
		Positions.Add(Offset);
	}
	// 贴边修正也受部署区约束。场景预设在区外的队伍可原地变阵，但不能借此进一步前移。
	const auto Forward = AdvanceAxis(Candidate.FactionId == LeftFactionId);
	const int32 Axis = Forward.Y != 0.f ? 1 : 0;
	if (Forward[Axis] > 0.f)
	{
		Upper[Axis] = FMath::Min(Upper[Axis], FMath::Max(Anchor[Axis], BattleField.Origin2D[Axis] + WorldSize[Axis] * .42f));
	}
	else
	{
		Lower[Axis] = FMath::Max(Lower[Axis], FMath::Min(Anchor[Axis], BattleField.Origin2D[Axis] + WorldSize[Axis] * .58f));
	}
	if (Lower.X > Upper.X || Lower.Y > Upper.Y)
	{
		return false;
	}
	Anchor.X = FMath::Clamp(Anchor.X, Lower.X, Upper.X);
	Anchor.Y = FMath::Clamp(Anchor.Y, Lower.Y, Upper.Y);
	Candidate.AnchorPos2D = Anchor;
	Candidate.TargetAnchorPos2D = Anchor;

	RefreshNavigationCosts();
	EnvironmentSimulator.RefreshHazardCosts(BattleField);
	int32 NextSlot = 0;
	for (int32 UnitIdx : Candidate.MemberUnitIndices)
	{
		if (Units.bAlive[UnitIdx])
		{
			FWSFNavTerrainCostProfile Costs;
			const FWSFMovementBodySpec Body = GetMovementBody(UnitIdx, Costs);
			FVector2f& Pos = Positions[NextSlot++];
			Pos += Anchor;
			if (!CanOccupySlot(Pos, Body, MovingSquad))
			{
				return false;
			}
		}
	}

	if (HasSlotOverlap(Positions, Units.Radius[Candidate.MemberUnitIndices[0]]))
	{
		return false;
	}

	// 通过校验后按同一成员顺序一次提交，前后帧位置同步，避免布阵瞬移产生虚假速度。
	++Candidate.DeploymentRevision;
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
			Units.AnimState[UnitIdx] = Squad.bIsBracing ? EWSFUnitAnimState::Brace : EWSFUnitAnimState::Idle;
			++Slot;
		}
	}
	SpatialHash.RebuildWithActiveRadii(Units.Pos2D, Units.Radius, Units.bAlive);
	// 暂停时没有下一逻辑步，提交位置的同时刷新光源和双方视野。
	RefreshVisibility();
	bFlowFieldsDirty = true;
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
	if (TargetSquad == nullptr || TargetSquad->TacticalGroup != INDEX_NONE || TargetSquad->bIsRouting || TargetSquad->AliveCount <= 0)
	{
		return false;
	}

	// 战前变阵沿用场景锚点，不重复套用玩家拖动时的阵营部署区限制。
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment || CurrentPhase == EWSFBattlePhase::EnvironmentSetup)
	{
		if (!TryDeploySquad(*TargetSquad, TargetSquad->AnchorPos2D, NewFormation))
		{
			return false;
		}
		// 变阵保留集结意图。以新槽位重算并即时刷新暂停中的调试快照。
		if (const auto* March = GetSquadMarch(SquadId))
		{
			TargetSquad->TargetAnchorPos2D = March->GetGoal();
			RefreshDeploymentMarches();
		}
		return true;
	}

	// 战中只校验目标阵型的内部间距，外部障碍由逐帧移动裁剪处理。
	FWSFSquadRuntime Candidate = *TargetSquad;
	Candidate.Formation = NewFormation;
	Candidate.RebuildFormationSlots();
	if (HasSlotOverlap(Candidate.LocalSlotOffsets, Units.Radius[Candidate.MemberUnitIndices[0]]))
	{
		return false;
	}
	TargetSquad->Formation = NewFormation;
	TargetSquad->LocalSlotOffsets = MoveTemp(Candidate.LocalSlotOffsets);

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
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

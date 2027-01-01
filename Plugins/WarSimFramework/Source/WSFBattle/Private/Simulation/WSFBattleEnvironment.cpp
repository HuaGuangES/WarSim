// Copyright WarSim Team. All Rights Reserved.

// 连接环境求解器与战局。反应、地形变化和调试命令在此同步导航与可见性。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#include "Algo/BinarySearch.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::StepEnvironmentAutomata(float EnvDt)
{
	if (!BattleField.IsValidGrid())
	{
		return;
	}

	const float DownwindBoost = ActiveRuleConfig ? ActiveRuleConfig->DownwindFireSpreadBoost : 2.5f;
	const uint64 PreviousCover = EnvironmentSimulator.GetGroundCoverRevision();
	const FWSFEnvironmentStepResult StepResult = EnvironmentSimulator.Step5Hz(
		BattleField,
		Environment,
		TerrainPalette,
		EnvironmentRandomStream,
		DownwindBoost);

	if (StepResult.bVisualChanged)
	{
		++TerrainRenderRevision;
	}
	if (StepResult.bTopologyChanged)
	{
		bFlowFieldsDirty = true;
	}

	if (!CombustibleObstacles.IsEmpty() && PreviousCover != EnvironmentSimulator.GetGroundCoverRevision())
	{
		// 水淹、蒸汽和短暂起火不清除实体。只有首次成为焦土才清除格内仍存活的可燃障碍。
		TArray<FWSFObstacleId, TInlineAllocator<32>> Burned;
		int32 Kept = 0;
		for (const auto Handle : CombustibleObstacles)
		{
			const auto* Shape = ObstacleField.FindObstacle(Handle);
			if (!Shape) { continue; }
			const FIntPoint Cell = BattleField.WorldToCell(Shape->Center2D);
			if (BattleField.IsValidCell(Cell) && GetCellElement(Cell).bScorchedInert)
			{
				Burned.Add(Handle);
			}
			else
			{
				CombustibleObstacles[Kept++] = Handle;
			}
		}
		CombustibleObstacles.SetNum(Kept, EAllowShrinking::No);
		if (ObstacleField.RemoveObstacles(BattleField, Burned))
		{
			bFlowFieldsDirty = true;
		}
	}

	// 周期灼烧与即时反应共用环境伤亡结算。灼烧沿用每队至少十人的士气折算基数。
	const float EnvStepScale = EnvDt / WSFBattleSimInternal::EnvAutomataIntervalSeconds;

	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}

		const FIntPoint UnitCell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
		if (!BattleField.IsValidCell(UnitCell))
		{
			continue;
		}

		const FWSFCellElementState& CellElem = GetCellElement(UnitCell);
		if (CellElem.ElementIndex == static_cast<uint8>(EWSFBuiltinElementType::Fire)
			&& CellElem.RemainingTicks > 0)
		{
			const float IntensityRatio = static_cast<float>(CellElem.Intensity) / 255.0f;
			const float BurnDamage = (3.5f + 2.5f * IntensityRatio) * EnvStepScale;
			const int32 SqIdx = Units.SquadIndex[UnitIdx];
			const float Scale = Squads.IsValidIndex(SqIdx) ? 1.0f / FMath::Max(10, Squads[SqIdx].InitialCount) : 0.0f;
			ApplyEnvironmentImpact(UnitIdx, BurnDamage, 0.95f * EnvStepScale * Scale);
		}
	}
}

void FWSFBattleSimulation::ResolveReactionEvents()
{
	if (ReactionEvents.IsEmpty())
	{
		return;
	}

	// 反应可在移动前后触发，直接读取当前位置，不依赖上一帧空间哈希。
	// 单位按稳定下标结算；友军和敌军共用地表规则，队伍士气按受影响人数占初始编制的比例扣减。
	for (int32 UnitIdx = 0; UnitIdx < Units.NumUnits; ++UnitIdx)
	{
		if (!Units.bAlive[UnitIdx])
		{
			continue;
		}
		const FIntPoint Cell = BattleField.WorldToCell(Units.Pos2D[UnitIdx]);
		if (!BattleField.IsValidCell(Cell))
		{
			continue;
		}
		const int32 Index = BattleField.GetCellIndex(Cell.X, Cell.Y);
		const int32 Slot = Algo::LowerBoundBy(ReactionEvents, Index, &FWSFElementReactionEvent::CellIndex);
		if (ReactionEvents.IsValidIndex(Slot) && ReactionEvents[Slot].CellIndex == Index)
		{
			const FWSFElementReactionEvent& Event = ReactionEvents[Slot];
			const int32 SqIdx = Units.SquadIndex[UnitIdx];
			const int32 Count = Squads.IsValidIndex(SqIdx) ? FMath::Max(1, Squads[SqIdx].InitialCount) : 1;
			ApplyEnvironmentImpact(UnitIdx, Event.InstantDamage, Event.MoraleShock / Count);
		}
	}
	ReactionEvents.Reset();
}

void FWSFBattleSimulation::ApplyEnvironmentImpact(int32 UnitIdx, float Damage, float MoraleLoss)
{
	const int32 SqIdx = Units.SquadIndex[UnitIdx];
	if (Squads.IsValidIndex(SqIdx))
	{
		Squads[SqIdx].CurrentMorale = FMath::Max(0.0f, Squads[SqIdx].CurrentMorale - MoraleLoss);
	}
	if (Damage <= 0.0f)
	{
		return;
	}
	Units.Health[UnitIdx] -= Damage;
	Units.HitFlashTimer[UnitIdx] = FMath::Max(Units.HitFlashTimer[UnitIdx], 0.14f);
	if (Units.Health[UnitIdx] <= 0.0f)
	{
		ResolveUnitDeath(UnitIdx, 1.0f);
	}
}

void FWSFBattleSimulation::SandboxSetTimeOfDayNormalized(float NewTimeOfDayNormalized)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	Environment.FixedTimeOfDayNormalized = WSFTimeOfDayNormalized::WrapNormalized(NewTimeOfDayNormalized);
	// 切换时辰时重算当前天气对应的视距，不改写调试面板手动指定的风力、温度和湿度。
	FWSFBattleEnvironmentState Preview = Environment;
	Preview.GlobalVisionMultiplier = Preview.IsNightBattle() ? 0.45f : 1.0f;
	FWSFWeatherSystem::ApplyWeatherTagTransition(Preview, Environment.WeatherTag);
	Environment.GlobalVisionMultiplier = Preview.GlobalVisionMultiplier;
	RefreshVisibility();
}

void FWSFBattleSimulation::SandboxSetWeatherAndWind(
	FGameplayTag WeatherTag,
	FVector2f WindDir,
	float WindStrength,
	float Wetness,
	float Coldness)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	FWSFWeatherSystem::ApplyWeatherTagTransition(Environment, WeatherTag);
	Environment.WindDirection = WindDir.IsNearlyZero() ? FVector2f(1.0f, 0.0f) : WindDir.GetSafeNormal();
	Environment.WindStrength = FMath::Clamp(WindStrength, 0.0f, 1.0f);
	Environment.AmbientWetness = FMath::Clamp(Wetness, 0.0f, 1.0f);
	Environment.AmbientColdness = FMath::Clamp(Coldness, 0.0f, 1.0f);
	RefreshVisibility();
}

void FWSFBattleSimulation::ApplySurfaceElementCircle(
	FVector2f Center2D,
	float Radius,
	EWSFBuiltinElementType Element,
	int32 DurationTicks,
	FGameplayTag SourceTag)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	if (!EnvironmentSimulator.Toggles.bEnableElements)
	{
		return;
	}

	EnvironmentSimulator.EnsureSized(BattleField.GetNumCells());
	ReactionEvents.Reset();
	if (EnvironmentSimulator.ElementalSolver.ApplySurfaceElementCircle(
		BattleField,
		EnvironmentSimulator.GetWaterDepthCells(),
		EnvironmentSimulator.GetElementCellsMutable(),
		Center2D,
		Radius,
		Element,
		DurationTicks,
		ReactionMatrix,
		TerrainPalette,
		EnvironmentSimulator.GetElementalStepParams(), &ReactionEvents, SourceTag, EnvironmentSimulator.GetGroundCoverCells()))
	{
		// 先结算本次地表反应再刷新通行代价，逻辑步外的操作还需立即更新视野。
		ResolveReactionEvents();
		EnvironmentSimulator.RefreshHazardCosts(BattleField);
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
		if (!bInFixedTick)
		{
			RefreshVisibility();
		}
	}
}

void FWSFBattleSimulation::SynchronizeTerrainGeometry()
{
	if (!bTerrainGeometryDirty) { return; }
	// 外部批量改号必须同时退出原配方，防止导航、火焰和战斗继续查旧的混合值。
	// 普通爆坑只改格高，不需要额外扫描；纯图也无需维护任何附加数组。
	if (bCheckSurfaceChanges)
	{
		bCheckSurfaceChanges = false;
		for (int32 I = 0; I < BattleField.Cells.Num(); ++I)
		{
			const auto* Recipe = BattleField.SurfaceRecipe(I);
			auto& Cell = BattleField.Cells[I];
			if (Recipe && Cell.TerrainPaletteIndex != Recipe->Slots[0])
			{
				BattleField.SurfaceKeys[I] = Cell.TerrainPaletteIndex;
				Cell.SurfaceMode = 2;
			}
		}
	}
	// 屏障保留全部正高差，查询时才按兵种与地表抓地力判断能否通过。贴地障碍在同一次重建中重新采高。
	ObstacleField.RebuildFromField(BattleField, /*MinSlopeBarrierHeightStep=*/0.0f);
	bTerrainGeometryDirty = false;
}

void FWSFBattleSimulation::DeformTerrainCircle(FVector2f Center2D, float Radius, float HeightDelta)
{
	DeformTerrainCircles(MakeArrayView(&Center2D, 1), Radius, HeightDelta);
}

bool FWSFBattleSimulation::DeformTerrainCircles(TConstArrayView<FVector2f> Centers, float Radius, float HeightDelta)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement || !EnvironmentSimulator.Toggles.bEnableTerrainDeform
		|| !FMath::IsFinite(Radius) || !FMath::IsFinite(HeightDelta) || Radius <= 0.0f)
	{
		return false;
	}
	for (const auto& Center : Centers)
	{
		if (Center.ContainsNaN()) { return false; }
	}
	// 按顺序累计重叠区域。即使前面的落点已生效，也要继续处理剩余落点。
	bool bChanged = false;
	for (const auto& Center : Centers)
	{
		bChanged |= EnvironmentSimulator.TerrainDeformSolver.ApplyCraterOrMound(BattleField, Center, Radius, HeightDelta);
	}
	if (bChanged)
	{
		// 高度改变会影响相邻格的坡度屏障，导航与表现必须使用同一份新地形。
		bTerrainGeometryDirty = true;
		SynchronizeTerrainGeometry();
		++TerrainRenderRevision;
		++GroundHeightRevision;
		bFlowFieldsDirty = true;
	}
	return bChanged;
}

void FWSFBattleSimulation::BreachObstacleRect(FVector2f WorldMin, FVector2f WorldMax)
{
	if (CurrentPhase == EWSFBattlePhase::Settlement)
	{
		return;
	}
	if (!EnvironmentSimulator.Toggles.bEnableTerrainDeform)
	{
		return;
	}

	const FVector2f ActualMin(FMath::Min(WorldMin.X, WorldMax.X), FMath::Min(WorldMin.Y, WorldMax.Y));
	const FVector2f ActualMax(FMath::Max(WorldMin.X, WorldMax.X), FMath::Max(WorldMin.Y, WorldMax.Y));

	bool bAnyChanged = EnvironmentSimulator.SetWaterDamRect(BattleField, ActualMin, ActualMax, false);

	// 清除与决堤/破障矩形重叠且带有战局可破坏通道位（Custom0）的三维形状障碍
	TArray<FWSFObstacleId, TInlineAllocator<16>> ShapesToRemove;
	ObstacleField.ForEachObstacle([&](FWSFObstacleId Handle, const FWSFObstacleShape25D& Shape)
	{
		if (!Shape.bEnabled)
		{
			return;
		}
		if ((Shape.CollisionLayerMask & WSFBattleSimInternal::DestructibleObstacleLayerBit) == 0)
		{
			return;
		}
		FVector2f ShapeMin, ShapeMax;
		Shape.ComputeWorldAABB2D(ShapeMin, ShapeMax);
		if (ShapeMax.X >= ActualMin.X && ShapeMin.X <= ActualMax.X
			&& ShapeMax.Y >= ActualMin.Y && ShapeMin.Y <= ActualMax.Y)
		{
			ShapesToRemove.Add(Handle);
		}
	});

	bAnyChanged |= ObstacleField.RemoveObstacles(BattleField, ShapesToRemove) != 0;

	if (bAnyChanged)
	{
		++TerrainRenderRevision;
		bFlowFieldsDirty = true;
	}
}

bool FWSFBattleSimulation::IsCellBlockedForGround(int32 CellX, int32 CellY) const
{
	if (!BattleField.IsValidCell(CellX, CellY))
	{
		return true;
	}

	const int32 CellIdx = BattleField.GetCellIndex(CellX, CellY);
	const FWSFCellElementState& Elem = EnvironmentSimulator.GetCellElement(CellIdx);
	if (Elem.HasHydraulicStructure())
	{
		return true;
	}
	if (EnvironmentSimulator.IsCellDeepLiquidWater(CellIdx))
	{
		return true;
	}
	if (ObstacleField.IsCellCenterBlockedByShapes(
		BattleField, CellX, CellY, 0.0f, 0.0f, 180.0f, WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement)))
	{
		return true;
	}
	return false;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

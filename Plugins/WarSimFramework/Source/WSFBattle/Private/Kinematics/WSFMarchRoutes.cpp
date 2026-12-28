// Copyright WarSim Team. All Rights Reserved.

// 按脏标记更新路线。并行阶段只处理独立路径，完成后按原名单顺序提交。
#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Simulation/WSFBattleSimulationInternal.h"
#if WITH_DEV_AUTOMATION_TESTS
#include "ProfilingDebugging/ScopedTimers.h"
#endif
#include "Async/ParallelFor.h"
#include "Terrain/WSFTerrainProfile.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

void FWSFBattleSimulation::PrepareMarchNavigation()
{
	if (bDeploymentTerrainDirty)
	{
		// 高度场的可写入口允许直接修改格高或地表索引。批量编辑完成后再重建屏障和净空缓存。
		ObstacleField.RebuildFromField(BattleField, 0.0f);
		bDeploymentTerrainDirty = false;
	}
	if (EnvironmentSimulator.AreHazardCostsDirty())
	{
		EnvironmentSimulator.RefreshHazardCosts(BattleField);
	}

	RefreshNavigationCosts(false);
}

bool FWSFBattleSimulation::IsMarchRouteDirty(const FWSFSquadMarch& March) const
{
	return bDeploymentTerrainDirty || EnvironmentSimulator.AreHazardCostsDirty()
		|| March.GeometryRevision != ObstacleField.GetGeometryRevision()
		|| March.HazardCostRevision != EnvironmentSimulator.GetHazardCostRevision()
		|| March.PaletteRevision != PaletteRevision;
}

bool FWSFBattleSimulation::IsSquadMarchDirty(FWSFSquadId Id) const
{
	const auto* March = GetSquadMarch(Id);
	return !March || IsMarchRouteDirty(*March) || !IsMarchPaletteCurrent();
}

void FWSFBattleSimulation::UpdateMarchRoutes(TArrayView<FWSFSquadMarch> Marches)
{
#if WITH_DEV_AUTOMATION_TESTS
	FScopedDurationTimer MeasureMarch(TestProbe.MarchSeconds);
#endif
	PrepareMarchNavigation();
	TArray<FWSFSquadMarch*, TInlineAllocator<32>> Pending;
	for (auto& March : Marches)
	{
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		// 独立预览直到整批通过 StepDeploymentMarch 校验才写回军团。
		Squad.FacingRad = March.ArrivalHeading;
		Squad.TargetAnchorPos2D = March.Goal;
		if (March.PendingSlices > 0 || IsMarchRouteDirty(March) || March.DeploymentRevision != Squad.DeploymentRevision
			|| March.Members.Num() != Squad.AliveCount)
		{
			const float Scale = March.DeploymentRevision == Squad.DeploymentRevision ? March.SlotScale : 1.0f;
			// 改道会改变进场路段。联合军令沿用整组校验过的方向，普通军令也须先通过原目标净空检查。
			if (!March.bFixedFacing && !March.bJoint && CurrentPhase == EWSFBattlePhase::PreBattleDeployment && IsMarchRouteDirty(March))
			{
				auto Candidate = Squad;
				Candidate.FacingRad = ResolveMarchHeading(Squad, March.Goal, March.Pathfinder);
				if (Candidate.FacingRad != Squad.FacingRad && BuildSquadMarch(Candidate, March.Goal, March, true, nullptr, Scale))
				{
					Squad.FacingRad = March.ArrivalHeading;
					continue;
				}
			}
			Pending.Add(&March);
		}
	}

	// 完成朝向和槽位的串行提交后，军令各自拥有流场、路径和搜索缓冲。只读同一帧地形快照。
	const auto Rebuild = [&](int32 Index)
	{
		auto& March = *Pending[Index];
		const auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		const float Scale = March.DeploymentRevision == Squad.DeploymentRevision ? March.SlotScale : 1.0f;
		// 持续漫灌会每个环境步改变代价。大队战中行军先刷新集结流场并立即截断失效路段，
		// 将剩余的逐人加权寻路均摊在六个逻辑步内。持续变化也不重置轮次，尾排不会饿死。
		const bool bHazard = March.HazardCostRevision != EnvironmentSimulator.GetHazardCostRevision();
		if (CurrentPhase == EWSFBattlePhase::CombatActive && March.Members.Num() >= 32
			&& (bHazard || March.PendingSlices > 0)
			&& March.GeometryRevision == ObstacleField.GetGeometryRevision() && March.PaletteRevision == PaletteRevision
			&& March.DeploymentRevision == Squad.DeploymentRevision && March.Members.Num() == Squad.AliveCount)
		{
			FWSFTacticalPathParams Params;
			Params.BodySpec = GetSquadMovementBody(Squad.SquadId, Params.TerrainCosts);
			constexpr int32 Slices = 6;
			if (bHazard)
			{
				FWSFFlowFieldCostParams Costs;
				Costs.TerrainCosts = Params.TerrainCosts;
				Costs.MaxClimbHeightDelta = Params.BodySpec.MaxClimbHeightDelta;
				Costs.ObstacleField = &ObstacleField;
				Costs.ObstacleProbeRadius = Params.BodySpec.Radius;
				const FIntPoint Target = BattleField.WorldToCell(March.Goal);
				March.Directions.GenerateFlowField(BattleField, MakeArrayView(&Target, 1), Costs);
				March.HazardCostRevision = EnvironmentSimulator.GetHazardCostRevision();
				March.PendingSlices = Slices;
			}
			TArray<FWSFTacticalPathfinder25D::FRouteRequest, TInlineAllocator<32>> Routes;
			for (int32 I = 0; I < March.Members.Num(); ++I)
			{
				auto& M = March.Members[I];
				const auto Pos = Units.Pos2D[M.UnitIndex];
				const auto Goal = March.Goal + M.Offset;
				if (I % Slices == March.NextSlice)
				{
					Routes.Add({Pos, Goal, M.Route});
					M.Next = 0;
					M.StalledTicks = 0;
					M.YieldOffset = FVector2f::ZeroVector;
				}
				else if (bHazard && M.Route.IsSuccess())
				{
					FVector2f From = Pos;
					for (int32 J = M.Next; J < M.Route.Waypoints.Num(); ++J)
					{
						const auto To = M.Route.Waypoints[J];
						if (!ObstacleField.IsCorridorClear(BattleField, From, To, Params.BodySpec))
						{
							M.Route.Reset();
							M.Next = 0;
							break;
						}
						From = To;
					}
				}
			}
			March.Pathfinder.PlanRoutes(BattleField, ObstacleField, Params, Routes);
#if WITH_DEV_AUTOMATION_TESTS
			FPlatformAtomics::InterlockedAdd(&TestProbe.PathRebuilds, static_cast<int64>(Routes.Num()));
#endif
			--March.PendingSlices;
			March.NextSlice = (March.NextSlice + 1) % Slices;
			return;
		}
		BuildSquadMarch(Squad, March.Goal, March, false, nullptr, Scale);
	};
	bool bParallel = Pending.Num() > 1 && CurrentPhase == EWSFBattlePhase::CombatActive;
#if WITH_DEV_AUTOMATION_TESTS
	bParallel &= !TestProbe.bForceSerialFlow;
#endif
	if (bParallel) { ParallelFor(Pending.Num(), Rebuild); }
	else { for (int32 I = 0; I < Pending.Num(); ++I) { Rebuild(I); } }
}

void FWSFBattleSimulation::UpdateOwnedMarches()
{
	// 战前减员也影响没有军令的军团。交战中未受令的军团继续使用原有的士气、重心和编队更新。
	if (CurrentPhase == EWSFBattlePhase::PreBattleDeployment)
	{
		for (auto& Squad : Squads)
		{
			RefreshDeploymentSlots(Squad);
		}
	}
	MarchOrders.RemoveAll([this](const FWSFSquadMarch& March)
	{
		auto& Squad = Squads[Units.SquadIndex[March.Members[0].UnitIndex]];
		if (Squad.AliveCount <= 0 || Squad.bIsRouting)
		{
			return true;
		}
		RefreshDeploymentSlots(Squad);
		return false;
	});
	UpdateMarchRoutes(MarchOrders);
}

bool FWSFBattleSimulation::RefreshDeploymentMarches()
{
	if (CurrentPhase != EWSFBattlePhase::PreBattleDeployment || bInFixedTick || bDispatchingSkill)
	{
		return false;
	}
	UpdateOwnedMarches();
	RefreshVisibility();
	return true;
}

bool FWSFBattleSimulation::IsMarchPaletteCurrent() const
{
	// 资产热改没有写入通知。只读查询核对各通行组的小型调色板，避免扫描整个战场。
	if (PaletteClimbScales.Num() != TerrainPalette.Num())
	{
		return false;
	}
	for (int32 Index = 0; Index < TerrainPalette.Num(); ++Index)
	{
		const UWSFTerrainProfile* Profile = TerrainPalette[Index];
		const float Scale = Profile ? FMath::Max(0.0f, Profile->MaxClimbScale) : 1.0f;
		if (PaletteClimbScales[Index] != Scale)
		{
			return false;
		}
		for (const auto& Group : NavigationGroups)
		{
			const float Cost = Profile ? Profile->GetTraversalCostForMoveType(Group.MoveType) : 1.0f;
			if (!Group.PaletteCosts.IsValidIndex(Index) || Group.PaletteCosts[Index] != Cost)
			{
				return false;
			}
		}
	}
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

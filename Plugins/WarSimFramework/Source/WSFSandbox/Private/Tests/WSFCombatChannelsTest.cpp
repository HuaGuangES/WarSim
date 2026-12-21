// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Tests/WSFMarchTestScene.h"

#include "Engine/DataTable.h"
#include "Misc/AutomationTest.h"

/**
 * @file WSFCombatChannelsTest.cpp
 * @brief 从交互地图装配原始场地、双方军团和五个可切换的障碍。先测三条物理通道，
 *        再按同一组条件实射。视野遮蔽时仍单独测弹道，避免把没有发射误判为撞墙。
 */
namespace WSFMarchTests::CombatInspection
{
	using EShot = EWSFProjectileTrajectory;
	constexpr uint8 MoveMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement);
	constexpr uint8 ShotMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Projectile);
	constexpr uint8 SightMask = WSFToObstacleMask(EWSFObstacleCollisionLayer::Vision);

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCombatChannels, "WarSim.M3.Combat.Channels",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FCombatChannels::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!TestTrue(TEXT("装配战斗观察场"), Lab.Initialize(false, TEXT("WSF.CombatComparison"))))
		{
			return false;
		}
		auto& Scene = *Lab.Scene;
		auto& Battle = *Scene.GetBattle();
		auto& Sim = Battle.GetSimulation();
		const auto Initial = Scene.Options;
		const auto* Preset = Scene.GetActivePreset();
		const FName Troop = Scene.GetTroopName();
		const auto* Table = Preset->TroopTable.Get();
		const auto ReadSource = [&]() { return Table->FindRow<FWSFTroopTableRow>(Troop, TEXT("CombatChannels"), false); };
		if (!TestTrue(TEXT("地图默认暂停，平射无散布，原表仍为抛射"), Preset->bCombatInspection
			&& Preset->RandomSeed == 103 && Battle.IsBattlePaused() && Initial.bDisableScatter
			&& Initial.TrajectoryOverride == EShot::DirectFlat && Table && ReadSource()
			&& ReadSource()->TrajectoryType == EShot::ParabolicArc && Sim.GetSquads().Num() == 2
			&& Sim.GetSquads()[0].TrajectoryType == EShot::DirectFlat && Sim.GetSquads()[1].TrajectoryType == EShot::None))
		{
			return false;
		}
		const auto Original = *ReadSource();
		const auto TableUnchanged = [&]()
		{
			return ReadSource() && FWSFTroopTableRow::StaticStruct()->CompareScriptStruct(&Original, ReadSource(), 0);
		};

		// 全长开口使每个通道能独立开关。这里直接检查反序列化后的摆放对象，防止默认值掩盖漏配。
		struct FBarrier { FName Key; uint8 Mask; float Top; };
		const FBarrier Barriers[] = {
			{TEXT("LowWall"), WSFDefaultFullObstacleLayers, 109},
			{TEXT("HighWall"), WSFDefaultFullObstacleLayers, 420},
			{TEXT("Stakes"), MoveMask, 109},
			{TEXT("ShotScreen"), ShotMask, 420},
			{TEXT("SightScreen"), SightMask, 420}
		};
		if (!TestTrue(TEXT("五组障碍各有一个开关"), Scene.GetGates().Num() == static_cast<int32>(UE_ARRAY_COUNT(Barriers))))
		{
			return false;
		}
		for (const auto& Item : Barriers)
		{
			const auto* Wall = Lab.World->PersistentLevel->Actors.FindByPredicate([&](const auto& Actor)
			{
				const auto* Barrier = Cast<AWSFScenarioBarrier>(Actor);
				return Barrier && Barrier->Gates.Num() == 1 && Barrier->Gates[0].Key == Item.Key;
			});
			const auto* Barrier = Wall ? Cast<AWSFScenarioBarrier>(*Wall) : nullptr;
			if (!TestTrue(Item.Key.ToString() + TEXT(" 保留物理掩码、开口和实际顶高"),
				Barrier && Barrier->CollisionLayerMask == Item.Mask && Barrier->bFitHeight && Barrier->TopZ == Item.Top
				&& Barrier->Gates[0].Width == 2 * Barrier->HalfLength && !Barrier->Gates[0].bClosed))
			{
				return false;
			}
		}

		// 通过布阵命令进场，用真实到达状态决定开战时刻。换局后重新读取军团句柄。
		const auto March = [&](FWSFSquadId Squad, FVector2D Goal, FVector2D Forward)
		{
			if (!Scene.RequestFacingMarch({ Squad }, Goal, Forward))
			{
				return false;
			}
			for (int32 Step = 0; Step < 450 && Scene.GetMarchProgress(Squad).Status != EWSFMarchStatus::Arrived; ++Step)
			{
				if (!Scene.StepOnce())
				{
					return false;
				}
			}
			return Scene.GetMarchProgress(Squad).Status == EWSFMarchStatus::Arrived;
		};
		const auto Restart = [&](EShot Shot)
		{
			auto Settings = Initial;
			Settings.PrimarySquadSize = 1;
			Settings.TrajectoryOverride = Shot;
			const auto Old = Scene.GetPrimarySquad();
			return Scene.RestartScenario(Settings) && Scene.GetPrimarySquad() != Old && Battle.IsBattlePaused()
				&& Sim.GetSquads().Num() == 2 && Sim.GetSquads()[0].MemberUnitIndices.Num() == 1
				&& Sim.GetSquads()[1].MemberUnitIndices.Num() == 1 && Sim.GetSquads()[0].TrajectoryType == Shot
				&& Sim.GetSquads()[1].TrajectoryType == EShot::None && Sim.GetProjectiles().IsEmpty()
				&& Sim.GetCombatTrace().Path.IsEmpty() && Sim.GetCombatTrace().End < 0 && TableUnchanged()
				&& !Scene.GetGates().ContainsByPredicate([](const auto& Gate) { return Gate.bClosed; });
		};
		enum class EResult { NoShot, Blocked, Hit };
		const auto Fire = [&](const FString& Label, EResult Expected)
		{
			const auto& A = Sim.GetSquads()[0];
			const auto& B = Sim.GetSquads()[1];
			const int32 Source = A.MemberUnitIndices[0], Target = B.MemberUnitIndices[0];
			const float Health = Sim.GetUnits().Health[Target];
			if (!TestTrue(Label + TEXT(" 开战固定双方站位"), Scene.BeginCombat() && Scene.SetOpponentManualControl(true)
				&& Scene.ChangeCapability(A.SquadId, INDEX_NONE, WSFTags::Capability::Move, EWSFCapabilityChange::Disable)
				&& Scene.ChangeCapability(B.SquadId, INDEX_NONE, WSFTags::Capability::Move, EWSFCapabilityChange::Disable)
				&& Scene.ChangeCapability(B.SquadId, INDEX_NONE, WSFTags::Capability::Turn, EWSFCapabilityChange::Disable)))
			{
				return false;
			}
			Sim.ObserveCombat(Source);
			const auto& Trace = Sim.GetCombatTrace();
			for (int32 Step = 0; Step < 120 && Trace.End < 0; ++Step)
			{
				if (!Scene.StepOnce())
				{
					AddError(Label + TEXT(" 单步失败 ") + Scene.LastMessage);
					return false;
				}
			}
			FWSFTacticalStatus Status;
			const float Lost = Health - Sim.GetUnits().Health[Target];
			AddInfo(FString::Printf(TEXT("战斗通道 | %s | 发射 %lld 结算 %lld | 撞墙 %d 扣血 %.2f"),
				*Label, Trace.Launch, Trace.End, Trace.Obstacle.IsValid(), Lost));
			if (!TestTrue(Label + TEXT(" 检查决策与在途状态"), Scene.GetTacticalStatus(A.SquadId, 0, Status)
				&& Sim.GetProjectiles().IsEmpty() && TableUnchanged()))
			{
				return false;
			}
			if (Expected == EResult::NoShot)
			{
				return TestTrue(Label + TEXT(" 未发射，无轨迹、无伤害"), Status.AttacksExecuted == 0
					&& Trace.Launch < 0 && Trace.Path.IsEmpty() && Lost == 0);
			}
			if (!TestTrue(Label + TEXT(" 首发完成"), Status.AttacksExecuted == 1 && Trace.Launch >= 0
				&& Trace.End > Trace.Launch && Trace.Target == Target && Trace.Trajectory == Scene.Options.TrajectoryOverride))
			{
				return false;
			}
			if (Expected == EResult::Blocked)
			{
				const auto* Stop = Sim.GetObstacleField().FindObstacle(Trace.Obstacle);
				return TestTrue(Label + TEXT(" 命中当前挡箭实体"), Stop && Stop->bEnabled && (Stop->CollisionLayerMask & ShotMask)
					&& Trace.HitUnit == INDEX_NONE && Trace.Victim == INDEX_NONE && Lost == 0);
			}
			return TestTrue(Label + TEXT(" 直击并核对实际伤害"), Trace.HitUnit == Target && Trace.Victim == Target
				&& !Trace.Obstacle.IsValid() && Lost > 0 && FMath::IsNearlyEqual(Lost, Trace.Damage, .01f));
		};

		for (const auto Shot : { EShot::DirectFlat, EShot::ParabolicArc })
		{
			const FString Prefix = Shot == EShot::DirectFlat ? TEXT("平射 ") : TEXT("抛射 ");
			// 八种位组合来自三道同位置的独立障碍。额外两组改用真正的全通道墙体。
			for (int32 I = 0; I < 10; ++I)
			{
				const bool bLow = I == 8;
				const uint8 Mask = I < 8 ? static_cast<uint8>(I) : WSFDefaultFullObstacleLayers;
				const FString Label = Prefix + (I < 8 ? FString::Printf(TEXT("组合 %d"), I) : FString(bLow ? TEXT("矮墙") : TEXT("高墙")));
				if (!TestTrue(Label + TEXT(" 重开清场"), Restart(Shot)))
				{
					return false;
				}
				const auto& Units = Sim.GetUnits();
				const int32 From = Sim.GetSquads()[0].MemberUnitIndices[0], To = Sim.GetSquads()[1].MemberUnitIndices[0];
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetMovementBody(From, Costs);
				const auto Check = [&](bool bEnabled)
				{
					const auto& Field = Sim.GetObstacleField();
					FWSFSpatialRayHit3D Hit;
					const bool bWalk = Field.IsCorridorClear(Lab.Field(), Units.Pos2D[From], Units.Pos2D[To], Body);
					const bool bSeen = Sim.HasUnitSight(From, To);
					const bool bStopped = Field.RaycastShapes3D({-600, 0, 80}, {600, 0, 80}, ShotMask, Hit);
					return bWalk == !(bEnabled && (Mask & MoveMask)) && bSeen == !(bEnabled && !bLow && (Mask & SightMask))
						&& bStopped == (bEnabled && (Mask & ShotMask));
				};
				for (const bool bEnabled : { true, false, true })
				{
					for (const auto& Item : Barriers)
					{
						const bool bUse = I < 8 ? Item.Mask != WSFDefaultFullObstacleLayers && (Item.Mask & Mask)
							: Item.Key == Barriers[I - 8].Key;
						if (bUse && !TestTrue(Label + TEXT(" 切换 ") + Item.Key.ToString(), Scene.SetGateClosed(Item.Key, bEnabled)))
						{
							return false;
						}
					}
					if (!TestTrue(Label + TEXT(" 开关后立即核对移动、视野和低空弹道"), Check(bEnabled)))
					{
						return false;
					}
				}
				const bool bHidden = !bLow && (Mask & SightMask);
				const bool bBlocked = (Mask & ShotMask) && !(bLow && Shot == EShot::ParabolicArc);
				if (!Fire(Label, bHidden ? EResult::NoShot : bBlocked ? EResult::Blocked : EResult::Hit))
				{
					return false;
				}
			}
		}

		// 仅沿南北轴平移靶道。两次的水平位移向量相同，靶距介于平地射程与高台射程之间。
		// 用平射隔离顺风因素；高台部队必须实际走上坡，不能只调用射程换算函数。
		float GroundRange = 0;
		for (const bool bElevated : { false, true })
		{
			const FString Label = bElevated ? TEXT("高台远靶") : TEXT("平地远靶");
			const FVector2D Forward(1760, 800);
			if (!TestTrue(Label + TEXT(" 布阵到位"), Restart(EShot::DirectFlat)
				&& (!bElevated || March(Scene.GetPrimarySquad(), {-700, -800}, Forward))
				&& March(Sim.GetSquads()[1].SquadId, FVector2D(1060, bElevated ? 0 : 800), -Forward)))
			{
				return false;
			}
			const int32 From = Sim.GetSquads()[0].MemberUnitIndices[0], To = Sim.GetSquads()[1].MemberUnitIndices[0];
			const auto Start = Sim.GetUnits().Pos2D[From], End = Sim.GetUnits().Pos2D[To];
			const float Rise = Lab.Field().SampleGroundHeight(Start) - Lab.Field().SampleGroundHeight(End);
			const float Range = Sim.GetAttackRangeAgainst(From, To);
			const float Distance = (End - Start).Size();
			if (!bElevated)
			{
				GroundRange = Range;
			}
			AddInfo(FString::Printf(TEXT("靶场高差 | %s | 高差 %.1f 靶距 %.1f 有效射程 %.1f cm"), *Label, Rise, Distance, Range));
			if (!TestTrue(Label + TEXT(" 可见且高差使目标进入射程"), Sim.HasUnitSight(From, To)
				&& Rise == (bElevated ? 240 : 0) && Distance > GroundRange && (Range >= Distance) == bElevated)
				|| !Fire(Label, bElevated ? EResult::Hit : EResult::NoShot))
			{
				return false;
			}
		}
		return TestTrue(TEXT("复位恢复原始部署、表行与空白观察记录"), Restart(Initial.TrajectoryOverride)
			&& Sim.GetUnits().Health == Sim.GetUnits().MaxHealth
			&& Sim.GetUnits().Pos2D[Sim.GetSquads()[0].MemberUnitIndices[0]].Equals(FVector2f(-700, 0), .1f));
	}
}

#endif

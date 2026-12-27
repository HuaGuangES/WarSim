// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Terrain/WSFTerrainProfile.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFShotTerrainTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FShotTerrain, "WarSim.M2.Battle.Combat.ShotTerrain",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FShotTerrain::RunTest(const FString&)
	{
		// 同一对静止单位，实际开火。两种速度各先清空场地，再仅改变一列地形。
		const auto CheckShot = [&](bool bFast, bool bBlock)
		{
			FWSFBattleField25D Field;
			Field.Initialize(40, 16, 100, FVector2f(-2000, -800));
			FWSFBattleInitContext Context;
			Context.RandomSeed = 319;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("Source"), 1, {-599, 50}, 0});
			Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Target"), 1, {1201, 50}, 180});
			if (bBlock)
			{
				if (bFast)
				{
					// 本步约从 X=400.9 到 1400.8。八等分采样相邻两点在 775.8 和 900.8，漏掉 [800,900)。
					auto* Cover = NewObject<UWSFTerrainProfile>();
					Cover->bBlocksDirectProjectiles = true;
					Context.TerrainPalette.Add(nullptr);
					Context.TerrainPalette.Add(Cover);
				}
				for (int32 Y = 0; Y < Field.GridHeight; ++Y)
				{
					if (bFast)
					{
						Field.GetCellMutable(28, Y).TerrainPaletteIndex = 1;
					}
					else
					{
						// 本步约从 X=0.9 到 60.9。两端和中点均高于地表加 20 厘米净空，唯独经过格心前撞上山脊。
						Field.GetCellMutable(20, Y).BaseHeight = 70;
					}
				}
			}

			FWSFTroopTableRow Source, Target;
			Source.MoveSpeed = Target.MoveSpeed = 0;
			Source.TrajectoryType = EWSFProjectileTrajectory::DirectFlat;
			Source.AttackRange = 2400;
			Source.AttackInterval = 5;
			Source.ProjectileSpeed = bFast ? 30000.0f : 1800.0f;
			Target.bUseAttackModes = true;
			FWSFBattleSimulation Sim;
			if (!TestTrue(TEXT("真实弹道与地形对照开局"), Sim.InitializeBattle(Context, Field,
				{{TEXT("Source"), Source}, {TEXT("Target"), Target}}, {})))
			{
				return;
			}
			Sim.SetOpponentAIDirector(nullptr);
			Sim.ObserveCombat(0);
			if (!TestTrue(TEXT("开始静靶射击"), Sim.StartCombat()))
			{
				return;
			}
			const auto& Trace = Sim.GetCombatTrace();
			for (int32 Step = 0; Step < 100 && Trace.End < 0; ++Step)
			{
				Sim.StepFixedTick(1.0f / 30.0f);
			}
			if (!TestTrue(TEXT("首发有完整飞行和结算记录"), Trace.Target == 1 && Trace.Launch >= 0
				&& Trace.End > Trace.Launch && !Trace.bExpired && Trace.Path.Num() >= 2 && Sim.GetProjectiles().IsEmpty()))
			{
				return;
			}
			const auto& Last = Trace.Path.Last();
			const float Damage = Target.MaxHealth - Sim.GetUnits().Health[1];
			const FString Label = FString::Printf(TEXT("种子 319 速度 %.0f 遮挡 %d"), Source.ProjectileSpeed, int32(bBlock));
			AddInfo(FString::Printf(TEXT("%s 出手 %lld 结算 %lld 首碰 (%.2f, %.2f, %.2f) 实伤 %.2f"),
				*Label, Trace.Launch, Trace.End, Last.X, Last.Y, Last.Z, Damage));
			if (!bBlock)
			{
				TestTrue(Label + TEXT(" 空场命中静靶"), Damage > 0 && Trace.HitUnit == 1 && Trace.Victim == 1);
				return;
			}
			// 以两格心间的上坡直线 z=0.7*(x+50) 和平射线 z=95-0.015*(x+599) 解析求交。
			// 平射净空 20 厘米。仅调色板阻挡时应在进入首个阻挡格的边界截停。
			const float ExpectedX = bFast ? 800.0f : (95.0f - 0.015f * 599 - 35 - 20) / (0.7f + 0.015f);
			TestTrue(Label + TEXT(" 地表先于单位截停，目标无损"), Trace.HitUnit == INDEX_NONE
				&& Trace.Victim == INDEX_NONE && !Trace.Obstacle.IsValid() && Trace.Damage == 0 && Damage == 0);
			TestTrue(Label + TEXT(" F4 路径止于实际入射点"), FMath::Abs(Last.X - ExpectedX) < 0.5f
				&& FMath::Abs(Last.Z - (95.0f - 0.015f * (ExpectedX + 599))) < 0.1f);
		};
		for (bool bFast : {false, true})
		{
			CheckShot(bFast, false);
			CheckShot(bFast, true);
		}
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

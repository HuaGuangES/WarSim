// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFProjectileTests
{
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FProjectileSweep, "WarSim.M2.Battle.Combat.ProjectileSweep",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FProjectileSweep::RunTest(const FString&)
	{
		// 只保留一发。目标静止，地形无闪避，射手与目标都不受其他兵种、编组和指挥干扰。
		// 墙厚 2 厘米，小于弹丸单步行程。仅开启投射物通道，以免视线被拦后根本没有出手。
		const auto Fire = [&](const TCHAR* Label, EWSFProjectileTrajectory Path, float WallTop, bool bExpectHit,
			float Platform = 0.0f, float Speed = 1800.0f, float Radius = 40.0f,
			EWSFObstacleCollisionLayer Layer = EWSFObstacleCollisionLayer::Projectile, float Distance = 1800.0f)
		{
			FWSFBattleField25D Field;
			Field.Initialize(22 + FMath::CeilToInt(Distance / 100.0f), 16, 100.0f, FVector2f(-2000, -800));
			for (int32 Y = 0; Y < Field.GridHeight; ++Y)
			{
				for (int32 X = 0; X < 14; ++X)
				{
					Field.GetCellMutable(X, Y).BaseHeight = Platform;
				}
			}

			const FWSFFactionId A(1), B(2);
			FWSFBattleInitContext Context;
			Context.RandomSeed = 319;
			Context.LeftSideFactionId = A;
			Context.RightSideFactionId = B;
			Context.ParticipatingSquads.Add({ FWSFSquadId(1), A, TEXT("Shooter"), 1, {-900, 0}, 0 });
			Context.ParticipatingSquads.Add({ FWSFSquadId(2), B, TEXT("Target"), 1, {Distance - 900, 0}, 180 });
			FWSFTroopTableRow Shooter, Target;
			Shooter.MoveSpeed = Target.MoveSpeed = 0;
			Shooter.TrajectoryType = Path;
			Shooter.ProjectileSpeed = Speed;
			Shooter.AttackRange = Distance + 600;
			Shooter.AttackInterval = 5;
			Shooter.AttackDamage = 30;
			Target.MaxHealth = 1000;
			Target.CollisionRadius = Radius;

			FWSFBattleSimulation Sim;
			if (!TestTrue(TEXT("初始化单发对照"), Sim.InitializeBattle(Context, Field,
				{{ TEXT("Shooter"), Shooter }, { TEXT("Target"), Target }}, {})))
			{
				return;
			}
			Sim.SetOpponentAIDirector(nullptr);
			if (WallTop > 0)
			{
				Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
					Field, {15, 0}, {1, 200}, 0, 0, WallTop, WSFToObstacleMask(Layer)));
			}
			if (!TestTrue(TEXT("单发对照开战"), Sim.StartCombat()))
			{
				return;
			}

			int32 Released = INDEX_NONE;
			int32 Resolved = INDEX_NONE;
			float LastX = 0.0f;
			for (int32 Tick = 1; Tick <= 140; ++Tick)
			{
				Sim.StepFixedTick(1.0f / 30.0f);
				if (!Sim.GetProjectiles().IsEmpty())
				{
					if (Released == INDEX_NONE)
					{
						Released = Tick;
					}
					LastX = Sim.GetProjectiles()[0].Pos3D.X;
				}
				else if (Released != INDEX_NONE)
				{
					Resolved = Tick;
					break;
				}
			}

			const int32 Victim = Sim.GetSquads()[1].MemberUnitIndices[0];
			const float Damage = Sim.GetUnits().MaxHealth[Victim] - Sim.GetUnits().Health[Victim];
			AddInfo(FString::Printf(TEXT("%s 种子 319 出手 %d 结算 %d 末次在途 X %.2f 伤害 %.2f"),
				Label, Released, Resolved, LastX, Damage));
			TestTrue(FString::Printf(TEXT("%s 已出手且完成结算"), Label), Released > 0 && Resolved > Released);
			TestEqual(FString::Printf(TEXT("%s 单发实际命中"), Label), Damage > 0, bExpectHit);
			if (!bExpectHit)
			{
				TestTrue(FString::Printf(TEXT("%s 穿越墙面当步即终止"), Label), LastX <= 14 && LastX + Speed / 30 >= 14);
			}
		};

		const auto Flat = EWSFProjectileTrajectory::DirectFlat;
		const auto Arc = EWSFProjectileTrajectory::ParabolicArc;
		Fire(TEXT("无遮挡平射"), Flat, 0, true);
		Fire(TEXT("无遮挡抛射"), Arc, 0, true);
		Fire(TEXT("平射遇矮墙"), Flat, 120, false);
		Fire(TEXT("抛射越矮墙"), Arc, 120, true);
		Fire(TEXT("平射遇高墙"), Flat, 600, false);
		Fire(TEXT("抛射遇高墙"), Arc, 600, false);
		Fire(TEXT("高台平射越矮墙"), Flat, 120, true, 240);
		Fire(TEXT("高台抛射越矮墙"), Arc, 120, true, 240);
		Fire(TEXT("抛射绕过仅阻移动的高墙"), Arc, 600, true, 0, 1800, 40, EWSFObstacleCollisionLayer::Movement);
		// 落点前后一帧都在小目标外侧，线段在接地前从躯干内部通过。
		Fire(TEXT("快速抛射命中小目标"), Arc, 0, true, 0, 3780, 10);
		// 远程无风静靶用于暴露连续反解与先更新速度再移动的半步重力误差。
		Fire(TEXT("六十米抛射命中小目标"), Arc, 0, true, 0, 5000, 10, EWSFObstacleCollisionLayer::Projectile, 6000);
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

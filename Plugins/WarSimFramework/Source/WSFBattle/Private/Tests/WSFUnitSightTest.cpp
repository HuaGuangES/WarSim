// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"

#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

namespace WSFUnitSightTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;
	using ELayer = EWSFObstacleCollisionLayer;
	using EShot = EWSFProjectileTrajectory;

	/** 一名守点射手在十二米外观察静靶，必要时增加斜向远靶。目标和发射数均读取正式战术快照。 */
	struct FTrial
	{
		FWSFBattleSimulation Sim;
		const FWSFSquadId Shooter{1};
		FWSFTacticalStatus Status;

		bool Start(FAutomationTestBase& Test, EShot Shot, bool bTwoTargets = false)
		{
			FWSFBattleField25D Field;
			Field.Initialize(41, 25, 100, FVector2f(-2050, -1250));
			FWSFBattleInitContext Context;
			Context.RandomSeed = 503;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.ParticipatingSquads.Add({Shooter, Context.LeftSideFactionId, TEXT("Observer"), 1, {-600, 0}, 0});
			Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("Target"), 1, {600, 0}, 180});
			if (bTwoTargets)
			{
				Context.ParticipatingSquads.Add({FWSFSquadId(3), Context.RightSideFactionId, TEXT("Target"), 1, {600, 800}, 180});
			}
			FWSFTroopTableRow Observer, Target;
			Observer.bUseAttackModes = Target.bUseAttackModes = true;
			auto& Mode = Observer.AttackModes.AddDefaulted_GetRef();
			Mode.Trajectory = Shot;
			Mode.Range = 2000;
			Mode.ArcDegrees = 360;
			Mode.Interval = 2;
			if (bTwoTargets)
			{
				// 有近战备选时，失去远处的旧目标也不能导致无效切换。
				Observer.AttackModes.AddDefaulted();
			}
			auto* Profile = NewObject<UWSFBehaviorProfile>();
			auto& Rule = Profile->Rules.AddDefaulted_GetRef();
			Rule.Name = TEXT("守点");
			Rule.Move = EWSFBehaviorMove::Hold;
			Rule.Attack = EWSFBehaviorAttack::Auto;
			Observer.BehaviorProfile = Profile;
			Target.MaxHealth = 10000;
			Target.MoveSpeed = 0;
			if (!Test.TestTrue(TEXT("装配视野试验"), Sim.InitializeBattle(Context, Field,
				{{TEXT("Observer"), Observer}, {TEXT("Target"), Target}}, {})))
			{
				return false;
			}
			Sim.SetOpponentAIDirector(nullptr);
			auto* Group = NewObject<UWSFGroupDefinition>();
			Group->Squads.Add({Shooter.Value, FVector2D::ZeroVector, NewObject<UWSFFormationProfile>()});
			FString Reason;
			if (!Sim.ConfigureGroup(*Group, Reason))
			{
				Test.AddError(Reason);
				return false;
			}
			return Test.TestTrue(TEXT("开始交战"), Sim.StartCombat());
		}

		FWSFObstacleId AddScreen(ELayer Layer, float Height = 400)
		{
			const auto& Field = Sim.GetBattleField();
			return Sim.GetObstacleFieldMutable().AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeBox(
				Field, {0, 0}, {10, 120}, 0, 0, Height, WSFToObstacleMask(Layer)));
		}

		bool Step(int32 Count)
		{
			for (int32 I = 0; I < Count; ++I)
			{
				Sim.StepFixedTick(1.0f / 30.0f);
			}
			return Sim.GetTacticalStatus(Shooter, 0, Status) && Status.bAlive;
		}
	};

	/** 只改变同一处屏障的通道和高度。视线被挡时，两条弹道都不应取得瞄准目标或进入冷却。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FChannels, "WarSim.M2.Battle.Sight.Channels", Flags)

	bool FChannels::RunTest(const FString&)
	{
		for (const auto Shot : {EShot::DirectFlat, EShot::ParabolicArc})
		{
			for (const auto Layer : {ELayer::Movement, ELayer::Projectile, ELayer::Vision})
			{
				FTrial Trial;
				if (!Trial.Start(*this, Shot))
				{
					return false;
				}
				const auto Screen = Trial.AddScreen(Layer);
				const bool bHidden = Layer == ELayer::Vision;
				const auto& Units = Trial.Sim.GetUnits();
				const FString Label = FString::Printf(TEXT("弹道 %d 通道 %d"), int32(Shot), int32(Layer));
				TestTrue(Label + TEXT(" 双向视线"), Trial.Sim.HasUnitSight(0, 1) == !bHidden
					&& Trial.Sim.HasUnitSight(1, 0) == !bHidden);
				// 入场冷却最多为间隔的 35%，等满 30 帧，仍早于第二发。
				TestTrue(Label + TEXT(" 个人索敌与实际发射"), Trial.Step(30)
					&& Trial.Status.TargetUnit == (bHidden ? INDEX_NONE : 1)
					&& Units.LastTargetUnitIndex[0] == (bHidden ? INDEX_NONE : 1)
					&& Trial.Status.AttacksExecuted == (bHidden ? 0 : 1));
				if (bHidden)
				{
					TestTrue(Label + TEXT(" 降低遮挡后恢复"), Trial.Sim.GetObstacleFieldMutable().RemoveObstacle(
						Trial.Sim.GetBattleField(), Screen) && Trial.AddScreen(ELayer::Vision, 100).IsValid()
						&& Trial.Step(8) && Trial.Status.TargetUnit == 1 && Trial.Status.AttacksExecuted == 1);
				}
			}
		}
		return true;
	}

	/** 原目标隐蔽后，冷却不得保留锁定，已离弦的投射物继续飞行，下一次射击可选中斜向可见目标。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FReacquire, "WarSim.M2.Battle.Sight.Reacquire", Flags)

	bool FReacquire::RunTest(const FString&)
	{
		for (const bool bSmoke : {false, true})
		{
			FTrial Trial;
			if (!Trial.Start(*this, EShot::DirectFlat, true))
			{
				return false;
			}
			auto& Sim = Trial.Sim;
			const auto& Units = Sim.GetUnits();
			const float Initial = Units.Health[1];
			// 以真正发射的逻辑步为相对零点，不依赖入场随机冷却。
			for (int32 I = 0; I < 30 && Sim.GetProjectiles().IsEmpty(); ++I)
			{
				if (!Trial.Step(1))
				{
					return false;
				}
			}
			if (!TestTrue(TEXT("第一发射向近靶"), Units.LastTargetUnitIndex[0] == 1
				&& Sim.GetProjectiles().Num() == 1))
			{
				return false;
			}
			if (bSmoke)
			{
				// 烟幕位于射线四分之一处，不能只采起点、中点和终点。
				Sim.ApplySurfaceElementCircle({-300, 0}, 45, EWSFBuiltinElementType::DenseSmoke, 80);
			}
			else
			{
				Trial.AddScreen(ELayer::Vision);
			}
			TestTrue(TEXT("冷却中立即脱锁，保持远射方式"), Trial.Step(1)
				&& Units.LastTargetUnitIndex[0] == INDEX_NONE && Trial.Status.AttackMode == 0);
			TestTrue(TEXT("在途弹丸仍能命中，战术选敌已转向远靶"), Trial.Step(30)
				&& Trial.Status.TargetUnit == 2 && Units.Health[1] < Initial && Trial.Status.AttacksExecuted == 1);
			TestTrue(TEXT("再次出手改打可见目标"), Trial.Step(40) && Units.LastTargetUnitIndex[0] == 2
				&& Trial.Status.AttacksExecuted == 2);
		}
		return true;
	}

	/** 直接编辑元素层后，即使还没到下一次环境更新，也不能用过期的无烟标志放行。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSmokeOverlay, "WarSim.M2.Battle.Sight.SmokeOverlay", Flags)

	bool FSmokeOverlay::RunTest(const FString&)
	{
		FTrial Trial;
		if (!Trial.Start(*this, EShot::DirectFlat))
		{
			return false;
		}
		auto& Sim = Trial.Sim;
		auto& Env = Sim.GetEnvironmentSimulator();
		const auto& Field = Sim.GetBattleField();
		TestFalse(TEXT("无效观察者无视野"), Sim.HasUnitSight(INDEX_NONE, 1));
		TestFalse(TEXT("越界目标无视野"), Sim.HasUnitSight(0, 2));
		Env.RefreshHazardCosts(Field);
		TestTrue(TEXT("无烟时直接放行"), !Env.MayHaveSmoke() && Sim.HasUnitSight(0, 1));
		Sim.GetCellElementMutable(17, 12).SmokeOverlayTicks = 10;
		TestTrue(TEXT("未刷新时叠加烟幕立即生效"), Env.MayHaveSmoke() && !Sim.HasUnitSight(0, 1));
		Env.RefreshHazardCosts(Field);
		TestTrue(TEXT("单独的叠加烟幕也计入缓存"), Env.MayHaveSmoke() && !Sim.HasUnitSight(1, 0));
		Sim.GetCellElementMutable(17, 12).SmokeOverlayTicks = 0;
		TestTrue(TEXT("未刷新时烟幕移除也立即生效"), Sim.HasUnitSight(0, 1));
		Env.RefreshHazardCosts(Field);
		TestFalse(TEXT("清除后恢复无烟标志"), Env.MayHaveSmoke());
		return true;
	}

	/** 同一条射线在空旷和稠密场地的首碰撞必须一致。两个形状的迎面重合，先入池的形状
	 *  位于较晚访问的格子，不能因为空间桶访问顺序而改变等距裁决。动态开、关和删除须立即生效。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDenseBarriers, "WarSim.M2.Battle.Sight.DenseBarriers", Flags)

	bool FDenseBarriers::RunTest(const FString&)
	{
		FWSFBattleField25D Field;
		Field.Initialize(41, 25, 100, FVector2f(-2050, -1250));
		FWSFObstacleField25D Obstacles;
		Obstacles.RebuildFromField(Field);
		constexpr uint8 Mask = WSFToObstacleMask(ELayer::Vision);
		const auto Trace = [&](FWSFObstacleId Expected)
		{
			FWSFSpatialRayHit3D Hit;
			const bool bHit = Obstacles.RaycastShapes3D({-600, 600, 150}, {600, -600, 150}, Mask, Hit);
			return bHit == Expected.IsValid() && (!bHit || (Hit.HitObstacleId == Expected
				&& Hit.HitLocation.Equals(FVector3f(0, 0, 150), 0.01f)));
		};
		TestTrue(TEXT("空场无视线阻挡"), Trace({}));
		const auto First = Obstacles.AddObstacle(Field,
			FWSFObstacleShape25D::MakeGroundRelativeBox(Field, {10, 0}, {10, 100}, 0, 0, 200, Mask));
		const auto Second = Obstacles.AddObstacle(Field,
			FWSFObstacleShape25D::MakeGroundRelativeBox(Field, {10, 0}, {10, 500}, 0, 0, 200, Mask));
		TestTrue(TEXT("两障碍按槽位决定等距命中"), Trace(First));
		for (int32 I = 0; I < 96; ++I)
		{
			// 交替使用纯投射通道与低矮视线障碍，覆盖桶内错层过滤和桶外无关候选。
			const bool bHigh = (I + I / 16) % 2 != 0;
			Obstacles.AddObstacle(Field, FWSFObstacleShape25D::MakeGroundRelativeCircle(Field,
				{-1400.0f + (I % 16) * 200.0f, -1000.0f + (I / 16) * 400.0f},
				20, 0, bHigh ? 300 : 100, bHigh ? WSFToObstacleMask(ELayer::Projectile) : Mask));
		}
		TestTrue(TEXT("稠密屏障不改变等距首命中"), Trace(First));
		TestTrue(TEXT("禁用后立即命中同一位置的另一障碍"),
			Obstacles.SetObstacleEnabled(Field, First, false) && Trace(Second));
		TestTrue(TEXT("移除后只剩低矮和其他通道"), Obstacles.RemoveObstacle(Field, Second) && Trace({}));
		TestTrue(TEXT("重新启用后立即恢复"), Obstacles.SetObstacleEnabled(Field, First, true) && Trace(First));
		return true;
	}
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

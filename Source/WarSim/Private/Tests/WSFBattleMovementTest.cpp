// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Tags/WSFUnitTags.h"

namespace WSFBattleMovementTests
{
	constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
	constexpr float Dt = 1.0f / 30.0f;
	const FWSFFactionId Left(1);
	const FWSFFactionId Right(2);

	/** 使用无坡度、无伤害的单兵军团，使断言只反映几何和行军规则。 */
	struct FMovementScenario
	{
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		TMap<FName, FWSFTroopTableRow> Troops;

		FMovementScenario()
		{
			Field.Initialize(30, 12, 100.0f, FVector2f(-1500.0f, -600.0f));
			Context.LeftSideFactionId = Left;
			Context.RightSideFactionId = Right;
			Context.Environment.FixedTimeOfDayNormalized = 0.5f;
		}

		void AddUnit(FWSFFactionId Side, FName Name, float X, float Radius)
		{
			FWSFTroopTableRow& Row = Troops.FindOrAdd(Name);
			Row.CollisionRadius = Radius;
			Row.AttackDamage = 0.0f;
			Context.ParticipatingSquads.Add({FWSFSquadId(Context.ParticipatingSquads.Num() + 1),
				Side, Name, 1, FVector2f(X, 10.0f), Side == Left ? 0.0f : 180.0f});
		}

		void Start(FWSFBattleSimulation& Sim) const
		{
			Sim.SetOpponentAIDirector(nullptr);
			Sim.InitializeBattle(Context, Field, Troops, {});
			Sim.StartCombat();
			Sim.IssueMacroCommand(Right, EWSFMacroCommandType::HoldAndBrace, true);
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFProjectileRadiusTest, "WarSim.M2.ProjectileRadiusCoverage", WSFBattleMovementTests::Flags)

bool FWSFProjectileRadiusTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	/**
	 * 固定投射物本帧末端到目标圆心的距离，分别覆盖平射线段、下落接触、落地单体和落地范围四个分支。
	 * 每个分支都验证边缘内外两侧，既能发现候选漏检，也能防止误将粗筛包络直接用于伤害结算。
	 */
	struct FContactCase
	{
		const TCHAR* Name;
		EWSFProjectileTrajectory Trajectory;
		float Height;
		float SplashRadius;
		float Margin;
	};
	const FContactCase Cases[] = {
		{ TEXT("平射"), EWSFProjectileTrajectory::DirectFlat, 90.0f, 0.0f, 10.0f },
		{ TEXT("下落"), EWSFProjectileTrajectory::ParabolicArc, 90.0f, 0.0f, 12.0f },
		{ TEXT("落地"), EWSFProjectileTrajectory::ParabolicArc, 0.0f, 0.0f, 18.0f },
		{ TEXT("范围"), EWSFProjectileTrajectory::ParabolicArc, 0.0f, 100.0f, 100.0f }
	};
	for (const FContactCase& Case : Cases)
	{
		for (float Radius : { 66.0f, 150.0f })
		{
			for (bool bInside : { true, false })
			{
				FMovementScenario Scene;
				Scene.Context.Environment.WindStrength = 0.0f;
				Scene.AddUnit(Left, TEXT("Source"), -1100.0f, 30.0f);
				Scene.AddUnit(Right, TEXT("Target"), 450.0f, Radius);
				FWSFBattleSimulation Sim;
				Scene.Start(Sim);
				Sim.IssueMacroCommand(Left, EWSFMacroCommandType::HoldAndBrace, true);
				const FVector2f Target = Sim.GetUnits().Pos2D[1];
				const float Health = Sim.GetUnits().Health[1];
				// 在非 const 的宿主测试实例上预置一帧输入，隔离索敌、散布和发射冷却。
				// 只在测试内访问可写数组，正式仿真仍仅向表现层提供只读视图。
				auto& Shots = const_cast<TArray<FWSFProjectileInstance>&>(Sim.GetProjectiles());
				FWSFProjectileInstance& Shot = Shots.AddDefaulted_GetRef();
				Shot.SourceFactionId = Left;
				Shot.SourceUnitIndex = 0;
				Shot.TrajectoryType = Case.Trajectory;
				Shot.SplashRadius = Case.SplashRadius;
				Shot.Damage = 40.0f;
				const float Distance = Radius + Case.Margin + (bInside ? -0.5f : 0.5f);
				Shot.Pos3D = FVector3f(Target.X - Distance - 10.0f, Target.Y, Case.Height);
				Shot.Vel3D = FVector3f(300.0f, 0.0f, 0.0f);
				Sim.StepFixedTick(Dt);
				TestEqual(FString::Printf(TEXT("%s，半径 %.0f，距圆心 %.1f"), Case.Name, Radius, Distance),
					Sim.GetUnits().Health[1] < Health, bInside);
			}
		}
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMovementPushTest, "WarSim.M2.HeterogeneousPushOrder", WSFBattleMovementTests::Flags)

bool FWSFMovementPushTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	for (bool bLargeFirst : { false, true })
	{
		FMovementScenario Scene;
		Scene.AddUnit(Left, TEXT("First"), bLargeFirst ? 150.0f : 0.0f, bLargeFirst ? 150.0f : 40.0f);
		Scene.AddUnit(Left, TEXT("Second"), bLargeFirst ? 0.0f : 150.0f, bLargeFirst ? 40.0f : 150.0f);
		Scene.AddUnit(Right, TEXT("Enemy"), 1100.0f, 40.0f);
		FWSFBattleSimulation Sim;
		Scene.Start(Sim);
		Sim.IssueMacroCommand(Left, EWSFMacroCommandType::HoldAndBrace, true);
		Sim.StepFixedTick(Dt);
		const auto& Positions = Sim.GetUnits().Pos2D;
		TestTrue(bLargeFirst ? TEXT("大单位在前时推开") : TEXT("大单位在后时推开"),
			FVector2f::Distance(Positions[0], Positions[1]) > 151.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMovementTerrainTest, "WarSim.M2.PerTroopTraversal", WSFBattleMovementTests::Flags)

bool FWSFMovementTerrainTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	// 横贯全图的地形带。分别检验通行标签、兵种坡度及抓地力对碰撞圆盘的约束。
	for (int32 Mode = 0; Mode < 4; ++Mode)
	{
		FMovementScenario Scene;
		Scene.AddUnit(Left, TEXT("March"), -450.0f, 30.0f);
		Scene.AddUnit(Right, TEXT("Enemy"), 950.0f, 30.0f);
		auto& Row = Scene.Troops.FindChecked(TEXT("March"));
		Row.MovementTypeTag = Mode == 0 ? WSFTags::MoveType::Infantry.GetTag() : WSFTags::MoveType::Cavalry.GetTag();
		Row.MaxWalkableSlopeDegrees = Mode == 2 ? 20.0f : 45.0f;
		UWSFTerrainProfile* Strip = NewObject<UWSFTerrainProfile>();
		Strip->TraversalCostByMoveType.Add(WSFTags::MoveType::Infantry, 1.0f);
		Strip->TraversalCostByMoveType.Add(WSFTags::MoveType::Cavalry, Mode == 1 ? 0.0f : 1.0f);
		Strip->MaxClimbScale = Mode == 3 ? 0.25f : 1.0f;
		Scene.Context.TerrainPalette.Add(nullptr);
		Scene.Context.TerrainPalette.Add(Strip);
		for (int32 Y = 0; Y < Scene.Field.GridHeight; ++Y)
		{
			FWSFBattleCell& Cell = Scene.Field.GetCellMutable(15, Y);
			Cell.TerrainPaletteIndex = 1;
			Cell.BaseHeight = 60.0f;
		}
		FWSFBattleSimulation Sim;
		Scene.Start(Sim);
		for (int32 Step = 0; Step < 90; ++Step)
		{
			Sim.StepFixedTick(Dt);
		}
		const float X = Sim.GetUnits().Pos2D[0].X;
		TestTrue(FString::Printf(TEXT("通行模式 %d，最终 X=%.2f"), Mode, X), Mode == 0 ? X > 100.0f : X <= -29.99f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainEscapeTest, "WarSim.M2.OneWayTerrainEscape", WSFBattleMovementTests::Flags)

bool FWSFTerrainEscapeTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	for (bool bSealBank : { false, true })
	{
		FMovementScenario Scene;
		Scene.AddUnit(Left, TEXT("March"), -50.0f, 30.0f);
		Scene.AddUnit(Right, TEXT("Enemy"), 950.0f, 30.0f);
		FWSFBattleSimulation Sim;
		Scene.Start(Sim);
		Sim.IssueMacroCommand(Left, EWSFMacroCommandType::AllOutCharge, true);
		const FVector2f Start = Sim.GetUnits().Pos2D[0];
		const int32 X = Scene.Field.WorldToCell(Start).X;
		FWSFEnvironmentSimulator& Env = Sim.GetEnvironmentSimulator();
		// 先完成部署，再淹没脚下整列。冻结水文演进以隔离通行规则，右侧水更深，左侧是唯一可用的岸。
		Env.Toggles.bEnableHydrology = false;
		for (int32 Y = 0; Y < Scene.Field.GridHeight; ++Y)
		{
			Env.SetWaterDepth(Scene.Field, X, Y, 150.0f);
			Env.SetWaterDepth(Scene.Field, X + 1, Y, 250.0f);
		}
		if (bSealBank)
		{
			const FVector2f First = Scene.Field.CellToWorldCenter(X - 1, 0);
			const FVector2f Last = Scene.Field.CellToWorldCenter(X - 1, Scene.Field.GridHeight - 1);
			TestTrue(TEXT("水坝封闭整列岸边"), Env.SetHydraulicWallRect(Scene.Field, First, Last, true));
			TestTrue(TEXT("受困单位正后方已封坝"), Sim.GetCellElement(X - 1, Scene.Field.WorldToCell(Start).Y).HasHydraulicStructure());
		}
		Env.RefreshHazardCosts(Scene.Field, 120.0f, 1.0f, false);
		bool bReachedBank = false;
		for (int32 Tick = 0; Tick < 30; ++Tick)
		{
			const FVector2f Prev = Sim.GetUnits().Pos2D[0];
			Sim.StepFixedTick(Dt);
			const FVector2f Pos = Sim.GetUnits().Pos2D[0];
			if (bSealBank)
			{
				TestTrue(TEXT("封岸后既不穿坝，也不借冲锋进入更深水域"), Pos == Start);
			}
			else
			{
				if (!bReachedBank)
				{
					TestTrue(TEXT("逐帧向岸边移动，位移不超过单帧行军预算"),
						Pos.X <= Prev.X && FVector2f::Distance(Pos, Prev) <= Sim.GetUnits().MoveSpeed[0] * Dt + 0.01f);
				}
				const bool bClear = Pos.X + Sim.GetUnits().Radius[0] <= Scene.Field.Origin2D.X + X * Scene.Field.CellSize;
				TestTrue(TEXT("圆盘完全上岸后不可重新进入深水"), !bReachedBank || bClear);
				bReachedBank |= bClear;
			}
		}
		TestTrue(TEXT("岸边开放时能在限时内脱困"), bSealBank || bReachedBank);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFMovementObstacleTest, "WarSim.M2.DynamicObstaclePlacement", WSFBattleMovementTests::Flags)

bool FWSFMovementObstacleTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	FMovementScenario Scene;
	Scene.AddUnit(Left, TEXT("Inside"), 10.0f, 30.0f);
	Scene.AddUnit(Right, TEXT("Remote"), 950.0f, 30.0f);
	FWSFBattleSimulation Sim;
	Scene.Start(Sim);
	const FVector2f Remote = Sim.GetUnits().Pos2D[1];
	// 旧场中另一个单位已被独立障碍包围，新造墙不得移动它。
	Sim.GetObstacleFieldMutable().AddObstacle(Scene.Field,
		FWSFObstacleShape25D::MakeGroundRelativeCircle(Scene.Field, Remote, 45.0f));
	const auto Box = FWSFObstacleShape25D::MakeGroundRelativeBox(Scene.Field, FVector2f::ZeroVector, FVector2f(200, 200));
	TestTrue(TEXT("有合法出口时造墙成功"), Sim.TryPlaceObstacle(Box));
	FWSFMovementBodySpec Body;
	Body.Radius = 30.0f;
	const FVector2f Exit = Sim.GetUnits().Pos2D[0];
	TestTrue(TEXT("斜角方向也完整退出"), Sim.GetObstacleField().IsFree(Scene.Field, Exit, Body));
	TestTrue(TEXT("没有移动远处的单位"), Sim.GetUnits().Pos2D[1] == Remote);
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("下一帧不回滚到墙内"), Sim.GetObstacleField().IsFree(Scene.Field, Sim.GetUnits().Pos2D[0], Body));
	const auto Before = Sim.GetObstacleField().GetGeometryRevision();
	const auto Closed = FWSFObstacleShape25D::MakeGroundRelativeBox(Scene.Field, FVector2f::ZeroVector, FVector2f(2000, 1000));
	TestFalse(TEXT("无出口时整体取消"), Sim.TryPlaceObstacle(Closed));
	TestTrue(TEXT("失败不污染几何版本"), Sim.GetObstacleField().GetGeometryRevision() == Before);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFHeroFallbackTest, "WarSim.M2.AIHeroFallback", WSFBattleMovementTests::Flags)

bool FWSFHeroFallbackTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	FMovementScenario Scene;
	TMap<FName, FWSFHeroTableRow> Table;
	for (int32 Id = 1; Id <= 2; ++Id)
	{
		FWSFHeroInstance& Hero = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
		Hero.HeroId = FWSFHeroId(Id);
		Hero.FactionId = FWSFFactionId(Id);
		Hero.HeroRowName = Id == 1 ? TEXT("Left") : TEXT("Right");
		Table.Add(Hero.HeroRowName, FWSFHeroTableRow());
	}
	UWSFSkillDataAsset* Skill = NewObject<UWSFSkillDataAsset>();
	Skill->ManaCost = 0.0f;
	Skill->bInfiniteCastRange = true;
	Table.FindChecked(TEXT("Right")).InitialSkills.Add(TSoftObjectPtr<UWSFSkillDataAsset>(Skill));
	FWSFBattleSimulation Sim;
	Sim.InitializeBattle(Scene.Context, Scene.Field, Scene.Troops, Table);
	auto Director = MakeUnique<FWSFDefaultBattleAIDirector>();
	Director->InitialSkillWarmupSeconds = 0.0f;
	Sim.SetOpponentAIDirector(MoveTemp(Director));
	Sim.StartCombat();
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("无军团时仍可选择敌将施法"), !Sim.GetActiveSkills().IsEmpty());
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBarrierCombatTest, "WarSim.M2.ThinWallAndLargeDeployment", WSFBattleMovementTests::Flags)

bool FWSFBarrierCombatTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleMovementTests;
	FMovementScenario Scene;
	Scene.AddUnit(Left, TEXT("Large"), -1490.0f, 150.0f);
	Scene.AddUnit(Right, TEXT("Small"), 65.0f, 30.0f);
	Scene.AddUnit(Left, TEXT("Small"), -65.0f, 30.0f);
	auto& Row = Scene.Troops.FindChecked(TEXT("Small"));
	Row.AttackDamage = 20.0f;
	Row.AttackInterval = 0.2f;
	FWSFBattleSimulation Sim;
	Scene.Start(Sim);
	TestTrue(TEXT("巨型单位出生时已与边界留出实际半径"), Sim.GetUnits().Pos2D[0].X >= -1350.0f);
	const auto Wall = FWSFObstacleShape25D::MakeGroundRelativeBox(Scene.Field, FVector2f::ZeroVector, FVector2f(3, 600));
	TestTrue(TEXT("格缝薄墙生成"), Sim.TryPlaceObstacle(Wall));
	for (int32 Frame = 0; Frame < 30; ++Frame)
	{
		Sim.StepFixedTick(Dt);
	}
	TestTrue(TEXT("隔墙不接战"), Sim.GetUnits().Health[1] == Row.MaxHealth && Sim.GetUnits().Health[2] == Row.MaxHealth);
	TestTrue(TEXT("移动不穿薄墙"), Sim.GetUnits().Pos2D[2].X <= -33.0f);
	return true;
}

#endif

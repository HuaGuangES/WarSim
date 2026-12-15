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

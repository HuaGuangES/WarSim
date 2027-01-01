// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Simulation/WSFBattleSimulation.h"
#include "Determinism/WSFFloatDeterminism.h"
#include "Misc/AutomationTest.h"
#include "Tags/WSFUnitTags.h"

WSF_PRAGMA_BEGIN_DETERMINISTIC_FLOAT

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSurfaceNavigationTest, "WarSim.M2.Battle.SurfaceNavigation",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSurfaceNavigationTest::RunTest(const FString&)
{
	// 同一军团沿直线跨过纵贯地图的窄带。两侧的地表 1 权重刚好低于一半，带内刚好高于一半。
	FWSFBattleField25D Field;
	Field.Initialize(51, 25, 100.f, FVector2f(-2550, -1250));
	const int32 Center = Field.GetCellIndex(25, 12);
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(1);
	Context.RightSideFactionId = FWSFFactionId(2);
	const FWSFSquadId Id(1);
	const FName Name(TEXT("SurfaceMarch"));
	const FVector2f Start(-1200.f, 0.f), Goal(1200.f, 0.f);
	Context.ParticipatingSquads.Add({Id, Context.LeftSideFactionId, Name, 1, Start, 0});
	FWSFTroopTableRow Troop;
	Troop.MovementTypeTag = WSFTags::MoveType::Infantry;
	auto* Slow = NewObject<UWSFTerrainProfile>();
	Slow->TraversalCostByMoveType.Add(Troop.MovementTypeTag, 3.f);
	Slow->MaxClimbScale = .5f;
	Context.TerrainPalette.Add(NewObject<UWSFTerrainProfile>());
	Context.TerrainPalette.Add(Slow);
	FWSFBattleSimulation Sim;
	auto Begin = [&]()
	{
		return Sim.InitializeBattle(Context, Field, {{Name, Troop}}, {}) && Sim.RequestSquadMarch(Id, Goal);
	};
	auto HasRoute = [&]()
	{
		const auto* March = Sim.GetSquadMarch(Id);
		return March && !March->GetMembers().IsEmpty() && March->GetMembers()[0].Route.IsSuccess();
	};
	constexpr float Dt = 1.f / 30.f;
	if (!TestTrue(TEXT("纯图直线对照军令"), Begin() && HasRoute())) { return false; }
	Sim.StepFixedTick(Dt);
	const float Speed = Sim.GetUnits().Vel2D[0].Size();

	FWSFSurfaceRecipe Common;
	Common.Count = 2;
	Common.Slots[0] = 0;
	Common.Slots[1] = 1;
	Common.Weights[0] = 128;
	Common.Weights[1] = 127;
	FWSFSurfaceRecipe Strip = Common;
	Swap(Strip.Slots[0], Strip.Slots[1]);
	Field.SurfaceRecipes.Add(Common);
	Field.SurfaceRecipes.Add(Strip);
	Field.SurfaceKeys.Init(256, Field.Cells.Num());
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		Field.GetCellMutable(25, Y).TerrainPaletteIndex = 1;
		Field.SurfaceKeys[Field.GetCellIndex(25, Y)] = 257;
	}
	if (!TestTrue(TEXT("混合图直线军令"), Begin() && HasRoute())) { return false; }
	FWSFNavTerrainCostProfile Costs;
	Sim.GetSquadMovementBody(Id, Costs);
	if (!TestTrue(TEXT("本组查询包含两个混合表项"), Costs.PaletteTraversalCosts.Num() == 258
		&& Costs.PaletteMaxClimbScales.Num() == 258)) { return false; }
	const uint64 InitialHash = Costs.PaletteClimbHash;
	TestTrue(TEXT("起点代价按权重合成，缓存指纹覆盖完整抓地力表"),
		FMath::Abs(Costs.PaletteTraversalCosts[256] - 509.f / 255.f) < .0001f
		&& InitialHash == FWSFNavTerrainCostProfile::ComputeClimbHash(Costs.PaletteMaxClimbScales));
	Sim.StepFixedTick(Dt);
	const float MixedSpeed = Sim.GetUnits().Vel2D[0].Size();
	TestTrue(TEXT("相同行军起步速度按本组寻路代价的倒数变化"),
		Speed > 0.f && FMath::Abs(MixedSpeed * Costs.PaletteTraversalCosts[256] - Speed) < .01f);
	TestFalse(TEXT("混合表不会使正常军令永久处于待重算状态"), Sim.IsSquadMarchDirty(Id));

	// 禁行参与覆盖率裁决。127/255 仍可进入，其余正代价归一；128/255 必须封死整条通道。
	Slow->TraversalCostByMoveType.Add(Troop.MovementTypeTag, 0.f);
	Slow->MaxClimbScale = .25f;
	TestTrue(TEXT("地表热改使旧军令失效"), Sim.IsSquadMarchDirty(Id));
	TestTrue(TEXT("重算后阻断，仍保留军令"), Sim.RefreshDeploymentMarches() && Sim.GetSquadMarch(Id) && !HasRoute());
	Sim.GetSquadMovementBody(Id, Costs);
	TestTrue(TEXT("门槛两侧的禁行与实际代价一致"),
		Costs.PaletteTraversalCosts[256] == 1.f && !Costs.IsCellPassable(Sim.GetBattleField(), Center));
	TestTrue(TEXT("热改更新混合抓地力与净空缓存指纹"), Costs.PaletteClimbHash != InitialHash
		&& Costs.PaletteClimbHash == FWSFNavTerrainCostProfile::ComputeClimbHash(Costs.PaletteMaxClimbScales)
		&& FMath::Abs(Costs.PaletteMaxClimbScales[257] - 159.f / 255.f) < .0001f);
	Slow->TraversalCostByMoveType.Add(Troop.MovementTypeTag, 1.f);
	TestTrue(TEXT("取消禁行后原军令恢复"), Sim.RefreshDeploymentMarches() && HasRoute() && !Sim.IsSquadMarchDirty(Id));

	// 同一仿真实例复用相同大小的表，不能仅凭源调色板数值和配方个数判定原缓存有效。
	Field.SurfaceRecipes[0].Weights[0] = 204;
	Field.SurfaceRecipes[0].Weights[1] = 51;
	if (!TestTrue(TEXT("复用战局"), Begin())) { return false; }
	Sim.GetSquadMovementBody(Id, Costs);
	TestTrue(TEXT("重开时更新同尺寸的混合表"), FMath::Abs(Costs.PaletteMaxClimbScales[256] - .85f) < .0001f);
	Sim.GetBattleFieldMutable().Cells[0].TerrainPaletteIndex = 1;
	Sim.StepFixedTick(Dt);
	TestTrue(TEXT("战时直接换号只解除该格混合，导航与战斗均不再查询旧配方"),
		Sim.GetBattleField().SurfaceKey(0) == 1 && !Sim.MixedProperties(0)
		&& Sim.GetBattleField().SurfaceKey(1) == 256 && Sim.MixedProperties(1));
	return true;
}

WSF_PRAGMA_END_DETERMINISTIC_FLOAT

#endif

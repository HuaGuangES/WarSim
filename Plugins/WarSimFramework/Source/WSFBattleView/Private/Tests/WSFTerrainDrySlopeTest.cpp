// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "WSFBattleWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainDrySlopeTest, "WarSim.M2.BattleView.TerrainLOD.DrySlope",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainDrySlopeTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleField25D Field;
	Field.Initialize(130, 9, 100.f, FVector2f::ZeroVector);
	// 第 63 至 64 格心之间是一个干鞍点。水网中点高 300 cm，L1 地面对角线为零。
	// 四分之一处与 L0 仍相差 75 cm，默认下沉 42 cm 时近远两档都会露水。
	Field.GetCellMutable(64, 3).BaseHeight = 600.f;
	Field.GetCellMutable(63, 4).BaseHeight = 600.f;
	if (!TestTrue(TEXT("建立带干坡的战局"), Battle && Battle->StartNewBattleSession({}, Field, {}, {}))) { return false; }
	auto& Sim = Battle->GetSimulation();
	const int32 River = Field.GetCellIndex(1, 1);
	Sim.GetEnvironmentSimulator().SetWaterDepth(River, 21.f);
	Sim.GetCellElementMutable(4, 1).bFrozenSurface = true;
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	Terrain->SetTerrainLayers({});
	Terrain->DispatchBeginPlay();
	auto* Water = Terrain->GetWaterMeshComponent();
	auto Vertex = [&](int32 X, int32 Y) { return (Y + 1) * (Field.GridWidth + 2) + X + 1; };
	auto CheckSlope = [&]()
	{
		const auto* Mesh = Water->GetMesh();
		if (!Mesh || !Water->IsVisible() || !Mesh->IsVertex(Vertex(64, 4))) { return false; }
		bool bMidpoint = false, bQuarter = false;
		for (int32 Id : Mesh->VertexIndicesItr())
		{
			const auto P = Mesh->GetVertex(Id);
			if (P.X < 6350. || P.X > 6450. || P.Y < 350. || P.Y > 450.) { continue; }
			bMidpoint |= P.X == 6400. && P.Y == 400.;
			bQuarter |= P.X == 6375. && P.Y == 375.;
			const float Floor = Terrain->SampleDisplayGround(Sim.GetBattleField(), FVector2f(P.X, P.Y));
			if (P.Z > Floor - 1.99) { return false; }
		}
		return bMidpoint && bQuarter && Mesh->GetVertex(Vertex(1, 1)).Z == 21.
			&& Mesh->GetVertex(Vertex(4, 1)).Z == 6. && Mesh->GetVertex(Vertex(2, 1)).Z == -42.;
	};
	TestTrue(TEXT("近景干坡不露水，远端河岸和冰面不变"), CheckSlope());

	// 临时世界没有控制器。写入眼位后让战时刷新按相同地形重新选档，不能依赖再次建水网。
	Terrain->UpdatePreviewView(Field, {}, FVector(0., 0., 1000000.));
	Terrain->Tick(.5f);
	TestTrue(TEXT("远景干坡保留水网间隙"), CheckSlope());

	FWSFTerrainLayers Legacy;
	Legacy.DetailWidth = Field.GridWidth;
	Legacy.DetailHeight = 1;
	Legacy.DetailLimitCm = 60.f;
	Legacy.DetailCm.Init(0.f, Field.GridWidth);
	for (int32 X = 61; X <= 66; ++X) { Legacy.DetailCm[X] = -60.f; }
	Terrain->SetTerrainLayers(Legacy);
	Terrain->Tick(.5f);
	TestTrue(TEXT("鞍点保护叠加旧图凹陷，邻近河岸不随残差上限下沉"), CheckSlope());
	TestEqual(TEXT("显示保护未改变地床"), Sim.GetBattleField().GetCell(64, 3).BaseHeight, 600.f);
	TestEqual(TEXT("显示保护未改变水深"), Sim.GetEnvironmentSimulator().GetWaterDepth(River), 21.f);

	Terrain->SetTerrainLayers({});
	Sim.GetEnvironmentSimulator().SetWaterDepth(River, 0.f);
	Sim.GetCellElementMutable(4, 1).bFrozenSurface = false;
	Terrain->Tick(.5f);
	const auto Levels = Terrain->GetDisplayLODLevels();
	TestTrue(TEXT("完全退水后隐藏水网不限制本帧远景档位"), !Water->IsVisible()
		&& Water->GetMesh()->TriangleCount() > 0 && Levels.Num() == 3 && Levels[1] > 1);

	// 重新漫水并消去鞍点，确认形变后使用当前高程，不累加旧的下沉量。
	Sim.GetEnvironmentSimulator().SetWaterDepth(River, 21.f);
	Sim.GetBattleFieldMutable().GetCellMutable(64, 3).BaseHeight = 0.f;
	Sim.GetBattleFieldMutable().GetCellMutable(63, 4).BaseHeight = 0.f;
	Terrain->Tick(.5f);
	TestTrue(TEXT("干坡变平后恢复默认偏移"), Water->IsVisible() && Water->GetMesh()->IsVertex(Vertex(64, 3))
		&& Water->GetMesh()->GetVertex(Vertex(64, 3)).Z == -42.);
	return true;
}

#endif

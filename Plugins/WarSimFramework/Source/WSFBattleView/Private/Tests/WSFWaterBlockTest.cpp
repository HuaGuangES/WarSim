// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFWaterBlockComponent.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "WSFEnvironmentSimulator.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFWaterBlockTest, "WarSim.M2.BattleView.WaterBlockStreams",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFWaterBlockTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Water = Terrain->GetWaterSurfaceComponent();
	auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
	FWSFBattleField25D Field;
	Field.Initialize(128, 97, 200.f, FVector2f(-38400.f, 18000.f));
	FWSFEnvironmentSimulator Environment;
	Environment.EnsureSized(Field.GetNumCells());
	auto Sync = [&]() { return Water->UpdateEnvironment(Field, Environment, Material); };
	const int32 Join = Field.GetCellIndex(31, 31);
	const int32 Edge = Field.GetCellIndex(127, 96);
	Environment.SetWaterDepth(Join, 64.f);
	Environment.SetWaterDepth(Edge, 15.f);
	if (!TestTrue(TEXT("四块交点和最末尾半格正确分块"), Sync() && Water->GetBlockCount() == 6)) { return false; }

	const auto* Tile = Cast<UWSFWaterBlockComponent>(Water->GetDisplayBlock({1, 1}));
	if (!TestTrue(TEXT("液态水使用共享顶点"), Tile && Tile->GetWaterFrame().IsValid())) { return false; }
	const auto A = Tile->GetWaterFrame();
	const auto* Mesh = Tile->GetMesh();
	TestEqual(TEXT("索引覆盖全部原始三角"), A->Grid->Indices.Num(), Mesh->TriangleCount() * 3);
	TestTrue(TEXT("不为远岸未引用顶点分配渲染流"), A->Positions.Num() < Mesh->VertexCount());
	for (int32 I = 0; I < A->Positions.Num(); ++I)
	{
		const int32 Id = A->Grid->VertexIds[I];
		TestTrue(TEXT("原顶点与位置、法线、UV和线性颜色一致"),
			A->Positions[I] == FVector3f(Mesh->GetVertex(Id))
			&& A->Normals[I] == Mesh->Attributes()->PrimaryNormals()->GetElement(Id)
			&& A->Grid->UVs[I] == Mesh->Attributes()->PrimaryUV()->GetElement(Id)
			&& A->Colors[I] == FLinearColor(Mesh->Attributes()->PrimaryColors()->GetElement(Id)).ToFColor(false));
	}
	for (int32 I = 0; I < A->Grid->Indices.Num(); ++I)
	{
		TestEqual(TEXT("共享索引保持原三角绕序"), A->Grid->VertexIds[A->Grid->Indices[I]], Mesh->GetTriangle(I / 3)[I % 3]);
	}

	// 同帧连续到达两次变化，先前排队的数据必须仍表示旧高度，当前流必须含最后一次修改。
	const uint64 OriginalCount = Water->GetSampledBlockCount();
	Environment.SetWaterDepth(Join, 64.0009765625f);
	Sync();
	const auto B = Tile->GetWaterFrame();
	Environment.SetWaterDepth(Join, 92.f);
	Sync();
	const auto C = Tile->GetWaterFrame();
	if (!TestTrue(TEXT("水位独立变化保留静态索引和UV"), B && C && A->Grid == B->Grid && B->Grid == C->Grid)) { return false; }
	TestTrue(TEXT("小幅水头仍按原精度上传，异步只读快照不被后续更新覆盖"),
		A->Positions[0].Z == 64.f && B->Positions[0].Z == 64.0009765625f && C->Positions[0].Z == 92.f);
	TestEqual(TEXT("只重新采样共享岸线的四块"), Water->GetSampledBlockCount(), OriginalCount + 8);
	Sync();
	TestTrue(TEXT("静水不产生新快照"), Tile->GetWaterFrame() == C);

	Environment.GetCellElementMutable(Join).bFrozenSurface = true;
	Sync();
	TestTrue(TEXT("结冰切回多材质"), !Tile->GetWaterFrame() && Tile->GetMaterial(1));
	Environment.GetCellElementMutable(Join).bFrozenSurface = false;
	Sync();
	TestTrue(TEXT("融冰恢复液态索引流"), Tile->GetWaterFrame().IsValid());
	Environment.SetWaterDepth(Join, 0.f);
	Sync();
	TestTrue(TEXT("已经退出活动区的旧块随退水撤销"), Water->GetBlockCount() == 2 && !Water->GetDisplayBlock({1, 1}));

	// 可写视图允许长持有。复用相同引用写入新区域，也不能被先前的稀疏活动范围截掉。
	auto MutableDepth = Environment.GetWaterDepthCellsMutable();
	MutableDepth[Edge] = 0.f;
	Sync();
	TestEqual(TEXT("末块退水"), Water->GetBlockCount(), 0);
	MutableDepth[Join] = 17.f;
	Sync();
	TestEqual(TEXT("再次用同一视图写入时重建四块"), Water->GetBlockCount(), 4);
	return true;
}

#endif

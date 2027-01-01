// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Terrain/WSFTerrainRenderCache.h"
#include "Terrain/WSFTerrainRenderComponent.h"

/** 无需设备和真实视口，直接验证未注册组件给渲染线程准备的快照。 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainRenderSnapshotTest,
	"WarSim.M2.BattleView.TerrainRenderSnapshot",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainRenderSnapshotTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkGrid;
	FWSFBattleField25D Field;
	Field.Initialize(3, 2, 100.f, FVector2f::ZeroVector);
	FWSFTerrainRenderCache Cache;
	const auto Size = WSFTerrainChunkGrid::Count(Field);
	auto* Component = NewObject<UWSFTerrainRenderComponent>();

	FWSFTerrainRenderPacket Packet;
	auto SetGrid = [&](uint8 Level)
	{
		const TArray<uint8> Levels{Level};
		Packet.Grid = Cache.FindGrid(Field, WSFTerrainChunkGrid::Bounds(Field, Size, 0), Level, FEdges(Levels, Size, 0));
	};
	SetGrid(1);
	Packet.CellSize = Field.CellSize;
	Packet.HeightRange = FVector2f(-60.f, 40.f);
	Packet.Cells = FIntPoint(3, 2);
	auto Ray = MakeShared<FWSFTerrainRayGrid, ESPMode::ThreadSafe>();
	Ray->Size = FIntPoint(2, 2);
	Ray->Positions.Init(FVector3f::ZeroVector, 4);
	Ray->Normals.Init(FVector3f(0, 0, 1), 4);
	Ray->UVs.Init(FVector2f::ZeroVector, 4);
	Ray->Colors.Init(FColor::Black, 4);
	Packet.RayGrid = Ray;
	auto Publish = [&]() { return Component->PublishTerrain(FWSFTerrainRenderPacket(Packet)); };
	const uint64 InitialBytes = Publish();
	const auto Initial = Component->Snapshot;
	if (!TestTrue(TEXT("首帧只提交光追顶点流"), Initial && Initial->RayGrid == Ray && InitialBytes == 4 * 32)) { return false; }
	const auto Bounds = Component->CalcBounds(FTransform::Identity);
	TestTrue(TEXT("格心范围覆盖光栅和光追几何，首尾为半格"), Bounds.BoxExtent.Equals(FVector(150, 100, 50)));

	auto Tint = MakeShared<TArray<FColor>, ESPMode::ThreadSafe>();
	Tint->Init(FColor::Red, 4);
	Packet.RayGrid.Reset();
	Packet.RayColors = Tint;
	const uint64 PaintBytes = Publish();
	const auto Paint = Component->Snapshot;
	TestTrue(TEXT("纯绘制只更新光追颜色，保留几何和历史快照"), PaintBytes == 4 * sizeof(FColor)
		&& Paint->RayGrid == Ray && Paint->RayColors == Tint && !Initial->RayColors);

	Packet.RayColors.Reset();
	Packet.Morph = .5f;
	const uint64 MorphBytes = Publish();
	const auto Morph = Component->Snapshot;
	TestTrue(TEXT("纯渐变不重传属性且保留上一笔光追覆色"), MorphBytes == 0 && Morph->Morph == .5f
		&& Morph->Grid == Initial->Grid && Morph->RayGrid == Ray && Morph->RayColors == Tint);
	SetGrid(0);
	const uint64 SwitchBytes = Publish();
	const auto Switched = Component->Snapshot;
	TestTrue(TEXT("换档只切换同一组索引中的绘制区间"), !SwitchBytes && Switched->Grid != Morph->Grid
		&& Switched->Grid->Family == Morph->Grid->Family && Switched->RayColors == Tint && Switched->RayGrid == Ray);

	Packet.RayGrid = MakeShared<FWSFTerrainRayGrid, ESPMode::ThreadSafe>(*Ray);
	const uint64 PatchBytes = Publish();
	auto Patch = Component->Snapshot;
	TestTrue(TEXT("同尺寸光追更新复用 UV，并解除旧覆色"), !Patch->RayColors && Patch->RayGrid == Packet.RayGrid
		&& PatchBytes == 4 * 24);
	TWeakPtr<const FWSFTerrainRenderPacket, ESPMode::ThreadSafe> Lifetime = Patch;
	Component->DestroyComponent();
	TestTrue(TEXT("销毁组件不使已发布快照失效"), Patch->Grid == Packet.Grid);
	Patch.Reset();
	TestFalse(TEXT("无在途命令时无需等 GC 即可释放快照"), Lifetime.IsValid());
	return true;
}

#endif

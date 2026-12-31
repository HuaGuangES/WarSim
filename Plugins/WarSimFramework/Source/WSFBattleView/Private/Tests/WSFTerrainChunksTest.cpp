// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "WSFBattleWorldSubsystem.h"

/** 在独立临时世界检查真实网格，按块的最小 X 区分首块、相邻块和非整块的尾部。 */
namespace WSFTerrainChunkTests
{
	using namespace UE::Geometry;
	static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	static TArray<UDynamicMeshComponent*> Display(AWSFDynamicBattleTerrainActor& Terrain)
	{
		TArray<UDynamicMeshComponent*> Result;
		Terrain.GetComponents(Result);
		Result.RemoveAll([&](UDynamicMeshComponent* Item)
		{
			return Item == Terrain.GetGroundMeshComponent() || Item == Terrain.GetWaterMeshComponent() || !Item->IsVisible();
		});
		Result.Sort([](const UDynamicMeshComponent& A, const UDynamicMeshComponent& B)
		{
			return A.GetMesh()->GetVertex(0).X < B.GetMesh()->GetVertex(0).X;
		});
		return Result;
	}

	static bool SameSeam(const FDynamicMesh3& Left, const FDynamicMesh3& Right, int32 Expected)
	{
		TMap<double, int32> Row;
		for (int32 Id : Left.VertexIndicesItr())
		{
			const FVector3d P = Left.GetVertex(Id);
			if (P.X == 6350.) { Row.Add(P.Y, Id); }
		}
		if (Row.Num() != Expected) { return false; }
		for (int32 Id : Right.VertexIndicesItr())
		{
			const FVector3d P = Right.GetVertex(Id);
			if (P.X != 6350.) { continue; }
			int32 Other = INDEX_NONE;
			if (!Row.RemoveAndCopyValue(P.Y, Other) || P != Left.GetVertex(Other)
				|| Right.Attributes()->PrimaryNormals()->GetElement(Id) != Left.Attributes()->PrimaryNormals()->GetElement(Other)
				|| Right.Attributes()->PrimaryColors()->GetElement(Id) != Left.Attributes()->PrimaryColors()->GetElement(Other)
				|| Right.Attributes()->PrimaryUV()->GetElement(Id) != Left.Attributes()->PrimaryUV()->GetElement(Other))
			{
				return false;
			}
		}
		return Row.IsEmpty();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainChunkPreviewTest,
	"WarSim.M2.BattleView.TerrainChunksPreview", WSFTerrainChunkTests::Flags)

bool FWSFTerrainChunkPreviewTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(129, 9, 100.f, FVector2f::ZeroVector);
	FWSFTerrainLayers Settings;
	Settings.RenderScale = 4;
	Settings.LodDistanceCm = 2000.f;
	Settings.DetailLimitCm = 7.f;
	Settings.DetailWidth = Settings.DetailHeight = 1;
	Settings.DetailCm = { 100.f };
	Settings.MaskWidth = Settings.MaskHeight = 1;
	Settings.Weights0 = { FColor(128, 0, 0, 0) };
	Settings.Weights1 = { FColor(0, 0, 0, 128) };
	Settings.LayerSlots = { 0, 0, 0, 0, 0, 0, 0, 1 };
	Terrain->SetTerrainLayers(Settings);
	Terrain->SetGroundAppearance(nullptr, { FLinearColor::Green, FLinearColor::Red });
	Terrain->PreviewField(Field, {});
	auto Blocks = Display(*Terrain);
	if (!TestEqual(TEXT("权重图自动开启分块并保留尾块"), Blocks.Num(), 3)) { return false; }
	const auto& First = *Blocks[0]->GetMesh();
	const auto& Middle = *Blocks[1]->GetMesh();
	const auto& Last = *Blocks[2]->GetMesh();
	TestEqual(TEXT("近景每轴四倍细分"), First.TriangleCount(), 64 * 10 * 2 * 16);
	TestEqual(TEXT("尾块覆盖最后半格"), Last.GetVertex(Last.VertexCount() - 1), FVector3d(12900, 900, 7));
	TestTrue(TEXT("第 0 与第 7 通道归一化混色"), First.Attributes()->PrimaryColors()->GetElement(0)
		.Equals(FVector4f(.5f, .5f, 0, 1), .0001f));
	TestTrue(TEXT("精细边与粗边有完整的共同采样点与法线"), SameSeam(First, Middle, 41));
	TestTrue(TEXT("细节不修改逻辑高度与碰撞"), Field.GetCell(0, 0).BaseHeight == 0
		&& Blocks[0]->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
	const FIntRect Dirty(63, 4, 64, 5);
	Field.GetCellMutable(63, 4).BaseHeight = 120.f;
	Terrain->PreviewField(Field, {}, &Dirty);
	TestTrue(TEXT("边缘笔刷同时刷新邻块且只叠加限幅残差"), SameSeam(First, Middle, 41)
		&& First.GetVertex(20 * 257 + 256).Z == 127.);
	Terrain->UpdatePreviewView(Field, {}, FVector(0, 0, 3100));
	TestTrue(TEXT("中景细分降为二倍，边界同步"), First.TriangleCount() == 64 * 10 * 2 * 4 && SameSeam(First, Middle, 21));
	Terrain->UpdatePreviewView(Field, {}, FVector(0, 0, 6000));
	TestTrue(TEXT("远景保留全部格心"), First.TriangleCount() == 64 * 10 * 2 && SameSeam(First, Middle, 11));
	// 远景前两块的长宽相同，第二块走拓扑拷贝。首块含半格，拷贝块只有整格。
	TestTrue(TEXT("复用索引后使用目标格坐标和全图纹理坐标"),
		Middle.GetVertex(1) == FVector3d(6450, 0, 7)
		&& Middle.Attributes()->PrimaryUV()->GetElement(1).Equals(FVector2f(64.5f / 129.f, 0.f)));
	Field.GetCellMutable(64, 4).BaseHeight = -37.f;
	const FIntRect Adjacent(64, 4, 65, 5);
	Terrain->PreviewField(Field, {}, &Adjacent);
	TestTrue(TEXT("拷贝块独立响应后续形变，两块不共享高程与属性"),
		Middle.GetVertex(5 * 65 + 1).Z == -30. && First.GetVertex(5 * 65 + 1).Z == 7.
		&& SameSeam(First, Middle, 11));
	Field.Initialize(130, 9, 125.f, FVector2f(50, 75));
	Terrain->PreviewField(Field, {});
	Blocks = Display(*Terrain);
	if (!TestEqual(TEXT("改宽度后区块数量仍为三个"), Blocks.Num(), 3)) { return false; }
	const auto& End = *Blocks[2]->GetMesh();
	TestEqual(TEXT("尺寸变化重建区块的世界坐标"), End.GetVertex(End.VertexCount() - 1), FVector3d(16300, 1200, 7));
	Terrain->SetTerrainLayers({});
	Terrain->PreviewField(Field, {});
	TestTrue(TEXT("旧场地撤下分块，恢复原有预览"), Display(*Terrain).IsEmpty() && Terrain->GetGroundMeshComponent()->IsVisible());

	// 即使把整张百万格地图都设为近景，也只向预算内的块分配高精度。直接核算拓扑，无须上传百万个顶点。
	using namespace WSFTerrainChunkGrid;
	Field.Initialize(1024, 1024, 100.f, FVector2f::ZeroVector);
	Settings.LodDistanceCm = 1.e6f;
	const FIntPoint Size = Count(Field);
	const auto Scales = ChooseScales(Field, Size, Settings, FVector::ZeroVector);
	int64 Triangles = 0;
	for (int32 I = 0; I < Scales.Num(); ++I)
	{
		const FIntRect Rect = WSFTerrainChunkGrid::Bounds(Field, Size, I);
		const FEdges Edges(Scales, Size, I);
		const int32 W = Rect.Width() * Scales[I];
		const int32 H = Rect.Height() * Scales[I];
		auto Added = [](int32 Ratio) { return Ratio > 1 ? Ratio + 1 : 0; };
		Triangles += 2 * W * H + W * (Added(Edges.North) + Added(Edges.South))
			+ H * (Added(Edges.West) + Added(Edges.East));
	}
	TestTrue(TEXT("接缝开销已计入 300 万三角形预算，优先保留近处精度"),
		Triangles <= WSFBattleGroundPatch::MeshTriangleBudget && Scales[0] == 4 && Scales.Last() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainWeightPaintPreviewTest,
	"WarSim.M2.BattleView.TerrainWeightPaintPreview", WSFTerrainChunkTests::Flags)

bool FWSFTerrainWeightPaintPreviewTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(128, 6, 100.f, FVector2f::ZeroVector);
	Terrain->SetGroundAppearance(nullptr, { FLinearColor::Green, FLinearColor::Red, FLinearColor::Blue });
	Terrain->PreviewField(Field, {});

	FWSFTerrainLayers Layers;
	Layers.RenderScale = 1;
	Layers.MaskWidth = Layers.MaskHeight = 2;
	Layers.LayerSlots = { 0, 2, 0, 0, 0, 0, 0, 1 };
	Layers.Weights0.Init(FColor(0, 0, 0, 0), 4);
	Layers.Weights1.Init(FColor(0, 0, 0, 0), 4);
	Layers.Weights1[0].A = 64;
	const FIntRect Brush(0, 0, 1, 1);
	Terrain->PreviewWeights(Layers, Brush);
	Terrain->PreviewField(Field, {}, &Brush);
	auto Blocks = Display(*Terrain);
	if (!TestEqual(TEXT("首次涂绘自动切换到两个显示分块"), Blocks.Num(), 2)) { return false; }
	const auto& First = *Blocks[0]->GetMesh();
	const auto& Last = *Blocks[1]->GetMesh();
	TestTrue(TEXT("空余权重由绿色逻辑底色补足"), First.Attributes()->PrimaryColors()->GetElement(0)
		.Equals(FVector4f(64.f / 255.f, 191.f / 255.f, 0, 1), .0001f));

	// 刻意让脏区外的源像素与快照不同，随后全刷网格，验证这一笔没有覆盖未提交的区域。
	Layers.Weights0[0].G = 48;
	Layers.Weights1[0].A = 192;
	Layers.Weights1[1].A = 255;
	Terrain->PreviewWeights(Layers, FIntRect(-1, -1, 1, 1));
	Terrain->PreviewField(Field, {}, &Brush);
	TestTrue(TEXT("两组权重局部叠加，保留连续过渡"), First.Attributes()->PrimaryColors()->GetElement(0)
		.Equals(FVector4f(192.f / 255.f, 15.f / 255.f, 48.f / 255.f, 1), .0001f));
	const float Alpha = 1.5f - 63.5f / 64.f;
	TestTrue(TEXT("低分辨率权重的双线性影响跨越分块，边界两侧同步"),
		SameSeam(First, Last, 8) && FMath::IsNearlyEqual(Last.Attributes()->PrimaryColors()->GetElement(0).X,
			Alpha * 192.f / 255.f, .0001f));
	Terrain->PreviewField(Field, {});
	TestTrue(TEXT("重绘后仍仅保留已提交的像素"), Last.Attributes()->PrimaryColors()->GetElement(65)
		.Equals(FVector4f(0, 1, 0, 1), .0001f));
	Field.GetCellMutable(0, 0).BaseHeight = 10.f;
	Terrain->PreviewField(Field, {}, &Brush);
	TestEqual(TEXT("下一笔雕刻恢复高程更新"), First.GetVertex(0).Z, 10.);

	// 编辑模式对空图只预建显示分块。首组和次组权重都只能提交笔刷矩形。
	// 刻意给未提交的远端写入红色，检查它不会随新增通道组提前显现。
	FWSFTerrainLayers Prepared;
	Prepared.bChunked = true;
	Prepared.RenderScale = 1;
	Prepared.LayerSlots = Layers.LayerSlots;
	Terrain->SetTerrainLayers(Prepared);
	Terrain->PreviewField(Field, {});
	auto PreparedBlocks = Display(*Terrain);
	if (!TestEqual(TEXT("空白显示准备完毕"), PreparedBlocks.Num(), 2)) { return false; }
	Prepared.MaskWidth = 128;
	Prepared.MaskHeight = 6;
	Prepared.Weights0.SetNumZeroed(128 * 6);
	Prepared.Weights0[0].G = 64;
	Prepared.Weights0.Last().G = 255;
	Terrain->PreviewWeights(Prepared, Brush);
	Terrain->PreviewField(Field, {}, &Brush);
	Prepared.Weights1.SetNumZeroed(128 * 6);
	Prepared.Weights1[0].A = 64;
	Prepared.Weights1.Last().A = 255;
	Terrain->PreviewWeights(Prepared, Brush);
	Terrain->PreviewField(Field, {}, &Brush);
	Terrain->PreviewField(Field, {});
	const auto Current = Display(*Terrain);
	if (!TestTrue(TEXT("新增通道组沿用两个分块"), Current == PreparedBlocks)) { return false; }
	auto* Distant = Current.Last()->GetMesh();
	TestTrue(TEXT("新组矩形外的未提交值不能污染快照"), Distant->Attributes()->PrimaryColors()
		->GetElement(Distant->VertexCount() - 1).Equals(FVector4f(0, 1, 0, 1), .0001f));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainChunkBattleTest,
	"WarSim.M2.BattleView.TerrainChunksBattle", WSFTerrainChunkTests::Flags)

bool FWSFTerrainChunkBattleTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleField25D Field;
	Field.Initialize(70, 12, 100.f, FVector2f::ZeroVector);
	if (!TestTrue(TEXT("战局建立"), Battle && Battle->StartNewBattleSession({}, Field, {}, {}))) { return false; }
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFTerrainLayers Settings;
	Settings.bChunked = true;
	Settings.RenderScale = 1;
	Settings.DetailWidth = Settings.DetailHeight = 1;
	Settings.DetailCm = { -30.f };
	Terrain->SetTerrainLayers(Settings);
	Terrain->DispatchBeginPlay();
	auto Blocks = Display(*Terrain);
	if (!TestEqual(TEXT("运行时启用两个地面块"), Blocks.Num(), 2)) { return false; }
	const auto& First = *Blocks[0]->GetMesh();
	const auto& Other = *Blocks[1]->GetMesh();
	auto* Collision = Terrain->GetGroundMeshComponent();
	TestTrue(TEXT("高频细节只影响可见地面"), !Collision->IsVisible() && Collision->GetMesh()->GetVertex(0).Z == 0.
		&& Collision->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && First.GetVertex(0).Z == -10.);
	Battle->GetSimulation().DeformTerrainCircle(Field.CellToWorldCenter(63, 4), 90.f, 20.f);
	Terrain->Tick(0.f);
	TestTrue(TEXT("战时形变经过块边界"), SameSeam(First, Other, 14) && First.GetVertex(5 * 65 + 64).Z == 10.);
	const FVector4f Day = First.Attributes()->PrimaryColors()->GetElement(0);
	Battle->GetSimulation().SandboxSetTimeOfDayNormalized(0.f);
	Terrain->Tick(0.f);
	TestTrue(TEXT("地表分块刷新夜间颜色"), First.Attributes()->PrimaryColors()->GetElement(0).X < Day.X);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainWaterDetailTest,
	"WarSim.M2.BattleView.TerrainWaterDetail", WSFTerrainChunkTests::Flags)

bool FWSFTerrainWaterDetailTest::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleField25D Field;
	Field.Initialize(12, 4, 100.f, FVector2f::ZeroVector);
	if (!TestTrue(TEXT("战局建立"), Battle && Battle->StartNewBattleSession({}, Field, {}, {}))) { return false; }
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFTerrainLayers Settings;
	Settings.bChunked = true;
	Settings.RenderScale = 1;
	Settings.DetailWidth = Field.GridWidth;
	Settings.DetailHeight = 1;
	Settings.DetailLimitCm = 10000.f;
	Settings.DetailCm.Init(10.f, Field.GridWidth);
	Settings.DetailCm[0] = -60.f;
	Terrain->SetTerrainLayers(Settings);
	Terrain->DispatchBeginPlay();
	const auto Blocks = Display(*Terrain);
	if (!TestEqual(TEXT("显示地面块"), Blocks.Num(), 1)) { return false; }

	// 取同一行的格心。地面采用一倍精度，此时水网和显示地面都在首尾各有半格。
	auto Vertex = [&](int32 X) { return 2 * (Field.GridWidth + 2) + X + 1; };
	const auto* Ground = Blocks[0]->GetMesh();
	auto& Sim = Battle->GetSimulation();
	TestEqual(TEXT("有高频残差的干地也不预分配水面"), Terrain->GetWaterMeshComponent()->GetMesh()->TriangleCount(), 0);
	TestEqual(TEXT("干地保留正残差"), Ground->GetVertex(Vertex(7)).Z, 10.);
	Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(7, 1), 3.f);
	Sim.GetCellElementMutable(9, 1).bFrozenSurface = true;
	Terrain->Tick(.5f);
	const auto* Water = Terrain->GetWaterMeshComponent()->GetMesh();
	if (!TestTrue(TEXT("局部进水创建水面"), Water && Water->IsVertex(Vertex(9)))) { return false; }
	TestEqual(TEXT("首次漫水复用当前地形拓扑"), Water->TriangleCount(), Terrain->GetGroundMeshComponent()->GetMesh()->TriangleCount());
	TestTrue(TEXT("深凹的干地不漏出远方激活的水面"), Ground->GetVertex(Vertex(0)).Z == -60.
		&& Water->GetVertex(Vertex(0)).Z < Ground->GetVertex(Vertex(0)).Z);
	TestEqual(TEXT("岸线不随残差上限整体下沉"), Water->GetVertex(Vertex(6)).Z, -42.);
	for (int32 X : {7, 9})
	{
		TestTrue(TEXT("浅水和冰面仍在原水位，显示地面留在其下"), Water->GetVertex(Vertex(X)).Z == 6.
			&& Ground->GetVertex(Vertex(X)).Z == 4.);
		TestEqual(TEXT("视觉变化不影响拾取地面"), Terrain->GetGroundMeshComponent()->GetMesh()->GetVertex(Vertex(X)).Z, 0.);
	}
	Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(7, 1), 0.f);
	Terrain->Tick(.5f);
	TestTrue(TEXT("退水恢复原始残差，未融化的冰面仍可见"), Terrain->GetWaterMeshComponent()->IsVisible()
		&& Ground->GetVertex(Vertex(7)).Z == 10. && Ground->GetVertex(Vertex(9)).Z == 4.);
	Sim.GetCellElementMutable(9, 1).bFrozenSurface = false;
	Terrain->ForceRebuildTerrain();
	TestTrue(TEXT("重建时融冰也恢复原始残差"), !Terrain->GetWaterMeshComponent()->IsVisible()
		&& Blocks[0]->GetMesh()->GetVertex(Vertex(9)).Z == 10.);
	return true;
}

#endif

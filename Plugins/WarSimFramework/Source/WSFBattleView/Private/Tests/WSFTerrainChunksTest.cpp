// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Tests/WSFTerrainProbe.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFTerrainChunkTests
{
	static constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	static bool SameSeam(const FWSFTerrainProbe& Left, const FWSFTerrainProbe& Right, int32 Expected)
	{
		// 按实际引用的共享编号查找边界，包括粗块补点，避免按行号推算漏检。
		TMap<double, FWSFTerrainProbe::FVertex> Row;
		TArray<uint16> Ids, Indices;
		Left.Grid().Compact(Ids, Indices);
		for (uint16 Id : Ids)
		{
			if (Id % FWSFTerrainGrid::MasterStride != Left.Grid().Size.X * 2) { continue; }
			const auto P = Left.Read(Id);
			Row.Add(P.Position.Y, P);
		}
		if (Row.Num() != Expected) { return false; }
		Right.Grid().Compact(Ids, Indices);
		for (uint16 Id : Ids)
		{
			if (Id >= FWSFTerrainGrid::MasterPlane || Id % FWSFTerrainGrid::MasterStride != 0) { continue; }
			const auto P = Right.Read(Id);
			FWSFTerrainProbe::FVertex Other;
			if (!Row.RemoveAndCopyValue(P.Position.Y, Other) || P.Position != Other.Position
				|| !P.Normal.Equals(Other.Normal, 1.e-5f) || P.Color != Other.Color || P.UV != Other.UV)
			{
				return false;
			}
		}
		return Row.IsEmpty();
	}
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFDisplayTriangleHeight,
	"WarSim.M2.BattleView.TerrainDisplayTriangles", WSFTerrainChunkTests::Flags)

bool FWSFDisplayTriangleHeight::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(133, 11, 87.5f, FVector2f(-487.5f, -200.f));
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			Field.GetCellMutable(X, Y).BaseHeight = float((X * 7 + Y * 3) % 11) * 17.f;
		}
	}
	Terrain->SetTerrainLayers({});
	Terrain->PreviewField(Field, {});
	for (const double Height : { 100., 12000., 180000. })
	{
		Terrain->UpdatePreviewView(Field, {}, FVector(-400., -100., Height));
		const auto Parts = Display(*Terrain, Field);
		if (!TestEqual(TEXT("普通关卡无额外图层也有显示块"), Parts.Num(), 3)) { return false; }
		bool bDifferent = false;
		for (const auto& Part : Parts)
		{
			for (int32 Id = 0; Id < Part.TriangleCount(); ++Id)
			{
				const FVector3d P = Part.TriangleCenter(Id);
				const FVector2f XY(P.X, P.Y);
				bDifferent |= FMath::Abs(Field.SampleGroundHeight(XY) - P.Z) > .1;
				if (!TestTrue(TEXT("每个三角形重心贴合可见表面，包含补点扇形和短尾段"),
					FMath::Abs(Terrain->SampleDisplayGround(Field, XY) - P.Z) < .005)) { return false; }
			}
		}
		TestTrue(TEXT("起伏样本能区分双线性高度与显示面"), bDifferent);
	}
	return true;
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
	auto Blocks = Display(*Terrain, Field);
	if (!TestEqual(TEXT("带权重的预览保留尾块"), Blocks.Num(), 3)) { return false; }
	const auto& First = Blocks[0];
	const auto& Middle = Blocks[1];
	const auto& Last = Blocks[2];
	TestEqual(TEXT("历史倍率不影响统一近景二倍细分"), First.TriangleCount(), 64 * 10 * 2 * 4);
	TestEqual(TEXT("尾块覆盖最后半格"), Last.Last().Position, FVector3d(12900, 900, 7));
	TestTrue(TEXT("第 0 与第 7 通道归一化混色"), First.Read(0).Color
		.Equals(FVector4f(.5f, .5f, 0, 1), .0001f));
	TestTrue(TEXT("精细边与粗边有完整的共同采样点与法线"), SameSeam(First, Middle, 21));
	TestTrue(TEXT("细节不修改逻辑高度与碰撞"), Field.GetCell(0, 0).BaseHeight == 0
		&& First.Component->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
	const FIntRect Dirty(63, 4, 64, 5);
	Field.GetCellMutable(63, 4).BaseHeight = 120.f;
	Terrain->PreviewField(Field, {}, &Dirty);
	TestTrue(TEXT("边缘笔刷同时刷新邻块且只叠加限幅残差"), SameSeam(First, Middle, 21)
		&& First.Regular(128, 10).Position.Z == 127.);
	Terrain->UpdatePreviewView(Field, {}, FVector(0, 0, 16000));
	TestTrue(TEXT("中景回到格心，边界同步"), First.TriangleCount() == 64 * 10 * 2 && SameSeam(First, Middle, 11));
	Terrain->UpdatePreviewView(Field, {}, FVector(0, 0, 36000));
	TestTrue(TEXT("有旧残差的远景仍保留全部格心"), First.TriangleCount() == 64 * 10 * 2 && SameSeam(First, Middle, 11));
	// 远景前两块共享同一份索引。首块含半格，第二块只有整格，物理坐标要独立解码。
	TestTrue(TEXT("复用索引后使用目标格坐标和全图纹理坐标"),
		First.Grid().Family == Middle.Grid().Family && First.Grid().FirstIndex == Middle.Grid().FirstIndex
		&& Middle.Regular(1, 0).Position == FVector3d(6450, 0, 7)
		&& Middle.Regular(1, 0).UV.Equals(FVector2f(64.5f / 129.f, 0.f)));
	Field.GetCellMutable(64, 4).BaseHeight = -37.f;
	const FIntRect Adjacent(64, 4, 65, 5);
	Terrain->PreviewField(Field, {}, &Adjacent);
	TestTrue(TEXT("共享索引的分块独立响应后续形变"),
		Middle.Regular(1, 5).Position.Z == -30. && First.Regular(1, 5).Position.Z == 7.
		&& SameSeam(First, Middle, 11));
	Field.Initialize(130, 9, 125.f, FVector2f(50, 75));
	Terrain->PreviewField(Field, {});
	Blocks = Display(*Terrain, Field);
	if (!TestEqual(TEXT("改宽度后区块数量仍为三个"), Blocks.Num(), 3)) { return false; }
	const auto& End = Blocks[2];
	TestEqual(TEXT("尺寸变化重建区块的世界坐标"), End.Last().Position, FVector3d(16300, 1200, 7));
	Terrain->SetTerrainLayers({});
	Terrain->PreviewField(Field, {});
	TestTrue(TEXT("无附加图时仍按统一分块预览"), Display(*Terrain, Field).Num() == 3 && !Terrain->GetGroundMeshComponent()->IsVisible());

	// 即使把整张百万格地图都设为近景，也只向预算内的块分配高精度。直接核算拓扑，无须上传百万个顶点。
	using namespace WSFTerrainChunkGrid;
	Field.Initialize(1024, 1024, 100.f, FVector2f::ZeroVector);
	const FIntPoint Size = Count(Field);
	TArray<uint8> Desired;
	Desired.Init(0, Size.X * Size.Y);
	TArray<float> Priority;
	for (int32 I = 0; I < Desired.Num(); ++I) { Priority.Add(float(-I)); }
	const auto Levels = FitLevels(Field, Desired, Priority, WSFBattleGroundPatch::MeshTriangleBudget);
	TestTrue(TEXT("接缝开销已计入 300 万三角形预算，优先保留近处精度"),
		CountTriangles(Field, Levels) <= WSFBattleGroundPatch::MeshTriangleBudget
		&& Levels.Num() == Desired.Num() && Levels[0] == 0 && Levels.Last() > 0);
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
	Layers.MaskWidth = Layers.MaskHeight = 2;
	Layers.LayerSlots = { 0, 2, 0, 0, 0, 0, 0, 1 };
	Layers.Weights0.Init(FColor(0, 0, 0, 0), 4);
	Layers.Weights1.Init(FColor(0, 0, 0, 0), 4);
	Layers.Weights1[0].A = 64;
	const FIntRect Brush(0, 0, 1, 1);
	Terrain->PreviewWeights(Layers, Brush);
	Terrain->PreviewField(Field, {}, &Brush);
	auto Blocks = Display(*Terrain, Field);
	if (!TestEqual(TEXT("首次涂绘沿用两个显示分块"), Blocks.Num(), 2)) { return false; }
	const auto& First = Blocks[0];
	const auto& Last = Blocks[1];
	TestTrue(TEXT("空余权重由绿色逻辑底色补足"), First.Read(0).Color
		.Equals(FVector4f(64.f / 255.f, 191.f / 255.f, 0, 1), .0001f));

	// 刻意让脏区外的源像素与快照不同，随后全刷预览，验证这一笔没有覆盖未提交的区域。
	Layers.Weights0[0].G = 48;
	Layers.Weights1[0].A = 192;
	Layers.Weights1[1].A = 255;
	const auto Previous = Terrain->GetTerrainRenderStats();
	Terrain->PreviewWeights(Layers, FIntRect(-1, -1, 1, 1));
	Terrain->PreviewField(Field, {}, &Brush);
	if (Previous.bGPU)
	{
		const auto& Updated = Terrain->GetTerrainRenderStats();
		TestTrue(TEXT("连续涂绘只上传地表色，不重复上传高度或重建光追几何"),
			Updated.AttributeBytes > Previous.AttributeBytes && Updated.HeightBytes == Previous.HeightBytes
			&& Updated.RayUpdates == Previous.RayUpdates);
	}
	TestTrue(TEXT("两组权重局部叠加，保留连续过渡"), First.Read(0).Color
		.Equals(FVector4f(192.f / 255.f, 15.f / 255.f, 48.f / 255.f, 1), .0001f));
	const float Alpha = 1.5f - 63.5f / 64.f;
	TestTrue(TEXT("低分辨率权重的双线性影响跨越分块，边界两侧同步"),
		SameSeam(First, Last, 15) && FMath::IsNearlyEqual(Last.Read(0).Color.X,
			Alpha * 192.f / 255.f, .0001f));
	Terrain->PreviewField(Field, {});
	TestTrue(TEXT("重绘后仍仅保留已提交的像素"), Last.Regular(65, 0).Color
		.Equals(FVector4f(0, 1, 0, 1), .0001f));
	Field.GetCellMutable(0, 0).BaseHeight = 10.f;
	Terrain->PreviewField(Field, {}, &Brush);
	TestEqual(TEXT("下一笔雕刻恢复高程更新"), First.Read(0).Position.Z, 10.);

	// 编辑模式对空图只预建显示分块。首组和次组权重都只能提交笔刷矩形。
	// 刻意给未提交的远端写入红色，检查它不会随新增通道组提前显现。
	FWSFTerrainLayers Prepared;
	Prepared.LayerSlots = Layers.LayerSlots;
	Terrain->SetTerrainLayers(Prepared);
	Terrain->PreviewField(Field, {});
	auto PreparedBlocks = Display(*Terrain, Field);
	if (!TestEqual(TEXT("空白显示准备完毕"), PreparedBlocks.Num(), 2)) { return false; }
	const auto Blank = Terrain->GetTerrainRenderStats();
	Prepared.MaskWidth = 128;
	Prepared.MaskHeight = 6;
	Prepared.Weights0.SetNumZeroed(128 * 6);
	Prepared.Weights0[0].G = 64;
	Prepared.Weights0.Last().G = 255;
	Terrain->PreviewWeights(Prepared, Brush);
	Terrain->PreviewField(Field, {}, &Brush);
	const auto& Painted = Terrain->GetTerrainRenderStats();
	TestTrue(TEXT("首笔格心权重沿用高度、光追几何和现有分块"),
		Blank.HeightBytes == Painted.HeightBytes && Blank.RayUpdates == Painted.RayUpdates
		&& Blank.ProxyRebuilds == Painted.ProxyRebuilds);
	Prepared.Weights1.SetNumZeroed(128 * 6);
	Prepared.Weights1[0].A = 64;
	Prepared.Weights1.Last().A = 255;
	Terrain->PreviewWeights(Prepared, Brush);
	Terrain->PreviewField(Field, {}, &Brush);
	Terrain->PreviewField(Field, {});
	const auto Current = Display(*Terrain, Field);
	if (!TestTrue(TEXT("新增通道组沿用两个分块"), Current == PreparedBlocks)) { return false; }
	TestTrue(TEXT("新组矩形外的未提交值不能污染快照"),
		Current.Last().Last().Color.Equals(FVector4f(0, 1, 0, 1), .0001f));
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
	Settings.DetailWidth = Settings.DetailHeight = 1;
	Settings.DetailCm = { -30.f };
	Terrain->SetTerrainLayers(Settings);
	Terrain->DispatchBeginPlay();
	auto Blocks = Display(*Terrain, Battle->GetSimulation().GetBattleField());
	if (!TestEqual(TEXT("运行时启用两个地面块"), Blocks.Num(), 2)) { return false; }
	const auto& First = Blocks[0];
	const auto& Other = Blocks[1];
	auto* Collision = Terrain->GetGroundMeshComponent();
	TestTrue(TEXT("高频细节只影响可见地面"), !Collision->IsVisible() && Collision->GetMesh()->GetVertex(0).Z == 0.
		&& Collision->GetCollisionEnabled() == ECollisionEnabled::QueryOnly && First.Read(0).Position.Z == -10.);
	Battle->GetSimulation().DeformTerrainCircle(Field.CellToWorldCenter(63, 4), 90.f, 20.f);
	Terrain->Tick(0.f);
	TestTrue(TEXT("战时形变经过块边界"), SameSeam(First, Other, 27) && First.Regular(128, 10).Position.Z == 10.);
	const FVector4f Day = First.Read(0).Color;
	Battle->GetSimulation().SandboxSetTimeOfDayNormalized(0.f);
	Terrain->Tick(0.f);
	TestTrue(TEXT("地表分块刷新夜间颜色"), First.Read(0).Color.X < Day.X);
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
	Settings.DetailWidth = Field.GridWidth;
	Settings.DetailHeight = 1;
	Settings.DetailLimitCm = 10000.f;
	Settings.DetailCm.Init(10.f, Field.GridWidth);
	Settings.DetailCm[0] = -60.f;
	Terrain->SetTerrainLayers(Settings);
	Terrain->DispatchBeginPlay();
	const auto Blocks = Display(*Terrain, Battle->GetSimulation().GetBattleField());
	if (!TestEqual(TEXT("显示地面块"), Blocks.Num(), 1)) { return false; }

	// 取同一行的格心。近景每轴两段，水网格心仍以一个完整区间编号。
	auto DisplayHeight = [&](int32 X) { return Blocks[0].Regular(2 * (X + 1), 4).Position.Z; };
	auto Vertex = [&](int32 X) { return 2 * (Field.GridWidth + 2) + X + 1; };
	auto& Sim = Battle->GetSimulation();
	TestEqual(TEXT("有高频残差的干地也不预分配水面"), Terrain->GetWaterMeshComponent()->GetMesh()->TriangleCount(), 0);
	TestEqual(TEXT("干地保留正残差"), DisplayHeight(7), 10.);
	Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(7, 1), 3.f);
	Sim.GetCellElementMutable(9, 1).bFrozenSurface = true;
	Terrain->Tick(.5f);
	const auto* Water = Terrain->GetWaterMeshComponent()->GetMesh();
	if (!TestTrue(TEXT("局部进水创建水面"), Water && Water->IsVertex(Vertex(9)))) { return false; }
	TestEqual(TEXT("首次漫水复用当前地形拓扑"), Water->TriangleCount(), Terrain->GetGroundMeshComponent()->GetMesh()->TriangleCount());
	TestTrue(TEXT("深凹的干地不漏出远方激活的水面"), DisplayHeight(0) == -60.
		&& Water->GetVertex(Vertex(0)).Z < DisplayHeight(0));
	TestEqual(TEXT("岸线不随残差上限整体下沉"), Water->GetVertex(Vertex(6)).Z, -42.);
	for (int32 X : {7, 9})
	{
		TestTrue(TEXT("浅水和冰面仍在原水位，显示地面留在其下"), Water->GetVertex(Vertex(X)).Z == 6.
			&& DisplayHeight(X) == 4.);
		TestEqual(TEXT("视觉变化不影响拾取地面"), Terrain->GetGroundMeshComponent()->GetMesh()->GetVertex(Vertex(X)).Z, 0.);
	}
	Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(7, 1), 0.f);
	Terrain->Tick(.5f);
	TestTrue(TEXT("退水恢复原始残差，未融化的冰面仍可见"), Terrain->GetWaterMeshComponent()->IsVisible()
		&& DisplayHeight(7) == 10. && DisplayHeight(9) == 4.);
	Sim.GetCellElementMutable(9, 1).bFrozenSurface = false;
	Terrain->ForceRebuildTerrain();
	TestTrue(TEXT("重建时融冰也恢复原始残差"), !Terrain->GetWaterMeshComponent()->IsVisible()
		&& DisplayHeight(9) == 10.);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainCameraLOD,
	"WarSim.M2.BattleView.TerrainLOD.Camera", WSFTerrainChunkTests::Flags)

bool FWSFTerrainCameraLOD::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(37, 11, 100.f, FVector2f::ZeroVector);
	Terrain->SetTerrainLayers({});
	const FVector Eye(1800., 500., 8000.);
	const FVector Down(0., 0., -1.);
	Terrain->UpdatePreviewView(Field, {}, Eye, FWSFTerrainView::Perspective(Down, 1280, 90));
	Terrain->PreviewField(Field, {});
	auto Level = [&]() { return int32(Terrain->GetDisplayLODLevels()[0]); };
	TestEqual(TEXT("原始分辨率一格一段"), Level(), 1);
	Terrain->UpdatePreviewView(Field, {}, Eye, FWSFTerrainView::Perspective(Down, 2560, 90));
	TestEqual(TEXT("相机不动，分辨率翻倍升至近景"), Level(), 0);
	Terrain->UpdatePreviewView(Field, {}, Eye, FWSFTerrainView::Perspective(Down, 2560, 135));
	TestEqual(TEXT("同位置同分辨率改变视场角也会换档"), Level(), 1);
	Terrain->UpdatePreviewView(Field, {}, Eye, FWSFTerrainView::Orthographic(Down, 100.f));
	TestEqual(TEXT("正交远景每八格一段"), Level(), 4);
	Terrain->UpdatePreviewView(Field, {}, Eye, FWSFTerrainView::Orthographic(Down, 4.f));
	TestEqual(TEXT("正交放大到近景"), Level(), 0);
	const uint64 Built = Terrain->GetDisplayRebuildCount();
	for (int32 I = 0; I < 12; ++I)
	{
		Terrain->UpdatePreviewView(Field, {}, FVector(1000., 500., I % 2 == 0 ? 5100. : 5600.));
	}
	TestEqual(TEXT("阈值附近往返不会重建"), Terrain->GetDisplayRebuildCount(), Built);
	Terrain->UpdatePreviewView(Field, {}, Eye);
	TestEqual(TEXT("超出迟滞区正常降档"), Level(), 1);
	Terrain->UpdatePreviewView(Field, {}, FVector(1800., 500., 5100.));
	TestEqual(TEXT("回到迟滞区保持较粗一档"), Level(), 1);

	// 正交外接圆半径 1000 cm，地形半对角线约 1930 cm。小幅平移不能在视锥边缘反复启停。
	const auto Window = FWSFTerrainView::Orthographic(Down, 5.f, FIntPoint(320, 240));
	auto Offset = [&](double X) { Terrain->UpdatePreviewView(Field, {}, FVector(1850. + X, 550., 8000.), Window); };
	Offset(0.);
	Offset(3400.);
	TestEqual(TEXT("视野外保留退出缓冲"), Level(), 0);
	Offset(3900.);
	TestEqual(TEXT("离开缓冲带后降低精度"), Level(), 4);
	Offset(3200.);
	TestEqual(TEXT("返回缓冲带内保持低档"), Level(), 4);
	Offset(2800.);
	TestEqual(TEXT("进入视野前恢复近景"), Level(), 0);

	FWSFTerrainLayers Legacy;
	Legacy.DetailWidth = 74;
	Legacy.DetailHeight = 1;
	Legacy.DetailLimitCm = 60.f;
	for (int32 I = 0; I < Legacy.DetailWidth; ++I) { Legacy.DetailCm.Add(I % 2 ? 60.f : -60.f); }
	Terrain->SetTerrainLayers(Legacy);
	Terrain->UpdatePreviewView(Field, {}, Eye);
	Terrain->PreviewField(Field, {});
	TestEqual(TEXT("旧图高频残差仍参与屏幕误差评估"), Level(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainFanTransition, "WarSim.M2.BattleView.TerrainLOD.FanTransition",
	WSFTerrainChunkTests::Flags)

bool FWSFTerrainFanTransition::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(127, 63, 100.f, FVector2f::ZeroVector);
	Field.GetCellMutable(10, 16).BaseHeight = 100.f;
	Field.GetCellMutable(64, 16).BaseHeight = 80.f;
	Terrain->SetTerrainLayers({});
	auto Zoom = [&](float Pixels)
	{
		Terrain->UpdatePreviewView(Field, {}, FVector(6400., 3200., 2000.),
			FWSFTerrainView::Orthographic(FVector(0., 0., -1.), 1.f / Pixels));
	};
	Zoom(.12f);
	Terrain->PreviewField(Field, {});
	Zoom(.075f);
	Zoom(.0681f);
	const auto Before = Terrain->GetDisplayLODLevels();
	TestTrue(TEXT("左近右远，粗端存在过渡扇面"), Before.Num() == 2 && Before[0] == 0 && Before[1] == 1);
	const FVector2f Center(6400.f, 1600.f);
	const float FanHeight = Terrain->SampleDisplayGround(Field, Center);
	Zoom(.0679f);
	const auto After = Terrain->GetDisplayLODLevels();
	TestTrue(TEXT("左侧降档后两侧同档，扇面消失"), After.Num() == 2 && After[0] == 1 && After[1] == 1);
	const float PlainHeight = Terrain->SampleDisplayGround(Field, Center);
	TestTrue(TEXT("右侧对角线中心为 40 厘米"), FMath::IsNearlyEqual(PlainHeight, 40.f, .01f));
	TestTrue(TEXT("共边合并前扇心已经回到原三角面"), FMath::IsNearlyEqual(FanHeight, PlainHeight, .01f));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainRidgeLOD,
	"WarSim.M2.BattleView.TerrainLOD.Ridge", WSFTerrainChunkTests::Flags)

bool FWSFTerrainRidgeLOD::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(257, 13, 100.f, FVector2f::ZeroVector);
	const FVector Eye(12000., 500., 90000.);
	const auto Ortho = FWSFTerrainView::Orthographic(FVector(0., 0., -1.), 100.f);
	Terrain->UpdatePreviewView(Field, {}, Eye, Ortho);
	Terrain->SetTerrainLayers({});
	Terrain->PreviewField(Field, {});
	auto Levels = [&]() { return Terrain->GetDisplayLODLevels(); };
	if (!TestTrue(TEXT("平原使用最粗档"), Levels().Num() == 5 && Levels()[0] == 4 && Levels()[4] == 4)) { return false; }
	const FIntRect Ridge(12, 0, 13, Field.GridHeight);
	for (int32 Y = 0; Y < Field.GridHeight; ++Y) { Field.GetCellMutable(12, Y).BaseHeight = 550.f; }
	Terrain->PreviewField(Field, {}, &Ridge);
	TestTrue(TEXT("同一投影按最大误差保护单格山脊，相邻逐级过渡"),
		Levels()[0] == 1 && Levels()[1] == 2 && Levels()[2] == 3 && Levels()[3] == 4 && Levels()[4] == 4
		&& Terrain->SampleDisplayGround(Field, Field.CellToWorldCenter(12, 2)) == 550.f);
	auto Parts = Display(*Terrain, Field);
	if (!TestEqual(TEXT("五个显示块"), Parts.Num(), 5)) { return false; }
	TestTrue(TEXT("粗边补点后两边的高程、法线、权重颜色和 UV 相同"),
		SameSeam(Parts[0], Parts[1], 15));
	// 改动公共边上的非粗格心，局部更新必须同时刷新粗边补点、扇形三角面和相邻法线。
	const FIntRect Border(63, 4, 64, 5);
	Field.GetCellMutable(63, 4).BaseHeight = 80.f;
	const auto Before = Terrain->GetTerrainRenderStats();
	Terrain->PreviewField(Field, {}, &Border);
	if (Before.bGPU)
	{
		TestEqual(TEXT("粗细块共享的格心只提交一次高度"), Terrain->GetTerrainRenderStats().HeightBytes,
			Before.HeightBytes + uint64(sizeof(float)));
	}
	TestTrue(TEXT("边缘增量刷新"), SameSeam(Parts[0], Parts[1], 15));
	auto* Full = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	Full->SetTerrainLayers({});
	Full->UpdatePreviewView(Field, {}, Eye, Ortho);
	Full->PreviewField(Field, {});
	auto Reference = Display(*Full, Field);
	bool bMatch = Reference.Num() == Parts.Num();
	for (int32 I = 0; bMatch && I < Parts.Num(); ++I)
	{
		const auto& A = Parts[I];
		const auto& B = Reference[I];
		bMatch = A.SameSurface(B);
		for (int32 J = 0; bMatch && J < A.TriangleCount(); ++J)
		{
			const FVector3d P = A.TriangleCenter(J);
			bMatch = FMath::Abs(Terrain->SampleDisplayGround(Field, FVector2f(P.X, P.Y)) - P.Z) < .01;
		}
	}
	TestTrue(TEXT("局部与全量形变结果一致，各档实际三角面均贴地"), bMatch);
	for (int32 Y = 0; Y < Field.GridHeight; ++Y) { Field.GetCellMutable(12, Y).BaseHeight = 0.f; }
	Terrain->PreviewField(Field, {}, &Ridge);
	TestEqual(TEXT("撤销山脊后恢复粗档"), int32(Levels()[0]), 4);
	FWSFTerrainLayers Painted;
	Painted.MaskWidth = Field.GridWidth;
	Painted.MaskHeight = 1;
	Painted.Weights0.Init(FColor(0, 0, 0, 0), Field.GridWidth);
	Painted.Weights0[12] = FColor(255, 0, 0, 0);
	Terrain->SetTerrainLayers(Painted);
	Terrain->PreviewField(Field, {});
	TestTrue(TEXT("单格宽的权重道路不被跨格采样跳过"), Levels()[0] == 1 && Levels()[4] == 4);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBattleLOD,
	"WarSim.M2.BattleView.TerrainLOD.Battle", WSFTerrainChunkTests::Flags)

bool FWSFTerrainBattleLOD::RunTest(const FString& Parameters)
{
	using namespace WSFTerrainChunkTests;
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleField25D Source;
	Source.Initialize(129, 9, 100.f, FVector2f::ZeroVector);
	if (!Battle || !Battle->StartNewBattleSession({}, Source, {}, {})) { return false; }
	auto& Sim = Battle->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	auto& Eyes = World->ViewLocationsRenderedLastFrame;
	Eyes = { FVector(3200., 450., 90000.) };
	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	Terrain->SetTerrainLayers({});
	Terrain->DispatchBeginPlay();
	auto Levels = [&]() { return Terrain->GetDisplayLODLevels(); };
	if (!TestTrue(TEXT("战局初始远景跨格显示"), Levels().Num() == 3 && Levels()[0] == 4)) { return false; }
	auto Fingerprint = [&]()
	{
		FWSFChecksum Value;
		Field.AppendChecksum(Value);
		return Value.Finalize();
	};
	const auto Initial = Fingerprint();
	const uint32 GroundRevision = Sim.GetGroundHeightRevision();
	const auto* Base = Terrain->GetGroundMeshComponent();
	const int32 CollisionFaces = Base->GetMesh()->TriangleCount();
	Eyes[0].Z = 500.;
	Terrain->Tick(.01f);
	TestTrue(TEXT("战局相机只改变显示档，不触碰仿真或碰撞"), Levels()[0] == 0 && Fingerprint() == Initial
		&& Sim.GetGroundHeightRevision() == GroundRevision && Base->GetMesh()->TriangleCount() == CollisionFaces
		&& Base->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
	Eyes[0].Z = 90000.;
	Terrain->Tick(.01f);
	const FVector2f Center = Field.CellToWorldCenter(63, 4);
	Sim.DeformTerrainCircle(Center, 90.f, 500.f);
	Terrain->Tick(.01f);
	TestTrue(TEXT("单点战时形变强制重算跨边界误差"), Levels()[0] <= 1 && Levels()[1] <= 1
		&& FMath::IsNearlyEqual(Terrain->SampleDisplayGround(Field, Center), Field.GetCell(63, 4).BaseHeight)
		&& Fingerprint() != Initial);
	Sim.DeformTerrainCircle(Center, 90.f, -500.f);
	Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(20, 4), 10.f);
	Terrain->Tick(.5f);
	TestTrue(TEXT("水面保护当前岸线的格心采样"), Terrain->GetWaterMeshComponent()->IsVisible() && Levels()[0] <= 1);
	FWSFBattleField25D Larger;
	Larger.Initialize(131, 18, 100.f, FVector2f::ZeroVector);
	Terrain->PreviewField(Larger, {});
	TestTrue(TEXT("大预览不沿用战局湿格和旧拓扑"), Levels()[0] == 4 && !Terrain->GetWaterMeshComponent()->IsVisible());
	Terrain->ForceRebuildTerrain();
	TestTrue(TEXT("预览结束恢复当前战局的水网和地表"), Levels()[0] <= 1 && Terrain->GetWaterMeshComponent()->IsVisible());
	return true;
}

#endif

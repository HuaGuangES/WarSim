// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <limits>

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Determinism/WSFChecksum.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Tests/WSFTerrainProbe.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFBattleGroundPreviewTest.cpp
 * @brief 临时世界中对照增量及完整分块预览与战局表现，覆盖场地边界和细分切换。
 */

namespace WSFBattleGroundTests
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattleGroundAppearanceTest,
	"WarSim.M2.BattleView.GroundAppearance", WSFBattleGroundTests::Flags)

bool FWSFBattleGroundAppearanceTest::RunTest(const FString& Parameters)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleField25D Field;
	Field.Initialize(32, 16, 100.f, FVector2f(-1600, -800));
	if (!TestTrue(TEXT("开启晴昼战局"), Battle && Battle->StartNewBattleSession({}, Field, {}, {})))
	{
		return false;
	}

	auto* Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	Terrain->DispatchBeginPlay();
	auto* Ground = Terrain->GetGroundMeshComponent();
	auto* DefaultMaterial = Ground->GetMaterial(0);
	auto* Substitute = UMaterial::GetDefaultMaterial(MD_Surface);
	TestTrue(TEXT("战局地面仅保留拾取几何"), !Ground->IsVisible() && Ground->GetMesh()->VertexCount() > 0
		&& !Ground->GetMesh()->HasAttributes());
	auto Color = [&]()
	{
		float Height;
		FVector4f Tint;
		FVector3f Normal;
		Terrain->InspectDisplayPoint(Battle->GetSimulation().GetBattleField(), FVector2f(.5f, .5f), Height, Tint, Normal);
		return Tint;
	};
	const FVector4f DefaultColor = Color();
	FWSFChecksum Before;
	Battle->GetSimulation().GetBattleField().AppendChecksum(Before);

	Terrain->SetGroundAppearance(Substitute, { FLinearColor(0.7f, 0.3f, 0.2f) });
	Terrain->Tick(0.f);
	TestTrue(TEXT("无环境修订也立即采用宿主地面外观"), Substitute && Ground->GetMaterial(0) == Substitute
		&& Color() == FVector4f(0.7f, 0.3f, 0.2f, 1.f));
	TestTrue(TEXT("水面保留原材质"), Terrain->GetWaterMeshComponent()->GetMaterial(0) == DefaultMaterial);
	Battle->GetSimulation().SandboxSetTimeOfDayNormalized(0.f);
	Terrain->Tick(0.f);
	TestTrue(TEXT("宿主底色仍叠加夜间照明"), Color().X < 0.7f);
	Battle->GetSimulation().SandboxSetTimeOfDayNormalized(0.5f);
	Terrain->SetGroundAppearance(nullptr, { FLinearColor(std::numeric_limits<float>::infinity(), 1.f, 0.f) });
	Terrain->Tick(0.f);
	TestTrue(TEXT("空材质与非有限配色回退到默认地貌"), Ground->GetMaterial(0) == DefaultMaterial && Color() == DefaultColor);
	FWSFChecksum After;
	Battle->GetSimulation().GetBattleField().AppendChecksum(After);
	TestEqual(TEXT("外观切换不改变场地指纹"), After.Finalize(), Before.Finalize());

	// 同一实例从战局转预览再恢复，应区分两个组件原有的选择开关。
	Ground->bSelectable = true;
	Terrain->GetWaterMeshComponent()->bSelectable = false;
	Terrain->PreviewField(Field, {});
	Terrain->PreviewField(Field, {});
	TestTrue(TEXT("复用战局实例预览时仅显示分块，禁用战局拾取与选择"),
		!Ground->IsVisible() && !Ground->bSelectable && !Terrain->GetWaterMeshComponent()->bSelectable
		&& Ground->GetCollisionEnabled() == ECollisionEnabled::NoCollision
		&& WSFTerrainChunkTests::Display(*Terrain, Field).Num() == 1);
	Terrain->ForceRebuildTerrain();
	TestTrue(TEXT("重回战局后恢复原选择权限和拾取碰撞"), Ground->bSelectable
		&& !Terrain->GetWaterMeshComponent()->bSelectable && Ground->GetCollisionEnabled() == ECollisionEnabled::QueryOnly);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattlePreviewTriangleBudgetTest,
	"WarSim.M2.BattleView.PreviewTriangleBudget", WSFBattleGroundTests::Flags)

bool FWSFBattlePreviewTriangleBudgetTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleGroundPatch;
	// 场地预检需保证战局碰撞与水网可以完整铺设。直接构造等价的档位计数，避免分配数百万个三角形。
	TestTrue(TEXT("常用大图可以保留全部格心"), CanPreviewGrid(1024, 1024));
	TestFalse(TEXT("基础网格超预算时拒绝预览"), CanPreviewGrid(2048, 2048));
	TArray<int32> Counts;
	Counts.Init(0, MaxLevel + 1);
	Counts[MaxLevel] = 1023 * 1023;
	TestEqual(TEXT("百万格全图极端高差时仅保留基础拓扑"),
		int32(ChooseMeshLimit(1024, 1024, Counts)), 0);

	Counts[0] = Counts[MaxLevel] - 4;
	Counts[MaxLevel] = 4;
	TestEqual(TEXT("同尺寸大图仅有局部高峰时恢复最高精度"),
		int32(ChooseMeshLimit(1024, 1024, Counts)), MaxLevel);

	Counts[0] = 0;
	Counts[MaxLevel] = 511 * 511;
	const uint8 Limit = ChooseMeshLimit(512, 512, Counts);
	const auto Cost = [&](uint8 Level)
	{
		return 4096 + int64(Counts[MaxLevel]) * GetPattern(Level).Triangles.Num();
	};
	TestTrue(TEXT("含外圈半格后采用预算内的最高可用细分档位"),
		Limit > 0 && Limit < MaxLevel && Cost(Limit) <= MeshTriangleBudget && Cost(Limit + 1) > MeshTriangleBudget);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattleGroundPreviewTest,
	"WarSim.M2.BattleView.GroundPreview", WSFBattleGroundTests::Flags)

bool FWSFBattleGroundPreviewTest::RunTest(const FString& Parameters)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* Preview = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Reference = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFBattleField25D Field;
	Field.Initialize(64, 34, 100.f, FVector2f(-3200, -1700));
	const TArray<FLinearColor> Colors = { FLinearColor::Red, FLinearColor::Green };
	// 故意不调用 SetTerrainLayers。空白关卡和已有图层的关卡应走相同的分块路径。
	const auto View = FWSFTerrainView::Orthographic(FVector(0., 0., -1.), 25.f);
	for (auto* Actor : {Preview, Reference})
	{
		Actor->SetGroundAppearance(nullptr, Colors);
		Actor->UpdatePreviewView(Field, {}, FVector(0., 0., 10000.), View);
	}
	Preview->PreviewField(Field, {});
	const auto* Ground = Preview->GetGroundMeshComponent();
	TestTrue(TEXT("空白预览无全图地面、水面或拾取碰撞"), !Ground->IsVisible() && Ground->GetMesh()->VertexCount() == 0
		&& !Preview->GetWaterMeshComponent()->IsVisible() && Preview->GetWaterMeshComponent()->GetMesh()->VertexCount() == 0
		&& Ground->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
	const auto Blocks = WSFTerrainChunkTests::Display(*Preview, Field);
	if (!TestEqual(TEXT("默认预览包含一个可见分块"), Blocks.Num(), 1)) { return false; }
	const auto& Local = Blocks[0];
	const auto Initial = Preview->GetDisplayChunkCounts(0);
	if (!TestTrue(TEXT("远看平地使用跨格档位，分块不可选且无碰撞"), Local.Grid().Level > 1
		&& !Local.Component->bSelectable && Local.Component->GetCollisionEnabled() == ECollisionEnabled::NoCollision))
	{
		return false;
	}
	auto SameGround = [&]()
	{
		Reference->PreviewField(Field, {});
		const auto Full = WSFTerrainChunkTests::Display(*Reference, Field);
		return Full.Num() == 1 && Local.SameSurface(Full[0]);
	};

	// 相机始终不动。单点高峰造成的屏幕投影误差必须单独触发升档。
	const FIntRect Center(32, 17, 33, 18);
	auto& Peak = Field.GetCellMutable(32, 17);
	Peak.BaseHeight = 400.f;
	Preview->PreviewField(Field, {}, &Center);
	TestTrue(TEXT("细分升级后与完整预览一致"), SameGround());
	const int32 BaseVertices = (Field.GridWidth + 2) * (Field.GridHeight + 2);
	if (!TestTrue(TEXT("局部高峰触发每格二倍细分且峰顶高度准确"), Local.Grid().Level == 0
		&& Preview->GetDisplayChunkCounts(0).X > BaseVertices && Local.Regular(66, 36).Position.Z == 400.))
	{
		return false;
	}
	const FVector3f FarNormal = Local.Read(0).Normal;
	const FVector3f Slope = Local.Regular(64, 36).Normal;
	Peak.BaseHeight = 480.f;
	Preview->PreviewField(Field, {}, &Center);
	TestTrue(TEXT("同档局部高程、相邻法线与完整预览一致"), SameGround()
		&& Local.Regular(66, 36).Position.Z == 480. && Local.Regular(64, 36).Normal != Slope);
	TestTrue(TEXT("远端法线保持原值"), Local.Read(0).Normal == FarNormal);

	const auto Grid = Local.Tile().Grid;
	const auto Midpoint = Local.Regular(65, 36);
	const auto Stamp = Preview->GetTerrainRenderStats().TopologyChanges;
	Peak.TerrainPaletteIndex = 1;
	Preview->PreviewField(Field, {}, &Center);
	const auto Blend = Local.Regular(65, 36);
	TestTrue(TEXT("涂绘不换索引或改变几何"), Grid == Local.Tile().Grid
		&& Preview->GetTerrainRenderStats().TopologyChanges == Stamp
		&& Blend.Position == Midpoint.Position && Blend.Normal == Midpoint.Normal);
	TestTrue(TEXT("细分点同步邻接底色"), SameGround());
	TestTrue(TEXT("峰顶与相邻格心的中点按等权混色"), Blend.Color.Equals(FVector4f(.5f, .5f, 0, 1), 1.e-5f)
		&& Midpoint.Color == FVector4f(1, 0, 0, 1));

	Field.GetCellMutable(0, 0).BaseHeight = 30.f;
	const FIntRect Corner(-1, -1, 1, 1);
	Preview->PreviewField(Field, {}, &Corner);
	TestTrue(TEXT("边缘半格更新后与完整预览一致"), Local.Read(0).Position.Z == 30. && SameGround());
	Peak.BaseHeight = 0.f;
	Preview->PreviewField(Field, {}, &Center);
	TestTrue(TEXT("抹平高峰后移除额外细分，仍保留涂绘地表的格心"),
		Preview->GetDisplayChunkCounts(0).X == BaseVertices && SameGround());
	Peak.TerrainPaletteIndex = 0;
	Field.GetCellMutable(0, 0).BaseHeight = 0.f;
	const FIntRect Restore(0, 0, 33, 18);
	Preview->PreviewField(Field, {}, &Restore);
	TestTrue(TEXT("清除地表差异后恢复原先的跨格档位"), Initial == Preview->GetDisplayChunkCounts(0) && SameGround());
	return !HasAnyErrors();
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <limits>

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Determinism/WSFChecksum.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/World.h"
#include "Materials/Material.h"
#include "Misc/ScopeExit.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFBattleGroundPreviewTest.cpp
 * @brief 临时世界中对照同步后的静态网格、完整重建结果与战局表现，覆盖场地边界和细分切换。
 */

namespace WSFBattleGroundTests
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	static bool SameGround(const UE::Geometry::FDynamicMesh3& Local, const UE::Geometry::FDynamicMesh3& Full)
	{
		if (Local.TriangleCount() != Full.TriangleCount() || Local.VertexCount() != Full.VertexCount())
		{
			return false;
		}
		const auto* A = Local.Attributes();
		const auto* B = Full.Attributes();
		for (int32 Id : Local.VertexIndicesItr())
		{
			// 局部法线按顶点汇总，整图法线按面并行汇总，浮点累加顺序允许极小差异。
			if (Local.GetVertex(Id) != Full.GetVertex(Id)
				|| A->PrimaryUV()->GetElement(Id) != B->PrimaryUV()->GetElement(Id)
				|| !A->PrimaryNormals()->GetElement(Id).Equals(B->PrimaryNormals()->GetElement(Id), 1.e-5f)
				|| A->PrimaryColors()->GetElement(Id) != B->PrimaryColors()->GetElement(Id))
			{
				return false;
			}
		}
		return true;
	}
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
	auto Color = [&]() { return Ground->GetMesh()->Attributes()->PrimaryColors()->GetElement(0); };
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
	TestTrue(TEXT("预览不可选中"), !Ground->bSelectable && !Terrain->GetWaterMeshComponent()->bSelectable);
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
	// 直接构造等价的档位计数，避免为验证极端高差而实际分配数百万个三角形。
	TestTrue(TEXT("常用大图可以保留全部格心"), CanPreviewGrid(1024, 1024));
	TestFalse(TEXT("基础网格超预算时拒绝预览"), CanPreviewGrid(2048, 2048));
	TArray<int32> Counts;
	Counts.Init(0, MaxLevel + 1);
	Counts[MaxLevel] = 1023 * 1023;
	TestEqual(TEXT("百万格全图极端高差时仅保留基础拓扑"),
		int32(ChoosePreviewLimit(1024, 1024, Counts)), 0);

	Counts[0] = Counts[MaxLevel] - 4;
	Counts[MaxLevel] = 4;
	TestEqual(TEXT("同尺寸大图仅有局部高峰时恢复最高精度"),
		int32(ChoosePreviewLimit(1024, 1024, Counts)), MaxLevel);

	Counts[0] = 0;
	Counts[MaxLevel] = 511 * 511;
	const uint8 Limit = ChoosePreviewLimit(512, 512, Counts);
	const auto Cost = [&](uint8 Level)
	{
		return 4096 + int64(Counts[MaxLevel]) * GetPattern(Level).Triangles.Num();
	};
	TestTrue(TEXT("含外圈半格后采用预算内的最高可用细分档位"),
		Limit > 0 && Limit < MaxLevel && Cost(Limit) <= PreviewTriangleBudget && Cost(Limit + 1) > PreviewTriangleBudget);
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
	Preview->SetGroundAppearance(nullptr, Colors);
	Reference->SetGroundAppearance(nullptr, Colors);
	Preview->PreviewField(Field, {});
	auto* Ground = Preview->GetGroundMeshComponent();
	auto* Local = Ground->GetMesh();
	auto* Full = Reference->GetGroundMeshComponent()->GetMesh();
	TestTrue(TEXT("场地预览不生成水面或拾取碰撞"), !Preview->GetWaterMeshComponent()->IsVisible()
		&& Preview->GetWaterMeshComponent()->GetMesh()->VertexCount() == 0
		&& Ground->GetCollisionEnabled() == ECollisionEnabled::NoCollision);

	const FIntRect Center(32, 17, 33, 18);
	auto& Peak = Field.GetCellMutable(32, 17);
	Peak.BaseHeight = 400.f;
	Preview->PreviewField(Field, {}, &Center);
	Reference->PreviewField(Field, {});
	TestTrue(TEXT("细分升级后与完整预览一致"), WSFBattleGroundTests::SameGround(*Local, *Full));
	const int32 BaseVertices = (Field.GridWidth + 2) * (Field.GridHeight + 2);
	if (!TestTrue(TEXT("局部高峰触发细分"), Local->VertexCount() > BaseVertices))
	{
		return false;
	}
	const auto FarNormal = Local->Attributes()->PrimaryNormals()->GetElement(0);
	Peak.BaseHeight = 480.f;
	Preview->PreviewField(Field, {}, &Center);
	Reference->PreviewField(Field, {});
	TestTrue(TEXT("同档局部高程、相邻法线与完整预览一致"), WSFBattleGroundTests::SameGround(*Local, *Full));
	TestTrue(TEXT("远端法线保持原值"), Local->Attributes()->PrimaryNormals()->GetElement(0) == FarNormal);

	Local->SetShapeChangeStampEnabled(true);
	const uint32 Stamp = Local->GetShapeChangeStamp();
	Peak.TerrainPaletteIndex = 1;
	Preview->PreviewField(Field, {}, &Center);
	Reference->PreviewField(Field, {});
	TestEqual(TEXT("涂绘不改写几何"), Local->GetShapeChangeStamp(), Stamp);
	TestTrue(TEXT("细分点同步邻接底色"), WSFBattleGroundTests::SameGround(*Local, *Full));
	const FVector4f Blend = Local->Attributes()->PrimaryColors()->GetElement(BaseVertices);
	TestTrue(TEXT("高峰与周边地表连续过渡"), Blend.X > 0 && Blend.Y > 0 && Blend.Z == 0);

	Field.GetCellMutable(0, 0).BaseHeight = 30.f;
	const FIntRect Corner(-1, -1, 1, 1);
	Preview->PreviewField(Field, {}, &Corner);
	Reference->PreviewField(Field, {});
	TestTrue(TEXT("边缘半格更新后与完整预览一致"), Local->GetVertex(0).Z == 30.0
		&& WSFBattleGroundTests::SameGround(*Local, *Full));
	Peak.BaseHeight = 0.f;
	Preview->PreviewField(Field, {}, &Center);
	TestEqual(TEXT("恢复地形时移除多余细分点"), Local->VertexCount(), BaseVertices);
	return true;
}

#endif

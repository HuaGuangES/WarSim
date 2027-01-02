// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFBattleScenario.h"
#include "Battle/WSFScenarioPlan.h"
#include "Components/DynamicMeshComponent.h"
#include "Data/WSFTroopTypes.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "PhysicsEngine/BodySetup.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainPalette.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "Terrain/WSFWaterBoundaryActor.h"
#include "UObject/StrongObjectPtr.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFScenarioValidationTest.cpp
 * @brief 从无初始军令的场景核对候选表行、覆盖参数与第一次发令，预检不能依赖已建好的路线。
 */

namespace WSFScenarioValidationTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 单兵从平地中央出发，地表和兵种表只由本用例持有。 */
	struct FFixture
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AWSFBattleScenario* Entry = World->SpawnActor<AWSFBattleScenario>();
		AWSFSquadSpawner* Start = World->SpawnActor<AWSFSquadSpawner>();
		UWSFBattleScenarioAsset* Preset = NewObject<UWSFBattleScenarioAsset>(Entry);

		FFixture()
		{
			// 重开和接管都会销毁旧表现，保持上下文有效直到最后一次清理结束。
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			Entry->Preset = Preset;
			Preset->bAllowFallbackVisuals = true;
			Preset->bStartPaused = true;
			Preset->bDynamicTerrain = false;
			Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
			Preset->FieldAsset->Field.Initialize(41, 17, 100, FVector2f(-2050, -850));
			Preset->FieldAsset->Palette.Add(NewObject<UWSFTerrainProfile>(Preset));
			Preset->CostPaletteIndex = 0;
			Preset->TroopTable = NewObject<UDataTable>(Preset);
			Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
			Start->TroopRow = TEXT("First");
			Preset->TroopTable->AddRow(Start->TroopRow, FWSFTroopTableRow());
		}

		~FFixture()
		{
			Entry->StopScenario();
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}

		/** 只比较同场地、同兵种、相同路程的固定步数，与宿主帧率无关。 */
		int32 March(FWSFScenarioOptions Options, float ExpectedCost)
		{
			if (!Entry->RestartScenario(Options))
			{
				return INDEX_NONE;
			}
			const auto Id = Entry->GetPrimarySquad();
			FWSFNavTerrainCostProfile Costs;
			Entry->GetBattle()->GetSimulation().GetSquadMovementBody(Id, Costs);
			if (!Costs.PaletteTraversalCosts.IsValidIndex(0) || Costs.PaletteTraversalCosts[0] != ExpectedCost
				|| !Entry->RequestMarch(Id, FVector2D(900, 0)))
			{
				return INDEX_NONE;
			}
			for (int32 Frame = 1; Frame <= 450 && Entry->StepOnce(); ++Frame)
			{
				if (Entry->GetMarchProgress(Id).Status == EWSFMarchStatus::Arrived)
				{
					return Frame;
				}
			}
			return INDEX_NONE;
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapWaterEdges, "WarSim.M2.Scenario.MapWaterEdges", Flags)

	bool FMapWaterEdges::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Asset = *Scene.Preset->FieldAsset;
		Asset.WaterCycle.bEnabled = true;
		auto* East = Scene.World->SpawnActor<AWSFWaterBoundaryActor>();
		East->BoundaryId = 2;
		East->bOutlet = true;
		East->SetActorLocation(FVector(2050, 50, 0));
		auto* West = Scene.World->SpawnActor<AWSFWaterBoundaryActor>();
		West->BoundaryId = 1;
		West->WidthCm = 300.f;
		West->SetActorLocation(FVector(-2050, 0, 0));
		FWSFScenarioPlan Plan;
		FString Error;
		auto Bind = [&]() { return Plan.BindWater(Asset, Scene.Entry->GetLevel(), Error); };
		if (!TestTrue(TEXT("重复装配不会叠加边界"), Bind() && Bind() && Plan.WaterCycle.Boundaries.Num() == 2)) { return false; }
		const auto& Ports = Plan.WaterCycle.Boundaries;
		TestTrue(TEXT("奇偶断面覆盖实际格心，正边界落在最后一列"),
			Ports[0].First == FIntPoint(0, 7) && Ports[0].Last == FIntPoint(0, 9)
			&& Ports[1].First == FIntPoint(40, 8) && Ports[1].Last == FIntPoint(40, 9));
		West->BoundaryId = 2;
		TestFalse(TEXT("重复编号阻止开局"), Bind());
		West->bEnabled = false;
		TestTrue(TEXT("禁用断面不会占用编号"), Bind() && Plan.WaterCycle.Boundaries.Num() == 1);
		East->SetActorLocation(FVector(2051, 50, 0));
		TestFalse(TEXT("越界断面不能静默吸附到河边"), Bind());
		Asset.WaterCycle.bEnabled = false;
		TestTrue(TEXT("旧地图不解析新边界"), Bind() && Plan.WaterCycle.Boundaries.IsEmpty());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicGroundCapacity, "WarSim.M2.Scenario.DynamicGroundCapacity", Flags)

	bool FDynamicGroundCapacity::RunTest(const FString& Parameters)
	{
		FFixture Scene;
		// 加上首尾半格后的尺寸为 1500 × 1000，恰好占满三百万面。只做预检，不启动百万格战局。
		auto& Field = Scene.Preset->FieldAsset->Field;
		FString Error;
		FWSFScenarioPlan Plan;
		Scene.Preset->bDynamicTerrain = true;
		Field.Initialize(1499, 999);
		TestTrue(TEXT("边界容量允许动态地面"), Plan.BindField(*Scene.Preset, Error));
		Field.Initialize(1500, 999);
		TestFalse(TEXT("超出基础预算在创建网格前拒绝"), Plan.BindField(*Scene.Preset, Error));
		TestTrue(TEXT("提供具体尺寸与原因"), Error.Contains(TEXT("1500")) && Error.Contains(TEXT("预算")));
		Scene.Preset->bDynamicTerrain = false;
		TestFalse(TEXT("遭遇使用动态地面，不能通过剧本开关绕过"), Plan.BindField(*Scene.Preset, Error, true));
		TestTrue(TEXT("使用自有地面的普通剧本仍可装配"), Plan.BindField(*Scene.Preset, Error));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSurfaceSource, "WarSim.M2.Scenario.SurfaceSource", Flags)

	bool FSurfaceSource::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Asset = *Scene.Preset->FieldAsset;
		auto& Grid = Asset.Field;
		auto& Cell = Grid.Cells[0];
		auto* Library = NewObject<UWSFTerrainPalette>(&Asset);
		auto& Entry = Library->Entries.AddDefaulted_GetRef();
		Entry.Id = TEXT("Base");
		Entry.Profile = Asset.Palette[0];
		FString Error;

		// 没有独立底色的旧格，编号本身仍须有效。覆盖得再厚也不能丢失擦除后显露的底色。
		Cell.TerrainPaletteIndex = 1;
		TestTrue(TEXT("越界原始格不能通过预检或绑定库"), !Asset.ValidateGround(Error) && !Asset.ApplyPalette(Library, Error));
		Cell.SetVisualBase(1);
		Cell.TerrainPaletteIndex = 0;
		Asset.Layers.MaskWidth = Asset.Layers.MaskHeight = 1;
		Asset.Layers.Weights0 = {FColor(255, 0, 0, 0)};
		TestTrue(TEXT("完全覆盖的无效底色仍被拒绝"), !Asset.ValidateGround(Error)
			&& !Asset.ApplyPalette(Library, Error) && Error.Contains(TEXT("1")) && !Asset.PaletteLibrary);
		Cell.SetVisualBase(0);
		Asset.Layers.Weights0[0] = FColor(0, 64, 0, 0);
		TestTrue(TEXT("次要绘制层也必须存在于库中"), !Asset.ValidateGround(Error) && !Asset.ApplyPalette(Library, Error));

		// 用外部生成的内存模板复现先编译再移除整张权重图。弱笔画的主编号前后没有任何变化。
		Asset.Palette.Add(NewObject<UWSFTerrainProfile>(&Asset));
		if (!TestTrue(TEXT("旧副本有混合配方"), Asset.Layers.CompileSurfaces(Grid, Error)
			&& Grid.SurfaceKey(0) >= 256 && Cell.TerrainPaletteIndex == 0)) { return false; }
		Asset.Layers = FWSFTerrainLayers();
		Asset.Palette.Pop();
		FWSFScenarioPlan Plan;
		if (!TestTrue(TEXT("无权重时从源数据装配"), Plan.BindField(*Scene.Preset, Error))) { return false; }
		const auto& Prepared = Plan.PreparedField(Grid);
		TestTrue(TEXT("新战局清除旧配方且不回写模板"), Prepared.SurfaceKeys.IsEmpty() && Prepared.SurfaceRecipes.IsEmpty()
			&& Prepared.SurfaceKey(0) == 0 && Grid.SurfaceKey(0) >= 256);
		Cell.TerrainPaletteIndex = 1;
		TestTrue(TEXT("独立底色有效时允许库缩小并恢复失效缓存"), Asset.ValidateGround(Error)
			&& Asset.ApplyPalette(Library, Error) && Asset.ValidateGround(Error) && Cell.TerrainPaletteIndex == 0
			&& Grid.SurfaceKeys.IsEmpty() && Grid.SurfaceRecipes.IsEmpty());
		return true;
	}

	/** 通过正式入口创建动态地面，从逻辑、渲染两侧检查固定底色和自动推导。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSurfaceAssembly, "WarSim.M2.Scenario.SurfaceAssembly", Flags)

	bool FSurfaceAssembly::RunTest(const FString&)
	{
		FFixture Scene;
		Scene.Preset->bDynamicTerrain = true;
		auto& Asset = *Scene.Preset->FieldAsset;
		auto* Second = NewObject<UWSFTerrainProfile>(Scene.Preset);
		Second->MeleeDefenseMultiplier = 2.f;
		Second->bBlocksDirectProjectiles = true;
		Second->MaxClimbScale = .25f;
		Asset.Palette.Add(Second);
		Asset.PaletteColors = {FLinearColor::Red, FLinearColor::Green};
		auto& Map = Asset.Field;
		auto& L = Asset.Layers;
		L.MaskWidth = Map.GridWidth;
		L.MaskHeight = Map.GridHeight;
		L.Weights0.Init(FColor(0, 0, 0, 0), Map.Cells.Num());
		L.Weights0[0] = L.Weights0[1] = FColor(0, 170, 0, 0);
		L.BakeSurfaces(Map, FIntRect(0, 0, 2, 1));
		// 模拟旧版本的覆盖格，正式装配也必须以外观为准。
		Map.Cells[1].SurfaceMode = 2;
		Map.Cells[1].TerrainPaletteIndex = 0;
		if (!TestTrue(TEXT("实际剧本自动装配"), Scene.Entry->RestartScenario({}))) { return false; }
		const auto& Sim = Scene.Entry->GetBattle()->GetSimulation();
		const auto& Grid = Sim.GetBattleField();
		const auto* Mixed = Sim.MixedProperties(0);
		TestTrue(TEXT("新旧格进入同一配方，装配不改写源关卡"), Map.SurfaceKeys.IsEmpty() && Grid.SurfaceRecipes.Num() == 1
			&& Grid.Cells[0].TerrainPaletteIndex == 1 && Grid.Cells[0].VisualBase() == 0 && Grid.SurfaceKey(1) == Grid.SurfaceKey(0) && Map.Cells[1].TerrainPaletteIndex == 0
			&& Mixed && Mixed->bBlocksDirectProjectiles && FMath::IsNearlyEqual(Mixed->Defense, 5.f / 3.f)
			&& Sim.MixedProperties(1) == Mixed);
		FWSFNavTerrainCostProfile Costs;
		Sim.GetSquadMovementBody(Scene.Entry->GetPrimarySquad(), Costs);
		TestTrue(TEXT("新旧格抓地力来自同一张表"), Costs.PaletteMaxClimbScales.Num() == 257
			&& FMath::IsNearlyEqual(Costs.PaletteMaxClimbScales[256], .5f) && Costs.PaletteMaxClimbScales[0] == 1.f);
		TActorIterator<AWSFDynamicBattleTerrainActor> Ground(Scene.World);
		if (!TestTrue(TEXT("地面代理存在"), !!Ground)) { return false; }
		Ground->DispatchBeginPlay();
		FVector4f A, B;
		FVector3f Normal;
		float Z;
		Ground->InspectDisplayPoint(Grid, FVector2f(.5f, .5f), Z, A, Normal);
		Ground->InspectDisplayPoint(Grid, FVector2f(1.5f, .5f), Z, B, Normal);
		TestTrue(TEXT("主地表变化不会反向污染底色"), A.Equals(B, .003f)
			&& A.X > .3f && A.X < .36f && A.Y > .63f && A.Y < .70f);
		L.Weights0[0] = FColor(0, 0, 0, 0);
		TestTrue(TEXT("外部直接改图后重开也会自动修正主地表"), Scene.Entry->RestartScenario({})
			&& Scene.Entry->GetBattle()->GetSimulation().GetBattleField().SurfaceKey(0) == 0
			&& Map.Cells[0].TerrainPaletteIndex == 1);
		return true;
	}

	/** 首次阶段通知允许宿主改动下一局外观，本局地形仍应使用装配时与地表一起取得的材质和配色。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGroundAppearance, "WarSim.M2.Scenario.GroundAppearance", Flags)

	bool FGroundAppearance::RunTest(const FString&)
	{
		FFixture Scene;
		Scene.Preset->bDynamicTerrain = true;
		auto& Asset = *Scene.Preset->FieldAsset;
		auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
		Asset.GroundMaterial = Material;
		Asset.PaletteColors = { FLinearColor::Red };
		auto* Battle = Scene.Entry->GetBattle();
		const auto Listener = Battle->OnBattlePhaseChanged.AddLambda([&Asset](EWSFBattlePhase)
		{
			Asset.GroundMaterial = nullptr;
			Asset.PaletteColors.Reset();
		});
		const bool bStarted = Scene.Entry->RestartScenario({});
		Battle->OnBattlePhaseChanged.Remove(Listener);

		auto FindGround = [&Scene]() -> AWSFDynamicBattleTerrainActor*
		{
			TActorIterator<AWSFDynamicBattleTerrainActor> It(Scene.World);
			return It ? *It : nullptr;
		};
		auto* First = FindGround();
		if (!TestTrue(TEXT("动态地面创建，下一局已清除外观"), bStarted && First && !Asset.GroundMaterial
			&& Asset.PaletteColors.IsEmpty()))
		{
			return false;
		}
		// 临时世界未开始运行，显式触发首次网格构建，读取实际地面组件。
		First->DispatchBeginPlay();
		auto* Component = First->GetGroundMeshComponent();
		TestTrue(TEXT("当前地面仍绑定预设材质"), Material && Component->GetMaterial(0) == Material);
		const auto* Mesh = Component->GetMesh();
		float Height;
		FVector4f Tint;
		FVector3f Normal;
		First->InspectDisplayPoint(Battle->GetSimulation().GetBattleField(), FVector2f(.5f, .5f), Height, Tint, Normal);
		TestTrue(TEXT("拾取网格没有显示属性，当前左下格仍为红色"), Mesh && Mesh->VertexCount() && !Mesh->HasAttributes()
			&& Tint == FVector4f(1, 0, 0, 1));
		FWSFChecksum Before;
		Battle->GetSimulation().GetBattleField().AppendChecksum(Before);

		if (!TestTrue(TEXT("相同场地可以清除外观后重开"), Scene.Entry->RestartScenario({})))
		{
			return false;
		}
		auto* Next = FindGround();
		const auto* Defaults = GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent();
		TestTrue(TEXT("重新生成地面并恢复默认材质"), Next && Next != First
			&& Next->GetGroundMeshComponent()->GetMaterial(0) == Defaults->GetMaterial(0) && Defaults->GetMaterial(0) != Material);
		FWSFChecksum After;
		Battle->GetSimulation().GetBattleField().AppendChecksum(After);
		TestTrue(TEXT("清除外观不改变高度场指纹或地表配置"), Before.Finalize() == After.Finalize()
			&& Battle->GetSimulation().GetTerrainPalette() == Asset.Palette);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDynamicTerrainRetirement, "WarSim.M2.Scenario.DynamicTerrainRetirement", Flags)

	bool FDynamicTerrainRetirement::RunTest(const FString&)
	{
		FFixture Scene;
		Scene.Preset->bDynamicTerrain = true;
		auto& Entry = *Scene.Entry;
		auto* Battle = Entry.GetBattle();
		auto FindGround = [&Scene]() -> AWSFDynamicBattleTerrainActor*
		{
			TActorIterator<AWSFDynamicBattleTerrainActor> It(Scene.World);
			return It ? *It : nullptr;
		};
		if (!TestTrue(TEXT("创建动态地面"), Entry.RestartScenario({}) && FindGround())) { return false; }
		auto* First = FindGround();
		First->DispatchBeginPlay();
		auto& Sim = Battle->GetSimulation();
		const auto& Field = Sim.GetBattleField();
		const FVector2f Center = Field.CellToWorldCenter(7, 4);
		auto Pick = [&Scene, Center](const UDynamicMeshComponent* Expected, double Z)
		{
			FHitResult Hit;
			FCollisionQueryParams Query;
			Query.bTraceComplex = true;
			const bool bHit = Scene.World->LineTraceSingleByChannel(Hit, FVector(Center.X, Center.Y, 800.),
				FVector(Center.X, Center.Y, -100.), ECC_Visibility, Query);
			return Expected ? bHit && Hit.GetComponent() == Expected && FMath::IsNearlyEqual(Hit.ImpactPoint.Z, Z, .01) : !bHit;
		};

		// 形变触发碰撞重烘与局部细分，漫水触发第二套网格，随后直接保活源对象检查 GC 前的真实数据。
		Sim.DeformTerrainCircle(Center, 90.f, 200.f);
		Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(11, 4), 20.f);
		First->Tick(.5f);
		const double Raised = Field.GetCell(7, 4).BaseHeight;
		auto* Ground = First->GetGroundMeshComponent();
		TStrongObjectPtr<UDynamicMesh> OldGround(Ground->GetDynamicMesh());
		TStrongObjectPtr<UDynamicMesh> OldWater(First->GetWaterMeshComponent()->GetDynamicMesh());
		TStrongObjectPtr<UBodySetup> OldBody(Ground->GetBodySetup());
		const int32 Faces = OldGround->GetMeshPtr()->TriangleCount();
		if (!TestTrue(TEXT("旧局形变可拾取，水网和复杂碰撞均已建立"), Raised > 0. && Pick(Ground, Raised)
			&& Faces > 0 && OldWater->GetMeshPtr()->TriangleCount() == Faces && !OldBody->TriMeshGeometries.IsEmpty()))
		{
			return false;
		}

		// 暂退子关卡也会注销全部组件。显式模拟退场与重新激活，期间仍须保留可恢复的战局网格。
		First->EndPlay(EEndPlayReason::RemovedFromWorld);
		First->UnregisterAllComponents();
		TestTrue(TEXT("暂退关闭拾取但不销毁源网格"), Pick(nullptr, 0.)
			&& OldGround->GetMeshPtr()->TriangleCount() == Faces && OldWater->GetMeshPtr()->TriangleCount() == Faces);
		First->RegisterAllComponents();
		First->DispatchBeginPlay(true);
		TestTrue(TEXT("恢复后仍命中原地形"), Pick(Ground, Raised) && First->GetWaterMeshComponent()->IsVisible());

		const uint64 Session = Battle->GetSessionRevision();
		FWSFScenarioOptions Invalid;
		Invalid.PrimarySquadSize = 0;
		if (!TestTrue(TEXT("重开预检失败保留原局及形变碰撞"), !Entry.RestartScenario(Invalid)
			&& Entry.IsReady() && Battle->GetSessionRevision() == Session && FindGround() == First
			&& OldGround->GetMeshPtr()->TriangleCount() == Faces && Pick(Ground, Raised))) { return false; }

		if (!TestTrue(TEXT("合法重开成功替换旧局"), Entry.RestartScenario({}) && FindGround() && FindGround() != First))
		{
			return false;
		}
		TestTrue(TEXT("无需 GC 即可释放旧局地面、水网和碰撞"), OldGround->GetMeshPtr()->VertexCount() == 0
			&& OldWater->GetMeshPtr()->VertexCount() == 0 && OldBody->TriMeshGeometries.IsEmpty() && Pick(nullptr, 0.));
		auto* Next = FindGround();
		Next->DispatchBeginPlay();
		auto* NewGround = Next->GetGroundMeshComponent();
		TStrongObjectPtr<UDynamicMesh> NewMesh(NewGround->GetDynamicMesh());
		TestTrue(TEXT("新局恢复平地，旧形变和水网不跨局"), Pick(NewGround, 0.)
			&& NewMesh->GetMeshPtr()->VertexCount() > 0 && Next->GetWaterMeshComponent()->GetMesh()->VertexCount() == 0);
		Entry.StopScenario();
		TestTrue(TEXT("正常停止同样移除碰撞并清空地面"), !FindGround() && Pick(nullptr, 0.)
			&& NewMesh->GetMeshPtr()->VertexCount() == 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlacedTerrain, "WarSim.M2.Scenario.PlacedTerrain", Flags)

	bool FPlacedTerrain::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		auto* Battle = Entry.GetBattle();
		// 旧关卡摆放的外部地形与剧本刻意使用不同尺寸，仿真、静态和动态地面必须都用摆放地形。
		auto* Field = NewObject<UWSFBattleFieldAsset>(Scene.Preset);
		Field->Field.Initialize(7, 5, 100, FVector2f(-350, -250));
		Field->Palette.Add(NewObject<UWSFTerrainProfile>(Field));
		auto Place = [&Scene, Field]()
		{
			auto* Actor = Scene.World->SpawnActor<AWSFTerrainActor>();
			Actor->SetFieldAsset(Field);
			Actor->DispatchBeginPlay();
			return Actor;
		};
		auto HasOneGround = [&Scene]()
		{
			// 直接检查世界里的组件，避免缓存已清空、旧组件却仍留在关卡上叠画。
			int32 Count = 0;
			for (TActorIterator<AActor> It(Scene.World); It; ++It)
			{
				TInlineComponentArray<UWSFTerrainSurfaceComponent*> Components(*It);
				Count += Components.Num();
			}
			return Count == 1;
		};
		auto* Placed = Place();
		auto* Initial = Placed->GetTerrainSurfaceComponent();
		if (!TestTrue(TEXT("静态地面直接挂在关卡 Actor 上，不生成战斗宿主或碰撞水网"),
			IsValid(Initial) && Initial->GetOwner() == Placed && Initial->IsRegistered()
			&& Initial->HasAllFlags(RF_Transient | RF_DuplicateTransient | RF_TextExportTransient)
			&& !Placed->FindComponentByClass<UDynamicMeshComponent>()
			&& !TActorIterator<AWSFDynamicBattleTerrainActor>(Scene.World) && HasOneGround())) { return false; }
		const auto* InitialChunk = Initial->GetDisplayChunk(0);
		TestTrue(TEXT("显示分块属于同一 Actor，关闭碰撞后大纲仍可聚焦"),
			InitialChunk && InitialChunk->GetOwner() == Placed && !InitialChunk->IsCollisionEnabled()
			&& Placed->GetComponentsBoundingBox().IsValid);
		TestTrue(TEXT("关闭动态地形的剧本沿用静态显示"), Entry.RestartScenario({})
			&& !Entry.HasDynamicTerrain() && Placed->GetTerrainSurfaceComponent() == Initial && HasOneGround());
		Scene.Preset->bDynamicTerrain = true;
		if (!TestTrue(TEXT("动态战场接管后仅保留一份地面"), Entry.RestartScenario({}) && Entry.HasDynamicTerrain()
			&& !Placed->GetTerrainSurfaceComponent() && HasOneGround()
			&& !Placed->FindComponentByClass<UMeshComponent>() && TActorIterator<AWSFDynamicBattleTerrainActor>(Scene.World)
			&& Battle->GetSimulation().GetBattleField().GridWidth == Field->Field.GridWidth
			&& Entry.GetActivePreset()->FieldAsset == Field && Scene.Preset->FieldAsset->Field.GridWidth == 41))
		{
			return false;
		}
		TestTrue(TEXT("动态重开不重复生成地面"), Entry.RestartScenario({}) && HasOneGround() && !Placed->GetTerrainSurfaceComponent());
		Entry.StopScenario();
		TestTrue(TEXT("停止后恢复原场地"), !Entry.HasDynamicTerrain() && HasOneGround()
			&& !TActorIterator<AWSFDynamicBattleTerrainActor>(Scene.World)
			&& IsValid(Placed->GetTerrainSurfaceComponent()) && Placed->FieldAsset == Field && Field->Field.GridWidth == 7);

		// 首次阶段通知中止战局，覆盖已撤下静态地面、尚未创建战场表现的失败路径。
		const auto Ticket = Battle->OnBattlePhaseChanged.AddLambda([Battle](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::PreBattleDeployment) { Battle->EndBattleSession(); }
		});
		const bool bStarted = Entry.RestartScenario({});
		Battle->OnBattlePhaseChanged.Remove(Ticket);
		TestTrue(TEXT("接管中断后恢复静态地面"), !bStarted && !Entry.HasDynamicTerrain()
			&& IsValid(Placed->GetTerrainSurfaceComponent()) && HasOneGround());

		// 模拟先开战、后加载关卡地形。释放时也应恢复后来加入的摆放实例。
		Placed->Destroy();
		if (!TestTrue(TEXT("无关卡地形也可启动"), Entry.RestartScenario({}))) { return false; }
		auto* Late = Place();
		TestTrue(TEXT("后加载的地形让出显示权"), !Late->GetTerrainSurfaceComponent() && HasOneGround());
		Battle->EndBattleSession();
		TestTrue(TEXT("外部结束会话也释放接管"), !Entry.HasDynamicTerrain()
			&& IsValid(Late->GetTerrainSurfaceComponent()) && HasOneGround());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelFieldOwnership, "WarSim.M2.Scenario.LevelFieldOwnership", Flags)

	bool FLevelFieldOwnership::RunTest(const FString&)
	{
		FFixture Scene;
		auto* Source = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transient | RF_Public);
		Source->Field.Initialize(8, 6, 100, FVector2f(-400, -300));
		Source->Palette.Add(NewObject<UWSFTerrainProfile>(Source));
		auto* Shared = NewObject<UWSFTerrainProfile>(Scene.Preset);
		Source->Palette.Add(Shared);
		Source->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Source);
		auto& Grass = Source->Vegetation.Layers.AddDefaulted_GetRef();
		Grass.TypeId = TEXT("Grass");
		Grass.Density.Init(87, Source->Field.Cells.Num());
		auto* Placed = Scene.World->SpawnActor<AWSFTerrainActor>();
		auto* Embedded = Placed->AdoptFieldTemplate(*Source);
		auto IsCopy = [Shared](const AWSFTerrainActor* Actor, const UWSFBattleFieldAsset& Original)
		{
			if (!Actor || !Actor->OwnsField()) { return false; }
			const auto* Copy = Actor->FieldAsset.Get();
			const auto* Library = Copy->Vegetation.Library.Get();
			return Copy != &Original && !Copy->HasAnyFlags(RF_Public | RF_Standalone | RF_Transient)
				&& Copy->Palette.Num() == 2 && Copy->Palette[0] && Copy->Palette[0]->GetOuter() == Copy
				&& Copy->Palette[0] != Original.Palette[0] && Copy->Palette[1] == Shared
				&& Library && Library->GetOuter() == Copy && Library != Original.Vegetation.Library.Get()
				&& Library->Types.Num() == 3 && Library->Types[0] && Library->Types[0]->GetOuter() == Library
				&& Library->Types[0] != Original.Vegetation.Library->Types[0]
				&& Copy->Vegetation.Layers.Num() == 1 && Copy->Vegetation.Layers[0].Density.Num() == 48
				&& Copy->Field.Cells.Num() == 48;
		};
		if (!TestTrue(TEXT("草稿按归属深复制，外部共享配置保持引用"), Embedded && IsCopy(Placed, *Source)
			&& Embedded->HasAnyFlags(RF_Transactional))) { return false; }
		TestTrue(TEXT("模板导入失败不替换现有地形"),
			!Placed->AdoptFieldTemplate(*GetDefault<UWSFBattleFieldAsset>()) && Placed->FieldAsset == Embedded);

		// 走引擎实际的复制归档，验证跨关卡复制与 PIE 路径均重映射整棵内嵌对象树。
		Placed->DispatchBeginPlay();
		if (!TestTrue(TEXT("复制源已有地形和植被派生组件"), Placed->GetTerrainSurfaceComponent()
			&& Placed->FindComponentByClass<UWSFVegetationRenderer>() && Placed->FindComponentByClass<UMeshComponent>()))
		{
			return false;
		}
		FFixture Destination;
		for (const auto Mode : { EDuplicateMode::Normal, EDuplicateMode::PIE })
		{
			auto Params = InitStaticDuplicateObjectParams(Placed, Destination.World->PersistentLevel,
				NAME_None, RF_AllFlags, nullptr, Mode);
			auto* Duplicate = Cast<AWSFTerrainActor>(StaticDuplicateObjectEx(Params));
			if (!TestTrue(TEXT("复制到另一关卡不共享任何地图私有对象"), IsCopy(Duplicate, *Embedded)
				&& Duplicate->GetLevel() == Destination.World->PersistentLevel)) { return false; }
			TestTrue(TEXT("复制和 PIE 不携带来源关卡的地表、植被或网格组件"),
				!Duplicate->GetTerrainSurfaceComponent() && !Duplicate->FindComponentByClass<UWSFTerrainSurfaceComponent>()
				&& !Duplicate->FindComponentByClass<UWSFVegetationRenderer>() && !Duplicate->FindComponentByClass<UMeshComponent>());
			Duplicate->FieldAsset->Field.Cells[0].BaseHeight = 300;
			Duplicate->FieldAsset->Vegetation.Layers[0].Density[0] = 9;
			Duplicate->FieldAsset->Vegetation.Library->Types[0]->Id = TEXT("Changed");
		}
		TestTrue(TEXT("复制地图施工不反写原图和来源模板"), Embedded->Field.Cells[0].BaseHeight == 0
			&& Embedded->Vegetation.Layers[0].Density[0] == 87 && Embedded->Vegetation.Library->Types[0]->Id == TEXT("Grass")
			&& Source->Field.Cells[0].BaseHeight == 0 && Source->Vegetation.Library->Types[0]->Id == TEXT("Grass"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FLevelFieldResolution, "WarSim.M2.Scenario.LevelFieldResolution", Flags)

	bool FLevelFieldResolution::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		auto& Preset = *Scene.Preset;
		auto* Placed = Scene.World->SpawnActor<AWSFTerrainActor>();
		FString Error;
		TestTrue(TEXT("空地形不能绕过校验回退到预设地图"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("缺少地图数据")) && !Entry.RestartScenario({}));
		auto* Field = Placed->AdoptFieldTemplate(*Preset.FieldAsset);
		if (!TestNotNull(TEXT("地形已归当前关卡所有"), Field)) { return false; }
		Preset.FieldAsset = nullptr;
		FActorSpawnParameters Params;
		Params.ObjectFlags = RF_Transient;
		Scene.World->SpawnActor<AWSFTerrainActor>(Params);
		if (!TestTrue(TEXT("无备用地图的剧本从关卡装配，忽略临时地面且不改原剧本"),
			Preset.ValidatePreset(Error) && Entry.ValidateScenario(Error) && Entry.RestartScenario({})
			&& !Preset.FieldAsset && Entry.GetActivePreset()->FieldAsset == Field)) { return false; }
		const auto Revision = Entry.GetBattle()->GetSessionRevision();
		auto* Extra = Scene.World->SpawnActor<AWSFTerrainActor>();
		TestTrue(TEXT("同关卡重复地形在预检与运行时都拒绝，旧局不受影响"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("多个 WSF 地形")) && !Entry.RestartScenario({}) && Entry.IsReady()
			&& Entry.GetBattle()->GetSessionRevision() == Revision);
		Extra->Destroy();
		auto& Region = Preset.WaterRegions.AddDefaulted_GetRef();
		Region.First = Region.Last = FIntPoint(41, 0);
		Region.Depth = 1;
		TestTrue(TEXT("独立剧本不猜网格上界，关卡预检与开战按实际尺寸拒绝"), Preset.ValidatePreset(Error)
			&& !Entry.ValidateScenario(Error) && Error.Contains(TEXT("水区")) && !Entry.RestartScenario({}));
		Preset.WaterRegions.AddDefaulted();
		Preset.WaterRegions[1] = Preset.WaterRegions[0];
		TestTrue(TEXT("无地图时仍可检出水区重叠"), !Preset.ValidatePreset(Error) && Error.Contains(TEXT("重叠")));
		Preset.WaterRegions.Reset();
		Preset.InspectionLightCells = { FIntPoint(41, 0) };
		TestTrue(TEXT("照明对照格在关卡预检时检查上界"), Preset.ValidatePreset(Error)
			&& !Entry.ValidateScenario(Error) && Error.Contains(TEXT("照明对照格")));
		Preset.InspectionLightCells.Reset();
		Placed->Destroy();
		TestTrue(TEXT("缺少关卡地形和备用模板时明确阻止开战"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("缺少地图数据")) && !Entry.RestartScenario({}));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FPlacedTerrainRuntimeLod, "WarSim.M2.Scenario.PlacedTerrainLod", Flags)

	bool FPlacedTerrainRuntimeLod::RunTest(const FString&)
	{
		FFixture Scene;
		// 城建地面和关卡地面都通过同一个静态实例生成。故意偏离世界原点，
		// 让遗漏初次取景或恢复视角时的错误退到跨格网格。
		auto* Asset = Scene.Preset->FieldAsset.Get();
		Asset->Field.Initialize(41, 17, 100.f, FVector2f(48000, 46000));
		Asset->Layers.bChunked = true;
		Asset->Layers.RenderScale = 4;
		Asset->Layers.LodDistanceCm = 1000.f;
		auto& Eyes = Scene.World->ViewLocationsRenderedLastFrame;
		Eyes = { FVector(50000, 47000, 500) };
		auto* Placed = Scene.World->SpawnActor<AWSFTerrainActor>();
		Placed->SetFieldAsset(Asset);
		Placed->DispatchBeginPlay();
		auto Triangles = [&]() -> int32
		{
			auto* Ground = Placed->GetTerrainSurfaceComponent();
			if (!Ground) { return INDEX_NONE; }
			int32 Result = 0;
			for (int32 I = 0; I < Ground->GetDisplayLODLevels().Num(); ++I)
			{
				if (const auto* Mesh = Ground->GetDisplayChunk(I); Mesh && Mesh->IsVisible())
				{
					Result += Ground->GetDisplayChunkCounts(I).Y;
				}
			}
			return Result;
		};
		constexpr int32 Base = 2 * 42 * 18;
		TestTrue(TEXT("运行时静态地面第一次建图统一为二倍近景"), Placed->IsActorTickEnabled() && Triangles() == Base * 4);
		Eyes[0].Z = 8000;
		Placed->Tick(.03f);
		TestEqual(TEXT("拉远到中景改为一倍网格"), Triangles(), Base);
		Eyes[0].X = 100;
		Placed->Tick(.03f);
		TestEqual(TEXT("平移到场地外，处于迟滞区时保持四格一段"), Triangles(), 2 * 11 * 5);
		Eyes[0].X = -10000;
		Placed->Tick(.03f);
		TestEqual(TEXT("继续远离后改为八格一段"), Triangles(), 2 * 6 * 3);
		Placed->SetBattleActive(true);
		TestTrue(TEXT("战斗接管后停止更新静态地形"), !Placed->IsActorTickEnabled() && !Placed->GetTerrainSurfaceComponent());
		Eyes[0] = FVector(50000, 47000, 500);
		Placed->SetBattleActive(false);
		TestTrue(TEXT("恢复时重新读取近景位置"), Placed->IsActorTickEnabled() && Triangles() == Base * 4);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FTerrainCost, "WarSim.M2.Scenario.TerrainCost", Flags)

	bool FTerrainCost::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		if (!TestTrue(TEXT("未覆盖代价时允许默认移动类型"), Entry.RestartScenario({})))
		{
			return false;
		}
		const uint64 Initial = Entry.GetBattle()->GetSessionRevision();
		FString Error;
		FWSFScenarioOptions Override;
		Override.TerrainCost = 3;
		Entry.Options = Override;
		TestTrue(TEXT("单类地表覆盖要求有效移动标签"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("First")) && Error.Contains(TEXT("MovementTypeTag")));
		Override.bUniformCost = true;
		TestTrue(TEXT("统一代价同样拒绝空标签且保留原局"), !Entry.RestartScenario(Override)
			&& Entry.LastMessage.Contains(TEXT("MovementTypeTag")) && Entry.IsReady()
			&& Entry.GetBattle()->GetSessionRevision() == Initial);

		FWSFTroopTableRow Row;
		Row.MovementTypeTag = WSFTags::MoveType::Infantry;
		Scene.Preset->TroopTable->AddRow(Scene.Start->TroopRow, Row);
		FWSFScenarioOptions Options;
		const int32 Normal = Scene.March(Options, 1);
		Options.TerrainCost = 3;
		const int32 Selected = Scene.March(Options, 3);
		Options.bUniformCost = true;
		const int32 Uniform = Scene.March(Options, 3);
		TestTrue(TEXT("导航与实际行进时间都反映地表代价"), Normal > 0 && Selected > Normal && Uniform == Selected);
		TestTrue(TEXT("代价覆盖不修改共享地表"), !Scene.Preset->FieldAsset->Palette[0]->TraversalCostByMoveType.Contains(Row.MovementTypeTag));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchRadius, "WarSim.M2.Scenario.MarchRadius", Flags)

	bool FMarchRadius::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Entry = *Scene.Entry;
		auto& Preset = *Scene.Preset;
		Preset.FieldAsset->Field.Initialize(64, 64, 8, FVector2f(-256, -256));
		FString Error;
		TestTrue(TEXT("无初始目标也检查半径"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("First")) && Error.Contains(TEXT("CollisionRadius")));
		TestFalse(TEXT("启动与预检共用半径上限"), Entry.RestartScenario({}));
		Preset.bAllowMarch = false;
		TestTrue(TEXT("禁用布阵行军不受战术寻路半径限制"), Entry.ValidateScenario(Error));
		Preset.bAllowMarch = true;

		FWSFTroopTableRow Row;
		Row.CollisionRadius = 32;
		Preset.TroopTable->AddRow(Scene.Start->TroopRow, Row);
		Preset.TroopChoices.Add(Scene.Start->TroopRow);
		TestTrue(TEXT("恰好四格半径支持首次行军"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})
			&& Entry.RequestMarch(Entry.GetPrimarySquad(), FVector2D(100, 0)));
		FWSFScenarioOptions Options;
		Options.CollisionRadius = 33;
		TestTrue(TEXT("半径覆盖同样预检，失败不覆盖旧目标"), !Entry.RestartScenario(Options)
			&& Entry.LastMessage.Contains(TEXT("CollisionRadius"))
			&& Entry.GetMarchProgress(Entry.GetPrimarySquad()).Goal == FVector2D(100, 0));

		Preset.TroopTable->AddRow(TEXT("Large"), FWSFTroopTableRow());
		Preset.TroopChoices.Add(TEXT("Large"));
		TestTrue(TEXT("显式候选尚未上场也检查半径"), !Preset.ValidatePreset(Error)
			&& Error.Contains(TEXT("Large")) && Error.Contains(TEXT("CollisionRadius")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCandidateVisual, "WarSim.M2.Scenario.CandidateVisual", Flags)

	bool FCandidateVisual::RunTest(const FString&)
	{
		FFixture Scene;
		auto& Preset = *Scene.Preset;
		FString Error;
		Preset.TroopChoices = { Scene.Start->TroopRow, TEXT("Reserve") };
		FWSFTroopTableRow Row;
		Preset.TroopTable->AddRow(TEXT("Reserve"), Row);
		TestTrue(TEXT("允许原型不指定表现"), Scene.Entry->ValidateScenario(Error));
		Row.VisualAsset = NewObject<UWSFTroopVisualAsset>(&Preset);
		Preset.TroopTable->AddRow(TEXT("Reserve"), Row);
		TestTrue(TEXT("原型不允许指定不完整的表现"), !Preset.ValidatePreset(Error)
			&& Error.Contains(TEXT("Reserve")) && Error.Contains(TEXT("VATStaticMesh"))
			&& Error.Contains(Preset.TroopTable->GetPathName()));
		TestTrue(TEXT("场景预检检查未选中的显式候选"), !Scene.Entry->ValidateScenario(Error)
			&& Error.Contains(TEXT("Reserve")));
		Preset.TroopChoices.Reset();
		TestTrue(TEXT("隐式候选与界面枚举的整张表一致"), !Preset.ValidatePreset(Error)
			&& !Scene.Entry->ValidateScenario(Error) && Error.Contains(TEXT("Reserve")));
		TestTrue(TEXT("实际开局只解析出阵兵种"), Scene.Entry->RestartScenario({}));
		FWSFScenarioOptions Switch;
		Switch.TroopRow = TEXT("Reserve");
		TestTrue(TEXT("切换时拒绝不完整表现并保留原军团"), !Scene.Entry->RestartScenario(Switch)
			&& Scene.Entry->LastMessage.Contains(TEXT("Reserve")) && Scene.Entry->IsReady()
			&& Scene.Entry->GetTroopName() == Scene.Start->TroopRow);
		Preset.TroopChoices.Add(Scene.Start->TroopRow);
		TestTrue(TEXT("候选范围外未部署的表行不影响本局"), Scene.Entry->ValidateScenario(Error));
		Preset.bAllowFallbackVisuals = false;
		TestTrue(TEXT("正式表现要求显式引用"), !Preset.ValidatePreset(Error) && Error.Contains(TEXT("VisualAsset")));

		Preset.bAllowFallbackVisuals = true;
		Preset.HeroTable = NewObject<UDataTable>(&Preset);
		Preset.HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
		FWSFHeroTableRow Hero;
		Hero.VisualAsset = NewObject<UWSFHeroVisualAsset>(&Preset);
		Preset.HeroTable->AddRow(TEXT("Leader"), Hero);
		Preset.Heroes.AddDefaulted_GetRef().HeroRowName = TEXT("Leader");
		TestTrue(TEXT("武将已指定表现时须有骨骼模型"), !Preset.ValidatePreset(Error)
			&& Error.Contains(TEXT("Leader")) && Error.Contains(TEXT("HeroSkeletalMesh")));
		return true;
	}
}

#endif

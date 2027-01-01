// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioPlan.h"
#include "Determinism/WSFDeterministicRng.h"
#include "Misc/AutomationTest.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationBattle.h"
#include "UObject/StrongObjectPtr.h"

namespace WSFVegetationTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	/** 创建带两个地表编号的内存场地，默认不带植被密度，便于逐层加入对照。 */
	struct FScene
	{
		TStrongObjectPtr<UWSFBattleScenarioAsset> Preset{NewObject<UWSFBattleScenarioAsset>()};
		UWSFBattleFieldAsset* Asset = NewObject<UWSFBattleFieldAsset>(Preset.Get());
		FWSFVegetationData& Data = Asset->Vegetation;
		FWSFBattleField25D& Field = Asset->Field;

		FScene(int32 Width = 41, int32 Height = 17)
		{
			Preset->FieldAsset = Asset;
			Preset->bAllowFallbackVisuals = true;
			Field.Initialize(Width, Height, 100.f, FVector2f(-50.f * Width, -50.f * Height));
			Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
			Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
			Data.Library = WSFVegetation::CreateDefaultLibrary(Asset);
		}

		FWSFVegetationLayer& Add(FName TypeId, uint8 Density = 0)
		{
			auto& Layer = Data.Layers.AddDefaulted_GetRef();
			Layer.TypeId = TypeId;
			Layer.Density.Init(Density, Field.GetNumCells());
			return Layer;
		}

		static void Armies(FWSFScenarioPlan& Plan)
		{
			auto& Context = Plan.Context;
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.RandomSeed = 91;
			Context.ParticipatingSquads.Add({FWSFSquadId(1), Context.LeftSideFactionId, TEXT("A"), 1, {-1300, 0}, 0});
			Context.ParticipatingSquads.Add({FWSFSquadId(2), Context.RightSideFactionId, TEXT("B"), 1, {1300, 0}, 180});
			Plan.Troops.Add(TEXT("A"), FWSFTroopTableRow());
			Plan.Troops.Add(TEXT("B"), FWSFTroopTableRow());
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FValidation, "WarSim.M2.Scenario.Vegetation.Storage", Flags)

	bool FValidation::RunTest(const FString&)
	{
		FScene Scene(4, 3);
		auto& Data = Scene.Data;
		FString Error;
		if (!TestTrue(TEXT("默认库持有三种独立类型"), Data.Library && Data.Library->Types.Num() == 3
			&& Data.Library->Find(TEXT("Tree"))->GetOuter() == Data.Library.Get()
			&& !WSFVegetation::InitializeDefaultLibrary(*Data.Library) && Scene.Asset->ValidateField(Error)))
		{
			return false;
		}
		auto& Grass = Scene.Add(TEXT("Grass"));
		Grass.Density[1] = 201;
		Grass.Density[6] = 80;
		Scene.Add(TEXT("Tree")).Density[8] = 123;
		TestTrue(TEXT("有效场地和植被图层通过"), Scene.Asset->ValidateField(Error));
		Data.Library->Types.Swap(0, 2);
		TestTrue(TEXT("库重新排序保持原有绑定"), Data.Validate(4, 3, Error)
			&& Data.Library->Find(Data.Layers[0].TypeId)->Kind == EWSFVegetationKind::Decorative);
		Data.Layers[1].TypeId = TEXT("grass");
		TestFalse(TEXT("重复标识不通过"), Scene.Asset->ValidateField(Error));
		Data.Layers[1].TypeId = TEXT("Missing");
		TestFalse(TEXT("找不到密度层的类型时拒绝"), Scene.Asset->ValidateField(Error));
		Data.Layers[1].TypeId = TEXT("Tree");
		Data.Layers[1].Density.Pop();
		TestTrue(TEXT("后层损坏，前层也不能改变"), !Data.Resize(4, 3, 3, 5) && !Scene.Asset->ValidateField(Error)
			&& Data.Layers[0].Density.Num() == 12 && Data.Layers[0].Density[6] == 80);
		Data.Layers[1].Density.Add(0);
		TestFalse(TEXT("层容量按总量约束"), Data.CanAddLayer(8192, 8192));
		TestFalse(TEXT("超大尺寸乘积不回绕"), Data.Resize(4, 3, MAX_int32, 4));
		TestTrue(TEXT("左下角固定，新增密度补零"), Data.Resize(4, 3, 3, 5) && Data.Validate(3, 5, Error)
			&& Data.Layers[0].Density[1] == 201 && Data.Layers[0].Density[5] == 80
			&& Data.Layers[1].Density[6] == 123 && Data.Layers[1].Density[14] == 0);
		Data.Library = nullptr;
		TestFalse(TEXT("有密度时不能丢失植被库"), Data.Validate(3, 5, Error));
		Data.Layers.Reset();
		TestTrue(TEXT("没有任何植被数据的旧场地仍然有效"), Scene.Asset->ValidateField(Error));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSurfaceFilter, "WarSim.M2.Scenario.Vegetation.SurfaceFilter", Flags)

	bool FSurfaceFilter::RunTest(const FString&)
	{
		FScene Scene(2, 1);
		auto& Tree = *Scene.Data.Library->Find(TEXT("Tree"));
		Tree.DensityPerCell = 1.f;
		Tree.AllowedSurfaces = {1};
		Scene.Add(Tree.Id, 255);
		auto& Layers = Scene.Asset->Layers;
		Layers.MaskWidth = 2;
		Layers.MaskHeight = 1;
		Layers.Weights0 = { FColor(0, 255, 0, 0), FColor(0, 0, 0, 0) };
		// 外部改图后，第一格缓存越界，第二格仍为旧主地表。预览、实体与开局快照都应只留下第一格。
		for (auto& Cell : Scene.Field.Cells) { Cell.SetVisualBase(0); }
		Scene.Field.Cells[0].TerrainPaletteIndex = 255;
		Scene.Field.Cells[1].TerrainPaletteIndex = 1;
		const FIntRect Bounds(0, 0, 2, 1);
		TArray<FWSFVegetationInstance> Items;
		if (!TestTrue(TEXT("资产预览只在第一格生成树"), WSFVegetation::Generate(*Scene.Asset, Tree, Bounds, Items)
			&& Items.Num() == 1 && Items[0].Cell == FIntPoint(0, 0))) { return false; }
		const uint64 Id = Items[0].StableId;
		FString Error;
		FWSFVegetationBake Direct;
		FWSFScenarioPlan Plan;
		Scene.Preset->bDynamicTerrain = true;
		if (!TestTrue(TEXT("两种装配入口均可恢复过期主地表"),
			Direct.Bake(*Scene.Asset, Error, true) && Plan.BindField(*Scene.Preset, Error))) { return false; }
		const auto& Prepared = Plan.PreparedField(Scene.Field);
		TestTrue(TEXT("战局主地表已更新，源缓存未改写"), Prepared.SurfaceKey(0) == 1 && Prepared.SurfaceKey(1) == 0
			&& Scene.Field.Cells[0].TerrainPaletteIndex == 255 && Scene.Field.Cells[1].TerrainPaletteIndex == 1);
		for (const auto* Bake : {&Direct, &Plan.VegetationBake})
		{
			const auto* Library = Bake->GetVisualData().Library.Get();
			const auto* Frozen = Library ? Library->Find(Tree.Id) : nullptr;
			TestTrue(TEXT("实体和冻结外观与预览为同一株树"), Bake->GetTrunks().Num() == 1 && Frozen
				&& Bake->GenerateVisuals(Prepared, *Frozen, Bounds, Items) && Items.Num() == 1 && Items[0].StableId == Id
				&& Bake->GetTrunks()[0].Center2D.X < 0.f);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDistribution, "WarSim.M2.Scenario.Vegetation.Distribution", Flags)

	bool FDistribution::RunTest(const FString&)
	{
		FScene Scene(8, 6);
		auto& Type = *Scene.Data.Library->Find(TEXT("Grass"));
		auto& Grass = Scene.Add(Type.Id, 255);
		const auto& Field = Scene.Field;
		const FIntRect Full(-2, -1, 12, 9);
		TArray<FWSFVegetationInstance> A, B;
		Type.DensityPerCell = 2.f;
		Scene.Data.Seed = MIN_int32;
		if (!TestTrue(TEXT("生成时裁剪到场地边界"), WSFVegetation::Generate(*Scene.Asset, Type, Full, A)
			&& A.Num() == 2 * Field.GetNumCells())) { return false; }
		TMap<uint64, FWSFVegetationInstance> Baseline;
		for (const auto& Item : A)
		{
			Baseline.Add(Item.StableId, Item);
			const FVector2f Position(float(Item.Location.X), float(Item.Location.Y));
			TestTrue(TEXT("采样点在格内且贴地"), Field.WorldToCell(Position) == Item.Cell
				&& Field.SampleGroundHeight(Position) == Item.Location.Z);
		}
		TestEqual(TEXT("稳定标识不重复"), Baseline.Num(), A.Num());
		Type.CullDistanceCm = 50.f;
		Scene.Data.Library->Types.Swap(0, 2);
		Grass.Density.Init(128, Field.GetNumCells());
		if (!TestTrue(TEXT("局部生成区间内的低密度实例"), WSFVegetation::Generate(*Scene.Asset, Type, FIntRect(3, 2, 7, 6), B)
			&& B.Num() >= 16 && B.Num() < 32)) { return false; }
		for (const auto& Item : B)
		{
			const auto* Previous = Baseline.Find(Item.StableId);
			TestTrue(TEXT("分块、降低密度和更换裁剪距离不重掷原有实例"), Previous && Previous->Location == Item.Location
				&& Item.Scale == Previous->Scale && Item.YawDegrees == Previous->YawDegrees);
		}
		Scene.Data.Seed = 777;
		TestTrue(TEXT("修改种子重掷"), WSFVegetation::Generate(*Scene.Asset, Type, Full, B)
			&& !B.IsEmpty() && !Baseline.Contains(B[0].StableId));
		Type.AllowedSurfaces = {1};
		Type.bRandomYaw = false;
		Type.MinScale = Type.MaxScale = 1.25f;
		Type.DensityPerCell = 1.f;
		Grass.Density.Init(255, Field.GetNumCells());
		Scene.Field.GetCellMutable(2, 3).TerrainPaletteIndex = 1;
		TestTrue(TEXT("地表编号、固定缩放和朝向生效"), WSFVegetation::Generate(*Scene.Asset, Type, Full, B)
			&& B.Num() == 1 && B[0].Cell == FIntPoint(2, 3) && B[0].Scale == 1.25f && B[0].YawDegrees == 0.f);
		Type.MaxSlopeDegrees = 10.f;
		Scene.Field.GetCellMutable(3, 3).BaseHeight = 95.f;
		TestTrue(TEXT("相邻格陡坡过滤"), WSFVegetation::Generate(*Scene.Asset, Type, Full, B) && B.IsEmpty());
		Type.MaxSlopeDegrees = 90.f;
		Type.MinHeightCm = 100.f;
		TestTrue(TEXT("平滑采样高度低于阈值"), WSFVegetation::Generate(*Scene.Asset, Type, Full, B) && B.IsEmpty());
		Type.MinHeightCm = 0.f;
		for (auto& Cell : Scene.Field.Cells) { Cell.BaseHeight = 120.f; }
		TestTrue(TEXT("抬高后恢复同一位置与标识"), WSFVegetation::Generate(*Scene.Asset, Type, Full, B)
			&& B.Num() == 1 && B[0].Location.Z == 120.);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FVisualSnapshot, "WarSim.M2.Scenario.Vegetation.VisualSnapshot", Flags)

	bool FVisualSnapshot::RunTest(const FString&)
	{
		FScene Scene;
		FString Error;
		auto& Data = Scene.Data;
		// 同时覆盖库内创建的默认类型和从其他对象引用的类型。只复制库会漏掉后者。
		auto* Oak = NewObject<UWSFVegetationType>(Scene.Preset.Get(), NAME_None, RF_Transactional);
		Oak->Id = TEXT("Oak");
		Oak->Kind = EWSFVegetationKind::Solid;
		Oak->AllowedSurfaces = {0};
		Data.Library->Types.Add(Oak);
		Data.Seed = -451;
		Scene.Add(Oak->Id).Density[Scene.Field.GetCellIndex(20, 8)] = 255;
		Scene.Add(TEXT("Grass"), 91);
		const FIntRect Bounds(0, 0, Scene.Field.GridWidth, Scene.Field.GridHeight);
		TArray<FWSFVegetationInstance> Before, After;
		if (!TestTrue(TEXT("源资产恰有一株实体"), WSFVegetation::Generate(*Scene.Asset, *Oak, Bounds, Before)
			&& Before.Num() == 1)) { return false; }

		FWSFScenarioPlan Static, Campaign, Dynamic;
		Scene.Preset->bDynamicTerrain = false;
		if (!TestTrue(TEXT("静态地面不额外保留表现图层"), Static.BindField(*Scene.Preset, Error)
			&& Static.VegetationBake.GetVisualData().Layers.IsEmpty()
			&& !Static.VegetationBake.GetVisualData().Library)) { AddError(Error); return false; }
		FScene::Armies(Campaign);
		if (!TestTrue(TEXT("战略入口强制保留动态地面数据"), Campaign.PrepareEncounterField(Scene.Preset.Get(), Error)
			&& Campaign.VegetationBake.GetVisualData().Layers.Num() == 2)) { AddError(Error); return false; }
		Scene.Preset->bDynamicTerrain = true;
		if (!TestTrue(TEXT("动态战术场景绑定地形"), Dynamic.BindField(*Scene.Preset, Error))) { AddError(Error); return false; }

		// 模拟切换战局时的阶段回调更换种子、改动类型并清空密度。这些改动只能影响下一局。
		Oak->DensityPerCell = 0.f;
		Oak->AllowedSurfaces[0] = 1;
		auto* Grass = Data.Library->Find(TEXT("Grass"));
		Grass->Id = TEXT("Edited");
		Data.Layers.Reset();
		Data.Seed = 7;
		for (const auto* Plan : {&Campaign, &Dynamic})
		{
			const auto& Frozen = Plan->VegetationBake.GetVisualData();
			const auto* Tree = Frozen.Library ? Frozen.Library->Find(TEXT("Oak")) : nullptr;
			if (!TestTrue(TEXT("密度、种子、外部及内部类型按值冻结"), Tree && Tree != Oak
				&& Tree->GetOuter() == Frozen.Library.Get() && Tree->HasAnyFlags(RF_Transient)
				&& !Tree->HasAnyFlags(RF_Transactional | RF_Standalone | RF_Public)
				&& Frozen.Library != Data.Library && Frozen.Library->Find(TEXT("Grass"))
				&& Frozen.Seed == -451 && Frozen.Layers.Num() == 2 && Frozen.Layers[1].Density[0] == 91))
			{
				return false;
			}
			TestTrue(TEXT("快照配合战局持有的网格可重现全部实体变换"), Plan->VegetationBake.GenerateVisuals(Scene.Field,
				*Tree, Bounds, After) && After.Num() == 1 && Before[0].StableId == After[0].StableId
				&& Before[0].Location == After[0].Location && Before[0].Scale == After[0].Scale
				&& Before[0].YawDegrees == After[0].YawDegrees);
		}
		FWSFBattleSimulation Sim;
		TestTrue(TEXT("实战障碍句柄仍能由原表现标识定位"), Sim.InitializeBattle(Campaign.Context, Scene.Field,
			Campaign.Troops, {}) && Campaign.Deploy(Sim, Error) && Campaign.VegetationHandles.Contains(Before[0].StableId));
		TestTrue(TEXT("改绑空图时释放表现引用"), Dynamic.BindField(*Scene.Preset, Error)
			&& !Dynamic.VegetationBake.GetVisualData().Library);
		return true;
	}

	// 使用同一份资产分别检查开局快照、世界形变与分块回读，避免用两次相同生成代替快照验证。
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDistributionFreeze, "WarSim.M2.Scenario.Vegetation.DistributionFreeze", Flags)

	bool FDistributionFreeze::RunTest(const FString&)
	{
		FScene Scene(9, 9);
		auto& Field = Scene.Field;
		const FIntRect All(0, 0, 9, 9);
		const FIntRect Middle(4, 4, 5, 5);
		for (int32 Y = 0; Y < 9; ++Y)
		{
			for (int32 X = 0; X < 9; ++X) { Field.GetCellMutable(X, Y).BaseHeight = float(X - 4) * 80.f; }
		}
		// 同一行从左到右依次为高程全拒、部分通过、全过、地表拒绝、坡度拒绝。
		Field.GetCellMutable(6, 4).TerrainPaletteIndex = 1;
		Field.GetCellMutable(7, 5).BaseHeight = 1000.f;
		TMap<FName, TArray<FWSFVegetationInstance>> Original;
		for (const auto& Type : Scene.Data.Library->Types)
		{
			Type->DensityPerCell = 16.f;
			Type->MaxSlopeDegrees = 65.f;
			Type->AllowedSurfaces = {0};
			auto& Layer = Scene.Add(Type->Id);
			for (int32 X = 3; X <= 7; ++X) { Layer.Density[Field.GetCellIndex(X, 4)] = 255; }
			TArray<FWSFVegetationInstance> Center;
			if (!TestTrue(TEXT("格内可取十六个独立采样点"),
				WSFVegetation::Generate(*Scene.Asset, *Type, Middle, Center) && Center.Num() == 16)) { return false; }
			Center.Sort([](const auto& A, const auto& B) { return A.Location.Z < B.Location.Z; });
			Type->MinHeightCm = float((Center[7].Location.Z + Center[8].Location.Z) * .5);
			auto& Before = Original.Add(Type->Id);
			if (!TestTrue(TEXT("中间格一半和右邻格全部通过"),
				WSFVegetation::Generate(*Scene.Asset, *Type, All, Before) && Before.Num() == 24)) { return false; }
		}
		FWSFVegetationBake Bake;
		FString Error;
		if (!TestTrue(TEXT("固定三类植被的开局筛选和格内株位"), Bake.Bake(*Scene.Asset, Error, true)))
		{
			AddError(Error);
			return false;
		}
		// 形变使坡度、地表、高程条件全部翻转。表现只能随地面上移，不能调整原来入选的株位。
		for (auto& Cell : Field.Cells) { Cell.BaseHeight = 500.f; Cell.TerrainPaletteIndex = 1; }
		for (const auto& Type : Bake.GetVisualData().Library->Types)
		{
			const auto& Before = Original.FindChecked(Type->Id);
			TArray<FWSFVegetationInstance> After;
			if (!TestTrue(TEXT("坡度和地表变化不重筛开局分布"),
				Bake.GenerateVisuals(Field, *Type, All, After) && Before.Num() == After.Num())) { return false; }
			for (int32 I = 0; I < After.Num(); ++I)
			{
				TestTrue(TEXT("实际保留的株位编号、水平位置、旋转和缩放一致，仅高程跟随新地面"),
					Before[I].StableId == After[I].StableId && Before[I].Location.X == After[I].Location.X
					&& Before[I].Location.Y == After[I].Location.Y && After[I].Location.Z == 500.
					&& Before[I].Scale == After[I].Scale && Before[I].YawDegrees == After[I].YawDegrees);
			}
			TestTrue(TEXT("局部分块读取同一份格内筛选"), Bake.GenerateVisuals(Field, *Type, Middle, After)
				&& After.Num() == 8 && Scene.Data.FindLayer(Type->Id)->Density[Field.GetCellIndex(6, 4)] == 255);
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FHeightRevision, "WarSim.M2.Scenario.Vegetation.HeightRevision", Flags)

	bool FHeightRevision::RunTest(const FString&)
	{
		FScene Scene;
		FWSFScenarioPlan Plan;
		FScene::Armies(Plan);
		FString Error;
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("准备水文与地形版本对照"), Plan.PrepareEncounterField(Scene.Preset.Get(), Error)
			&& Sim.InitializeBattle(Plan.Context, Scene.Field, Plan.Troops, {}) && Plan.Deploy(Sim, Error)
			&& Sim.StartCombat())) { AddError(Error); return false; }
		const uint32 Height = Sim.GetGroundHeightRevision();
		const uint32 Visual = Sim.GetTerrainRenderRevision();
		auto& Environment = Sim.GetEnvironmentSimulator();
		const int32 Center = Scene.Field.GetCellIndex(20, 8);
		Environment.SetWaterDepth(Center, 100.f);
		for (int32 I = 0; I < 8; ++I) { Sim.StepFixedTick(1.f / 30.f); }
		TestTrue(TEXT("水深实际扩散并更新外观，植被无需重新采高"), Environment.GetWaterDepthCells()[Center + 1] > 0.f
			&& Sim.GetTerrainRenderRevision() != Visual && Sim.GetGroundHeightRevision() == Height);
		Sim.DeformTerrainCircle(FVector2f::ZeroVector, 0.f, 40.f);
		TestTrue(TEXT("未生效的形变不更新高程版本"), Sim.GetGroundHeightRevision() == Height);
		Sim.DeformTerrainCircle(FVector2f::ZeroVector, 250.f, 40.f);
		const uint32 Raised = Sim.GetGroundHeightRevision();
		TestTrue(TEXT("实际形变才触发重新采高"), Raised != Height && Sim.GetBattleField().Cells[Center].BaseHeight > 0.f);
		Sim.GetBattleFieldMutable().Cells[Center].BaseHeight += 1.f;
		TestTrue(TEXT("宿主可写网格入口也触发重新采高"), Sim.GetGroundHeightRevision() != Raised);
		TestTrue(TEXT("换局后重置高程版本"), Sim.InitializeBattle(Plan.Context, Scene.Field, Plan.Troops, {})
			&& Sim.GetGroundHeightRevision() == Height);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDeployment, "WarSim.M2.Scenario.Vegetation.Deployment", Flags)

	bool FDeployment::RunTest(const FString&)
	{
		FScene Scene;
		FString Error;
		auto& Type = *Scene.Data.Library->Find(TEXT("Tree"));
		Type.DensityPerCell = 1.f;
		Type.MinScale = Type.MaxScale = 1.f;
		Type.RadiusCm = 20.f;
		Scene.Add(Type.Id).Density[Scene.Field.GetCellIndex(20, 8)] = 255;
		Scene.Add(TEXT("Grass"), 255);
		TArray<FWSFVegetationInstance> Visible;
		if (!TestTrue(TEXT("表现读取同一株树"), WSFVegetation::Generate(*Scene.Asset, Type, FIntRect(0, 0, 41, 17), Visible)
			&& Visible.Num() == 1)) { return false; }
		const uint64 Key = Visible[0].StableId;
		const FVector2f Tree(float(Visible[0].Location.X), float(Visible[0].Location.Y));
		uint64 Reference = 0;
		for (const bool bCampaign : {false, true})
		{
			FWSFScenarioPlan Plan;
			FScene::Armies(Plan);
			if (bCampaign)
			{
				Type.CullDistanceCm = 1.f;
				Scene.Data.Layers.Swap(0, 1);
				Scene.Data.Library->Types.Swap(0, 2);
				if (!TestTrue(TEXT("战略入口装配"), Plan.PrepareEncounterField(Scene.Preset.Get(), Error))) { return false; }
			}
			else
			{
				if (!TestTrue(TEXT("战术入口装配"), Plan.BindField(*Scene.Preset, Error))) { return false; }
				for (const auto& Squad : Plan.Context.ParticipatingSquads)
				{
					Plan.Deployments.AddDefaulted_GetRef().Squad = Squad.SquadId;
				}
			}
			FWSFBattleSimulation Sim;
			if (!TestTrue(TEXT("预检与实际部署使用同一份快照"), Plan.Preview(*Scene.Preset, Error)
				&& Sim.InitializeBattle(Plan.Context, Scene.Field, Plan.Troops, {})
				&& Plan.Deploy(Sim, Error) && Plan.VegetationHandles.Contains(Key))) { AddError(Error); return false; }
			const auto& Obstacles = Sim.GetObstacleField();
			const auto Id = Plan.VegetationHandles.FindChecked(Key);
			const auto* Shape = Obstacles.FindObstacle(Id);
			if (!TestTrue(TEXT("装配只为实体树干生成障碍"), Shape && Obstacles.GetNumObstacles() == 1
				&& Shape->Center2D == Tree && Shape->Radius == 20.f && Shape->TopZ == Type.HeightCm)) { return false; }
			FWSFChecksum Sum;
			Obstacles.AppendChecksum(Sum);
			if (!bCampaign) { Reference = Sum.Finalize(); }
			else { TestTrue(TEXT("裁剪和库重排不改变两条入口的物理指纹"), Reference == Sum.Finalize()); }
			FWSFMovementBodySpec Body;
			Body.Radius = 10.f;
			const FVector2f Probe = Tree + FVector2f(45.f, 0.f);
			TestTrue(TEXT("窄体可通行"), Obstacles.IsFree(Sim.GetBattleField(), Probe, Body));
			Body.Radius = 40.f;
			TestFalse(TEXT("大体型需要避让树干"), Obstacles.IsFree(Sim.GetBattleField(), Probe, Body));
			Sim.DeformTerrainCircle(Tree, 400.f, 60.f);
			Shape = Obstacles.FindObstacle(Id);
			TestTrue(TEXT("地表形变后树干底部仍与高度场一致"), Shape && Shape->BottomZ > 0.f
				&& Shape->BottomZ == Sim.GetBattleField().SampleGroundHeight(Tree)
				&& Shape->TopZ == Shape->BottomZ + Type.HeightCm);
			Sim.BreachObstacleRect(Tree - FVector2f(3.f), Tree + FVector2f(3.f));
			TestTrue(TEXT("破障后句柄失效，原始密度不变"), !Obstacles.FindObstacle(Id)
				&& Scene.Data.FindLayer(Type.Id)->Density[Scene.Field.GetCellIndex(20, 8)] == 255);
		}
		FWSFScenarioPlan Blocked;
		FScene::Armies(Blocked);
		Type.RadiusCm = 100.f;
		Scene.Data.FindLayer(Type.Id)->Density[Scene.Field.GetCellIndex(7, 8)] = 255;
		TestTrue(TEXT("初始位置与树干冲突时拒绝部署"), Blocked.PrepareEncounterField(Scene.Preset.Get(), Error)
			&& !Blocked.Preview(*Scene.Preset, Error) && Error.Contains(TEXT("障碍")));
		FScene Dense(65, 65);
		Dense.Data.Library->Find(TEXT("Tree"))->DensityPerCell = 16.f;
		Dense.Add(TEXT("Tree"), 255);
		FWSFVegetationBake Bake;
		TestTrue(TEXT("过密实体在建图前明确报错"), !Bake.Bake(*Dense.Asset, Error) && Error.Contains(TEXT("65536")));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FSpread, "WarSim.M2.Scenario.Vegetation.Spread", Flags)

	bool FSpread::RunTest(const FString&)
	{
		FScene Scene;
		FWSFScenarioPlan Plan;
		FScene::Armies(Plan);
		Scene.Asset->Palette[0]->bFlammable = false;
		Scene.Asset->Palette[0]->DefaultFuelTicks = 60;
		auto& Layer = Scene.Add(TEXT("Shrub"));
		const int32 Fuel = Scene.Field.GetCellIndex(21, 8);
		const int32 Bare = Scene.Field.GetCellIndex(21, 7);
		const int32 Wet = Scene.Field.GetCellIndex(21, 9);
		Layer.Density[Fuel] = 255;
		Layer.Density[Wet] = 255;
		Layer.Density[Fuel + 1] = 255;
		FString Error;
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("准备不燃地面上相邻的干、湿、有、无燃料区域"),
			Plan.PrepareEncounterField(Scene.Preset.Get(), Error)
			&& Sim.InitializeBattle(Plan.Context, Scene.Field, Plan.Troops, {})
			&& Plan.Deploy(Sim, Error))) { AddError(Error); return false; }
		auto& Environment = Sim.GetEnvironmentSimulator();
		Environment.Toggles.bEnableHydrology = false;
		Environment.SetWaterDepth(Wet, 20.f);
		Sim.ApplySurfaceElementCircle(Scene.Field.CellToWorldCenter(FIntPoint(20, 8)), 25.f, EWSFBuiltinElementType::Fire, 1);

		// 测试固定强顺风，使三个下风方向在满足传火条件时都能点燃，无需挑选碰巧命中的随机种子。
		FWSFDeterministicRng Random(122);
		FWSFBattleEnvironmentState Weather;
		Weather.WindDirection = FVector2f(1.f, 0.f);
		Weather.WindStrength = 1.f;
		Environment.Step5Hz(Scene.Field, Weather, Scene.Asset->Palette, Random, 100.f);
		const uint8 Fire = uint8(EWSFBuiltinElementType::Fire);
		TestTrue(TEXT("区域燃料在不燃地面传火并增加时长"), Environment.GetCellElement(Fuel).ElementIndex == Fire
			&& Environment.GetCellElement(Fuel).RemainingTicks == 105);
		TestTrue(TEXT("无植被和有积水处不点燃，新火源在同一环境刻内不再传火"),
			Environment.GetCellElement(Bare).ElementIndex != Fire && Environment.GetCellElement(Wet).ElementIndex != Fire
			&& Environment.GetCellElement(Fuel + 1).ElementIndex != Fire);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FCoverAndFire, "WarSim.M2.Scenario.Vegetation.CoverAndFire", Flags)

	bool FCoverAndFire::RunTest(const FString&)
	{
		FScene Scene;
		FWSFScenarioPlan Plan;
		FScene::Armies(Plan);
		Scene.Asset->Palette[0]->DefaultFuelTicks = 60;
		const FIntPoint Center(20, 8);
		const int32 Index = Scene.Field.GetCellIndex(Center);
		const FVector2f Point = Scene.Field.CellToWorldCenter(Center);
		auto& Type = *Scene.Data.Library->Find(TEXT("Tree"));
		Type.DensityPerCell = 1.f;
		Scene.Add(Type.Id).Density[Index] = 255;
		auto& Shrub = Scene.Add(TEXT("Shrub"));
		Shrub.Density[Index] = 255;
		Shrub.Density[Index + 3] = 128;
		FString Error;
		FWSFBattleSimulation Sim;
		if (!TestTrue(TEXT("准备区域与实体重叠的林地"), Plan.PrepareEncounterField(Scene.Preset.Get(), Error)
			&& Sim.InitializeBattle(Plan.Context, Scene.Field, Plan.Troops, {})
			&& Plan.Deploy(Sim, Error))) { AddError(Error); return false; }
		auto& Environment = Sim.GetEnvironmentSimulator();
		const auto Full = Environment.GetGroundCover(Index);
		const auto Half = Environment.GetGroundCover(Index + 3);
		TestTrue(TEXT("线性密度形成独立的掩护与燃料"), Full.Coverage == 255 && Full.FuelTicks == 45 && Full.Evasion == 38
			&& Half.Coverage == 128 && Half.FuelTicks == 23 && Half.Evasion == 19
			&& Environment.GetGroundCover(Index + 1).Coverage == 0);
		const uint64 Before = Environment.GetGroundCoverRevision();
		TestTrue(TEXT("错误的覆盖尺寸不改变原值和修订号"), !Environment.SetGroundCover(MakeArrayView(&Full, 1))
			&& Environment.GetGroundCoverRevision() == Before);
		FWSFChecksum Baseline, WithCover, Empty;
		Environment.AppendGroundCoverChecksum(WithCover);
		TestTrue(TEXT("区域参与玩法校验"), WithCover.Finalize() != Baseline.Finalize());
		Sim.ApplySurfaceElementCircle(Point, 25.f, EWSFBuiltinElementType::Fire, 0);
		TestEqual(TEXT("默认时长附加植被燃料"), int32(Sim.GetCellElement(Center).RemainingTicks), 105);
		Sim.ApplySurfaceElementCircle(Point, 25.f, EWSFBuiltinElementType::Fire, 1);
		TestEqual(TEXT("显式持续刻数优先"), int32(Sim.GetCellElement(Center).RemainingTicks), 1);
		if (!TestTrue(TEXT("开始实际战斗"), Sim.StartCombat())) { return false; }
		for (int32 I = 0; I < 8; ++I) { Sim.StepFixedTick(1.f / 30.f); }
		TestTrue(TEXT("成为焦土时失去掩护、燃料与可燃树干"), Sim.GetCellElement(Center).bScorchedInert
			&& Environment.GetGroundCoverRevision() != Before && Environment.GetGroundCover(Index).Coverage == 0
			&& Sim.GetObstacleField().GetNumObstacles() == 0 && Environment.GetGroundCover(Index + 3).Coverage == 128);
		TestTrue(TEXT("换局后不沿用上一局覆盖数据"), Sim.InitializeBattle(Plan.Context, Scene.Field, Plan.Troops, {})
			&& Environment.GetGroundCoverCells().IsEmpty() && !Sim.GetCellElement(Center).bScorchedInert);
		Environment.AppendGroundCoverChecksum(Empty);
		TestTrue(TEXT("无覆盖数据时旧地图指纹不变"), Empty.Finalize() == Baseline.Finalize());
		TestTrue(TEXT("重新装配恢复原始树干和覆盖"), Plan.Deploy(Sim, Error)
			&& Sim.GetObstacleField().GetNumObstacles() == 1 && Environment.GetGroundCover(Index).Coverage == 255);
		return true;
	}
}

#endif

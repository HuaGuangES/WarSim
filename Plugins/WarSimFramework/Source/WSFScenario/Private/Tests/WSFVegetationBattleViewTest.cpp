// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioPlan.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Tags/WSFBattleTags.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetationRenderer.h"
#include "WSFBattleWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFVegetationBattleViewTest, "WarSim.M2.Scenario.VegetationBattleView",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFVegetationBattleViewTest::RunTest(const FString&)
{
	// 战局子系统只在游戏类世界存在。独立创建世界和上下文，不进入当前编辑器关卡的 PIE。
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("临时战局世界"), World)) { return false; }
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestNotNull(TEXT("战局子系统"), Battle)) { return false; }

	// 对照组和被破坏组处在同一个实例组件。燃烧区同时有可燃树干和区域植被。
	TStrongObjectPtr<UWSFBattleScenarioAsset> Preset(NewObject<UWSFBattleScenarioAsset>());
	auto* Asset = NewObject<UWSFBattleFieldAsset>(Preset.Get());
	Preset->FieldAsset = Asset;
	Preset->bDynamicTerrain = true;
	Preset->bAllowFallbackVisuals = true;
	auto& Field = Asset->Field;
	Field.Initialize(41, 17, 100.f, FVector2f(-2050.f, -850.f));
	Asset->Palette.Add(NewObject<UWSFTerrainProfile>(Asset));
	Asset->Palette[0]->bFlammable = false;
	Asset->Layers.DetailCm = {6.f};
	Asset->Layers.DetailWidth = Asset->Layers.DetailHeight = 1;
	Asset->Layers.DetailLimitCm = 5.f;
	auto& Data = Asset->Vegetation;
	Data.Library = WSFVegetation::CreateDefaultLibrary(Asset);
	const FIntPoint Cut(15, 8), Burn(20, 8), Control(25, 8), Bush(20, 9), Spare(25, 9);
	auto Paint = [&](FName Id, std::initializer_list<FIntPoint> Cells)
	{
		auto* Type = Data.Library->Find(Id);
		Type->DensityPerCell = 1.f;
		Type->MaxHeightCm = 2.f;
		auto& Layer = Data.Layers.AddDefaulted_GetRef();
		Layer.TypeId = Id;
		Layer.Density.SetNumZeroed(Field.GetNumCells());
		for (const auto Cell : Cells) { Layer.Density[Field.GetCellIndex(Cell)] = 255; }
	};
	Paint(TEXT("Tree"), { Cut, Burn, Control });
	Paint(TEXT("Shrub"), { Bush, Spare });
	// 格长 100 厘米，最小缩放 0.8。即使株位落在格角，树干也必定覆盖格心。
	Data.Library->Find(TEXT("Tree"))->RadiusCm = 90.f;

	FWSFScenarioPlan Plan;
	auto& Init = Plan.Context;
	Init.LeftSideFactionId = FWSFFactionId(1);
	Init.RightSideFactionId = FWSFFactionId(2);
	Init.RandomSeed = 605;
	Init.ParticipatingSquads.Add({FWSFSquadId(1), Init.LeftSideFactionId, TEXT("Unit"), 1, {-1300, 0}, 0});
	Init.ParticipatingSquads.Add({FWSFSquadId(2), Init.RightSideFactionId, TEXT("Unit"), 1, {1300, 0}, 180});
	Plan.Troops.Add(TEXT("Unit"), FWSFTroopTableRow());
	auto& Hero = Init.ParticipatingHeroes.AddDefaulted_GetRef();
	Hero.HeroId = FWSFHeroId(5);
	Hero.FactionId = Init.LeftSideFactionId;
	Hero.HeroRowName = TEXT("Operator");
	auto* Skill = NewObject<UWSFSkillDataAsset>();
	Plan.Retain(Skill);
	Plan.Heroes.Add(Hero.HeroRowName).InitialSkills.Emplace(Skill);
	Skill->AllowedPhaseTags.AddTag(WSFTags::Phase::CombatActive.GetTag());
	Skill->bInfiniteCastRange = true;
	Skill->ManaCost = Skill->RageCost = 0.f;
	Skill->TotalDuration = .8f;
	auto& Lift = Skill->EnvironmentTrack.AddDefaulted_GetRef();
	Lift.Operation = EWSFEnvironmentMutationOp::DeformTerrainHeight;
	Lift.TimeSeconds = .02f;
	Lift.Radius = 300.f;
	Lift.HeightDelta = 80.f;
	auto& Breach = Skill->EnvironmentTrack.AddDefaulted_GetRef();
	Breach.Operation = EWSFEnvironmentMutationOp::BreachObstacleOrDam;
	Breach.TimeSeconds = .35f;
	Breach.Radius = 90.f;

	// 首次阶段回调在部署完成与创建地面之间执行。此时抬高对照区会使两种植被都超出原高程限制。
	const auto RaiseTicket = Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
	{
		if (Phase == EWSFBattlePhase::PreBattleDeployment)
		{
			Battle->GetSimulation().DeformTerrainCircle(Field.CellToWorldCenter(Control), 300.f, 40.f);
		}
	});
	FString Error;
	const bool bStarted = Plan.PrepareEncounterField(Preset.Get(), Error)
		&& Battle->StartNewBattleSession(Init, Field, Plan.Troops, Plan.Heroes, nullptr,
			[&](FWSFBattleSimulation& Sim) { return Plan.Deploy(Sim, Error); });
	Battle->OnBattlePhaseChanged.Remove(RaiseTicket);
	if (!TestTrue(TEXT("从场地快照部署同一组逻辑实体"), bStarted && Plan.VegetationHandles.Num() == 3
		&& Battle->GetSimulation().GetBattleField().GetCell(Control).BaseHeight > 2.f))
	{
		AddError(Error);
		return false;
	}
	auto& Sim = Battle->GetSimulation();
	const auto& Obstacles = Sim.GetObstacleField();
	const auto& Environment = Sim.GetEnvironmentSimulator();
	const int32 BushIndex = Field.GetCellIndex(Bush);
	const int32 SpareIndex = Field.GetCellIndex(Spare);
	// 只在生成时固定区域显示比例，不把运行测试前的用户画质配置带进断言。
	auto* Density = IConsoleManager::Get().FindConsoleVariable(TEXT("wsf.Vegetation.DensityScale"));
	const float OriginalDensity = Density ? Density->GetFloat() : 1.f;
	if (Density && OriginalDensity != 1.f) { Density->SetWithCurrentPriority(1.f); }
	auto* Ground = Plan.SpawnTerrain(*World);
	if (Density && OriginalDensity != 1.f) { Density->SetWithCurrentPriority(OriginalDensity); }
	if (!TestNotNull(TEXT("生成本局动态地形"), Ground)) { return false; }
	if (!Ground->HasActorBegunPlay()) { Ground->DispatchBeginPlay(); }
	// 逻辑障碍和可拾取地面各自验证。树根有 5 厘米的显示细节，鼠标仍应命中未抬高的逻辑平地。
	const auto& BattleField = Sim.GetBattleField();
	const auto Center = BattleField.CellToWorldCenter(Cut);
	auto* Collision = Ground->GetGroundMeshComponent();
	const int32 Vertex = (Cut.Y + 1) * (BattleField.GridWidth + 2) + Cut.X + 1;
	const auto* MeshData = Collision->GetMesh();
	TestTrue(TEXT("树干仍阻挡格心移动，但不会把拾取网格抬成路障"),
		Obstacles.IsCellCenterBlockedByShapes(BattleField, Cut.X, Cut.Y, 0.f, 0.f, 180.f,
			WSFToObstacleMask(EWSFObstacleCollisionLayer::Movement))
		&& MeshData && MeshData->IsVertex(Vertex) && MeshData->GetVertex(Vertex).Z == BattleField.GetCell(Cut).BaseHeight);
	FHitResult Hit;
	FCollisionQueryParams Query;
	Query.bTraceComplex = true;
	TestTrue(TEXT("从树下格心拾取命中地面原高程"), World->LineTraceSingleByChannel(Hit,
		FVector(Center.X, Center.Y, 800.), FVector(Center.X, Center.Y, -100.), ECC_Visibility, Query)
		&& Hit.GetComponent() == Collision && FMath::IsNearlyEqual(Hit.ImpactPoint.Z, 0., .01));
	auto* View = Ground->FindComponentByClass<UWSFVegetationRenderer>();
	if (!TestTrue(TEXT("动态显示订阅战局更新，初始两个批次五个实例"), View && View->IsRegistered()
		&& View->IsComponentTickEnabled() && View->GetBlockCount() == 2 && View->GetInstanceCount() == 5
		&& Environment.GetGroundCover(BushIndex).Coverage == 255)) { return false; }

	// 沿用组件真实的每帧入口，逻辑步使用暂停单步推进。全程不再次提交或重建植被。
	auto Sync = [&]() { View->TickComponent(.2f, LEVELTICK_All, &View->PrimaryComponentTick); };
	Sync();
	struct FSample
	{
		UInstancedStaticMeshComponent* Mesh = nullptr;
		int32 Index = INDEX_NONE;
		FTransform Initial;
		FWSFObstacleId Handle;

		bool Read(FTransform& Current) const { return IsValid(Mesh) && Mesh->GetInstanceTransform(Index, Current); }
		bool Hidden() const
		{
			FTransform Current;
			return Read(Current) && Current.GetScale3D().IsNearlyZero();
		}
		bool Unchanged() const
		{
			FTransform Current;
			return Read(Current) && Current.Equals(Initial);
		}
	};
	TMap<FIntPoint, FSample> Samples;
	TInlineComponentArray<UInstancedStaticMeshComponent*> Meshes(Ground);
	for (auto* Mesh : Meshes)
	{
		for (int32 I = 0; I < Mesh->GetInstanceCount(); ++I)
		{
			FTransform T;
			if (!Mesh->GetInstanceTransform(I, T)) { continue; }
			const FVector P = T.GetLocation();
			auto& Sample = Samples.FindOrAdd(Field.WorldToCell(FVector2f(P.X, P.Y)));
			Sample.Mesh = Mesh;
			Sample.Index = I;
			Sample.Initial = T;
		}
	}
	for (const auto& Pair : Plan.VegetationHandles)
	{
		const auto* Shape = Obstacles.FindObstacle(Pair.Value);
		if (Shape)
		{
			if (auto* Sample = Samples.Find(Field.WorldToCell(Shape->Center2D))) { Sample->Handle = Pair.Value; }
		}
	}
	for (const auto Cell : {Cut, Burn, Control, Bush, Spare})
	{
		const auto* Sample = Samples.Find(Cell);
		if (!TestTrue(TEXT("阶段回调不重筛原始株位，树干关联对应世代句柄"),
			Sample && Sample->Handle.IsValid() == (Cell.Y == 8) && Sample->Initial.GetScale3D().X > 0.)) { return false; }
		const FVector P = Sample->Initial.GetLocation();
		const float Height = Ground->SampleDisplayGround(BattleField, FVector2f(P.X, P.Y));
		TestTrue(TEXT("首次表现跟随已提交的地面三角形，旧图平地保留限幅细节"),
			FMath::IsNearlyEqual(P.Z, double(Height), .01)
			&& (Cell.X == Control.X ? Height > 7.f : FMath::IsNearlyEqual(Height, 5.f, .01f)));
	}
	auto& Target = Samples.FindChecked(Cut);
	if (!TestTrue(TEXT("进入交战阶段"), Battle->BeginCombatPhase())) { return false; }
	Battle->SetBattlePaused(true);
	auto Advance = [&](int32 Steps)
	{
		for (int32 I = 0; I < Steps; ++I)
		{
			if (!Battle->StepPausedBattle()) { return false; }
		}
		// 手动推进的测试世界不会自动 Tick。实际地面先提交形变，再触发植被贴地。
		Ground->Tick(.2f);
		Sync();
		return true;
	};
	const uint32 InitialRevision = Sim.GetGroundHeightRevision();
	if (!TestTrue(TEXT("施放带形变和破障两帧的技能"), Sim.TryCastHeroSkill(Hero.HeroId, 0,
		Field.CellToWorldCenter(Cut), &Error) && Advance(2))) { AddError(Error); return false; }
	const uint32 RaisedRevision = Sim.GetGroundHeightRevision();
	FTransform Raised;
	const auto* Shape = Obstacles.FindObstacle(Target.Handle);
	TestTrue(TEXT("形变后实体与根部同步抬升，保留细节偏移、平面位置、朝向和缩放"),
		RaisedRevision != InitialRevision && Shape && Shape->BottomZ > 0.f && Target.Read(Raised)
		&& Raised.GetLocation().Z > Target.Initial.GetLocation().Z
		&& FMath::IsNearlyEqual(Raised.GetLocation().Z, double(Ground->SampleDisplayGround(BattleField,
			FVector2f(Raised.GetLocation().X, Raised.GetLocation().Y))), .01)
		&& FVector::DistSquared2D(Raised.GetLocation(), Target.Initial.GetLocation()) < .0001
		&& Raised.GetRotation().Equals(Target.Initial.GetRotation()) && Raised.GetScale3D().Equals(Target.Initial.GetScale3D()));
	TestTrue(TEXT("同技能后续破障只隐藏被命中的树"), Advance(12) && !Obstacles.FindObstacle(Target.Handle)
		&& Target.Hidden() && Samples.FindChecked(Burn).Unchanged() && Samples.FindChecked(Control).Unchanged());

	Sim.ApplySurfaceElementCircle(Field.CellToWorldCenter(Burn), 130.f, EWSFBuiltinElementType::Fire, 1);
	Sync();
	TestTrue(TEXT("点燃尚未耗尽时区域和实体依旧可见"), Samples.FindChecked(Burn).Unchanged()
		&& Samples.FindChecked(Bush).Unchanged() && Environment.GetGroundCover(BushIndex).Coverage == 255);
	TestTrue(TEXT("耗尽后实体与区域同时失效，先前破障处不会复生"), Advance(8)
		&& Sim.GetCellElement(Burn).bScorchedInert && Sim.GetCellElement(Bush).bScorchedInert
		&& !Obstacles.FindObstacle(Samples.FindChecked(Burn).Handle) && Environment.GetGroundCover(BushIndex).Coverage == 0
		&& Samples.FindChecked(Burn).Hidden() && Samples.FindChecked(Bush).Hidden() && Target.Hidden());
	TestTrue(TEXT("同批次中未命中的两株保持原变换，局内变化不回写场地"),
		Samples.FindChecked(Control).Unchanged() && Samples.FindChecked(Spare).Unchanged()
		&& Obstacles.GetNumObstacles() == 1 && Environment.GetGroundCover(SpareIndex).Coverage == 255
		&& Field.GetCell(Cut).BaseHeight == 0.f && Data.FindLayer(TEXT("Tree"))->Density[Field.GetCellIndex(Burn)] == 255
		&& Data.FindLayer(TEXT("Shrub"))->Density[BushIndex] == 255);

	// 实例底层以矩阵储存。零缩放隐藏后仅恢复比例会丢失原始朝向，故需对照完整变换。
	const auto& Survivor = Samples.FindChecked(Control);
	auto& Mutable = Sim.GetObstacleFieldMutable();
	if (!TestTrue(TEXT("暂时禁用存活树干"), Mutable.SetObstacleEnabled(Sim.GetBattleField(), Survivor.Handle, false)))
	{
		return false;
	}
	Sync();
	TestTrue(TEXT("仅禁用也隐藏对应实例"), Survivor.Hidden() && Samples.FindChecked(Spare).Unchanged());
	if (!TestTrue(TEXT("重新开启树干"), Mutable.SetObstacleEnabled(Sim.GetBattleField(), Survivor.Handle, true)))
	{
		return false;
	}
	Sync();
	TestTrue(TEXT("重新开启后完整恢复树干的位置、朝向和缩放"), Survivor.Unchanged());
	TestTrue(TEXT("破障、燃烧、焦土和启用变化均不触发全图重新采高"), Sim.GetGroundHeightRevision() == RaisedRevision);

	// 覆盖根部周围全部格心，保证株位不论随机偏向哪一角都落在同一片浅水中。
	// 单独改变水深，验证视觉限幅无需借助仿真形变或重新提交实例即可出现和解除。
	auto Flood = [&](float Depth)
	{
		for (int32 Y = Control.Y - 1; Y <= Control.Y + 1; ++Y)
		{
			for (int32 X = Control.X - 1; X <= Control.X + 1; ++X)
			{
				Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(X, Y), Depth);
			}
		}
		Ground->Tick(.5f);
		Sync();
	};
	Flood(3.f);
	FTransform Wetted;
	TestTrue(TEXT("漫水后根部随地面从五厘米压至四厘米，逻辑高程不变"), Survivor.Read(Wetted)
		&& FMath::IsNearlyEqual(Wetted.GetLocation().Z, Survivor.Initial.GetLocation().Z - 1., .01)
		&& Sim.GetGroundHeightRevision() == RaisedRevision);
	Flood(0.f);
	TestTrue(TEXT("退水后恢复原始偏移且未复活被破坏的植被"), Survivor.Unchanged() && Target.Hidden());
	return true;
}

#endif

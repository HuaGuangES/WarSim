// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Campaign/WSFCampaignScenario.h"
#include "Camera/CameraComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Data/WSFTroopTypes.h"
#include "Determinism/WSFChecksum.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetation.h"
#include "WSFBattleContracts.h"
#include "WSFBattleWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCityEncounterSessionTest, "WarSim.M2.Scenario.CityEncounterSession",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFCityEncounterSessionTest::RunTest(const FString&)
{
	auto* World = UWorld::CreateWorld(EWorldType::Game, false);
	if (!TestNotNull(TEXT("创建同城遭遇临时世界"), World)) { return false; }
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* Entry = World->SpawnActor<AWSFCampaignScenario>();
	auto* Controller = World->SpawnActor<APlayerController>();
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!TestTrue(TEXT("具备战略入口、控制器和世界战局"), Entry && Controller && Battle)) { return false; }
	Controller->Possess(Entry);
	Entry->SetActorLocation(FVector(160., -210., 75.));

	// 局部相机与世界地形都远离原点。建设区从战术格 (16,10) 起，每格横跨四个战术格。
	TStrongObjectPtr<UWSFBattleScenarioAsset> Preset(NewObject<UWSFBattleScenarioAsset>());
	Preset->bAllowFallbackVisuals = true;
	Preset->Rules = NewObject<UWSFBattleRuleConfig>(Preset.Get());
	Preset->Rules->MaxBattleDurationSeconds = 1.f;
	auto* Source = NewObject<UWSFBattleFieldAsset>(Preset.Get());
	Preset->FieldAsset = Source;
	Source->Palette.Add(NewObject<UWSFTerrainProfile>(Source));
	auto& Field = Source->Field;
	Field.Initialize(48, 32, 100.f, FVector2f(3100.f, -4800.f));
	// 全城每格正好一平方米。开局一格水深 10 cm，离城后的首个六小时时段降雨 6 mm。
	Source->WaterCycle.bEnabled = true;
	Source->WaterCycle.InitialSaturation = 0.f;
	Preset->Environment.AmbientWetness = .5f;
	Source->WaterCycle.Weather.RainMmPerHour = 0.f;
	Source->WaterCycle.Weather.EvaporationMmPerHour = 0.f;
	auto& Pond = Source->WaterRegions.AddDefaulted_GetRef();
	Pond.First = Pond.Last = FIntPoint(0, 0);
	Pond.Depth = 10.f;
	for (auto& Cell : Field.Cells) { Cell.BaseHeight = 40.f; }
	for (int32 Y = 10; Y < 18; ++Y)
	{
		for (int32 X = 20; X < 24; ++X) { Field.GetCellMutable(X, Y).BaseHeight = Y < 14 ? 20.f : 60.f; }
	}
	// 一棵在建筑足迹内，一棵留给战斗破障。两棵均保证生成，排除概率筛选的影响。
	const FIntPoint Foundation(21, 11), Outside(29, 17);
	auto& Plants = Source->Vegetation;
	Plants.Library = WSFVegetation::CreateDefaultLibrary(Source);
	auto* Tree = Plants.Library->Find(TEXT("Tree"));
	Tree->DensityPerCell = 1.f;
	auto& Layer = Plants.Layers.AddDefaulted_GetRef();
	Layer.TypeId = Tree->Id;
	Layer.Density.SetNumZeroed(Field.GetNumCells());
	Layer.Density[Field.GetCellIndex(Foundation)] = Layer.Density[Field.GetCellIndex(Outside)] = 255;
	TArray<FWSFVegetationInstance> Trees;
	const FIntRect Bounds(0, 0, Field.GridWidth, Field.GridHeight);
	if (!TestTrue(TEXT("原场地两棵树均存在"), WSFVegetation::Generate(*Source, *Tree, Bounds, Trees)
		&& Trees.Num() == 2 && Trees[1].Cell == Outside)) { return false; }
	const uint64 TreeId = Trees[1].StableId;

	// 城中驻军和邻城来军各一人。先让城市正常开工，再由时段推进完成建设、触发接敌。
	auto& Settings = Entry->Settings;
	const FWSFSettlementId Home(1), Away(2);
	Settings.Player = FWSFFactionId(1);
	TStrongObjectPtr<UDataTable> Troops(NewObject<UDataTable>());
	Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
	Troops->AddRow(TEXT("Unit"), FWSFTroopTableRow());
	Settings.EncounterTroops = Troops.Get();
	for (const bool bHome : {true, false})
	{
		auto& Site = Settings.Settlements.AddDefaulted_GetRef();
		Site.Node.NodeId = (bHome ? Home : Away).ToGraphNodeId();
		Site.Node.OwnerGroupId = bHome ? 1 : 2;
		Site.Node.MapPos2D = FVector2f(bHome ? 0.f : 800.f, 0.f);
		Site.Materials = 20;
		Site.GridSize = FIntPoint(4, 3);
		Site.CellsPerPlot = 4;
		if (bHome) { Site.CityPreset = Preset.Get(); }
		auto& Army = Settings.Armies.AddDefaulted_GetRef();
		Army.Id = FWSFArmyId(bHome ? 1 : 2);
		Army.Faction = FWSFFactionId(Site.Node.OwnerGroupId);
		Army.Station = bHome ? Home : Away;
		Army.TroopRow = TEXT("Unit");
		Army.Soldiers = 1;
		Army.Speed = 1000.f;
		Army.Grain = 5;
		if (!bHome) { Army.Destination = Home; }
	}
	auto& Road = Settings.Roads.AddDefaulted_GetRef();
	Road.EdgeId = 1;
	Road.NodeA = Away.ToGraphNodeId();
	Road.NodeB = Home.ToGraphNodeId();
	auto& Plan = Settings.Plans.AddDefaulted_GetRef();
	Plan.Type = TEXT("Depot");
	Plan.Size = FIntPoint(2, 1);
	Plan.Cost = 3;
	Plan.Phases = 1;
	if (!TestTrue(TEXT("进入带底图的己方城市"), Entry->LoadOpening() && Entry->EnterCity(Home)
		&& Entry->CitySurface.IsValid() && Entry->CitySurface->FieldAsset != Source)) { return false; }
	auto* Camera = Entry->FindComponentByClass<UCameraComponent>();
	TestTrue(TEXT("镜头聚焦建设区世界中心，包含地面高程"), Camera &&
		// 中心在第 23、24 列格心之间。开工前两列分别为 60、40 cm，双线性插值为 50 cm。
		(Camera->GetComponentLocation() + Camera->GetForwardVector() * 2720.).Equals(FVector(5500., -3200., 50.), .01));
	FVector Hit;
	TestTrue(TEXT("鼠标射线先命中旋转占地内原有的低地"),
		Entry->TraceCityGround(FVector(5250., -3650., 800.), FVector::DownVector, Hit)
		&& FMath::IsNearlyEqual(Hit.Z, 20., .01));
	if (!TestTrue(TEXT("旋转后跨两格建造"), Entry->PreviewBuilding({1, 0}, 1) && Entry->PlaceBuilding()
		&& Entry->CitySurface.IsValid() && Entry->CityBuildings.IsValid())) { return false; }
	const auto& Campaign = Entry->GetSimulation();
	auto WaterFingerprint = [&]()
	{
		FWSFChecksum Sum;
		Campaign.FindCity(Home)->Ground.Water.State.AppendChecksum(Sum);
		return Sum.Finalize();
	};
	const auto& OpeningWater = Campaign.FindCity(Home)->Ground.Water;
	if (!TestTrue(TEXT("进城开工只应用一次开局池水，不因显示重复计雨"), OpeningWater.IsEnabled()
		&& OpeningWater.ThroughPhase == 0 && OpeningWater.State.Budget.RainM3 == 0.
		&& FMath::IsNearlyEqual(OpeningWater.State.Budget.InitialM3, .1, 1.e-6))) { return false; }
	auto* Built = Entry->CitySurface->FieldAsset.Get();
	auto* Model = Entry->CityBuildings->FindComponentByClass<UInstancedStaticMeshComponent>();
	FTransform Placement;
	TestTrue(TEXT("施工体块与平整后的地基对齐，只清除足迹内的树"),
		Model && Model->GetInstanceTransform(0, Placement, true)
		&& Placement.GetLocation().Equals(FVector(5300., -3400., 90.), .01)
		&& Built && Built->Field.GetCell(Foundation).BaseHeight == 40.f && Built->Field.GetCell(21, 16).BaseHeight == 40.f
		&& WSFVegetation::Generate(*Built, *Tree, Bounds, Trees) && Trees.Num() == 1 && Trees[0].StableId == TreeId);
	const auto PreviousGround = Entry->CitySurface;
	const auto PreviousModel = Entry->CityBuildings;
	// 通过正式战略命令设置雨势，湿润度 0.5 下有效雨强为 1 mm/h。设置本身不推进水文。
	if (!TestTrue(TEXT("城内可改后续气象，不修改场地资产，也不向无水文的城市写入配置"),
		!Entry->SetCityWaterWeather(Away, 1.f, 0.f, false)
		&& Entry->SetCityWaterWeather(Home, 2.f, .25f, true)
		&& OpeningWater.State.Budget.RainM3 == 0. && Source->WaterCycle.Weather.RainMmPerHour == 0.f
		&& Entry->CitySurface == PreviousGround)) { return false; }
	Entry->LeaveCity();
	TestTrue(TEXT("退城释放地面和建筑，保留城市进度"), !PreviousGround.IsValid() && !PreviousModel.IsValid()
		&& !Entry->GetOpenCity().IsValid() && Campaign.FindCity(Home)->Materials == 17);
	if (!TestTrue(TEXT("敌军抵达同城，完成施工并冻结战略"), Entry->StepCampaign() && Campaign.HasEncounter()
		&& Campaign.FindCity(Home)->Buildings.Num() == 1 && Campaign.FindCity(Home)->Buildings[0].Remaining == 0))
	{
		return false;
	}
	const int64 Serial = Campaign.GetState().Encounter.Serial;
	const uint64 AtContact = WaterFingerprint();
	const auto& ContactWater = Campaign.FindCity(Home)->Ground.Water;
	if (!TestTrue(TEXT("离城后仍计六小时的雨，接敌即冻结时钟和气象命令"),
		!Entry->SetCityWaterWeather(Home, 0.f, 0.f, false) &&
		ContactWater.ThroughPhase == 1 && FMath::IsNearlyEqual(ContactWater.State.Budget.RainM3,
			Field.GetNumCells() * .006, 1.e-5) && !Entry->StepCampaign() && WaterFingerprint() == AtContact)) { return false; }
	TArray<uint8> PendingBytes;
	if (!TestTrue(TEXT("四版存档保存尚未开战的同城遭遇"), Campaign.Save(PendingBytes)
		&& PendingBytes.Num() > 4 && PendingBytes[4] == 4)) { return false; }
	// 同一遭遇重开时序号、人数、城市和版本均未变化，构造一份能通过战略校验的旧战报。
	FWSFBattleInitContext PendingContext;
	if (!Campaign.PrepareBattle(PendingContext)) { return false; }
	FWSFBattleResult Delayed;
	Delayed.EndReason = EWSFBattleEndReason::Timeout;
	for (const auto& Squad : PendingContext.ParticipatingSquads)
	{
		auto& Outcome = Delayed.SquadOutcomes.AddDefaulted_GetRef();
		Outcome.SquadId = Squad.SquadId;
		Outcome.SurvivingCount = Squad.InitialSoldierCount;
	}
	FWSFCityBattleChanges Stale{Home, Campaign.FindCity(Home)->Ground.Layout, {TreeId}};
	FWSFCampaignSimulation Check;
	if (!TestTrue(TEXT("旧战报本身满足战略提交条件"), Check.Load(PendingBytes)
		&& Check.ResolveBattle(Serial, Delayed, &Stale))) { return false; }
	const auto RejectExternalReport = [&]()
	{
		TArray<uint8> Retained;
		return !Entry->SubmitBattle(Serial, Delayed, &Stale) && !Entry->SubmitBattle(Serial, Delayed)
			&& Campaign.Save(Retained) && Retained == PendingBytes;
	};
	{
		// 不触发真实地图旅行，单独验证旅程交接期间的保护条件。
		TGuardValue<bool> Leaving(Entry->bLeaving, true);
		TestFalse(TEXT("离开当前地图期间拒绝替换战略状态"), Entry->RestoreCampaign(PendingBytes));
		if (!TestTrue(TEXT("切图期间拒绝宿主提前提交战报"), RejectExternalReport())) { return false; }
	}
	auto StartAndCut = [&]()
	{
		Entry->ConfirmEncounter();
		auto& Sim = Battle->GetSimulation();
		if (!TestTrue(TEXT("同世界布阵沿用整城地基、建筑和未清除的树"), Entry->OwnedBattle() == Battle
			&& Entry->IsHidden() && Entry->HasDynamicTerrain() && Battle->IsBattlePaused()
			&& Sim.GetBattleField().Origin2D == Field.Origin2D && Sim.GetBattleField().GetCell(Foundation).BaseHeight == 40.f
			&& Entry->CityTrees.Num() == 1 && Entry->CityTrees.Contains(TreeId)
			&& Sim.GetObstacleField().GetNumObstacles() == 2 && Entry->BattleActors.Num() == 4)) { return false; }
		const auto Handle = Entry->CityTrees.FindChecked(TreeId);
		const auto& Weather = Sim.GetEnvironmentSimulator().GetWaterCycleConfig().Weather;
		if (!TestTrue(TEXT("首次入战和读档重试都沿用战略气象而非资产默认值"),
			Weather.bUseBattleWeather && Weather.RainMmPerHour == 2.f && Weather.EvaporationMmPerHour == .25f
			&& !Entry->SetCityWaterWeather(Home, 0.f, 0.f, false))) { return false; }
		FWSFChecksum Deployed;
		Sim.GetEnvironmentSimulator().AppendWaterCycleChecksum(Deployed);
		if (!TestTrue(TEXT("布阵、取消后重试都恢复接敌时的全城水情，未叠加初始水区"),
			Deployed.Finalize() == AtContact && WaterFingerprint() == AtContact)) { return false; }
		Entry->ConfirmEncounter();
		if (!TestTrue(TEXT("第二次确认进入正式交战"), Sim.GetPhase() == EWSFBattlePhase::CombatActive)) { return false; }
		Battle->SetBattlePaused(true);
		// 在局内显式改变水深，保证下方对取消和正式结算的隔离检查确实能检出错误回写。
		auto& Environment = Sim.GetEnvironmentSimulator();
		Environment.SetWaterDepth(0, Environment.GetWaterDepth(0) + 3.f);
		FWSFChecksum Changed;
		Environment.AppendWaterCycleChecksum(Changed);
		if (!TestTrue(TEXT("战时改水仅作用于局内副本"),
			Changed.Finalize() != AtContact && WaterFingerprint() == AtContact)) { return false; }
		const FVector2f Center = Field.CellToWorldCenter(Outside);
		Sim.BreachObstacleRect(Center - FVector2f(50.f, 50.f), Center + FVector2f(50.f, 50.f));
		Sim.DeformTerrainCircle(Center, 120.f, -12.f);
		return TestTrue(TEXT("破障移除指定树干，保留建筑，地面留下临时弹坑"),
			!Sim.GetObstacleField().FindObstacle(Handle) && Sim.GetObstacleField().GetNumObstacles() == 1
			&& Sim.GetBattleField().GetCell(Outside).BaseHeight < 40.f);
	};
	auto Released = [&]()
	{
		return !Battle->IsBattleActive() && !Entry->HasDynamicTerrain() && !Entry->IsHidden()
			&& Entry->BattleActors.IsEmpty() && Entry->CityTrees.IsEmpty()
			&& !TActorIterator<AWSFDynamicBattleTerrainActor>(World);
	};
	// 同一份挂起存档也有相同的遭遇序号。首次通知仅登记了地面接管版本，此时同样不能替换战略状态。
	bool bGuardedDuringSetup = false;
	const auto SetupTicket = Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
	{
		if (Phase == EWSFBattlePhase::PreBattleDeployment)
		{
			bGuardedDuringSetup = Entry->HasDynamicTerrain() && !Entry->OwnedBattle() && !Entry->RestoreCampaign(PendingBytes)
				&& RejectExternalReport();
		}
	});
	const bool bStarted = StartAndCut();
	Battle->OnBattlePhaseChanged.Remove(SetupTicket);
	if (!bStarted || !TestTrue(TEXT("首次阶段通知拒绝同序号读档"), bGuardedDuringSetup)) { return false; }
	const uint64 MapBefore = Entry->GetMapRevision();
	Entry->AttachCampaign(Entry->ShareCampaign(), FWSFFactionId(2));
	if (!TestTrue(TEXT("战斗中拒绝接管、读档与重新初始化，保留原玩家和战报归属"),
		!Entry->RestoreCampaign(PendingBytes) && !Entry->InitializeCampaign(Campaign.GetState(), FWSFFactionId(2))
		&& Entry->GetPlayerFaction() == Settings.Player && Entry->GetMapRevision() == MapBefore
		&& Entry->OwnedBattle() == Battle && Campaign.GetState().Encounter.Serial == Serial)) { return false; }
	const auto FirstActors = Entry->BattleActors;
	Entry->CancelEncounter();
	TestTrue(TEXT("取消后销毁临时表现，保留原遭遇与未砍伐状态"), Released() && Campaign.HasEncounter()
		&& Campaign.GetState().Encounter.Serial == Serial && Campaign.FindCity(Home)->Ground.Removed.IsEmpty()
		&& WaterFingerprint() == AtContact
		&& !FirstActors.ContainsByPredicate([](const auto& Actor) { return Actor.IsValid(); }));
	if (!TestTrue(TEXT("正常取消后可读入同一份挂起存档并重试"), Entry->RestoreCampaign(PendingBytes)
		&& Campaign.HasEncounter() && Campaign.GetState().Encounter.Serial == Serial)) { return false; }
	if (!StartAndCut()) { return false; }
	if (!TestTrue(TEXT("重试后同序号旧战报不能改写城市或解冻战略"),
		RejectExternalReport() && Entry->OwnedBattle() == Battle)) { return false; }

	// 用世界子系统实际推进至时限。让正式战报广播完成编制合并、一次性回写和表现销毁。
	int32 Reports = 0;
	const double StrategicRain = Campaign.FindCity(Home)->Ground.Water.State.Budget.RainM3;
	bool bBattleRain = false;
	const auto Ticket = Battle->OnBattleFinished.AddLambda([&](const FWSFBattleResult& Result)
	{
		if (Result.EndReason == EWSFBattleEndReason::Timeout) { ++Reports; }
	});
	for (int32 Step = 0; Step < 40 && Battle->IsBattleActive(); ++Step)
	{
		if (!Battle->StepPausedBattle()) { break; }
		if (Battle->IsBattleActive())
		{
			bBattleRain |= Battle->GetSimulation().GetEnvironmentSimulator().GetWaterBudget().RainM3 > StrategicRain;
		}
	}
	Battle->OnBattleFinished.Remove(Ticket);
	const auto& Removed = Campaign.FindCity(Home)->Ground.Removed;
	if (!TestTrue(TEXT("正式战报只结算一次并回写稳定标识"), Reports == 1 && Released() && !Campaign.HasEncounter()
		&& Removed.Num() == 1 && Removed[0] == TreeId && Campaign.FindCity(Away)->Ground.Removed.IsEmpty())) { return false; }
	TestTrue(TEXT("战术时钟确实继续降雨，战后只续行，不重复计入战略降雨"),
		bBattleRain && WaterFingerprint() == AtContact);
	TArray<uint8> Bytes;
	++Settings.Settlements[0].LayoutVersion;
	TestTrue(TEXT("底图版本不符时不能读入旧遭遇，保留当前已结算城市"),
		!Entry->RestoreCampaign(PendingBytes) && !Campaign.HasEncounter() && Campaign.FindCity(Home)->Ground.Removed.Contains(TreeId));
	--Settings.Settlements[0].LayoutVersion;
	if (!TestTrue(TEXT("战略存读档后重新进入原城"), Campaign.Save(Bytes) && Entry->RestoreCampaign(Bytes)
		&& Entry->EnterCity(Home) && Entry->CitySurface.IsValid() && Entry->CityBuildings.IsValid())) { return false; }
	const auto* Restored = Entry->CitySurface->FieldAsset.Get();
	TestTrue(TEXT("读档重入未重建初始池或重复累计同一段雨"), WaterFingerprint() == AtContact);
	TestTrue(TEXT("保留地基及砍伐，丢弃战时弹坑，原始资产不变"), Restored
		&& Restored->Field.GetCell(Foundation).BaseHeight == 40.f && Restored->Field.GetCell(Outside).BaseHeight == 40.f
		&& WSFVegetation::Generate(*Restored, *Tree, Bounds, Trees) && Trees.IsEmpty()
		&& Field.GetCell(Foundation).BaseHeight == 20.f && Plants.RemovedSolids.IsEmpty()
		&& WSFVegetation::Generate(*Source, *Tree, Bounds, Trees) && Trees.Num() == 2);
	Entry->LeaveCity();
	if (!TestTrue(TEXT("未接管时仍支持宿主直接提交有效战报"), Entry->RestoreCampaign(PendingBytes)
		&& Entry->SubmitBattle(Serial, Delayed, &Stale) && !Campaign.HasEncounter()
		&& Campaign.FindCity(Home)->Ground.Removed.Contains(TreeId))) { return false; }
	return true;
}

#endif

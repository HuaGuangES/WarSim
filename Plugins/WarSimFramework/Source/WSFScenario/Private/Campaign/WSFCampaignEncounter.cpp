// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCampaignScenario.h"
#include "Campaign/WSFCityBattle.h"
#include "Campaign/WSFCampaignJourney.h"
#include "Battle/WSFScenarioPlan.h"
#include "Animation/AnimMontage.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "WSFScenarioModule.h"

#include "Camera/CameraComponent.h"
#include "Camera/WSFBattlePawn.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/DataTable.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Misc/ScopeExit.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainTakeover.h"
#include "WSFBattleWorldSubsystem.h"


bool FWSFScenarioPlan::ResolveEncounterTroops(UDataTable* SourceTable, const UWSFBattleScenarioAsset* Preset, FString& Error)
{
	Error.Reset();
	if (!SourceTable || !SourceTable->GetRowStruct() || !SourceTable->GetRowStruct()->IsChildOf(FWSFTroopTableRow::StaticStruct()))
	{
		Error = FString::Printf(TEXT("遭遇兵种表未指定或行类型错误  %s"), *GetPathNameSafe(SourceTable));
		return false;
	}
	if (Preset && !Preset->FieldAsset)
	{
		Error = TEXT("遭遇预设缺少场地");
		return false;
	}

	// 名单来自战略快照。只有全体分队均能从遭遇表解析后才提交，避免失败时混入预设同名行。
	Retain(SourceTable);
	TMap<FName, FWSFTroopTableRow> Resolved;
	for (const auto& Squad : Context.ParticipatingSquads)
	{
		const FName Name = Squad.TroopRowName;
		if (Resolved.Contains(Name))
		{
			continue;
		}
		const auto* Row = SourceTable->FindRow<FWSFTroopTableRow>(Name, TEXT("Encounter"), false);
		if (!Row)
		{
			Error = FString::Printf(TEXT("%s 找不到遭遇兵种 %s"), *SourceTable->GetPathName(), *Name.ToString());
			return false;
		}
		if (Preset && !Preset->ValidateTroop(*SourceTable, Name, *Row, false, false, Error))
		{
			return false;
		}
		Resolved.Add(Name, *Row);
		Retain(Row->VisualAsset.Get());
	}
	Troops = MoveTemp(Resolved);
	return true;
}

UWSFBattleWorldSubsystem* AWSFCampaignScenario::OwnedBattle() const
{
	if (!BattleRevision) { return nullptr; }
	auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	return Battle && Battle->IsBattleActive() && Battle->GetSessionRevision() == BattleRevision ? Battle : nullptr;
}

void AWSFCampaignScenario::ConfirmEncounter()
{
	if (bLeaving || bResolvingLevel)
	{
		return;
	}
	if (auto* Active = OwnedBattle())
	{
		// 开战通知会同步执行宿主逻辑。回调中可能取消并重开，旧命令不能解除新局的暂停。
		const uint64 ExpectedRevision = BattleRevision;
		if (Active->GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment
			&& Active->BeginCombatPhase() && !bLeaving && BattleRevision == ExpectedRevision && OwnedBattle() == Active)
		{
			Active->SetBattlePaused(false);
		}
		return;
	}
	if (!GetSimulation().HasEncounter() || Settings.EncounterTroops.IsNull())
	{
		return;
	}
	if (BattleRevision)
	{
		CloseEncounter();
	}
	const auto* City = FWSFCityBattle::Encounter(GetSimulation());
	if (!City && !Settings.bEncounterStage && !Settings.EncounterMap.IsNull())
	{
		// PIE 返回后软引用可能已带上一次世界的前缀。出发前还原磁盘包名。
		TravelCampaign(UWorld::RemovePIEPrefix(Settings.EncounterMap.ToSoftObjectPath().GetLongPackageName()), FString());
		return;
	}
	auto* PC = Cast<APlayerController>(GetController());
	auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (!PC || !Battle || Battle->IsBattleActive())
	{
		Notify(TEXT("当前战场不可用"));
		return;
	}

	// 先按战略快照展开分队。此时只写本次候选名单，场地或部署失败时不发布战报映射。
	const int64 PendingSerial = GetSimulation().GetState().Encounter.Serial;
	FWSFEncounterRoster CandidateRoster;
	FWSFScenarioPlan Plan;
	auto& Context = Plan.Context;
	if (!GetSimulation().PrepareBattle(Context) || !CandidateRoster.Expand(Context, Settings.Detachments, GetPlayerFaction()))
	{
		Notify(TEXT("出征编制无效，保留遭遇"));
		return;
	}
	FWSFBattleField25D Plain;
	FString Error;
	FWSFCityBattle CityScene;
	// 预检、首次阶段通知和模型绑定都可能中途失败或触发重试。关卡也按版本完成交接。
	FWSFCityLevel CandidateLevel;
	ON_SCOPE_EXIT { CandidateLevel.Release(); };
	FWSFCityBattleChanges CandidateChanges;
	if (City)
	{
		TGuardValue<bool> ResolveGuard(bResolvingLevel, true);
		const auto* Site = FWSFCityBattle::Find(Settings, City->Id);
		if (!Site || !CandidateLevel.Load(*GetWorld(), Site->CityMap, Error)
			|| bLeaving || IsActorBeingDestroyed()
			|| !CityScene.Prepare(*City, *Site, Plan, Error, CandidateLevel.GetLevel()))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("城市战场装配失败 %s"), *Error);
			Notify(TEXT("城市底图或建筑不匹配，保留遭遇"));
			return;
		}
		CandidateChanges.City = City->Id;
		CandidateChanges.Layout = City->Ground.Layout;
	}
	auto* Preset = City ? CityScene.Preset : Settings.EncounterPreset.LoadSynchronous();
	if (!City)
	{
		Plan.Retain(Preset);
		// 以入口所在关卡为准，不扫描整个世界。仅旧同世界剧本用外链地形作战略背景，
		// 它在野战时仍由预设覆盖。独立遭遇关卡和内嵌地图都直接使用关卡地形。
		bool bAmbiguous = false;
		auto* Terrain = AWSFTerrainActor::FindInLevel(GetLevel(), bAmbiguous);
		if (bAmbiguous || (Terrain && !IsValid(Terrain->FieldAsset)) || (!Preset && !Settings.EncounterPreset.IsNull()))
		{
			Notify(TEXT("遭遇关卡地形不唯一或配置无效，保留遭遇"));
			return;
		}
		if (Terrain && (Settings.bEncounterStage || Terrain->OwnsField()))
		{
			Preset = FWSFCityLevel::MakePreset(Plan, Preset, *Terrain->FieldAsset);
			if (!Preset->FieldAsset->ValidateField(Error) || !Plan.AddBarriers(*GetLevel(), Preset->FieldAsset->Field, Error))
			{
				UE_LOG(LogWSFScenario, Warning, TEXT("遭遇关卡地形或墙体无效 %s"), *Error);
				Notify(TEXT("遭遇关卡地形或墙体无效，保留遭遇"));
				return;
			}
		}
	}
	if (!Preset)
	{
		// 仅主动留空且没有随军武将时沿用默认平原。加载失败不能静默跳过作者指定的场地。
		if (!Settings.EncounterPreset.IsNull() || !Context.ParticipatingHeroes.IsEmpty())
		{
			Notify(TEXT("缺少战场或武将配置，保留遭遇"));
			return;
		}
		Plain.Initialize(48, 32, 100.f, FVector2f(-2400, -1600));
	}
	if (!Plan.PrepareEncounterField(Preset, Error) || (Preset && !Plan.ResolveHeroes(Preset, Error)))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("遭遇战装配失败 %s"), *Error);
		Notify(TEXT("战场或武将配置无效，保留遭遇"));
		return;
	}
	const auto& Field = Preset ? Plan.PreparedField(Preset->FieldAsset->Field) : Plain;
	if (!Plan.ResolveEncounterTroops(Settings.EncounterTroops.LoadSynchronous(), Preset, Error))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("遭遇兵种装配失败 %s"), *Error);
		Notify(TEXT("兵种配置无效，保留遭遇"));
		return;
	}

	if (City ? !FWSFCityBattle::DeployFromRoads(GetSimulation(), Plan, Field)
		: (!CandidateRoster.bHasExplicitLayout && !WSFEncounterDeployment::FitDefaultArmies(Plan, Field)))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("遭遇部署失败 场地无法容纳双方默认阵型"));
		Notify(TEXT("场地不足，请调整战场或分队配置，保留遭遇"));
		return;
	}

	// 部署失败时保留原网格。成功后在首次阶段通知前撤下静态地面，回调里加载的地形也能看到接管状态。
	const uint64 Expected = Battle->GetSessionRevision() + 1;
	const TWeakObjectPtr<AWSFCampaignScenario> Entry(this);
	const TWeakObjectPtr<APlayerController> ControllerAtStart(PC);
	const TWeakObjectPtr<UWorld> WorldAtStart(GetWorld());
	auto PrepareDeployment = [this, &Plan, &Error, Expected](FWSFBattleSimulation& BattleSim)
	{
		if (!Plan.Deploy(BattleSim, Error)) { return false; }
		TerrainRevision = Expected;
		WSFTerrainTakeover::Refresh(GetWorld());
		return true;
	};
	ON_SCOPE_EXIT
	{
		// 阶段回调可中止战局甚至立即重开。只回收本次申请且尚未移交给 CloseEncounter 的显示权。
		if (!Entry.IsValid())
		{
			// 原入口已从世界删除。重新查询接管状态，避免解除回调中新场景取得的显示权。
			WSFTerrainTakeover::Refresh(WorldAtStart.Get());
		}
		else if (TerrainRevision == Expected && BattleRevision != Expected)
		{
			TerrainRevision = 0;
			WSFTerrainTakeover::Refresh(GetWorld());
		}
	};
	if (!Battle->StartNewBattleSession(Context, Field, Plan.Troops, Plan.Heroes,
			Preset ? Preset->ReactionMatrix.Get() : nullptr, MoveTemp(PrepareDeployment))
		|| Battle->GetSessionRevision() != Expected || !Battle->IsBattleActive())
	{
		if (!Error.IsEmpty())
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("遭遇部署失败 %s"), *Error);
		}
		if (Entry.IsValid() && !bLeaving) { Notify(TEXT("战场初始化失败，保留遭遇")); }
		return;
	}
	// 首次阶段通知可触发宿主切换。若原遭遇已经失效，只结束刚创建的这一版战局。
	const EWSFBattlePhase Phase = Battle->GetSimulation().GetPhase();
	if (!Entry.IsValid() || bLeaving || !ControllerAtStart.IsValid() || GetController() != PC
		|| !GetSimulation().HasEncounter() || GetSimulation().GetState().Encounter.Serial != PendingSerial
		|| Phase == EWSFBattlePhase::None || Phase == EWSFBattlePhase::Settlement)
	{
		Battle->RequestEndBattleSession(Expected);
		return;
	}
	BattleRevision = Expected;
	EncounterSerial = PendingSerial;
	// 若宿主已在首次通知中开战，保留它设定的暂停状态。
	if (Phase == EWSFBattlePhase::PreBattleDeployment)
	{
		Battle->SetBattlePaused(true);
	}
	auto* Ground = Plan.SpawnTerrain(*GetWorld());
	auto* Crowd = GetWorld()->SpawnActor<AWSFBattleCrowdRendererActor>();
	auto* CameraPawn = GetWorld()->SpawnActor<AWSFBattlePawn>();
	auto* Structures = CityScene.SpawnBuildings(*GetWorld());
	bool bVisualsReady = IsValid(Ground) && IsValid(Crowd) && IsValid(CameraPawn)
		&& (Plan.CityStructures.IsEmpty() || IsValid(Structures));
	if (bVisualsReady) { Crowd->BindDisplayGround(Ground); }
	for (const auto& Pair : Plan.Troops)
	{
		if (!bVisualsReady || Pair.Value.VisualAsset.IsNull()) { continue; }
		const auto* Visual = Pair.Value.VisualAsset.LoadSynchronous();
		bVisualsReady = Visual && Crowd->BindTroopVisualBatches(Pair.Key, *Visual);
	}
	for (const auto& Hero : Context.ParticipatingHeroes)
	{
		const auto& Link = Plan.Heroes.FindChecked(Hero.HeroRowName).VisualAsset;
		if (!bVisualsReady || Link.IsNull()) { continue; }
		const auto* Visual = Link.LoadSynchronous();
		bVisualsReady = Visual && Crowd->BindHeroVisual(Hero.HeroId, *Visual, Preset->SkillMontage);
	}
	// 此时战局已经接管地面，关卡实例 BeginPlay 时原有静态地形会直接让出显示权。
	if (bVisualsReady && Entry.IsValid() && BattleRevision == Expected)
	{
		TGuardValue<bool> ResolveGuard(bResolvingLevel, true);
		bVisualsReady = CandidateLevel.Show(GetLevel(), Plan, Preset ? Preset->FieldAsset.Get() : nullptr);
	}
	if (!bVisualsReady || !Entry.IsValid() || bLeaving || !ControllerAtStart.IsValid() || GetController() != PC
		|| BattleRevision != Expected || OwnedBattle() != Battle)
	{
		// 生成回调可能已经取消并重开。尚未移交的对象只归本次调用，不能塞入新局的回收列表。
		if (IsValid(Ground)) { Ground->Destroy(); }
		if (IsValid(Crowd)) { Crowd->Destroy(); }
		if (IsValid(CameraPawn)) { CameraPawn->Destroy(); }
		if (IsValid(Structures)) { Structures->Destroy(); }
		if (!Entry.IsValid())
		{
			Battle->RequestEndBattleSession(Expected);
			return;
		}
		if (BattleRevision != Expected) { return; }
		CloseEncounter();
		Notify(TEXT("战场表现装配失败，保留遭遇"));
		return;
	}
	Swap(BattleLevel, CandidateLevel);
	BattleActors.Add(Ground);
	BattleActors.Add(Crowd);
	BattleActors.Add(CameraPawn);
	if (Structures) { BattleActors.Add(Structures); }
	CityChanges = MoveTemp(CandidateChanges);
	if (CityChanges.City.IsValid()) { CityTrees = MoveTemp(Plan.VegetationHandles); }
	bVerticalApproach = Context.LeftRetreatExit.Edge == EWSFRetreatEdge::NegativeY
		|| Context.LeftRetreatExit.Edge == EWSFRetreatEdge::PositiveY;
	Roster = MoveTemp(CandidateRoster);
	for (const auto& Squad : Context.ParticipatingSquads)
	{
		if (Squad.FactionId == GetPlayerFaction())
		{
			PlayerSquad = Squad.SquadId;
			Deployment = Squad.DeployOffset2D;
			break;
		}
	}
	if (const auto* Source = FindComponentByClass<UCameraComponent>())
	{
		CameraPawn->GetCameraComponent()->PostProcessSettings = Source->PostProcessSettings;
	}
	CameraPawn->FocusWorldPosition2D(CityChanges.City.IsValid() && PlayerSquad.IsValid()
		? Deployment : Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * (.5f * Field.CellSize), true);
	// 外部结束或替换会话不一定发布战报，仍须移除本局表现并恢复关卡地面。
	Battle->OnBattlePhaseChanged.AddWeakLambda(this, [this, Expected](EWSFBattlePhase)
	{
		if (BattleRevision == Expected && !OwnedBattle()) { CloseEncounter(); }
	});
	Battle->OnBattleFinished.AddUObject(this, &AWSFCampaignScenario::FinishEncounter, JourneyId, BattleRevision);
	SetActorHiddenInGame(true);
	PC->SetViewTarget(CameraPawn);
}

void AWSFCampaignScenario::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bCityWaterPending && !bLeaving && !RefreshCityWater()) { LeaveCity(); }
	if (!BattleRevision || bLeaving) { return; }
	auto* PC = Cast<APlayerController>(GetController());
	auto* BattleCamera = PC ? Cast<AWSFBattlePawn>(PC->GetViewTarget()) : nullptr;
	if (!BattleCamera || !PC->IsLocalController()) { return; }
	// 同图模式只切换视角，控制器仍持有战略 Pawn。战术相机继续沿用战场的边缘限制和缩放曲线。
	BattleCamera->AddBroadsidePanInput(float(PC->IsInputKeyDown(EKeys::D)) - PC->IsInputKeyDown(EKeys::A),
		float(PC->IsInputKeyDown(EKeys::W)) - PC->IsInputKeyDown(EKeys::S));
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollUp)) { BattleCamera->AddCameraZoomStep(1); }
	if (PC->WasInputKeyJustPressed(EKeys::MouseScrollDown)) { BattleCamera->AddCameraZoomStep(-1); }
	if (PC->WasInputKeyJustPressed(EKeys::Home))
	{
		if (const auto* Active = OwnedBattle())
		{
			for (const auto& Team : Active->GetSimulation().GetSquads())
			{
				if (Team.SquadId == PlayerSquad) { BattleCamera->FocusWorldPosition2D(Team.AnchorPos2D); break; }
			}
		}
	}
}

void AWSFCampaignScenario::NextDetachment()
{
	const auto* Battle = OwnedBattle();
	if (!Battle || Battle->GetSimulation().GetPhase() != EWSFBattlePhase::PreBattleDeployment) { return; }
	const auto& Teams = Battle->GetSimulation().GetSquads();
	const int32 Current = Teams.IndexOfByPredicate([this](const auto& Team) { return Team.SquadId == PlayerSquad; });
	for (int32 I = 1; I <= Teams.Num(); ++I)
	{
		const auto& Team = Teams[(Current + I) % Teams.Num()];
		if (Team.FactionId != GetPlayerFaction()) { continue; }
		PlayerSquad = Team.SquadId;
		Deployment = Team.AnchorPos2D;
		break;
	}
}

void AWSFCampaignScenario::MoveDeployment(float Delta)
{
	auto* Battle = OwnedBattle();
	if (!Battle || !PlayerSquad.IsValid() || Battle->GetSimulation().GetPhase() != EWSFBattlePhase::PreBattleDeployment) { return; }
	const FVector2f Target = Deployment + (bVerticalApproach ? FVector2f(Delta, 0) : FVector2f(0, Delta));
	auto& Tactical = Battle->GetSimulation();
	if (!Tactical.SetSquadDeploymentPosition(PlayerSquad, Target))
	{
		Notify(TEXT("阵位受阻，检查地形和相邻军团"));
		return;
	}
	// 贴边部署可能被整体平移，下一次移动应从真实阵心开始。
	for (const auto& Team : Tactical.GetSquads())
	{
		if (Team.SquadId == PlayerSquad) { Deployment = Team.AnchorPos2D; break; }
	}
}

void AWSFCampaignScenario::DeployNorth() { MoveDeployment(-100); }
void AWSFCampaignScenario::DeploySouth() { MoveDeployment(100); }

void AWSFCampaignScenario::AdvanceOrder()
{
	if (auto* Battle = OwnedBattle()) { Battle->GetSimulation().IssueMacroCommand(GetPlayerFaction(), EWSFMacroCommandType::AllOutCharge); }
}

void AWSFCampaignScenario::HoldOrder()
{
	if (auto* Battle = OwnedBattle()) { Battle->GetSimulation().IssueMacroCommand(GetPlayerFaction(), EWSFMacroCommandType::HoldAndBrace); }
}

void AWSFCampaignScenario::RetreatOrder()
{
	if (auto* Battle = OwnedBattle())
	{
		if (Battle->GetSimulation().GetPhase() == EWSFBattlePhase::CombatActive)
		{
			Battle->GetSimulation().IssueMacroCommand(GetPlayerFaction(), EWSFMacroCommandType::SoundRetreat);
		}
	}
}

void AWSFCampaignScenario::ChangeSpeed()
{
	if (auto* Battle = OwnedBattle())
	{
		if (Battle->GetSimulation().GetPhase() != EWSFBattlePhase::PreBattleDeployment)
		{
			Battle->SetBattleTimeScale(Battle->GetUserBattleTimeScale() > 1 ? 1.f : 4.f);
		}
	}
}

void AWSFCampaignScenario::FinishEncounter(const FWSFBattleResult& Report, uint64 ExpectedJourney, uint64 ExpectedBattle)
{
	// 重试、取消或读档后，遭遇序号可以再次出现，旧世界的战局版本也可能从同一数字开始。
	if (ExpectedJourney != JourneyId || ExpectedBattle != BattleRevision || !OwnedBattle() || bLeaving)
	{
		return;
	}
	if (Settings.bEncounterStage)
	{
		// 场景退出期间可能已经释放跨地图会话，失去来源后不能提交旧战报。
		auto* Instance = GetGameInstance();
		const auto* Journey = Instance ? Instance->GetSubsystem<UWSFCampaignJourney>() : nullptr;
		if (!Journey || JourneyId != Journey->Revision)
		{
			return;
		}
	}
	FWSFBattleResult Merged;
	// 只从仍持有的战局读取稳定标识。战时水、火、弹坑和动态句柄不会进入城市存档。
	if (CityChanges.City.IsValid())
	{
		const auto& Shapes = OwnedBattle()->GetSimulation().GetObstacleField();
		for (const auto& Pair : CityTrees)
		{
			if (!Shapes.FindObstacle(Pair.Value)) { CityChanges.Removed.Add(Pair.Key); }
		}
	}
	const bool bAccepted = Roster.Merge(Report, Merged)
		&& CommitBattleReport(EncounterSerial, Merged, CityChanges.City.IsValid() ? &CityChanges : nullptr);
	if (!bAccepted)
	{
		// 取消入口根据持有的战局版本决定是否通知宿主，不能提前清空版本。
		CancelEncounter();
		return;
	}
	CloseEncounter();

	FString Outcome = TEXT("平局");
	if (Report.WinnerFactionId.IsValid())
	{
		Outcome = Report.WinnerFactionId == GetPlayerFaction() ? TEXT("胜利") : TEXT("失利");
	}
	const FString Summary = FString::Printf(TEXT("%s    两军幸存 %d / %d    已返回战略地图"), *Outcome,
		Merged.SquadOutcomes[0].SurvivingCount, Merged.SquadOutcomes[1].SurvivingCount);
	if (ReturnMap.IsEmpty()) { Notify(Summary); }
	else { TravelCampaign(ReturnMap, Summary); }
}

void AWSFCampaignScenario::CloseEncounter()
{
	if (!BattleRevision) { return; }
	const uint64 Previous = BattleRevision;
	BattleRevision = 0;
	EncounterSerial = 0;
	CityChanges = {};
	CityTrees.Reset();
	bVerticalApproach = false;
	Roster = {};
	PlayerSquad.Invalidate();
	Deployment = FVector2f::ZeroVector;
	if (auto* PC = Cast<APlayerController>(GetController())) { PC->SetViewTarget(this); }
	SetActorHiddenInGame(false);
	for (const auto& Actor : BattleActors)
	{
		if (Actor.IsValid()) { Actor->Destroy(); }
	}
	BattleActors.Reset();
	{
		TGuardValue<bool> ResolveGuard(bResolvingLevel, true);
		BattleLevel.Release();
	}
	if (auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Battle->OnBattlePhaseChanged.RemoveAll(this);
		Battle->OnBattleFinished.RemoveAll(this);
		Battle->RequestEndBattleSession(Previous);
	}
	if (TerrainRevision == Previous)
	{
		TerrainRevision = 0;
		WSFTerrainTakeover::Refresh(GetWorld());
	}
}

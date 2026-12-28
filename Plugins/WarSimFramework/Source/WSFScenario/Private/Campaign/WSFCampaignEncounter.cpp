// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCampaignScenario.h"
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
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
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
	if (bLeaving)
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
	if (!Settings.bEncounterStage && !Settings.EncounterMap.IsNull())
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
	auto* Preset = Settings.EncounterPreset.LoadSynchronous();
	Plan.Retain(Preset);
	FWSFBattleField25D Plain;
	FString Error;
	TFunction<bool(FWSFBattleSimulation&)> PrepareDeployment;
	if (Preset)
	{
		if (!Plan.PrepareEncounterField(*Preset, Error) || !Plan.ResolveHeroes(Preset, Error))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("遭遇战装配失败 %s"), *Error);
			Notify(TEXT("战场或武将配置无效，保留遭遇"));
			return;
		}
		// 世界子系统在首次阶段通知前同步调用。先写入初始水深，再校验实际兵种的出生净空。
		PrepareDeployment = [&Plan, &Error](FWSFBattleSimulation& BattleSim)
		{
			return Plan.Deploy(BattleSim, Error);
		};
	}
	else
	{
		// 仅主动留空且没有随军武将时沿用默认平原。加载失败不能静默跳过作者指定的场地。
		if (!Settings.EncounterPreset.IsNull() || !Context.ParticipatingHeroes.IsEmpty())
		{
			Notify(TEXT("缺少战场或武将配置，保留遭遇"));
			return;
		}
		Plain.Initialize(48, 32, 100.f, FVector2f(-2400, -1600));
	}
	const auto& Field = Preset ? Preset->FieldAsset->Field : Plain;
	if (!Plan.ResolveEncounterTroops(Settings.EncounterTroops.LoadSynchronous(), Preset, Error))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("遭遇兵种装配失败 %s"), *Error);
		Notify(TEXT("兵种配置无效，保留遭遇"));
		return;
	}

	const uint64 Expected = Battle->GetSessionRevision() + 1;
	if (!Battle->StartNewBattleSession(Context, Field, Plan.Troops, Plan.Heroes,
			Preset ? Preset->ReactionMatrix.Get() : nullptr, MoveTemp(PrepareDeployment))
		|| Battle->GetSessionRevision() != Expected || !Battle->IsBattleActive())
	{
		if (!Error.IsEmpty())
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("遭遇部署失败 %s"), *Error);
		}
		Notify(TEXT("战场初始化失败，保留遭遇"));
		return;
	}
	// 首次阶段通知可触发宿主切换。若原遭遇已经失效，只结束刚创建的这一版战局。
	const EWSFBattlePhase Phase = Battle->GetSimulation().GetPhase();
	if (bLeaving || !GetSimulation().HasEncounter() || GetSimulation().GetState().Encounter.Serial != PendingSerial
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
	auto* Ground = GetWorld()->SpawnActor<AWSFDynamicBattleTerrainActor>();
	auto* Crowd = GetWorld()->SpawnActor<AWSFBattleCrowdRendererActor>();
	auto* CameraPawn = GetWorld()->SpawnActor<AWSFBattlePawn>();
	BattleActors.Add(Ground);
	BattleActors.Add(Crowd);
	BattleActors.Add(CameraPawn);
	bool bVisualsReady = Ground && Crowd && CameraPawn;
	for (const auto& Pair : Plan.Troops)
	{
		if (!bVisualsReady || Pair.Value.VisualAsset.IsNull()) { continue; }
		const auto* Visual = Pair.Value.VisualAsset.LoadSynchronous();
		bVisualsReady = Visual && Crowd->BindTroopVisual(Pair.Key, *Visual);
	}
	for (const auto& Hero : Context.ParticipatingHeroes)
	{
		const auto& Link = Plan.Heroes.FindChecked(Hero.HeroRowName).VisualAsset;
		if (!bVisualsReady || Link.IsNull()) { continue; }
		const auto* Visual = Link.LoadSynchronous();
		bVisualsReady = Visual && Crowd->BindHeroVisual(Hero.HeroId, *Visual, Preset->SkillMontage);
	}
	if (!bVisualsReady)
	{
		CloseEncounter();
		Notify(TEXT("战场表现装配失败，保留遭遇"));
		return;
	}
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
	CameraPawn->FocusWorldPosition2D(FVector2f::ZeroVector, true);
	Battle->OnBattleFinished.AddUObject(this, &AWSFCampaignScenario::FinishEncounter, JourneyId, BattleRevision);
	SetActorHiddenInGame(true);
	PC->SetViewTarget(CameraPawn);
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
	const FVector2f Target = Deployment + FVector2f(0, Delta);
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
	const bool bAccepted = Roster.Merge(Report, Merged) && SubmitBattle(EncounterSerial, Merged);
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
	if (auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Battle->OnBattleFinished.RemoveAll(this);
		Battle->RequestEndBattleSession(Previous);
	}
}

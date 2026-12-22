// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFBattleScenario.h"

#include "Animation/AnimMontage.h"
#include "Battle/WSFScenarioPlan.h"
#include "Camera/CameraActor.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFScenarioModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattleScenario)

AWSFBattleScenarioMode::AWSFBattleScenarioMode()
{
	DefaultPawnClass = AWSFBattlePawn::StaticClass();
	PlayerControllerClass = AWSFBattlePlayerController::StaticClass();
}

void AWSFBattleScenarioMode::StartPlay()
{
	Super::StartPlay();

	// 复制行军对照场切换为正式模式时，范例全景相机会在自身 BeginPlay 中抢占视角。
	// 等全部摆放对象启动后再处理，仅接管生成时与玩家出生点同址的原生自动相机。
	// 自定义观战目标、相机蓝图和不带对照标记的正式地图均保留作者指定的视角。
	auto* Player = Cast<AWSFBattlePlayerController>(GetWorld()->GetFirstPlayerController());
	auto* Pawn = Player ? Cast<AWSFBattlePawn>(Player->GetPawn()) : nullptr;
	const auto* Camera = Pawn ? Cast<ACameraActor>(Player->GetViewTarget()) : nullptr;
	if (!Camera || Camera->GetClass() != ACameraActor::StaticClass() || Camera->GetAutoActivatePlayerIndex() != 0)
	{
		return;
	}
	const auto* Scene = AWSFBattleScenario::Find(this);
	if (!Scene || !Scene->ActorHasTag(TEXT("WSF.MarchComparison")))
	{
		return;
	}
	for (TActorIterator<APlayerStart> It(GetWorld()); It; ++It)
	{
		if (It->GetClass() == APlayerStart::StaticClass() && It->GetActorLocation().Equals(Camera->GetActorLocation(), 0.1))
		{
			Player->SetViewTarget(Pawn);
			break;
		}
	}
}

AWSFBattleScenario::AWSFBattleScenario()
{
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("ScenarioRoot")));
}

AWSFBattleScenario* AWSFBattleScenario::Find(const UObject* WorldContextObject)
{
	auto* World = WorldContextObject ? WorldContextObject->GetWorld() : nullptr;
	AWSFBattleScenario* Result = nullptr;
	if (World)
	{
		for (TActorIterator<AWSFBattleScenario> It(World); It; ++It)
		{
			if (Result)
			{
				return nullptr;
			}
			Result = *It;
		}
	}
	return Result;
}

UWSFBattleWorldSubsystem* AWSFBattleScenario::GetBattle() const
{
	return GetWorld() ? GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
}

AWSFBattleCrowdRendererActor* AWSFBattleScenario::GetCrowd() const
{
	return Crowd.Get();
}

bool AWSFBattleScenario::IsReady() const
{
	const auto* Battle = GetBattle();
	return bReady && Battle && Battle->IsBattleActive() && Battle->GetSessionRevision() == OwnedSession;
}

void AWSFBattleScenario::BeginPlay()
{
	Super::BeginPlay();
	if (bAutoStart && !bReady && !RestartScenario(Options))
	{
		UE_LOG(LogWSFScenario, Error, TEXT("%s 无法启动，%s"), *GetName(), *LastMessage);
	}
}

void AWSFBattleScenario::EndPlay(const EEndPlayReason::Type Reason)
{
	ReleaseSession();
	// Actor 终止后弱委托不会再被调用。仿真若仍在派发，由世界子系统独立处理已受理的结束请求。
	DetachSession();
	Super::EndPlay(Reason);
}

bool AWSFBattleScenario::Reject(FString Reason)
{
	LastMessage = MoveTemp(Reason);
	if (!bReportingRejection)
	{
		EnqueueNotification(ENotification::Rejected).Reason = LastMessage;
		DispatchNotifications();
	}
	return false;
}

AWSFBattleScenario::FNotification& AWSFBattleScenario::EnqueueNotification(ENotification Kind)
{
	auto& Event = Notifications.AddDefaulted_GetRef();
	Event.Kind = Kind;
	Event.Depth = DispatchDepth + 1;
	return Event;
}

bool AWSFBattleScenario::CanApplyCommand()
{
	// 只限制同一串回调里的递归下令，单步同时变化的军团数量不受限制。先拒绝再修改，避免漏发已生效的状态。
	constexpr int32 MaxCallbackDepth = 64;
	return DispatchDepth < MaxCallbackDepth || Reject(TEXT("场景回调连续下令过多，请检查事件是否循环触发"));
}

void AWSFBattleScenario::DispatchNotifications()
{
	if (bDispatching)
	{
		return;
	}

	// 广播时蓝图可以追加通知、结束会话或销毁入口。每次都取值副本，不能跨回调保留数组内地址。
	TGuardValue<bool> Guard(bDispatching, true);
	for (int32 Index = 0; Index < Notifications.Num(); ++Index)
	{
		const FNotification Event = MoveTemp(Notifications[Index]);
		TGuardValue<int32> DepthGuard(DispatchDepth, Event.Depth);
		switch (Event.Kind)
		{
		case ENotification::Ready:
			OnReady.Broadcast();
			break;
		case ENotification::March:
			OnMarchChanged.Broadcast(Event.Squad, Event.Status);
			break;
		case ENotification::Tactics:
			OnTacticsChanged.Broadcast(Event.Squad, Event.Tactic, Event.Member);
			break;
		case ENotification::LeaderState:
			OnLeaderStateChanged.Broadcast(Event.Squad, Event.LeaderState);
			break;
		case ENotification::Gate:
			OnGateChanged.Broadcast(Event.Gate, Event.bClosed);
			break;
		case ENotification::Rejected:
		{
			TGuardValue<bool> Reporting(bReportingRejection, true);
			OnRejected.Broadcast(Event.Reason);
			break;
		}
		}
	}
	Notifications.Reset();
}

FWSFSquadId AWSFBattleScenario::GetSquadByNumber(int32 SquadNumber) const
{
	if (IsReady())
	{
		for (const auto& Squad : GetBattle()->GetSimulation().GetSquads())
		{
			if (Squad.SquadId.GetIndex() == SquadNumber)
			{
				return Squad.SquadId;
			}
		}
	}
	return FWSFSquadId();
}

bool AWSFBattleScenario::StartPresentation(const FWSFScenarioPlan& Plan)
{
	// 先建立战局，再创建表现对象。布阵阶段的重置通知不能清空本局刚绑定的兵种和武将。
	auto* World = GetWorld();
	if (ActivePreset->bDynamicTerrain)
	{
		Terrain = World->SpawnActor<AWSFDynamicBattleTerrainActor>();
		if (!Terrain)
		{
			return false;
		}
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->ActorHasTag(TEXT("WSF.ScenarioGround")))
			{
				SuppressedGround.Add({*It, It->IsHidden(), It->GetActorEnableCollision()});
				It->SetActorHiddenInGame(true);
				It->SetActorEnableCollision(false);
			}
		}
	}
	Crowd = World->SpawnActor<AWSFBattleCrowdRendererActor>();
	if (!Crowd)
	{
		return false;
	}
	TSet<FName> Bound;
	for (const auto& Squad : Plan.Context.ParticipatingSquads)
	{
		const auto Row = Squad.TroopRowName;
		if (Bound.Contains(Row))
		{
			continue;
		}
		Bound.Add(Row);
		const auto& Link = Plan.Troops.FindChecked(Row).VisualAsset;
		if (!Link.IsNull() && (!Link.Get() || !Crowd->BindTroopVisual(Row, *Link.Get())))
		{
			return false;
		}
	}
	for (const auto& Hero : GetBattle()->GetSimulation().GetHeroes())
	{
		const auto& Link = Plan.Heroes.FindChecked(Hero.HeroRowName).VisualAsset;
		if (!Link.IsNull() && (!Link.Get() || !Crowd->BindHeroVisual(Hero.HeroId, *Link.Get(), ActivePreset->SkillMontage)))
		{
			return false;
		}
	}
	RefreshBarriers();
	return true;
}

void AWSFBattleScenario::ReleaseSession()
{
	// 技能通知可能仍在访问本局数组。待子系统确认会话结束后再拆表现和输入。
	if (IsReady() && GetBattle()->RequestEndBattleSession(OwnedSession) && IsReady())
	{
		return;
	}
	DetachSession();
}

void AWSFBattleScenario::HandlePhaseChanged(EWSFBattlePhase Phase)
{
	if (bReady && !IsReady())
	{
		DetachSession();
	}
}

void AWSFBattleScenario::DetachSession()
{
	if (!bReady && !Crowd && !Terrain)
	{
		return;
	}
	bReady = false;
	OwnedSession = 0;
	Notifications.Reset();
	if (auto* Player = BoundPlayer.Get())
	{
		Player->OnRequestRestartScenario.RemoveAll(this);
		if (Player->OnSubmitScenarioMarch.IsBoundToObject(this))
		{
			Player->CancelSkillAiming();
			RestorePlayer(*Player);
		}
	}
	BoundPlayer.Reset();
	RestorePlayer = nullptr;
	ActivePreset = nullptr;
	if (auto* Battle = GetBattle())
	{
		Battle->OnBattlePhaseChanged.RemoveAll(this);
		Battle->OnBattleStep.RemoveAll(this);
		Battle->OnBattleFinished.RemoveAll(this);
	}
	for (const auto& Wall : Walls)
	{
		if (auto* Source = Wall.Source.Get())
		{
			Source->ClearSections();
		}
	}
	for (const auto& Previous : SuppressedGround)
	{
		if (auto* Ground = Previous.Actor.Get())
		{
			Ground->SetActorHiddenInGame(Previous.bHidden);
			Ground->SetActorEnableCollision(Previous.bCollision);
		}
	}
	SuppressedGround.Reset();
	Walls.Reset();
	GateHandles.Reset();
	GateStates.Reset();
	StatusBySquad.Reset();
	LeaderBySquad.Reset();
	PrimarySquad.Invalidate();
	SpawnCounts.Reset();
	PrimaryTroop = NAME_None;
	Revision = PushFrames = 0;
	if (IsValid(Crowd))
	{
		Crowd->Destroy();
	}
	if (IsValid(Terrain))
	{
		Terrain->Destroy();
	}
	Terrain = nullptr;
	Crowd = nullptr;
}

void AWSFBattleScenario::StopScenario()
{
	ReleaseSession();
}

void AWSFBattleScenario::Retry()
{
	RestartScenario(Options);
}

bool AWSFBattleScenario::RestartScenario(FWSFScenarioOptions NewOptions)
{
	auto* Battle = GetBattle();
	if (bDispatching || bChangingSession || !Battle || !Battle->CanReplaceSession() || (Battle->IsBattleActive() && !IsReady()))
	{
		return Reject(TEXT("当前世界没有可用的战局入口"));
	}

	FWSFScenarioPlan Plan;
	FString Error;
	// 编组或调整人数时要重新核对部署净空、领袖编号和编队目标。预检失败保留原局供继续操作。
	const bool bCheckRoster = NewOptions.PrimarySquadSize > 0 || Options.PrimarySquadSize > 0
		|| !NewOptions.SquadSizes.IsEmpty() || !Options.SquadSizes.IsEmpty()
		|| !NewOptions.SquadTroops.IsEmpty() || !Options.SquadTroops.IsEmpty()
		|| !NewOptions.TroopRow.IsNone() || !Options.TroopRow.IsNone();
	if (!Assemble(NewOptions, Plan, Error)
		|| (IsReady() && (bCheckRoster || !Plan.Groups.IsEmpty() || !Plan.WaterRegions.IsEmpty()) && !Plan.Preview(*Preset, Error, bCheckRoster)))
	{
		return Reject(MoveTemp(Error));
	}

	// 保留候选配置，直到旧局退出。阶段监听者可以改写下一次的 Preset，但不能改变本次部署。
	// 只复制剧本属性，场地、技能和表格沿用原资产引用，避免把编辑器资产标志和整个子对象树带入本局。
	TStrongObjectPtr<UWSFBattleScenarioAsset> Candidate(NewObject<UWSFBattleScenarioAsset>(
		this, Preset->GetClass(), MakeUniqueObjectName(this, Preset->GetClass(), Preset->GetFName()), RF_Transient, Preset.Get()));
	{
		TGuardValue<bool> Guard(bChangingSession, true);
		ReleaseSession();

		// 业务编号只表达关卡中的军团。世界会话号提供世代，旧局留下的延迟命令不能命中新局同号军团。
		const uint64 Expected = Battle->GetSessionRevision() + 1;
		const int32 Generation = static_cast<int32>((Expected - 1) & MAX_int32);
		for (int32 Index = 0; Index < Plan.Deployments.Num(); ++Index)
		{
			auto& Id = Plan.Context.ParticipatingSquads[Index].SquadId;
			Id = FWSFSquadId(Id.GetIndex(), Generation);
			Plan.Deployments[Index].Squad = Id;
		}
		auto Deploy = [&](FWSFBattleSimulation& Simulation) { return Plan.Deploy(Simulation, Error); };
		if (!Battle->IsBattleActive()
			&& Battle->StartNewBattleSession(Plan.Context, Candidate->FieldAsset->Field, Plan.Troops, Plan.Heroes,
				Candidate->ReactionMatrix, Deploy)
			&& Battle->IsBattleActive() && Battle->GetSessionRevision() == Expected)
		{
			OwnedSession = Expected;
			bReady = true;
			ActivePreset = Candidate.Get();
			Battle->OnBattlePhaseChanged.AddUObject(this, &AWSFBattleScenario::HandlePhaseChanged);
			PrimarySquad = Plan.Context.ParticipatingSquads[0].SquadId;
			SpawnCounts = MoveTemp(Plan.SpawnCounts);
			PrimaryTroop = Plan.Context.ParticipatingSquads[0].TroopRowName;
			GateStates = MoveTemp(Plan.Gates);
			GateHandles = MoveTemp(Plan.GateHandles);
			for (auto& Wall : Plan.Walls)
			{
				Walls.Add({Wall.Source, MoveTemp(Wall.Handles)});
			}
			if (!StartPresentation(Plan))
			{
				Error = TEXT("无法创建战场地形、军团或武将表现");
				ReleaseSession();
			}
		}
	}
	if (!bReady)
	{
		return Reject(Error.IsEmpty() ? TEXT("战局初始化失败") : MoveTemp(Error));
	}

	Options = NewOptions;
	Revision = 1;
	Battle->SetBattlePaused(ActivePreset->bStartPaused && !UsesAutomaticContact());
	Battle->OnBattleStep.AddUObject(this, &AWSFBattleScenario::HandleStep);
	Battle->OnBattleFinished.AddUObject(this, &AWSFBattleScenario::HandleFinish);
	if (auto* Player = Cast<AWSFBattlePlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		BoundPlayer = Player;
		RestorePlayer = [Submit = Player->OnSubmitScenarioMarch, Selection = Player->GetSelectedSquadId(),
			bEnabled = Player->IsDeploymentMarchEnabled()](AWSFBattlePlayerController& Controller)
		{
			Controller.OnSubmitScenarioMarch = Submit;
			Controller.SetSelectedSquadId(Selection);
			Controller.SetDeploymentMarchEnabled(bEnabled);
		};
		Player->OnSubmitScenarioMarch.BindUObject(this, &AWSFBattleScenario::RequestMarch);
		Player->OnRequestRestartScenario.AddUObject(this, &AWSFBattleScenario::Retry);
		Player->SetDeploymentMarchEnabled(ActivePreset->bAllowMarch);
		for (const auto& Squad : Plan.Context.ParticipatingSquads)
		{
			if (Squad.FactionId == Plan.Context.LeftSideFactionId)
			{
				Player->SetSelectedSquadId(Squad.SquadId);
				break;
			}
		}
	}
	LastMessage = TEXT("场景已就绪");
	EnqueueNotification(ENotification::Ready);
	ObserveMarches(false);
	return IsReady();
}

// Copyright WarSim Team. All Rights Reserved.

#include "Battle/WSFBattleScenario.h"

#include "Animation/AnimMontage.h"
#include "Battle/WSFScenarioPlan.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Elements/WSFElementReactionMatrix.h"
#include "Engine/World.h"
#include "EngineUtils.h"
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
	Super::EndPlay(Reason);
}

bool AWSFBattleScenario::Reject(FString Reason)
{
	LastMessage = MoveTemp(Reason);
	if (!bDispatching)
	{
		TGuardValue<bool> Guard(bDispatching, true);
		OnRejected.Broadcast(LastMessage);
	}
	return false;
}

bool AWSFBattleScenario::StartPresentation(const FWSFScenarioPlan& Plan)
{
	// 先建立战局，再创建表现对象。布阵阶段的重置通知不能清空本局刚绑定的兵种和武将。
	auto* World = GetWorld();
	if (Preset->bDynamicTerrain)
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
		if (!Link.IsNull() && (!Link.Get() || !Crowd->BindHeroVisual(Hero.HeroId, *Link.Get(), Preset->SkillMontage)))
		{
			return false;
		}
	}
	RefreshBarriers();
	return true;
}

void AWSFBattleScenario::ReleaseSession()
{
	if (!bReady && !Crowd && !Terrain)
	{
		return;
	}
	const bool bOwnsBattle = IsReady();
	bReady = false;
	OwnedSession = 0;
	if (auto* Player = Cast<AWSFBattlePlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		Player->OnRequestRestartScenario.RemoveAll(this);
		if (bOwnsBattle)
		{
			Player->CancelSkillAiming();
			Player->SetSelectedSquadId(FWSFSquadId());
			Player->SetDeploymentMarchEnabled(false);
		}
	}
	if (auto* Battle = GetBattle())
	{
		Battle->OnBattleStep.RemoveAll(this);
		Battle->OnBattleFinished.RemoveAll(this);
		if (bOwnsBattle)
		{
			Battle->EndBattleSession();
		}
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
	PrimarySquad.Invalidate();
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
	if (!bDispatching)
	{
		TGuardValue<bool> Guard(bDispatching, true);
		ReleaseSession();
	}
}

void AWSFBattleScenario::Retry()
{
	RestartScenario(Options);
}

bool AWSFBattleScenario::RestartScenario(FWSFScenarioOptions NewOptions)
{
	auto* Battle = GetBattle();
	if (bDispatching || !Battle || (Battle->IsBattleActive() && !IsReady()))
	{
		return Reject(TEXT("当前世界没有可用的战局入口"));
	}

	FWSFScenarioPlan Plan;
	FString Error;
	if (!Assemble(NewOptions, Plan, Error))
	{
		return Reject(MoveTemp(Error));
	}

	// 预检失败时保留当前局。可运行战局只初始化一次，依赖仿真结果的错误统一回到未启动状态。
	{
		TGuardValue<bool> Guard(bDispatching, true);
		ReleaseSession();
		// 阶段通知允许宿主切换会话。只有本次启动的战局仍在运行时才能继续装配。
		const uint64 Expected = Battle->GetSessionRevision() + 1;
		if (!Battle->IsBattleActive()
			&& Battle->StartNewBattleSession(Plan.Context, Preset->FieldAsset->Field, Plan.Troops, Plan.Heroes, Preset->ReactionMatrix)
			&& Battle->IsBattleActive() && Battle->GetSessionRevision() == Expected)
		{
			OwnedSession = Expected;
			bReady = true;
			PrimarySquad = Plan.Context.ParticipatingSquads[0].SquadId;
			PrimaryTroop = Plan.Context.ParticipatingSquads[0].TroopRowName;
			if (!Plan.Deploy(Battle->GetSimulation(), Error))
			{
				ReleaseSession();
			}
			else
			{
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
	}
	if (!bReady)
	{
		return Reject(Error.IsEmpty() ? TEXT("战局初始化失败") : MoveTemp(Error));
	}

	Options = NewOptions;
	Revision = 1;
	Battle->SetBattlePaused(Preset->bStartPaused);
	Battle->OnBattleStep.AddUObject(this, &AWSFBattleScenario::HandleStep);
	Battle->OnBattleFinished.AddUObject(this, &AWSFBattleScenario::HandleFinish);
	if (auto* Player = Cast<AWSFBattlePlayerController>(GetWorld()->GetFirstPlayerController()))
	{
		Player->OnRequestRestartScenario.AddUObject(this, &AWSFBattleScenario::Retry);
		Player->SetDeploymentMarchEnabled(Preset->bAllowMarch);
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
	ObserveMarches(false);
	TGuardValue<bool> Guard(bDispatching, true);
	OnReady.Broadcast();
	return true;
}

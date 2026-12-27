// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCampaignJourney.h"
#include "Campaign/WSFCampaignScenario.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "WSFBattleWorldSubsystem.h"

void UWSFCampaignJourney::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	FCoreUObjectDelegates::PostLoadMapWithWorld.AddUObject(this, &UWSFCampaignJourney::CheckArrival);
}

void UWSFCampaignJourney::Deinitialize()
{
	FCoreUObjectDelegates::PostLoadMapWithWorld.RemoveAll(this);
	Pending = {};
	Super::Deinitialize();
}

void UWSFCampaignJourney::CheckArrival(UWorld* World)
{
	// 正常入口在 BeginPlay 已消费交接。未消费时只允许原票据退回一次，其他旅行直接作废。
	if (!Pending.Simulation || !World || World->GetGameInstance() != GetGameInstance()) { return; }
	if (!Pending.bOutbound || IWSFMapScenario::IncomingOrigin(*World).IsEmpty())
	{
		Pending = {};
		return;
	}
	Pending.bOutbound = false;
	Pending.Target = Pending.Origin;
	Pending.Message = TEXT("未找到遭遇入口，保留原遭遇");
	UGameplayStatics::OpenLevel(World, FName(*Pending.Target), true, FString::Printf(TEXT("WSFTrip=%llu"), ++Revision));
}

FString IWSFMapScenario::IncomingOrigin(UWorld& World)
{
	const auto* Instance = World.GetGameInstance();
	const auto* Journey = Instance ? Instance->GetSubsystem<UWSFCampaignJourney>() : nullptr;
	if (!Journey || !Journey->Pending.Simulation) { return {}; }
	const TCHAR* Option = World.URL.GetOption(TEXT("WSFTrip="), nullptr);
	if (!Option || FString(Option) != FString::Printf(TEXT("%llu"), Journey->Revision) ||
		UWorld::RemovePIEPrefix(World.GetOutermost()->GetName()) != Journey->Pending.Target) { return {}; }
	return Journey->Pending.Origin;
}

void AWSFCampaignScenario::TravelCampaign(const FString& Target, const FString& Message)
{
	if (bLeaving) { return; }
	auto* Journey = GetGameInstance()->GetSubsystem<UWSFCampaignJourney>();
	const FString Here = UWorld::RemovePIEPrefix(GetWorld()->GetOutermost()->GetName());
	FString Filename;
	if (!Journey || Target == Here || !FPackageName::IsValidLongPackageName(Target) ||
		!FPackageName::DoesPackageExist(Target, &Filename) || !Filename.EndsWith(FPackageName::GetMapPackageExtension()))
	{
		Notify(TEXT("目标地图不可用，保留当前进度"));
		return;
	}

	// 交接许可随 URL 一次消费。外部打开同名地图或读回同一遭遇序号也不能继承旧战报。
	auto& Next = Journey->Pending;
	Next.Simulation = ShareCampaign();
	Next.Target = Target;
	// 即使误配为另一张战略地图，也应回到原图，不得把回程再次当作出发。
	Next.bOutbound = ReturnMap.IsEmpty();
	Next.Origin = Next.bOutbound ? Here : ReturnMap;
	Next.Player = GetPlayerFaction();
	Next.Message = Message;
	Next.Checkpoint = Checkpoint;
	Next.Selection = SavedSelection;
	Next.City = SavedCity;
	JourneyId = ++Journey->Revision;
	bLeaving = true;
	SetActorTickEnabled(false);
	if (!TravelFailure.IsValid())
	{
		TravelFailure = GEngine->OnTravelFailure().AddWeakLambda(this, [this](UWorld* From, ETravelFailure::Type, const FString& Reason)
		{
			if (!bLeaving || From != GetWorld()) { return; }
			auto* Current = GetGameInstance()->GetSubsystem<UWSFCampaignJourney>();
			if (Current && JourneyId == Current->Revision) { Current->Pending = {}; }
			bLeaving = false;
			SetActorTickEnabled(!Settings.bEncounterStage);
			Notify(TEXT("切换失败，稍后重试  ") + Reason.Left(60));
		});
	}
	UGameplayStatics::OpenLevel(this, FName(*Target), true, FString::Printf(TEXT("WSFTrip=%llu"), JourneyId));
}

bool AWSFCampaignScenario::ResumeJourney()
{
	auto* Journey = GetGameInstance()->GetSubsystem<UWSFCampaignJourney>();
	if (!Journey || !Journey->Pending.Simulation) { return false; }
	const FString Origin = IWSFMapScenario::IncomingOrigin(*GetWorld());
	auto Incoming = MoveTemp(Journey->Pending);
	Journey->Pending = {};
	if (Origin.IsEmpty())
	{
		return false;
	}
	JourneyId = Journey->Revision;
	AttachCampaign(Incoming.Simulation.ToSharedRef(), Incoming.Player);
	Checkpoint = MoveTemp(Incoming.Checkpoint);
	SavedSelection = Incoming.Selection;
	SavedCity = Incoming.City;
	ConfigureCityLabels();
	if (!Incoming.bOutbound)
	{
		Notify(Incoming.Message);
		return true;
	}
	ReturnMap = Incoming.Origin;
	SetActorTickEnabled(false);
	// 等战场拥有本地控制器和关卡相机后再布阵。装配失败不推进战略时钟，原路退回。
	GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		if (Settings.bEncounterStage) { ConfirmEncounter(); }
		if (!OwnedBattle()) { TravelCampaign(ReturnMap, TEXT("战场装配失败，保留原遭遇")); }
	}));
	return true;
}

void AWSFCampaignScenario::CancelEncounter()
{
	if (bLeaving || (!BattleRevision && ReturnMap.IsEmpty())) { return; }
	CloseEncounter();
	if (!ReturnMap.IsEmpty()) { TravelCampaign(ReturnMap, TEXT("已返回战略地图，未提交战报")); }
	else { Notify(TEXT("取消入战，保留遭遇")); }
}

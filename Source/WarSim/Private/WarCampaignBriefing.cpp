// Copyright WarSim Team. All Rights Reserved.

#include "WarCampaignBriefing.h"
#include "Components/InputComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "WSFCampaignPawn.h"

AWarCampaignBriefing::AWarCampaignBriefing()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickInterval = .1f;
}

void AWarCampaignBriefing::BeginPlay()
{
	Super::BeginPlay();
	AHUD::OnHUDPostRender.AddUObject(this, &AWarCampaignBriefing::Draw);
	if (auto* PC = GetWorld()->GetFirstPlayerController())
	{
		EnableInput(PC);
		// 不消费剧本已有的改路、换旗、重开和读档按键。下一次采样以执行后的真实状态为准。
		for (FKey Key : {EKeys::B, EKeys::O, EKeys::Home, EKeys::F7, EKeys::BackSpace})
		{
			InputComponent->BindKey(Key, IE_Pressed, this, &AWarCampaignBriefing::Invalidate).bConsumeInput = false;
		}
	}
}

void AWarCampaignBriefing::EndPlay(const EEndPlayReason::Type Reason)
{
	AHUD::OnHUDPostRender.RemoveAll(this);
	Super::EndPlay(Reason);
}

void AWarCampaignBriefing::Invalidate()
{
	CachedPhase = INDEX_NONE;
}

void AWarCampaignBriefing::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	auto* PC = GetWorld()->GetFirstPlayerController();
	auto* Map = PC ? Cast<AWSFCampaignPawn>(PC->GetPawn()) : nullptr;
	if (!Map || !Map->GetPlayerFaction().IsValid()) { return; }
	if (Map != View.Get()) { View = Map; Invalidate(); }
	const auto& Sim = Map->GetSimulation();
	const auto& State = Sim.GetState();
	// 剧本入口提供每战经验，宿主补充升级阈值。只在开局处理，读档和战后沿用战略层保存的规则。
	if (!State.Clock.TotalElapsedPhases && !Sim.HasEncounter() && State.ExperiencePerLevel != ExperiencePerLevel)
	{
		auto Opening = State;
		Opening.ExperiencePerLevel = ExperiencePerLevel;
		const auto City = Map->GetOpenCity();
		const auto Selection = Map->GetSelectedArmy();
		if (!Map->InitializeCampaign(MoveTemp(Opening), Map->GetPlayerFaction())) { return; }
		if (City.IsValid()) { Map->EnterCity(City); }
		else if (Selection.IsValid()) { Map->SelectArmy(Selection); }
		Invalidate();
	}
	if (Map->GetOpenCity().IsValid()) { Invalidate(); return; }
	const auto Player = Map->GetPlayerFaction();
	const auto* Army = Sim.FindArmy(Map->GetSelectedArmy());
	if (!Army)
	{
		Army = State.Armies.FindByPredicate([Player](const auto& A) { return A.Faction == Player && A.Soldiers > 0; });
	}
	if (!Army)
	{
		StrengthText = TEXT("本方已无可用军团");
		ForecastText = TEXT("F7 恢复出征前进度    Home 重新开局");
		Invalidate();
		return;
	}
	if (CachedPhase == State.Clock.TotalElapsedPhases && Army->Id == CachedArmy
		&& Army->Destination == CachedTarget && bContact == Sim.HasEncounter()) { return; }
	CachedPhase = State.Clock.TotalElapsedPhases;
	CachedArmy = Army->Id;
	CachedTarget = Army->Destination;
	bContact = Sim.HasEncounter();
	const int32* Start = OpeningStrength.Find(Army->Id);
	StrengthText = FString::Printf(TEXT("军团 %d    兵力 %d    随军粮 %d"), Army->Id.Value, Army->Soldiers, Army->Grain);
	if (Start) { StrengthText += FString::Printf(TEXT("    较开局 %+d 人"), Army->Soldiers - *Start); }
	if (!Army->Heroes.IsEmpty())
	{
		const auto& Hero = Army->Heroes[0];
		StrengthText += FString::Printf(TEXT("    主将 %d 级    经验 %d"), Hero.Level, Hero.Experience);
	}
	Forecast(Sim, *Army);
}

void AWarCampaignBriefing::Forecast(const FWSFCampaignSimulation& Live, const FWSFCampaignArmy& Army)
{
	Source = {};
	ContactPhase = INDEX_NONE;
	ContactTime = 0.f;
	if (!Live.HasEncounter() && !Army.Destination.IsValid())
	{
		const bool bEnemy = Live.GetState().Armies.ContainsByPredicate([&Army](const auto& Other)
		{
			return Other.Soldiers > 0 && Other.Faction != Army.Faction;
		});
		ForecastText = bEnemy ? TEXT("选军后右键敌城预估接敌    F6 存档    F7 读档    B 开关道路")
			: TEXT("敌军已清除    可回城扩建或按 Home 重开");
		return;
	}
	// 直接复用完整战略推进。补给竞争、绕路和断粮都交给同一套规则，副本绝不提交战报。
	auto Preview = Live;
	Preview.SetPaused(true);
	bool bHungry = false;
	const int32 Limit = FMath::Clamp(Horizon, 1, 32);
	for (int32 I = 0; I < Limit && !Preview.HasEncounter(); ++I)
	{
		if (!Preview.StepPhase()) { break; }
		if (const auto* Receipt = Preview.GetSupply(Army.Id)) { Source = Receipt->Source; }
		const auto* Moving = Preview.FindArmy(Army.Id);
		if (!Moving) { break; }
		bHungry |= !Moving->bSupplied;
		if (!Moving->Destination.IsValid()) { break; }
	}
	if (Live.HasEncounter())
	{
		if (const auto* Receipt = Live.GetSupply(Army.Id)) { Source = Receipt->Source; }
		bHungry = !Army.bSupplied;
	}
	const auto& Future = Preview.GetState();
	const auto& Event = Future.Encounter;
	if (Preview.HasEncounter() && (Event.Left == Army.Id || Event.Right == Army.Id))
	{
		ContactPhase = Future.Clock.TotalElapsedPhases;
		ContactTime = Future.Clock.GetNormalizedTimeOfDay();
		const int32 Minutes = FMath::FloorToInt(ContactTime * 1440.f);
		ForecastText = FString::Printf(TEXT("%s接敌   第 %lld 段  %02d:%02d"), Live.HasEncounter() ? TEXT("已") : TEXT("预计"),
			ContactPhase, Minutes / 60, Minutes % 60);
	}
	else { ForecastText = Preview.HasEncounter() ? TEXT("其他军团先接敌") : TEXT("预测范围内未接敌"); }
	const FString* Name = Labels.Find(Source);
	ForecastText += FString::Printf(TEXT("    粮源 %s%s"), Name ? **Name : Source.IsValid() ? TEXT("友城") :
		TEXT("无调入"), bHungry ? TEXT("    断粮减速") : TEXT(""));
	if (!Live.HasEncounter() && !Army.Next.IsValid())
	{
		ForecastText += TEXT("    B 开关道路");
	}
}

void AWarCampaignBriefing::Draw(AHUD* HUD, UCanvas* Canvas)
{
	auto* Map = View.Get();
	if (!Map || !HUD || !Canvas || !GEngine || HUD->GetOwningPlayerController() != Map->GetController()
		|| Map->GetOpenCity().IsValid() || StrengthText.IsEmpty()
		|| (CachedPhase != INDEX_NONE && (bContact != Map->GetSimulation().HasEncounter()
			|| CachedPhase != Map->GetSimulation().GetState().Clock.TotalElapsedPhases))) { return; }
	const float S = FMath::Min(Canvas->ClipX / 1280.f, Canvas->ClipY / 720.f);
	const float Y = Canvas->ClipY - 122*S;
	HUD->DrawRect(FLinearColor(.008f,.028f,.04f,.95f), 18*S, Y, 574*S, 68*S);
	HUD->DrawRect(FLinearColor(.9f,.62f,.2f), 18*S, Y, 3*S, 68*S);
	HUD->DrawText(StrengthText, FLinearColor(1,.8f,.4f), 34*S, Y+8*S, GEngine->GetMediumFont(), S);
	HUD->DrawText(ForecastText, FLinearColor(.55f,.93f,1), 34*S, Y+36*S, GEngine->GetMediumFont(), S);
	++DrawCount;
}

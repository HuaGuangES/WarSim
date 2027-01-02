// Copyright WarSim Team. All Rights Reserved.

#include "WSFCampaignPawn.h"

#include "Time/WSFFixedTickClock.h"

/**
 * @file WSFCampaignSession.cpp
 * @brief 视图只持有会话引用并同步画面。战略层负责时段推进、遭遇冻结和战报校验。
 *        实时与单步推进都先显示接触位置，遭遇通知统一留给 Tick，避免命令提交时重入宿主。
 */

bool AWSFCampaignPawn::InitializeCampaign(FWSFCampaignState Scenario, FWSFFactionId Player)
{
	if (!CanReplaceCampaign() || !Player.IsValid() || !Simulation->Initialize(MoveTemp(Scenario)))
	{
		return false;
	}
	PlayerFaction = Player;
	ResetView();
	return true;
}

bool AWSFCampaignPawn::RestoreCampaign(TConstArrayView<uint8> Bytes)
{
	FWSFCampaignSimulation Candidate;
	if (!CanReplaceCampaign() || !bReady || !Candidate.Load(Bytes) || !CanRestoreState(Candidate.GetState()))
	{
		return false;
	}
	*Simulation = MoveTemp(Candidate);
	ResetView();
	return true;
}

void AWSFCampaignPawn::AttachCampaign(TSharedRef<FWSFCampaignSimulation> Session, FWSFFactionId Player)
{
	if (!CanReplaceCampaign()) { return; }
	Simulation = MoveTemp(Session);
	PlayerFaction = Player;
	ResetView();
}

void AWSFCampaignPawn::ResetView()
{
	bReady = true;
	OpenCity.Invalidate();
	Selection.Invalidate();
	NotifiedSerial = 0;
	VisualPhase = 1.0f;
	FBox2f Bounds(ForceInit);
	for (const auto& Node : Simulation->GetState().Graph.GetNodes())
	{
		Bounds += Node.MapPos2D;
	}
	Focus = Bounds.GetCenter();
	Zoom = FMath::Max(800.0f, Bounds.GetSize().GetMax() * 1.65f + 500.0f);
	UpdateCamera();
	RefreshScene();
}

void AWSFCampaignPawn::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bReady)
	{
		return;
	}

	const int32 Steps = Simulation->Advance(DeltaSeconds);
	if (Simulation->HasEncounter())
	{
		const int64 Serial = Simulation->GetState().Encounter.Serial;
		// 接敌立即收起城建并显示接触位置。宿主稍后绑定时仍能收到本次交接。
		if (Steps > 0 || OpenCity.IsValid())
		{
			VisualPhase = 1.0f;
			LeaveCity();
			RefreshScene();
		}
		if (Serial != NotifiedSerial && OnEncounter.IsBound())
		{
			// 回调可能当场提交战报，甚至切换世界。先记录序号，广播后本帧不再读取会话或处理输入。
			NotifiedSerial = Serial;
			OnEncounter.Broadcast(Serial);
		}
		return;
	}

	if (Steps > 0)
	{
		VisualPhase = 0.0f;
		if (OpenCity.IsValid() && Simulation->GetState().Graph.FindNode(OpenCity.ToGraphNodeId())->OwnerGroupId != PlayerFaction.Value)
		{
			LeaveCity();
		}
		RefreshScene();
	}

	const FWSFCampaignClock& Clock = Simulation->GetState().Clock;
	if (VisualPhase < 1.0f && !Clock.IsPaused())
	{
		const float InterpolationSeconds = FMath::Min(0.75f, Clock.SecondsPerPhase);
		VisualPhase = FMath::Min(1.0f, VisualPhase + DeltaSeconds * Clock.GetTimeScale() / InterpolationSeconds);
		if (!OpenCity.IsValid())
		{
			UpdateArmies();
		}
	}

	UpdateLocalInput(DeltaSeconds);
}

void AWSFCampaignPawn::Pause()
{
	if (!Simulation->HasEncounter())
	{
		Simulation->SetPaused(!Simulation->GetState().Clock.IsPaused());
	}
}

bool AWSFCampaignPawn::StepCampaign()
{
	if (!bReady || !Simulation->StepPhase())
	{
		return false;
	}
	VisualPhase = 1.0f;
	// 与实时推进一致，接敌或据点易主后立即关闭内政，不能继续向失去的城池下令。
	if (OpenCity.IsValid() && (Simulation->HasEncounter() ||
		Simulation->GetState().Graph.FindNode(OpenCity.ToGraphNodeId())->OwnerGroupId != PlayerFaction.Value))
	{
		LeaveCity();
		return true;
	}
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::SetCityWaterWeather(FWSFSettlementId City, float RainMmPerHour, float EvaporationMmPerHour,
	bool bUseBattleWeather)
{
	return bReady && CanReplaceCampaign()
		&& Simulation->SetCityWaterWeather(City, RainMmPerHour, EvaporationMmPerHour, bUseBattleWeather);
}

bool AWSFCampaignPawn::SetCityWaterWeather(FWSFSettlementId City, const FWSFWaterWeather& Weather)
{
	return bReady && CanReplaceCampaign() && Simulation->SetCityWaterWeather(City, Weather);
}

bool AWSFCampaignPawn::SetCityGateOpening(FWSFSettlementId City, int32 Id, float Opening)
{
	return bReady && CanReplaceCampaign() && Simulation->SetCityGateOpening(City, Id, Opening);
}

bool AWSFCampaignPawn::BreachCityDam(FWSFSettlementId City, int32 Id)
{
	return bReady && CanReplaceCampaign() && Simulation->BreachCityDam(City, Id);
}

bool AWSFCampaignPawn::SetRoadCost(int32 EdgeId, float Cost)
{
	if (!bReady || OpenCity.IsValid() || !Simulation->SetRoadCost(EdgeId, Cost))
	{
		return false;
	}
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::SetControl(FWSFSettlementId Site, int32 Group)
{
	if (!bReady || OpenCity.IsValid() || !Simulation->SetControl(Site, Group))
	{
		return false;
	}
	RefreshScene();
	return true;
}

bool AWSFCampaignPawn::SubmitBattle(int64 Serial, const FWSFBattleResult& Result, const FWSFCityBattleChanges* Changes)
{
	// 取消后重试使用原遭遇序号。公开入口没有战局版本，不能在场景接管期间消费该序号。
	return CanReplaceCampaign() && CommitBattleReport(Serial, Result, Changes);
}

bool AWSFCampaignPawn::CommitBattleReport(int64 Serial, const FWSFBattleResult& Result, const FWSFCityBattleChanges* Changes)
{
	if (!Simulation->ResolveBattle(Serial, Result, Changes))
	{
		return false;
	}
	// 战略层已续行本时段，画面从最新行军轨迹的起点重新插值。
	Selection.Invalidate();
	VisualPhase = 0.0f;
	RefreshScene();
	return true;
}

FString AWSFCampaignPawn::GetStatus() const
{
	const FWSFCampaignClock& Clock = Simulation->GetState().Clock;
	FString Text = FString::Printf(TEXT("%d 年 %d 月 %d 日   时段 %d / %d   %s"), Clock.Year, Clock.Month, Clock.Day,
		Clock.PhaseOfDay + 1, Clock.PhasesPerDay, Clock.IsPaused() ? TEXT("暂停") : TEXT("推进中"));
	if (const auto* City = Simulation->FindCity(OpenCity))
	{
		Text += FString::Printf(TEXT("    粮食 %d    建材 %d"), City->Grain, City->Materials);
		if (Blueprints.IsValidIndex(BlueprintIndex))
		{
			const auto& Plan = Blueprints[BlueprintIndex];
			Text += FString::Printf(TEXT("    %s  建材 %d  工期 %d"), *Plan.Type.ToString(), Plan.Cost, Plan.Phases);
		}
	}
	else if (const auto* Army = Simulation->FindArmy(Selection))
	{
		Text += FString::Printf(TEXT("    军团 %d    兵力 %d    军粮 %d"), Army->Id.Value, Army->Soldiers, Army->Grain);
	}
	return Text;
}

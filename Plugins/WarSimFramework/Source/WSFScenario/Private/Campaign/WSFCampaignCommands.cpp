// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCampaignScenario.h"
#include "Engine/World.h"

void AWSFCampaignScenario::Notify(const FString& Message)
{
	Notice = Message;
	NoticeUntil = GetWorld()->GetTimeSeconds() + 2.5;
	PreviewPhase = INDEX_NONE;
}

void AWSFCampaignScenario::OnMarchOrder(bool bAccepted, FWSFSettlementId Target)
{
	const auto* Army = GetSimulation().FindArmy(GetSelectedArmy());
	if (bAccepted)
	{
		Notify(Army && Army->Destination.IsValid() ? TEXT("行军命令已受理") : TEXT("已取消行军"));
	}
	else if (!Army) { Notify(TEXT("请先选中本方军团")); }
	else if (!Target.IsValid()) { Notify(TEXT("请指向据点")); }
	else if (Army->Next.IsValid()) { Notify(TEXT("正在通过路段，驻扎后可改令")); }
	else { Notify(TEXT("目标不可达，保留原命令")); }
}

FString AWSFCampaignScenario::RouteText(const FWSFCampaignArmy& Army)
{
	const auto Phase = GetSimulation().GetState().Clock.TotalElapsedPhases;
	if (Phase != PreviewPhase || PreviewArmy != Army.Id || PreviewGoal != Army.Destination || PreviewRevision != GetMapRevision())
	{
		PreviewRevision = GetMapRevision();
		PreviewArmy = Army.Id;
		PreviewPhase = Phase;
		PreviewGoal = Army.Destination;
		PreviewText = Army.Next.IsValid() ? TEXT("下一站起预计路线  ") : TEXT("预计路线  ");
		TArray<FWSFGraphNodeId> Nodes;
		if (GetSimulation().PreviewRoute(Army.Id, Nodes))
		{
			for (int32 I = 0; I < Nodes.Num(); ++I)
			{
				if (I == 4 && Nodes.Num() > 6) { PreviewText += TEXT(" … "); I = Nodes.Num() - 1; }
				else if (I > 0) { PreviewText += TEXT(" → "); }
				PreviewText += SettlementName(FWSFSettlementId::FromGraphNodeId(Nodes[I]));
			}
		}
		else { PreviewText += TEXT("不可达，到站时复核"); }
	}
	return PreviewText;
}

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

void AWSFCampaignScenario::SingleStep()
{
	if (!StepCampaign()) { Notify(TEXT("请先暂停，接敌期间不能单步")); }
	else { Notice.Reset(); }
}

void AWSFCampaignScenario::SaveCheckpoint()
{
	// 接敌后保留行军现场，避免误覆盖用来复演本次遭遇的存档。
	if (GetSimulation().HasEncounter())
	{
		Notify(TEXT("请在接敌前保存"));
		return;
	}
	TArray<uint8> Candidate;
	if (!GetSimulation().Save(Candidate))
	{
		Notify(TEXT("保存失败，原试验存档保留"));
		return;
	}
	Checkpoint = MoveTemp(Candidate);
	SavedSelection = GetSelectedArmy();
	SavedCity = GetOpenCity();
	Notify(TEXT("已保存至本地图内存，离开地图清除"));
}

void AWSFCampaignScenario::LoadCheckpoint()
{
	if (BattleRevision || bLeaving || Settings.bEncounterStage) { return; }
	if (Checkpoint.IsEmpty()) { Notify(TEXT("当前地图尚无试验存档")); return; }
	// 正式恢复接口先完整校验候选状态，再替换仿真和视图。失败不重置选军与时钟。
	if (!RestoreCampaign(Checkpoint)) { Notify(TEXT("读档失败，保留当前进度")); return; }
	if (SavedCity.IsValid()) { EnterCity(SavedCity); }
	else if (SavedSelection.IsValid()) { SelectArmy(SavedSelection); }
	Notify(TEXT("已恢复试验存档"));
}

void AWSFCampaignScenario::ToggleRoad()
{
	FVector2f Local;
	if (GetSimulation().HasEncounter() || GetOpenCity().IsValid() || !CursorLocal(Local)) { return; }
	const auto& Graph = GetSimulation().GetState().Graph;
	int32 EdgeId = INDEX_NONE;
	float Best = FMath::Square(42.f);
	// 只在按键时沿视图实际绘制的曲线拾取，平行道路按距离和稳定编号决胜。
	for (const auto& Edge : Graph.GetEdges())
	{
		auto From = RoadPoint(Graph, Edge, 0);
		for (int32 Part = 1; Part <= 16; ++Part)
		{
			const auto To = RoadPoint(Graph, Edge, Part / 16.f);
			const auto Delta = To - From;
			const float T = FMath::Clamp(FVector2f::DotProduct(Local - From, Delta) /
				FMath::Max(Delta.SizeSquared(), SMALL_NUMBER), 0.f, 1.f);
			const float D = FVector2f::DistSquared(Local, From + T * Delta);
			if (D < Best || (D == Best && Edge.EdgeId < EdgeId))
			{
				EdgeId = Edge.EdgeId;
				Best = D;
			}
			From = To;
		}
	}
	const auto* Road = Graph.FindEdge(EdgeId);
	if (!Road) { Notify(TEXT("请指向道路中段")); return; }
	const auto* Opening = Settings.Roads.FindByPredicate([EdgeId](const auto& R) { return R.EdgeId == EdgeId; });
	const bool bClose = Road->BaseCostMultiplier > KINDA_SMALL_NUMBER;
	const float Reopen = Opening && Opening->BaseCostMultiplier > KINDA_SMALL_NUMBER ? Opening->BaseCostMultiplier : 1.f;
	if (!SetRoadCost(EdgeId, bClose ? 0.f : Reopen)) { Notify(TEXT("有军团正在通行，路况保持不变")); return; }
	Notify(FString::Printf(TEXT("道路 %d %s"), EdgeId, bClose ? TEXT("已封闭") : TEXT("已恢复")));
}

void AWSFCampaignScenario::CycleOwner()
{
	FVector2f Local;
	if (GetSimulation().HasEncounter() || GetOpenCity().IsValid() || !CursorLocal(Local)) { return; }
	const auto Site = PickNode(Local);
	const auto* Node = GetSimulation().GetState().Graph.FindNode(Site.ToGraphNodeId());
	if (!Node) { Notify(TEXT("请指向据点")); return; }
	// 允许没有初始军队的势力，循环顺序与作者摆放先后无关。
	TArray<int32> Groups{INDEX_NONE, GetPlayerFaction().Value};
	for (const auto& Army : Settings.Armies) { Groups.AddUnique(Army.Faction.Value); }
	for (const auto& Entry : Settings.Settlements) { Groups.AddUnique(Entry.Node.OwnerGroupId); }
	Groups.Sort();
	const int32 Group = Groups[(Groups.IndexOfByKey(Node->OwnerGroupId) + 1) % Groups.Num()];
	if (!SetControl(Site, Group)) { Notify(TEXT("据点有驻军，无法换旗")); return; }
	Notify(SettlementName(Site) + (Group == INDEX_NONE ? FString(TEXT(" 已中立")) : FString::Printf(TEXT(" 归属势力 %d"), Group)));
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

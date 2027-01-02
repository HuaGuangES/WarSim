// Copyright WarSim Team. All Rights Reserved.

#include "UI/SWSFBattleTacticalOverlay.h"
#include "Battle/WSFBattleScenario.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/DataTable.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Simulation/WSFBattleSimulation.h"
#include "UI/WSFExperimentReservePoint.h"
#include "UI/WSFTacticalOverlayColors.h"
#include "WSFBattleContracts.h"
#include "WSFBattleWorldSubsystem.h"
#include "Widgets/SBoxPanel.h"

/**
 * @file SWSFBattleTacticalReserves.cpp
 * @brief 按会话收集增援候选，确认会话仍有效后再绑定表现并请求部署。战场可用性由仿真层裁决。
 */

void SWSFBattleTacticalOverlay::RefreshReinforcementsIfNeeded()
{
	const auto* Sub = GetEditableSubsystem();
	if (!Sub || !Reinforcements || ReinforcementSession == Sub->GetSessionRevision()) { return; }
	ReinforcementSession = Sub->GetSessionRevision();
	Reinforcements->ClearChildren();
	const auto* Scene = AWSFBattleScenario::Find(Sub->GetWorld());
	const auto* Preset = Scene && Scene->IsReady() ? Scene->GetActivePreset() : nullptr;
	if (!Preset || !Preset->TroopTable) { return; }

	const auto& Sim = Sub->GetSimulation();
	const auto AddButton = [&](const FWSFSquadSpawnSnapshot& Snapshot)
	{
		const auto Name = Snapshot.TroopRowName;
		const auto* Row = Preset->TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("SandboxReserve"), false);
		const auto Label = Row && !Row->DisplayName.IsEmpty() ? Row->DisplayName.ToString() : Name.ToString();
		const auto Side = Snapshot.FactionId == Sim.GetRightFactionId() ? TEXT("右") : TEXT("左");
		auto Button = MakeStyledActionButton(
			FText::FromString(FString::Printf(TEXT("+ %s侧援军  %s ×%d"), Side, *Label, Snapshot.InitialSoldierCount)),
			FOnClicked::CreateSP(this, &SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement, Snapshot, ReinforcementSession),
			FSlateColor(WSFSandboxUIColors::BtnIdleSlate), FVector2D(120.0f, 28.0f), 10);
		Button->SetTag(FName(*FString::Printf(TEXT("WSF.Reserve.%s"), *Name.ToString())));
		Button->SetToolTipText(FText::FromString(FString::Printf(TEXT("%s  (%.0f, %.0f)"), *Name.ToString(),
			Snapshot.DeployOffset2D.X, Snapshot.DeployOffset2D.Y)));
		Reinforcements->AddSlot().AutoHeight().Padding(1.5f)[Button];
	};

	TArray<AWSFExperimentReservePoint*> Points;
	for (TActorIterator<AWSFExperimentReservePoint> It(Sub->GetWorld()); It; ++It) { Points.Add(*It); }
	if (!Points.IsEmpty())
	{
		Points.Sort([](const auto& A, const auto& B) { return A.GetPathName() < B.GetPathName(); });
		for (const auto* Point : Points) { AddButton(Point->Describe(Sim)); }
		return;
	}

	// 旧地图没有单独的增援起点。每个候选兵种沿用主队编制、阵型与朝向，落在主队起点与己方边界之间。
	// 不搜索空位，不绕过碰撞或边界。场地过窄时由内容作者摆放独立起点。
	const auto* Primary = Sim.GetSquads().FindByPredicate([Scene](const auto& Squad) { return Squad.SquadId == Scene->GetPrimarySquad(); });
	if (!Primary) { return; }
	for (TActorIterator<AWSFSquadSpawner> It(Sub->GetWorld()); It; ++It)
	{
		if (It->SquadNumber != Primary->SquadId.GetIndex()) { continue; }
		const auto& Field = Sim.GetBattleField();
		const auto Start = It->GetActorLocation();
		const float Edge = Field.Origin2D.X + (It->bRightSide ? Field.GridWidth * Field.CellSize : 0.0f);
		const FVector2f Position((Edge + float(Start.X)) * 0.5f, float(Start.Y));
		for (FName Name : Scene->GetTroopNames())
		{
			AddButton({FWSFSquadId(), Primary->FactionId, Name, Primary->InitialCount,
				Position, float(It->GetActorRotation().Yaw), It->Formation});
		}
		break;
	}
}

FReply SWSFBattleTacticalOverlay::OnClickSandboxSpawnReinforcement(FWSFSquadSpawnSnapshot Snapshot, uint64 Session)
{
	auto* Sub = GetEditableSubsystem();
	if (!Sub || Sub->GetSessionRevision() != Session) { return FReply::Handled(); }
	auto* Scene = AWSFBattleScenario::Find(Sub->GetWorld());
	if (Scene && Scene->IsReady() && Scene->GetActivePreset())
	{
		DeployReserve(Snapshot, Session, *Scene->GetActivePreset(), Scene->GetCrowd());
	}
	return FReply::Handled();
}

bool SWSFBattleTacticalOverlay::DeployReserve(const FWSFSquadSpawnSnapshot& Snapshot, uint64 Session,
	const UWSFBattleScenarioAsset& Preset, AWSFBattleCrowdRendererActor* Crowd)
{
	auto* Sub = GetEditableSubsystem();
	if (!Sub || Sub->GetSessionRevision() != Session) { return false; }
	auto& Sim = Sub->GetSimulation();
	const FName Name = Snapshot.TroopRowName;
	const auto* Row = Preset.TroopTable ? Preset.TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("SandboxReserve"), false) : nullptr;
	if (!Row)
	{
		Sim.AnnounceBanner(FText::FromString(FString::Printf(TEXT("剧本缺少增援兵种 %s"), *Name.ToString())), 2.2f);
		return false;
	}
	// 同行共享表现批次。只有首次引入新行才加载并绑定表现，避免清空已经显示的同种军团。
	if (!Sim.GetSquads().ContainsByPredicate([Name](const auto& Squad) { return Squad.TroopRowName == Name; }))
	{
		if (!Row->VisualAsset.IsNull())
		{
			const auto* Visual = Row->VisualAsset.LoadSynchronous();
			if (!Crowd || !Visual || !Crowd->BindTroopVisualBatches(Name, *Visual))
			{
				Sim.AnnounceBanner(FText::FromString(TEXT("增援兵种表现资源加载失败")), 2.2f);
				return false;
			}
		}
		else if (!Preset.bAllowFallbackVisuals)
		{
			Sim.AnnounceBanner(FText::FromString(TEXT("增援兵种缺少表现资源")), 2.2f);
			return false;
		}
	}

	if (!Sim.SpawnSquad(Snapshot, *Row).IsValid())
	{
		Sim.AnnounceBanner(FText::FromString(TEXT("当前阶段、兵种配置或部署位置不允许增援")), 2.2f);
		return false;
	}
	Sim.AnnounceBanner(FText::FromString(Sim.GetSquads().Last().DisplayName.ToString() + TEXT(" 援军抵达")), 2.2f);
	return true;
}

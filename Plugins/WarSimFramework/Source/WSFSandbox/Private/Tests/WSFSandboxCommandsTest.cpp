// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFBattleScenario.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/ScopeExit.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainProfile.h"
#include "UI/SWSFBattleTacticalOverlay.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "WSFBattleContracts.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFSandboxCommandsTest.cpp
 * @brief 同一块面板先后操作独立战局、正式场景和由宿主接管的新局。用真实阶段通知触发重入。
 */
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxCommandsTest, "WarSim.M2.Sandbox.ScenarioCommands",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSandboxCommandsTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	auto* PC = World->SpawnActor<AWSFBattlePlayerController>();
	auto* HUD = World->SpawnActor<AWSFBattleSandboxHUD>();
	if (!TestTrue(TEXT("临时世界具备战局和面板宿主"), Battle && PC && HUD))
	{
		return false;
	}
	World->AddController(PC);
	HUD->SetOwner(PC);
	auto Panel = SNew(SWSFBattleTacticalOverlay).OwningHUD(TWeakObjectPtr<AWSFBattleSandboxHUD>(HUD));

	// 独立宿主可以自行指定阵营编号与时钟。开战不隐式解除其暂停。
	FWSFBattleField25D Field;
	Field.Initialize(40, 24, 100.0f, FVector2f(-2000, -1200));
	const FName RowName(TEXT("Line"));
	const TMap<FName, FWSFTroopTableRow> Rows = {{RowName, FWSFTroopTableRow()}};
	FWSFBattleInitContext Context;
	Context.LeftSideFactionId = FWSFFactionId(5);
	Context.RightSideFactionId = FWSFFactionId(12);
	const FWSFSquadId Left(3);
	Context.ParticipatingSquads.Add({Left, Context.LeftSideFactionId, RowName, 1, FVector2f(-800, 0), 0});
	Context.ParticipatingSquads.Add({FWSFSquadId(7), Context.RightSideFactionId, RowName, 1, FVector2f(800, 0), 180});
	if (!TestTrue(TEXT("启动无场景的独立战局"), Battle->StartNewBattleSession(Context, Field, Rows, {})))
	{
		return false;
	}
	const auto& Sim = Battle->GetSimulation();
	PC->SetSelectedSquadId(Left);
	Battle->SetBattlePaused(true);
	Panel->OnClickSetFormation(EWSFFormationType::ChargeWedge);
	Panel->OnClickStartCombat();
	Panel->OnClickMacroCommand(EWSFMacroCommandType::AllOutCharge);
	TestTrue(TEXT("无入口时仍可直接变阵、开战并向左侧发令"),
		Sim.GetSquads()[0].Formation == EWSFFormationType::ChargeWedge
		&& Sim.GetPhase() == EWSFBattlePhase::CombatActive && Battle->IsBattlePaused()
		&& Sim.GetFactionMacroCommand(Context.LeftSideFactionId) == EWSFMacroCommandType::AllOutCharge);
	Battle->EndBattleSession();

	auto* Scene = World->SpawnActor<AWSFBattleScenario>();
	ON_SCOPE_EXIT { Scene->StopScenario(); };
	auto* Preset = NewObject<UWSFBattleScenarioAsset>(Scene);
	Scene->Preset = Preset;
	Preset->bStartPaused = true;
	Preset->bDynamicTerrain = false;
	Preset->bAllowFallbackVisuals = true;
	Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
	Preset->FieldAsset->Field = Field;
	Preset->FieldAsset->Palette.Add(NewObject<UWSFTerrainProfile>(Preset));
	Preset->TroopTable = NewObject<UDataTable>(Preset);
	Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
	Preset->TroopTable->AddRow(RowName, Rows.FindChecked(RowName));
	for (const auto& Squad : Context.ParticipatingSquads)
	{
		auto* Spawn = World->SpawnActor<AWSFSquadSpawner>();
		Spawn->SquadNumber = Squad.SquadId.GetIndex();
		Spawn->bRightSide = Squad.FactionId == Context.RightSideFactionId;
		Spawn->TroopRow = RowName;
		Spawn->SetActorLocation(FVector(Squad.DeployOffset2D.X, Squad.DeployOffset2D.Y, 0));
	}

	// 子系统先广播布阵阶段，随后场景才取得本次会话。在这段窗口内不能绕过入口开战。
	const auto OnSetup = Battle->OnBattlePhaseChanged.AddLambda([&Panel](EWSFBattlePhase Phase)
	{
		if (Phase == EWSFBattlePhase::PreBattleDeployment)
		{
			Panel->OnClickStartCombat();
		}
	});
	// 生成群体表现时，场景已取得新会话，但还没有发布就绪通知。此处再点击一次，
	// 核对同步回调不能提前开战，也不能留下可能被后续初始化覆盖的修订号或拒绝提示。
	bool bCheckedPresentation = false;
	const auto OnSpawn = World->AddOnActorSpawnedHandler(FOnActorSpawned::FDelegate::CreateLambda(
		[Scene, &Panel, &Sim, &bCheckedPresentation](AActor* Actor)
		{
			if (Actor->IsA<AWSFBattleCrowdRendererActor>())
			{
				const int32 PreviousRevision = Scene->Revision;
				const FString PreviousMessage = Scene->LastMessage;
				Panel->OnClickStartCombat();
				bCheckedPresentation = Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment
					&& Scene->Revision == PreviousRevision && Scene->LastMessage == PreviousMessage;
			}
		}));
	const bool bStarted = Scene->RestartScenario({});
	World->RemoveOnActorSpawnedHandler(OnSpawn);
	Battle->OnBattlePhaseChanged.Remove(OnSetup);
	TestTrue(TEXT("群体表现生成回调内的开战请求不修改场景"), bCheckedPresentation);
	if (!TestTrue(TEXT("场景接管前的点击未越过布阵阶段"), bStarted && Scene->IsReady()
		&& Battle->IsBattlePaused() && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment))
	{
		return false;
	}
	const int32 Before = Scene->Revision;
	Panel->OnClickSetFormation(EWSFFormationType::ChargeWedge);
	TestTrue(TEXT("变阵由场景提交一次"), Scene->Revision == Before + 1
		&& Sim.GetSquads()[0].Formation == EWSFFormationType::ChargeWedge && Battle->IsBattlePaused());
	Panel->OnClickStartCombat();
	TestTrue(TEXT("正式开战解除暂停并递增场景修订号"), Scene->Revision == Before + 2
		&& Sim.GetPhase() == EWSFBattlePhase::CombatActive && !Battle->IsBattlePaused());
	Panel->OnClickMacroCommand(EWSFMacroCommandType::AllOutCharge);
	Panel->OnClickMacroCommand(EWSFMacroCommandType::HoldAndBrace);
	TestTrue(TEXT("冷却拒绝经场景反馈，保留首条指令"), Scene->Revision == Before + 3
		&& Scene->LastMessage.Contains(TEXT("冷却"))
		&& Sim.GetFactionMacroCommand(Sim.GetLeftFactionId()) == EWSFMacroCommandType::AllOutCharge);

	if (!TestTrue(TEXT("重开以验证阶段回调"), Scene->RestartScenario({})))
	{
		return false;
	}
	bool bReplaced = false;
	const auto OnCombat = Battle->OnBattlePhaseChanged.AddLambda([Scene, &bReplaced](EWSFBattlePhase Phase)
	{
		if (Phase == EWSFBattlePhase::CombatActive && !bReplaced)
		{
			bReplaced = Scene->RestartScenario({});
		}
	});
	Panel->OnClickStartCombat();
	Battle->OnBattlePhaseChanged.Remove(OnCombat);
	TestTrue(TEXT("阶段通知内换局后不重试旧局军令，也不解除新局暂停"), bReplaced && Scene->IsReady()
		&& Scene->Revision == 1 && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Battle->IsBattlePaused());

	if (!TestTrue(TEXT("独立宿主接管会话"), Battle->StartNewBattleSession(Context, Field, Rows, {}) && !Scene->IsReady()))
	{
		return false;
	}
	PC->SetSelectedSquadId(Left);
	const auto Original = Sim.GetFactionMacroCommand(Sim.GetLeftFactionId());
	Panel->OnClickSetFormation(EWSFFormationType::ChargeWedge);
	Panel->OnClickStartCombat();
	Panel->OnClickMacroCommand(EWSFMacroCommandType::SoundRetreat);
	TestTrue(TEXT("旧入口不向宿主新局转交命令，也不绕过入口直调"),
		Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Sim.GetSquads()[0].Formation == EWSFFormationType::CloseLine
		&& Sim.GetFactionMacroCommand(Sim.GetLeftFactionId()) == Original);
	World->SpawnActor<AWSFBattleScenario>();
	Panel->OnClickStartCombat();
	TestTrue(TEXT("存在多个入口时也不直调"), Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment);
	return !HasAnyErrors();
}

#endif

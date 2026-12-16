// Copyright WarSim Team. All Rights Reserved.

#include "Demo/WSFDemoCampaignGameMode.h"

#include "Camera/CameraComponent.h"
#include "Camera/WSFBattlePawn.h"
#include "Components/InputComponent.h"
#include "Components/LightComponent.h"
#include "Engine/Canvas.h"
#include "Engine/DirectionalLight.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFDemoCampaignGameMode)

/**
 * @file WSFDemoCampaignGameMode.cpp
 * @brief 战略地图、城建内政、单局战斗与战报回写的独立可玩样例。默认关卡与项目配置保持不变。
 */

namespace WSFCampaignDemo
{
	/** 两个镜头共用曝光基准，防止空关卡黑色背景占比变化导致地表和标记过曝。 */
	static void ConfigureCamera(AActor& Actor)
	{
		if (auto* Camera = Actor.FindComponentByClass<UCameraComponent>())
		{
			auto& Settings = Camera->PostProcessSettings;
			Settings.bOverride_AutoExposureMethod = true;
			Settings.AutoExposureMethod = AEM_Manual;
			Settings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
			Settings.AutoExposureApplyPhysicalCameraExposure = false;
			Settings.bOverride_AutoExposureBias = true;
			Settings.AutoExposureBias = 0;
		}
	}

	static const FString Slot(TEXT("WarSim_Campaign_Demo"));
	static const FName Troop(TEXT("DemoInfantry"));
}

AWSFDemoCampaignGameMode::AWSFDemoCampaignGameMode()
{
	DefaultPawnClass = AWSFDemoCampaignPawn::StaticClass();
	HUDClass = AWSFDemoCampaignHUD::StaticClass();
}

void AWSFDemoCampaignGameMode::StartPlay()
{
	// 空关卡补光。已有方向光时保留关卡的照明选择。
	UWorld* World = GetWorld();
	if (!TActorIterator<ADirectionalLight>(World))
	{
		auto* Light = World->SpawnActor<ADirectionalLight>(FVector(0, 0, 3000), FRotator(-55, -30, 0));
		if (Light)
		{
			Light->GetLightComponent()->SetMobility(EComponentMobility::Movable);
			Light->GetLightComponent()->SetIntensity(5.0f);
		}
	}
	Super::StartPlay();
}

FWSFCampaignState AWSFDemoCampaignPawn::MakeScenario()
{
	FWSFCampaignState State;
	State.Clock.PhasesPerDay = 12;
	State.Clock.PhaseOfDay = 6;
	State.Clock.SecondsPerPhase = 3.0f;
	State.BattleExperience = 20;
	State.ExperiencePerLevel = 100;
	const FVector2f Positions[] = { {-850, 0}, {-370, -300}, {-200, 330}, {250, -180}, {850, 0} };
	for (int32 Index = 0; Index < UE_ARRAY_COUNT(Positions); ++Index)
	{
		FWSFGraphNode Node;
		Node.NodeId = FWSFGraphNodeId(Index);
		Node.MapPos2D = Positions[Index];
		Node.OwnerGroupId = Index < 2 ? 1 : Index == 4 ? 2 : INDEX_NONE;
		State.Graph.AddOrUpdateNode(Node);
		auto& City = State.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId(Index);
		City.Grid.Initialize(12, 8);
		City.Grid.SetCellTerrainMask(1, 2, static_cast<uint8>(EWSFGridTerrainMask::Blocked));
		City.Materials = 120;
		City.Grain = 40;
	}
	for (const FIntPoint Pair : { FIntPoint(0, 1), FIntPoint(0, 2), FIntPoint(1, 3), FIntPoint(2, 3),
		FIntPoint(2, 4), FIntPoint(3, 4) })
	{
		FWSFGraphEdge Edge;
		Edge.EdgeId = State.Graph.GetEdges().Num();
		Edge.NodeA = FWSFGraphNodeId(Pair.X);
		Edge.NodeB = FWSFGraphNodeId(Pair.Y);
		State.Graph.AddOrUpdateEdge(Edge);
	}
	for (int32 Side : { 1, 2 })
	{
		auto& Army = State.Armies.AddDefaulted_GetRef();
		Army.Id = FWSFArmyId(Side);
		Army.Faction = FWSFFactionId(Side);
		Army.Station = FWSFSettlementId(Side == 1 ? 0 : 4);
		Army.Speed = 150;
		Army.Soldiers = 60;
		Army.TroopRow = WSFCampaignDemo::Troop;
		Army.Grain = 15;
		Army.GrainCapacity = 30;
		Army.bAutoMarch = Side == 2;
	}
	return State;
}

void AWSFDemoCampaignPawn::BeginPlay()
{
	Super::BeginPlay();
	WSFCampaignDemo::ConfigureCamera(*this);
	FWSFConstructionSpec Farm;
	Farm.Type = TEXT("农田");
	Farm.Size = FIntPoint(2, 1);
	Farm.Cost = 15;
	Farm.Grain = 3;
	Farm.NeighborBonus = 1;
	Blueprints.Add(Farm);
	FWSFConstructionSpec Workshop;
	Workshop.Type = TEXT("工坊");
	Workshop.Size = FIntPoint(2, 2);
	Workshop.Cost = 25;
	Workshop.Phases = 2;
	Workshop.Materials = 5;
	Blueprints.Add(Workshop);
	OnEncounter.AddUObject(this, &AWSFDemoCampaignPawn::OpenBattle);
	InitializeCampaign(MakeScenario(), FWSFFactionId(1));
}

void AWSFDemoCampaignPawn::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::F6, IE_Pressed, this, &AWSFDemoCampaignPawn::SaveSlot);
	Input->BindKey(EKeys::F7, IE_Pressed, this, &AWSFDemoCampaignPawn::LoadSlot);
	Input->BindKey(EKeys::One, IE_Pressed, this, &AWSFDemoCampaignPawn::AdvanceOrder);
	Input->BindKey(EKeys::Two, IE_Pressed, this, &AWSFDemoCampaignPawn::HoldOrder);
	Input->BindKey(EKeys::Three, IE_Pressed, this, &AWSFDemoCampaignPawn::ToggleSpeed);
}

void AWSFDemoCampaignPawn::SaveSlot()
{
	if (!IsInBattle())
	{
		TArray<uint8> Bytes;
		Notice = GetSimulation().Save(Bytes) && UGameplayStatics::SaveDataToSlot(Bytes, WSFCampaignDemo::Slot, 0)
			? TEXT("已保存战略进度") : TEXT("保存失败");
	}
}

void AWSFDemoCampaignPawn::LoadSlot()
{
	if (!IsInBattle())
	{
		TArray<uint8> Bytes;
		Notice = UGameplayStatics::LoadDataFromSlot(Bytes, WSFCampaignDemo::Slot, 0) && RestoreCampaign(Bytes)
			? TEXT("已读取战略进度") : TEXT("没有可用存档");
	}
}

void AWSFDemoCampaignPawn::OpenBattle(int64 Serial)
{
	UWorld* World = GetWorld();
	auto* Subsystem = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	FWSFBattleInitContext Context;
	FWSFBattleField25D Field;
	Field.Initialize(48, 32, 100.0f, FVector2f(-2400, -1600));
	if (!Subsystem || !GetSimulation().PrepareBattle(Context)
		|| !Subsystem->StartNewBattleSession(Context, Field, {{WSFCampaignDemo::Troop, FWSFTroopTableRow()}}, {})
		|| !Subsystem->BeginCombatPhase())
	{
		Notice = TEXT("战场初始化失败，战略时钟保持冻结");
		return;
	}
	ActiveSerial = Serial;
	Subsystem->OnBattleFinished.AddUObject(this, &AWSFDemoCampaignPawn::FinishBattle);
	SetActorHiddenInGame(true);
	Presentation.Add(World->SpawnActor<AWSFDynamicBattleTerrainActor>());
	Presentation.Add(World->SpawnActor<AWSFBattleCrowdRendererActor>());
	auto* View = World->SpawnActor<AWSFBattlePawn>();
	if (View)
	{
		Presentation.Add(View);
		WSFCampaignDemo::ConfigureCamera(*View);
		View->FocusWorldPosition2D(FVector2f::ZeroVector, true);
		if (auto* PC = Cast<APlayerController>(GetController()))
		{
			PC->SetViewTarget(View);
		}
	}
}

void AWSFDemoCampaignPawn::AdvanceOrder()
{
	if (IsInBattle())
	{
		GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>()->GetSimulation().IssueMacroCommand(
			GetPlayerFaction(), EWSFMacroCommandType::AllOutCharge);
	}
}

void AWSFDemoCampaignPawn::HoldOrder()
{
	if (IsInBattle())
	{
		GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>()->GetSimulation().IssueMacroCommand(
			GetPlayerFaction(), EWSFMacroCommandType::HoldAndBrace);
	}
}

void AWSFDemoCampaignPawn::ToggleSpeed()
{
	if (IsInBattle())
	{
		auto* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
		Subsystem->SetBattleTimeScale(Subsystem->GetUserBattleTimeScale() > 1.0f ? 1.0f : 4.0f);
	}
}

void AWSFDemoCampaignPawn::ClearPresentation()
{
	if (auto* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->OnBattleFinished.RemoveAll(this);
	}
	for (auto& Actor : Presentation)
	{
		if (IsValid(Actor))
		{
			Actor->Destroy();
		}
	}
	Presentation.Reset();
	ActiveSerial = 0;
}

void AWSFDemoCampaignPawn::FinishBattle(const FWSFBattleResult& Result)
{
	if (!SubmitBattle(ActiveSerial, Result))
	{
		Notice = TEXT("战报不匹配，战略进度保持原状");
		return;
	}
	Notice = !Result.WinnerFactionId.IsValid() ? TEXT("双方撤军")
		: Result.WinnerFactionId == GetPlayerFaction() ? TEXT("战斗胜利") : TEXT("战斗失利");
	if (auto* PC = Cast<APlayerController>(GetController()))
	{
		PC->SetViewTarget(this);
	}
	ClearPresentation();
	SetActorHiddenInGame(false);
}

void AWSFDemoCampaignPawn::EndPlay(const EEndPlayReason::Type Reason)
{
	ClearPresentation();
	Super::EndPlay(Reason);
}

void AWSFDemoCampaignHUD::DrawHUD()
{
	Super::DrawHUD();
	const auto* Map = PlayerOwner ? Cast<AWSFDemoCampaignPawn>(PlayerOwner->GetPawn()) : nullptr;
	if (!Map || !Canvas)
	{
		return;
	}
	const bool bBattle = Map->IsInBattle();
	const bool bCity = Map->GetOpenCity().IsValid();
	const FString Hint = bBattle ? TEXT("1 冲锋    2 结阵    3 切换四倍速    战斗结束后自动返回")
		: bCity ? TEXT("左键建造    右键拆除    Tab 切换建筑    R 旋转    退格键返回地图")
		: TEXT("左键选军或进入己城    右键行军    WASD 平移    滚轮缩放    空格暂停    F6 存档    F7 读档");
	DrawRect(FLinearColor(0.01f, 0.018f, 0.03f, 0.88f), 12, 12, Canvas->SizeX - 24, 74);
	DrawText(bBattle ? TEXT("遭遇战") : Map->GetStatus() + TEXT("    ") + Map->GetNotice(),
		FLinearColor(1, 0.8f, 0.4f), 28, 20, GEngine->GetMediumFont(), 1.25f);
	DrawText(Hint, FLinearColor::White, 28, 50, GEngine->GetMediumFont(), 1.1f);
}

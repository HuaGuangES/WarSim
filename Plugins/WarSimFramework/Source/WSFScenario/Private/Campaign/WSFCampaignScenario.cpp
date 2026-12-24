// Copyright WarSim Team. All Rights Reserved.

#include "Campaign/WSFCampaignScenario.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Components/InputComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/HUD.h"
#include "GameFramework/PlayerController.h"
#include "TimerManager.h"
#include "WSFScenarioModule.h"

AWSFCampaignScenario::AWSFCampaignScenario()
{
	AutoPossessPlayer = EAutoReceiveInput::Player0;
}

bool AWSFCampaignScenario::LoadOpening()
{
	FWSFCampaignState Initial;
	Initial.Clock.SecondsPerPhase = Settings.SecondsPerPhase;
	Initial.Clock.SetPaused(Settings.bStartPaused);
	for (const auto& Site : Settings.Settlements)
	{
		// AddOrUpdate 会覆盖同号记录，必须在写图前截住重复配置。
		if (!Site.Node.NodeId.IsValid() || Initial.Graph.FindNode(Site.Node.NodeId))
		{
			return false;
		}
		Initial.Graph.AddOrUpdateNode(Site.Node);
		auto& City = Initial.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId::FromGraphNodeId(Site.Node.NodeId);
		City.Grid.Initialize(Site.GridSize.X, Site.GridSize.Y);
		City.Grain = Site.Grain;
	}
	for (const auto& Road : Settings.Roads)
	{
		if (Initial.Graph.FindEdge(Road.EdgeId) || !Initial.Graph.FindNode(Road.NodeA)
			|| !Initial.Graph.FindNode(Road.NodeB) || Road.NodeA == Road.NodeB || Road.EdgeId < 0)
		{
			return false;
		}
		Initial.Graph.AddOrUpdateEdge(Road);
	}
	// 其余引用、通行代价、军粮和编制交给正式初始化校验。失败时旧场景不变。
	Initial.Armies = Settings.Armies;
	if (Initial.Cities.IsEmpty() || !InitializeCampaign(MoveTemp(Initial), Settings.Player))
	{
		return false;
	}
	Names.Reset();
	for (const auto& Site : Settings.Settlements)
	{
		if (!Site.Label.IsEmpty())
		{
			Names.Add(FWSFSettlementId::FromGraphNodeId(Site.Node.NodeId), Site.Label);
		}
	}
	return true;
}

void AWSFCampaignScenario::RestartOpening()
{
	if (!LoadOpening())
	{
		UE_LOG(LogWSFScenario, Error, TEXT("战略初态无效，请检查据点、道路及军团配置 %s"), *GetPathName());
	}
}

void AWSFCampaignScenario::BeginPlay()
{
	Super::BeginPlay();
	RestartOpening();
	AHUD::OnHUDPostRender.AddUObject(this, &AWSFCampaignScenario::DrawStatus);
	// 等同一关卡中的自动相机完成注册，仅在本地玩家持有该入口时交还交互镜头。
	GetWorldTimerManager().SetTimerForNextTick(FTimerDelegate::CreateWeakLambda(this, [this]()
	{
		auto* PC = Cast<APlayerController>(GetController());
		auto* Camera = PC ? Cast<ACameraActor>(PC->GetViewTarget()) : nullptr;
		if (PC && PC->IsLocalController() && Camera && Camera->GetClass() == ACameraActor::StaticClass()
			&& Camera->GetAutoActivatePlayerIndex() == 0)
		{
			// 延续关卡镜头的曝光与色彩设置，缩放时地图及道路不随画面平均亮度跳变。
			if (auto* View = FindComponentByClass<UCameraComponent>())
			{
				View->PostProcessSettings = Camera->GetCameraComponent()->PostProcessSettings;
			}
			PC->SetViewTarget(this);
		}
	}));
}

void AWSFCampaignScenario::EndPlay(const EEndPlayReason::Type Reason)
{
	AHUD::OnHUDPostRender.RemoveAll(this);
	Super::EndPlay(Reason);
}

void AWSFCampaignScenario::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::Home, IE_Pressed, this, &AWSFCampaignScenario::RestartOpening);
}

FString AWSFCampaignScenario::SettlementName(FWSFSettlementId Id) const
{
	if (const auto* Name = Names.Find(Id))
	{
		return *Name;
	}
	return FString::Printf(TEXT("据点 %d"), Id.Value);
}

void AWSFCampaignScenario::DrawStatus(AHUD* HUD, UCanvas* Canvas)
{
	auto* PC = Cast<APlayerController>(GetController());
	if (!PC || !HUD || HUD->GetOwningPlayerController() != PC || !Canvas || !GEngine)
	{
		return;
	}
	const auto& Sim = GetSimulation();
	const auto& State = Sim.GetState();
	const float W = Canvas->ClipX;
	const float H = Canvas->ClipY;
	const float S = FMath::Clamp(FMath::Min(W / 1280.f, H / 720.f), 0.65f, 2.f);
	const FLinearColor Ink(0.009f, 0.025f, 0.042f, 0.94f);
	const FLinearColor Gold(1.f, 0.73f, 0.26f);
	const FLinearColor Sky(0.28f, 0.84f, 1.f);
	const FLinearColor Red(1.f, 0.39f, 0.25f);
	auto* Font = GEngine->GetMediumFont();
	auto Label = [&](const FString& Text, float X, float Y, FLinearColor Color, float Scale = 1.f)
	{
		HUD->DrawText(Text, Color, X, Y, Font, Scale * S);
	};
	const bool bContact = Sim.HasEncounter();
	const auto* Army = Sim.FindArmy(bContact ? State.Encounter.Left : GetSelectedArmy());
	// 标签跟随投影。归属与库存必须取运行态，不能继续显示开局的所有者。
	if (!GetOpenCity().IsValid())
	{
		auto Pin = [&](FVector2f Pos, float Z, float Offset, const FString& Text, FLinearColor Tint)
		{
			FVector2D P;
			if (!PC->ProjectWorldLocationToScreen(GetActorTransform().TransformPosition(
				FVector(Pos.X, Pos.Y, Z)), P, true))
			{
				return;
			}
			float Width, Height;
			HUD->GetTextSize(Text, Width, Height, Font, S);
			const float X = P.X - Width / 2;
			const float Y = P.Y + Offset * S;
			HUD->DrawRect(Ink, X - 8*S, Y - 4*S, Width + 16*S, Height + 8*S);
			HUD->DrawRect(Tint, X - 8*S, Y - 4*S, 2*S, Height + 8*S);
			Label(Text, X, Y, Tint);
		};
		for (const auto& Road : State.Graph.GetEdges())
		{
			if (!FMath::IsNearlyEqual(Road.BaseCostMultiplier, 1.f))
			{
				const FString Cost = Road.BaseCostMultiplier > 0 ?
					FString::Printf(TEXT("× %.1f"), Road.BaseCostMultiplier) : TEXT("封路");
				Pin(RoadPoint(State.Graph, Road, .5f), 0, -7, Cost, Gold);
			}
		}
		for (const auto& City : State.Cities)
		{
			const auto* Node = State.Graph.FindNode(City.Id.ToGraphNodeId());
			if (!Node) { continue; }
			const FLinearColor Tint = Node->OwnerGroupId == INDEX_NONE ? FLinearColor::White :
				Node->OwnerGroupId == GetPlayerFaction().Value ? Sky : Red;
			Pin(Node->MapPos2D, 0, 18, FString::Printf(TEXT("%s   粮 %d"), *SettlementName(City.Id), City.Grain), Tint);
		}
		if (Army)
		{
			const FString Badge = bContact ? TEXT("接敌") :
				FString::Printf(TEXT("军团 %d   %d 人"), Army->Id.Value, Army->Soldiers);
			Pin(GetArmyPosition(*Army), 140, -26, Badge, Gold);
		}
	}
	HUD->DrawRect(Ink, 0, 0, W, 76*S);
	HUD->DrawRect(Ink, 0, H - 44*S, W, 44*S);
	const FString Status = bContact ? FString::Printf(TEXT("遭遇 #%lld    军团 %d 与 %d 接敌    时钟冻结"),
		State.Encounter.Serial, State.Encounter.Left.Value, State.Encounter.Right.Value) : GetStatus();
	Label(FString::Printf(TEXT("%s     /     已推进 %lld 段     %s"), *Settings.Title, State.Clock.TotalElapsedPhases,
		*Status), 22*S, 10*S, Gold, 1.1f);
	FString Detail = State.Clock.TotalElapsedPhases == 0 ? Settings.OpeningHint : TEXT("左键选中本方军团查看行军命令与补给");
	if (GetOpenCity().IsValid())
	{
		Detail = SettlementName(GetOpenCity()) + TEXT("     Backspace 返回战略地图");
	}
	else if (Army)
	{
		Detail = Army->Next.IsValid() ? FString::Printf(TEXT("路段 %d    %s → %s    %.0f%%"), Army->EdgeId,
			*SettlementName(Army->Station), *SettlementName(Army->Next), Army->Progress * 100.f)
			: TEXT("驻扎    ") + SettlementName(Army->Station);
		if (bContact)
		{
			Detail += FString::Printf(TEXT("      军团 %d 剩余军粮 %d"), Army->Id.Value, Army->Grain);
		}
		else if (Army->Destination.IsValid())
		{
			Detail += FString::Printf(TEXT("      目标  %s      每时段耗粮 %d    %s"), *SettlementName(Army->Destination),
				Army->Rations, !Army->bSupplied ? TEXT("断粮减速") :
				Army->Next.IsValid() ? TEXT("到达据点后可改令") : TEXT("已受令"));
		}
		else if (!Army->Next.IsValid())
		{
			Detail += TEXT("      右键目标据点下令");
		}
	}
	Label(Detail, 22*S, 42*S, FLinearColor::White);
	Label(bContact ? TEXT("遭遇已记录    Home 重新开始") :
		TEXT("左键 选军     右键 据点下令     空格 暂停 / 继续     WASD 平移     滚轮 缩放     Home 重开"),
		22*S, H - 32*S, Sky);
}

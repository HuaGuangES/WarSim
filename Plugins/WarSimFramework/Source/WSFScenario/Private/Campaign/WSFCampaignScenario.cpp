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
#include "SceneView.h"
#include "WSFScenarioModule.h"
#include "WSFBattleWorldSubsystem.h"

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
		City.Materials = Site.Materials;
		for (const FIntPoint Cell : Site.BlockedCells)
		{
			if (!City.Grid.IsValidCell(Cell.X, Cell.Y)) { return false; }
			City.Grid.SetCellTerrainMask(Cell.X, Cell.Y, static_cast<uint8>(EWSFGridTerrainMask::Blocked));
		}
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
	Initial.BattleExperience = Settings.BattleExperience;
	if (Settings.StartingCity.IsValid())
	{
		const auto* Node = Initial.Graph.FindNode(Settings.StartingCity.ToGraphNodeId());
		// 先验证初始视角，避免重开失败后覆盖原有会话。直接进城不接受开局即接敌的剧本。
		if (!Node || Node->OwnerGroupId != Settings.Player.Value) { return false; }
		if (!Initial.Armies.IsEmpty())
		{
			FWSFCampaignSimulation Check;
			if (!Check.Initialize(Initial) || Check.HasEncounter()) { return false; }
		}
	}
	if (Initial.Cities.IsEmpty() || !InitializeCampaign(MoveTemp(Initial), Settings.Player))
	{
		return false;
	}
	ConfigureCityLabels();
	return !Settings.StartingCity.IsValid() || EnterCity(Settings.StartingCity);
}

void AWSFCampaignScenario::ConfigureCityLabels()
{
	Names.Reset();
	if (!Settings.Plans.IsEmpty()) { Blueprints = Settings.Plans; }
	PreviewPhase = INDEX_NONE;
	Notice.Reset();
	for (const auto& Site : Settings.Settlements)
	{
		if (!Site.Label.IsEmpty())
		{
			Names.Add(FWSFSettlementId::FromGraphNodeId(Site.Node.NodeId), Site.Label);
		}
	}
}

void AWSFCampaignScenario::RestartOpening()
{
	if (bLeaving) { return; }
	if (Settings.bEncounterStage) { CancelEncounter(); return; }
	if (BattleRevision) { CloseEncounter(); }
	if (!LoadOpening())
	{
		UE_LOG(LogWSFScenario, Error, TEXT("战略初态无效，请检查据点、道路及军团配置 %s"), *GetPathName());
	}
}

void AWSFCampaignScenario::BeginPlay()
{
	Super::BeginPlay();
	if (!ResumeJourney() && !Settings.bEncounterStage) { RestartOpening(); }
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
			if (!BattleRevision) { PC->SetViewTarget(this); }
		}
	}));
}

void AWSFCampaignScenario::EndPlay(const EEndPlayReason::Type Reason)
{
	if (GEngine && TravelFailure.IsValid()) { GEngine->OnTravelFailure().Remove(TravelFailure); }
	CloseEncounter();
	AHUD::OnHUDPostRender.RemoveAll(this);
	Super::EndPlay(Reason);
}

void AWSFCampaignScenario::SetupPlayerInputComponent(UInputComponent* Input)
{
	Super::SetupPlayerInputComponent(Input);
	Input->BindKey(EKeys::End, IE_Pressed, this, &AWSFCampaignScenario::CancelEncounter);
	Input->BindKey(EKeys::Enter, IE_Pressed, this, &AWSFCampaignScenario::ConfirmEncounter);
	Input->BindKey(EKeys::N, IE_Pressed, this, &AWSFCampaignScenario::NextDetachment);
	Input->BindKey(EKeys::Up, IE_Pressed, this, &AWSFCampaignScenario::DeployNorth);
	Input->BindKey(EKeys::Down, IE_Pressed, this, &AWSFCampaignScenario::DeploySouth);
	Input->BindKey(EKeys::One, IE_Pressed, this, &AWSFCampaignScenario::AdvanceOrder);
	Input->BindKey(EKeys::Two, IE_Pressed, this, &AWSFCampaignScenario::HoldOrder);
	Input->BindKey(EKeys::Three, IE_Pressed, this, &AWSFCampaignScenario::ChangeSpeed);
	Input->BindKey(EKeys::Home, IE_Pressed, this, &AWSFCampaignScenario::RestartOpening);
	Input->BindKey(EKeys::Period, IE_Pressed, this, &AWSFCampaignScenario::SingleStep);
	Input->BindKey(EKeys::B, IE_Pressed, this, &AWSFCampaignScenario::ToggleRoad);
	Input->BindKey(EKeys::O, IE_Pressed, this, &AWSFCampaignScenario::CycleOwner);
	Input->BindKey(EKeys::F6, IE_Pressed, this, &AWSFCampaignScenario::SaveCheckpoint);
	Input->BindKey(EKeys::F7, IE_Pressed, this, &AWSFCampaignScenario::LoadCheckpoint);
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
	if (auto* Battle = OwnedBattle())
	{
		const auto& Tactical = Battle->GetSimulation();
		const auto& Teams = Tactical.GetSquads();
		const float Scale = FMath::Clamp(Canvas->ClipX / 1280.f, .65f, 2.f);
		HUD->DrawRect(FLinearColor(.009f,.025f,.042f,.94f), 0, 0, Canvas->ClipX, 76*Scale);
		if (!Teams.IsEmpty())
		{
			// 编制和兵力按所属阵营汇总，费用仅随军团数增长。
			int32 Alive[2] = {}, Counts[2] = {};
			for (const auto& Team : Teams)
			{
				const int32 Side = Team.FactionId == Teams[0].FactionId ? 0 : 1;
				Alive[Side] += Team.AliveCount;
				Counts[Side] += Team.InitialCount;
			}
			HUD->DrawText(FString::Printf(TEXT("遭遇 #%lld    战略冻结于第 %lld 段    左军 %d / %d    右军 %d / %d    %.0fx"),
				EncounterSerial, GetSimulation().GetState().Clock.TotalElapsedPhases, Alive[0], Counts[0],
				Alive[1], Counts[1], Battle->GetUserBattleTimeScale()),
				FLinearColor(1,.73f,.26f), 22*Scale, 12*Scale, GEngine->GetMediumFont(), Scale);
		}
		if (!Notice.IsEmpty() && GetWorld()->GetTimeSeconds() < NoticeUntil)
		{
			HUD->DrawText(Notice, FLinearColor::Yellow, 22*Scale, 80*Scale, GEngine->GetMediumFont(), Scale);
		}
		HUD->DrawText(Tactical.GetPhase() == EWSFBattlePhase::PreBattleDeployment
			? FString::Printf(TEXT("布阵    本方军团 #%d    N 切换    ↑ / ↓ 移动    Enter 开战    End 取消返回"), PlayerSquad.Value)
			: TEXT("1 冲锋    2 结阵    3 切换四倍速    结算后返回    End 取消返回"),
			FLinearColor::White, 22*Scale, 43*Scale, GEngine->GetMediumFont(), Scale);
		return;
	}
	const auto& Sim = GetSimulation();
	if (const auto* City = Sim.FindCity(GetOpenCity()))
	{
		DrawCityStatus(HUD, Canvas, *City);
		return;
	}
#if WITH_DEV_AUTOMATION_TESTS
	const double DrawStart = FPlatformTime::Seconds();
#endif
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
		const auto DrawPin = [&](const FMapPin& Item)
		{
			const auto Corner = Item.Box.Min;
			const auto Size = Item.Box.GetSize();
			HUD->DrawRect(Ink, Corner.X, Corner.Y, Size.X, Size.Y);
			HUD->DrawRect(Item.Tint, Corner.X, Corner.Y, 2*S, Size.Y);
			Label(Item.Text, Corner.X + 8*S, Corner.Y + 4*S, Item.Tint);
		};
		const auto Pin = [&](FVector2f Pos, float Z, float Offset, const FString& Text, FLinearColor Tint, bool bMoving = false)
		{
			const FVector P = Canvas->Project(GetActorTransform().TransformPosition(FVector(Pos.X, Pos.Y, Z)), false);
			if (P.Z <= 0 || P.X < 0 || P.X > W || P.Y < 0 || P.Y > H) { return; }
			float Width, Height;
			HUD->GetTextSize(Text, Width, Height, Font, S);
			const FVector2f Min(P.X - Width / 2 - 8*S, P.Y + (Offset - 4)*S);
			const FBox2f Box(Min, Min + FVector2f(Width + 16*S, Height + 8*S));
			if (Box.Min.X < 0 || Box.Max.X > W || Box.Min.Y < 99*S || Box.Max.Y > H - 44*S) { return; }
			if (bMoving) { DrawPin({Box, Text, Tint}); return; }
			if (!Pins.ContainsByPredicate([&](const auto& Other) { return Other.Box.Intersect(Box); }))
			{
				Pins.Add(FMapPin{Box, Text, Tint});
			}
		};
		const auto Projection = Canvas->SceneView ? Canvas->SceneView->ViewMatrices.GetWorldToClip() : FMatrix::Identity;
		if (PinRevision != GetMapRevision() || PinProjection != Projection || PinSize != FVector2f(W, H)
			|| !PinTransform.Equals(GetActorTransform()))
		{
			PinRevision = GetMapRevision();
#if WITH_DEV_AUTOMATION_TESTS
			++LayoutPasses;
#endif
			PinProjection = Projection;
			PinSize = FVector2f(W, H);
			PinTransform = GetActorTransform();
			Pins.Reset();
			// 先保留据点读数，再使用剩余空间显示非默认倍率。限制密集图的字体测量和绘制量。
			constexpr int32 MaxPins = 64;
			for (const auto& City : State.Cities)
			{
				if (Pins.Num() >= MaxPins) { break; }
				const auto* Node = State.Graph.FindNode(City.Id.ToGraphNodeId());
				if (!Node) { continue; }
				const FLinearColor Tint = Node->OwnerGroupId == INDEX_NONE ? FLinearColor::White :
					Node->OwnerGroupId == GetPlayerFaction().Value ? Sky : Red;
				Pin(Node->MapPos2D, 0, 18, FString::Printf(TEXT("%s   粮 %d"), *SettlementName(City.Id), City.Grain), Tint);
			}
			for (const auto& Road : State.Graph.GetEdges())
			{
				if (Pins.Num() >= MaxPins) { break; }
				if (FMath::IsNearlyEqual(Road.BaseCostMultiplier, 1.f)) { continue; }
				const FString Cost = Road.BaseCostMultiplier > KINDA_SMALL_NUMBER ?
					FString::Printf(TEXT("× %.1f"), Road.BaseCostMultiplier) : TEXT("封路");
				Pin(RoadPoint(State.Graph, Road, .5f), 0, -7, Cost, Gold);
			}
		}
		for (const auto& Item : Pins) { DrawPin(Item); }
		if (Army)
		{
			const FString Badge = bContact ? TEXT("接敌") :
				FString::Printf(TEXT("军团 %d   %d 人"), Army->Id.Value, Army->Soldiers);
			Pin(GetArmyPosition(*Army), 140, -26, Badge, Gold, true);
		}
	}
	HUD->DrawRect(Ink, 0, 0, W, 99*S);
	HUD->DrawRect(Ink, 0, H - 44*S, W, 44*S);
	const FString Status = bContact ? FString::Printf(TEXT("遭遇 #%lld    军团 %d 与 %d 接敌    时钟冻结"),
		State.Encounter.Serial, State.Encounter.Left.Value, State.Encounter.Right.Value) : GetStatus();
	Label(FString::Printf(TEXT("%s     /     已推进 %lld 段     %s"), *Settings.Title, State.Clock.TotalElapsedPhases,
		*Status), 22*S, 10*S, Gold, 1.1f);
	FString Detail = State.Clock.TotalElapsedPhases == 0 ? Settings.OpeningHint : TEXT("左键选中本方军团查看行军命令与补给");
	if (Army)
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
	FString Report;
	if (Army && !GetOpenCity().IsValid())
	{
		const auto* Receipt = Sim.GetSupply(Army->Id);
		Report = Receipt ? FString::Printf(TEXT("本段补给  %s +%d      "), *SettlementName(Receipt->Source), Receipt->Amount)
			: TEXT("本段无补给记录      ");
		if (!bContact && Army->Destination.IsValid()) { Report += RouteText(*Army); }
	}
	if (GetWorld()->GetTimeSeconds() < NoticeUntil) { Report = Notice + TEXT("      ") + Report; }
	Label(Report, 22*S, 69*S, Sky);
	Label(bContact ? (Settings.EncounterTroops.IsNull() ? TEXT("接敌冻结    F7 读回试验存档    Home 重新开始")
		: TEXT("接敌冻结    Enter 进入布阵    F7 读回试验存档    Home 重新开始")) :
		TEXT("左键 选军    右键 下令    空格 暂停    . 单步    道路 B 开闭    据点 O 换旗    F6 存 / F7 读    Home 重开"),
		22*S, H - 32*S, Sky);
#if WITH_DEV_AUTOMATION_TESTS
	DrawSeconds += FPlatformTime::Seconds() - DrawStart;
	++DrawPasses;
#endif
}

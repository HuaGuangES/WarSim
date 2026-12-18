// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchSandbox.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/HUDHitBox.h"
#include "InputCoreTypes.h"
#include "Misc/ScopeExit.h"
#include "UI/WSFMarchReadout.h"
#include "UI/WSFMarchSandboxMode.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFSandboxModule.h"

/**
 * @file WSFMarchSandbox.cpp
 * @brief 行军实验的本地操作。按键与界面共用命令，不直接修改队伍位置、通行规则或仿真时钟。
 */
AWSFMarchSandboxMode::AWSFMarchSandboxMode()
{
	DefaultPawnClass = nullptr;
	PlayerControllerClass = AWSFMarchSandboxController::StaticClass();
	HUDClass = AWSFMarchSandboxHUD::StaticClass();
}

void AWSFMarchSandboxMode::StartPlay()
{
	Super::StartPlay();
	if (auto* Local = Cast<AWSFMarchSandboxController>(GetWorld()->GetFirstPlayerController()))
	{
		Local->StartExperiment();
	}
}

void AWSFMarchSandboxController::StartExperiment()
{
	if (!IsLocalPlayerController() || Scenario.IsValid())
	{
		return;
	}
	Scenario = AWSFBattleScenario::Find(this);
	if (!Scenario.IsValid())
	{
		UE_LOG(LogWSFSandbox, Error, TEXT("行军实验找不到唯一的战术场景入口"));
		return;
	}

	RecordInput(TEXT("开始实验"), 0, Scenario->IsReady());
	bShowMouseCursor = true;
	bEnableClickEvents = true;
	SetInputMode(FInputModeGameAndUI().SetHideCursorDuringCapture(false)
		.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock));
	bAutoManageActiveCameraTarget = false;
	for (TActorIterator<ACameraActor> It(GetWorld()); It; ++It)
	{
		if (It->GetAutoActivatePlayerIndex() == 0)
		{
			Camera = *It;
			break;
		}
	}
	// 普通空白地图只需放入场景入口。未指定镜头时提供俯视全景，仍允许作者调整相机角度。
	if (!Camera.IsValid())
	{
		Camera = GetWorld()->SpawnActor<ACameraActor>(FVector::ZeroVector, FRotator(-62, -90, 0));
		if (Camera.IsValid())
		{
			Camera->GetCameraComponent()->SetFieldOfView(26);
		}
	}
	if (Camera.IsValid())
	{
		SetViewTarget(Camera.Get());
		FitView();
	}
}

const FString& AWSFMarchSandboxController::GetFeedback() const
{
	const auto* Entry = Scenario.Get();
	return Entry && (LocalFeedback.IsEmpty() || Entry->LastMessage != LastSceneMessage)
		? Entry->LastMessage : LocalFeedback;
}

void AWSFMarchSandboxController::RecordInput(const FString& Command, int64 InputFrame, bool bAccepted)
{
	const auto* Entry = Scenario.Get();
	if (!Entry)
	{
		return;
	}
	LastSceneMessage = Entry->LastMessage;
	if (!Entry->IsReady())
	{
		UE_LOG(LogWSFSandbox, Display, TEXT("行军实验 | 帧 %lld | %s | 未就绪 | %s"), InputFrame, *Command, *LastSceneMessage);
		return;
	}

	// 参数重开会把逻辑帧归零。输入时刻与受理后的状态各记一次，避免在帧循环中输出日志。
	const WSFMarchSandbox::FReadout State(*Entry);
	const auto& Gates = Entry->GetGates();
	const auto& Costs = State.Navigation.Costs.PaletteTraversalCosts;
	const int32 Index = Entry->GetActivePreset()->CostPaletteIndex;
	const float Climb = State.Navigation.Body.MaxClimbHeightDelta;
	const float Slope = Climb < 0 ? -1.0f : FMath::RadiansToDegrees(FMath::Atan(Climb / State.Field.CellSize));
	// 结算后时钟可能仍未标记为暂停。保留日志字段顺序，按实际阶段记录，方便对照重放。
	const auto Phase = State.Battle.GetSimulation().GetPhase();
	const TCHAR* Status = Phase == EWSFBattlePhase::Settlement ? TEXT("结算")
		: State.Battle.IsBattlePaused() ? TEXT("暂停")
		: Phase == EWSFBattlePhase::Pursuit ? TEXT("追击")
		: Phase == EWSFBattlePhase::CombatActive ? TEXT("交战") : TEXT("行军");
	const auto Progress = Entry->GetMarchProgress(Entry->GetPrimarySquad());
	UE_LOG(LogWSFSandbox, Display,
		TEXT("行军实验 | %s | 种子 %d | 输入帧 %lld | %s | %s | 当前帧 %lld | %s %.1fx | %s | 编制 %d | 半径 %.0f | 坡度 %.1f | 门宽 %.0f | 地表 %.2f | 归一 %d | F3 %d | 路线 %d | 到达 %d/%d | 受阻 %d | %s"),
		*Entry->GetActivePreset()->GetName(), Entry->GetActivePreset()->RandomSeed, InputFrame, *Command, bAccepted ? TEXT("已受理") : TEXT("已拒绝"),
		State.Battle.GetStepAccumulator().CurrentTickIndex, Status,
		State.Battle.GetUserBattleTimeScale(), *Entry->GetTroopName().ToString(), WSFMarchSandbox::ActiveMemberCount(*Entry), State.Navigation.Body.Radius, Slope,
		Gates.IsEmpty() ? 0.0f : Gates[0].Width, Costs.IsValidIndex(Index) ? Costs[Index] : -1.0f, Entry->Options.bUniformCost,
		bFlow, Entry->Revision, Progress.Arrived, Progress.Total, Progress.Stranded, *GetFeedback());
}

void AWSFMarchSandboxController::ExecuteAction(WSFMarchSandbox::EAction Action, int32 Index)
{
	using WSFMarchSandbox::EAction;
	auto* Entry = Scenario.Get();
	const auto* Mode = GetWorld()->GetAuthGameMode<AWSFMarchSandboxMode>();
	if (!Entry || !Mode)
	{
		return;
	}
	static const TCHAR* const Commands[] = {
		TEXT("行军或暂停"), TEXT("单步"), TEXT("重置"), TEXT("切换兵种"), TEXT("调整半径"), TEXT("调整爬坡上限"),
		TEXT("调整门宽"), TEXT("调整地表代价"), TEXT("统一或还原代价"), TEXT("切换流场"), TEXT("切换倍速"),
		TEXT("选择兵种"), TEXT("开关门"), TEXT("减少人数"), TEXT("增加人数"), TEXT("恢复摆放人数"),
		TEXT("开关队伍调试"), TEXT("观察队员"), TEXT("变阵"),
		TEXT("卸任或任命领袖"), TEXT("轮换领袖"), TEXT("切换能力"), TEXT("切换跟拍"), TEXT("开战")
	};
	static_assert(UE_ARRAY_COUNT(Commands) == static_cast<int32>(EAction::Combat) + 1);
	const int32 Code = static_cast<int32>(Action);
	if (Code >= static_cast<int32>(UE_ARRAY_COUNT(Commands)))
	{
		return;
	}
	const int64 InputFrame = Entry->IsReady() ? Entry->GetBattle()->GetStepAccumulator().CurrentTickIndex : 0;
	FString Command = Commands[Code];
	if (Index != INDEX_NONE)
	{
		Command += FString::Printf(TEXT(" %d"), Index + 1);
	}
	bool bAccepted = false;
	LocalFeedback.Reset();
	ON_SCOPE_EXIT
	{
		RecordInput(Command, InputFrame, bAccepted);
	};

	auto Setup = Entry->Options;
	if (Action == EAction::Reset)
	{
		ResetView();
		bAccepted = Entry->RestartScenario(Setup);
		return;
	}
	if (!Entry->IsReady())
	{
		return;
	}

	auto* Battle = Entry->GetBattle();
	if (Action >= EAction::Inspect)
	{
		bAccepted = ExecuteTactic(Action, Index, *Entry);
		return;
	}
	const auto Phase = Battle->GetSimulation().GetPhase();
	if (Phase == EWSFBattlePhase::Settlement && (Action == EAction::March || Action == EAction::Step))
	{
		LocalFeedback = TEXT("战斗结束，请重置");
		return;
	}
	switch (Action)
	{
	case EAction::March:
		Battle->ToggleBattlePaused();
		LocalFeedback = Battle->IsBattlePaused() ? TEXT("已暂停，可单帧推进")
			: Phase == EWSFBattlePhase::PreBattleDeployment ? TEXT("行军中，右键可改目标") : TEXT("继续交战");
		bAccepted = true;
		return;
	case EAction::Step:
		bAccepted = Entry->StepOnce();
		return;
	case EAction::Speed:
	{
		const float Scale = Battle->GetUserBattleTimeScale();
		Battle->SetBattleTimeScale(Scale == 1.0f ? 2.0f : Scale == 2.0f ? 0.5f : 1.0f, false);
		LocalFeedback = FString::Printf(TEXT("仿真倍率 %.1f"), Battle->GetUserBattleTimeScale());
		bAccepted = true;
		return;
	}
	case EAction::ToggleGate:
	{
		const auto& Gates = Entry->GetGates();
		if (Gates.IsValidIndex(Index))
		{
			Command += FString::Printf(TEXT(" %s %s"), *Gates[Index].Key.ToString(), Gates[Index].bClosed ? TEXT("开") : TEXT("关"));
			bAccepted = Entry->SetGateClosed(Gates[Index].Key, !Gates[Index].bClosed);
		}
		else
		{
			LocalFeedback = TEXT("该位置没有活动门");
		}
		return;
	}
	case EAction::Flow:
		bFlow = !bFlow;
		bAccepted = true;
		return;
	case EAction::Troop:
	case EAction::ChooseTroop:
	{
		const auto Names = Entry->GetTroopNames();
		if (Action == EAction::Troop && !Names.IsEmpty())
		{
			Index = (Names.IndexOfByKey(Entry->GetTroopName()) + 1) % Names.Num();
		}
		if (!Names.IsValidIndex(Index))
		{
			return;
		}
		Setup.TroopRow = Names[Index];
		Command += TEXT(" ") + Names[Index].ToString();
		break;
	}
	case EAction::FewerMembers:
	case EAction::MoreMembers:
	case EAction::DefaultMembers:
	{
		const int32 Count = WSFMarchSandbox::ActiveMemberCount(*Entry);
		const int32 Step = IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift) ? 5 : 1;
		int32 Target = INDEX_NONE;
		if (Action != EAction::DefaultMembers)
		{
			Target = Action == EAction::MoreMembers ? Count + Step : FMath::Max(1, Count - Step);
			if (Count <= 0 || Target == Count)
			{
				LocalFeedback = TEXT("至少保留一名在场成员");
				return;
			}
			Command += FString::Printf(TEXT(" 至 %d 人"), Target);
		}
		bAccepted = Entry->SetPrimarySquadSize(Target);
		return;
	}
	case EAction::Radius:
		Setup.CollisionRadius = Setup.CollisionRadius >= 0 ? -1 : Mode->ComparisonRadius;
		break;
	case EAction::Slope:
		Setup.MaxSlopeDegrees = Setup.MaxSlopeDegrees >= 0 ? -1 : Mode->ComparisonSlope;
		break;
	case EAction::Narrow:
		if (Entry->GetGates().IsEmpty())
		{
			return;
		}
		Setup.GateWidth = Setup.GateWidth >= 0 ? -1 : Mode->ComparisonGateWidth;
		break;
	case EAction::Ground:
		Setup.bUniformCost = !Setup.bUniformCost;
		Setup.TerrainCost = Setup.bUniformCost ? 1.0f : -1.0f;
		break;
	case EAction::Cost:
		if (!Battle->GetSimulation().GetTerrainPalette().IsValidIndex(Entry->GetActivePreset()->CostPaletteIndex))
		{
			return;
		}
		Setup.TerrainCost = !Setup.bUniformCost && Setup.TerrainCost >= 0 ? -1 : Mode->ComparisonCost;
		Setup.bUniformCost = false;
		break;
	default:
		return;
	}

	// 改变兵种、半径、地表或门宽后从同一预设重新部署，场景负责整体验证与失败反馈。
	bAccepted = Entry->RestartScenario(Setup);
}

bool AWSFMarchSandboxController::ResolveCell(FVector2D Screen, FIntPoint& Cell)
{
	FVector2D Point;
	if (!Scenario.IsValid() || !Scenario->IsReady()
		|| !Scenario->PickGround(this, Screen, Point))
	{
		return false;
	}
	const auto& Field = Scenario->GetBattle()->GetSimulation().GetBattleField();
	Cell = Field.WorldToCell(FVector2f(Point));
	return Field.IsValidCell(Cell);
}

void AWSFMarchSandboxController::PickDestination(FVector2D Screen)
{
	FIntPoint Cell;
	if (ResolveCell(Screen, Cell))
	{
		const auto& Field = Scenario->GetBattle()->GetSimulation().GetBattleField();
		const FVector2D Goal(Field.CellToWorldCenter(Cell.X, Cell.Y));
		const int64 Frame = Scenario->GetBattle()->GetStepAccumulator().CurrentTickIndex;
		LocalFeedback.Reset();
		const uint64 Session = Scenario->GetBattle()->GetSessionRevision();
		const double Start = FPlatformTime::Seconds();
		const bool bAccepted = Scenario->RequestNearbyMarch(Scenario->GetPrimarySquad(), Goal);
		const double End = FPlatformTime::Seconds();
		ClickPosition = FVector2f(Goal);
		ClickSession = Session;
		bClickAccepted = bAccepted;
		ClickUntil = End + 0.65;
		UE_LOG(LogWSFSandbox, Display, TEXT("行军改令 | 帧 %lld | 耗时 %.2f ms"), Frame, (End - Start) * 1000.0);
		// 右键表示立即执行。拒绝、回调重开或切换战局时，不改变原有的暂停状态。
		if (bAccepted && Scenario.IsValid() && Scenario->IsReady() && Scenario->GetBattle()->GetSessionRevision() == Session)
		{
			Scenario->GetBattle()->SetBattlePaused(false);
		}
		RecordInput(FString::Printf(TEXT("指定目标格 (%d, %d)，坐标 (%.0f, %.0f)"), Cell.X, Cell.Y, Goal.X, Goal.Y), Frame, bAccepted);
	}
}

void AWSFMarchSandboxController::ResetView()
{
	bTracking = false;
	Zoom = 1.0f;
	Offset = FVector::ZeroVector;
	LastSize = FIntPoint::ZeroValue;
}

int32 AWSFMarchSandboxController::GetObservedMember() const
{
	if (ObservedMember == INDEX_NONE || !Scenario.IsValid() || !Scenario->IsReady()
		|| ObservedSession != Scenario->GetBattle()->GetSessionRevision())
	{
		return INDEX_NONE;
	}
	FWSFTacticalStatus Status;
	return Scenario->GetTacticalStatus(Scenario->GetPrimarySquad(), ObservedMember, Status) && Status.bAlive
		? ObservedMember : INDEX_NONE;
}

bool AWSFMarchSandboxController::IsSuppressed(FGameplayTag Capability) const
{
	return Scenario.IsValid() && Scenario->IsReady()
		&& CapabilitySession == Scenario->GetBattle()->GetSessionRevision() && Suppressed.Contains(Capability);
}

bool AWSFMarchSandboxController::ExecuteTactic(WSFMarchSandbox::EAction Action, int32 Index, AWSFBattleScenario& Entry)
{
	using namespace WSFMarchSandbox;
	const auto Id = Entry.GetPrimarySquad();
	const auto& Preset = *Entry.GetActivePreset();
	if (Action == EAction::Inspect)
	{
		bInspector = !bInspector;
		LastSize = FIntPoint::ZeroValue;
		return true;
	}
	if (Action == EAction::Observe)
	{
		FWSFTacticalStatus Status;
		if (!Entry.GetTacticalStatus(Id, Index, Status) || !Status.bAlive)
		{
			return false;
		}
		ObservedSession = Entry.GetBattle()->GetSessionRevision();
		ObservedMember = Index;
		return true;
	}
	if (Action == EAction::Focus)
	{
		if (bTracking)
		{
			ResetView();
		}
		else
		{
			bTracking = true;
			Zoom = 2.5f;
		}
		return true;
	}
	if (Action == EAction::Combat)
	{
		return Preset.TacticalContactDistance <= 0.0f && Entry.BeginCombat();
	}
	if (Action == EAction::Formation)
	{
		const auto& Choices = Preset.FormationChoices;
		const int32 Current = Choices.IndexOfByKey(Entry.GetFormationProfile(Id));
		if (Choices.IsEmpty())
		{
			return false;
		}
		const uint64 Session = Entry.GetBattle()->GetSessionRevision();
		const bool bContinue = Session == FormationSession && Current == PreviousFormation && Choices.IsValidIndex(FailedFormation);
		int32 Next = ((bContinue ? FailedFormation : Current) + 1) % Choices.Num();
		if (Next == Current)
		{
			Next = (Next + 1) % Choices.Num();
		}
		const bool bApplied = Entry.SetFormationProfile(Id, Choices[Next]);
		FormationSession = Session;
		PreviousFormation = Current;
		FailedFormation = bApplied ? INDEX_NONE : Next;
		return bApplied;
	}

	const FTacticalView View(Entry, GetObservedMember());
	const auto* Focus = View.Focus();
	if (!Focus)
	{
		LocalFeedback = TEXT("主军团没有可操作的在场成员");
		return false;
	}
	if (Action == EAction::ToggleLeader || Action == EAction::NextLeader)
	{
		const bool bAssigned = Focus->Leader == EWSFLeaderState::Active || Focus->Leader == EWSFLeaderState::Separated;
		return Entry.SetLeader(Id, Action == EAction::ToggleLeader && bAssigned ? INDEX_NONE : View.NextLeader());
	}
	if (Action != EAction::Capability)
	{
		return false;
	}

	// 快捷键选中第一个可切换的能力。顶部逐项按钮还支持同时观察多个禁用效果。
	const auto Choices = CombatCapabilities();
	if (Index == INDEX_NONE)
	{
		Index = Choices.IndexOfByPredicate([&](const FCapability& Item)
		{
			return IsSuppressed(Item.Tag) || Entry.IsCapabilityEnabled(Id, Focus->Member, Item.Tag);
		});
	}
	if (!Choices.IsValidIndex(Index))
	{
		LocalFeedback = TEXT("本成员没有可切换的内置战斗能力");
		return false;
	}
	const auto Ability = Choices[Index];
	const bool bRestore = IsSuppressed(Ability.Tag);
	const uint64 Session = Entry.GetBattle()->GetSessionRevision();
	if ((!bRestore && !Entry.IsCapabilityEnabled(Id, Focus->Member, Ability.Tag))
		|| !Entry.ChangeCapability(Id, INDEX_NONE, Ability.Tag, bRestore ? EWSFCapabilityChange::Enable : EWSFCapabilityChange::Disable))
	{
		return false;
	}
	if (Session != CapabilitySession)
	{
		CapabilitySession = Session;
		Suppressed.Reset();
	}
	if (bRestore)
	{
		Suppressed.Remove(Ability.Tag);
	}
	else
	{
		Suppressed.Add(Ability.Tag);
	}
	LocalFeedback = FString::Printf(TEXT("全队%s%s"), bRestore ? TEXT("解除实验禁用 · ") : TEXT("禁用 · "), Ability.Name);
	return true;
}

void AWSFMarchSandboxController::FitView(float DeltaSeconds)
{
	FIntPoint Size;
	GetViewportSize(Size.X, Size.Y);
	if (!Scenario.IsValid() || !Scenario->IsReady() || !Camera.IsValid() || Size.X <= 0 || Size.Y <= 0)
	{
		return;
	}
	const auto* Battle = Scenario->GetBattle();
	const auto& Field = Battle->GetSimulation().GetBattleField();
	// 平移只使用本地视口帧间隔。暂停、单步或调整战斗倍率时，仍可按相同速度查看场地。
	const FVector2D Input(
		int32(IsInputKeyDown(EKeys::D)) - int32(IsInputKeyDown(EKeys::A)),
		int32(IsInputKeyDown(EKeys::W)) - int32(IsInputKeyDown(EKeys::S)));
	const bool bPan = DeltaSeconds > 0.0f && !Input.IsZero();
	if (LastSession != Battle->GetSessionRevision())
	{
		// 使用场地的实际基面，防止高原地图的全景镜头钻入地下。只在场地装配时扫描格子。
		LastSession = Battle->GetSessionRevision();
		float Low = MAX_flt, High = -MAX_flt;
		for (const auto& Cell : Field.Cells)
		{
			Low = FMath::Min(Low, Cell.BaseHeight);
			High = FMath::Max(High, Cell.BaseHeight);
		}
		GroundBase = Low;
		GroundRange = static_cast<double>(High) - Low;
	}
	else if (!bTracking && !bPan && Size == LastSize)
	{
		return;
	}
	LastSize = Size;
	const FVector2f Extent(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize);
	const FVector2f Center = Field.Origin2D + Extent * 0.5f;
	if (bPan)
	{
		// 继承跟拍的当前位置和倍率。按屏幕右、上两轴投到水平面，斜行归一化，
		// 每秒跨过相同的画幅比例。限制观察中心在场内，避免长按后丢失整张地图。
		bTracking = false;
		const FVector Right = Camera->GetActorRightVector().GetSafeNormal2D();
		const FVector Forward = FVector::CrossProduct(Right, FVector::UpVector);
		const FVector2D Direction = Input.GetSafeNormal();
		const float Step = 0.4f * Extent.X * FMath::Min(DeltaSeconds, 0.1f) / Zoom;
		Offset += (Right * Direction.X + Forward * Direction.Y) * Step;
		Offset.X = FMath::Clamp(Offset.X, -0.5 * Extent.X, 0.5 * Extent.X);
		Offset.Y = FMath::Clamp(Offset.Y, -0.5 * Extent.Y, 0.5 * Extent.Y);
	}
	else if (bTracking)
	{
		// 每帧从本局重读中心，换帅或撤换兵种后不持有旧军团地址。全员离场后保留最后的镜头。
		const FWSFSquadId Id = Scenario->GetPrimarySquad();
		const auto* Group = Battle->GetSimulation().GetSquads().FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
		if (Group && Group->AliveCount > 0)
		{
			const FVector2f Point = Group->AnchorPos2D;
			Offset = FVector(Point.X - Center.X, Point.Y - Center.Y, Field.SampleGroundHeight(Point) - GroundBase);
		}
	}
	const float Aspect = static_cast<float>(Size.X) / Size.Y;
	// 右侧调试栏始终固定。先按剩余宽度容纳整张地图，再沿镜头横轴平移半个面板，
	// 使全景和跟拍的关注点都落在可操作区域中心，避免面板在玩家准备点选成员时换边。
	const float Reserved = bInspector && Scenario->GetBehaviorProfile(Scenario->GetPrimarySquad())
		? WSFMarchSandbox::InspectorWidth * WSFMarchSandbox::ViewScale(Size.X, Size.Y) / Size.X : 0.0f;
	const float Width = FMath::Max(Extent.X * 1.175f / (1.0f - Reserved), Extent.Y * 1.38f * Aspect);
	auto* Lens = Camera->GetCameraComponent();
	Lens->bOverrideAspectRatioAxisConstraint = true;
	Lens->SetAspectRatioAxisConstraint(EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV);
	const float HalfFov = FMath::DegreesToRadians(FMath::Clamp(Lens->FieldOfView * 0.5f, 1.0f, 85.0f));
	const double Distance = Width * 0.5 / Zoom / FMath::Tan(HalfFov);
	const FVector Focus(Center.X, Center.Y + Extent.Y * 0.0735f / Zoom,
		GroundBase + FMath::Max(0.0, GroundRange + Field.CellSize + Camera->GetActorForwardVector().Z * Distance));
	const FVector Shift = Camera->GetActorRightVector() * (Width * Reserved * 0.5f / Zoom);
	Camera->SetActorLocation(Focus + Offset + Shift - Camera->GetActorForwardVector() * Distance);
}

bool AWSFMarchSandboxController::InputKey(const FInputKeyEventArgs& Params)
{
	if (Params.Key == EKeys::RightMouseButton && (Params.Event == IE_Pressed || Params.Event == IE_DoubleClick)
		&& Scenario.IsValid() && Scenario->IsReady())
	{
		float X, Y;
		const auto* HUD = GetHUD();
		if (HUD && GetMousePosition(X, Y))
		{
			const FVector2D Screen(X, Y);
			const auto* Hit = HUD->GetHitBoxAtCoordinates(Screen, true);
			if (Hit && Hit->GetName() == TEXT("Field"))
			{
				PendingClick = Screen;
				PendingSession = Scenario->GetBattle()->GetSessionRevision();
			}
		}
	}
	return Super::InputKey(Params);
}

bool AWSFMarchSandboxController::GetClickFeedback(FVector2f& Point, bool& bAccepted) const
{
	if (!Scenario.IsValid() || !Scenario->IsReady() || FPlatformTime::Seconds() >= ClickUntil
		|| Scenario->GetBattle()->GetSessionRevision() != ClickSession)
	{
		return false;
	}
	Point = ClickPosition;
	bAccepted = bClickAccepted;
	return true;
}

void AWSFMarchSandboxController::PlayerTick(float DeltaSeconds)
{
	Super::PlayerTick(DeltaSeconds);
	if (!Scenario.IsValid())
	{
		return;
	}

	if (PendingClick.IsSet())
	{
		const FVector2D Screen = PendingClick.GetValue();
		PendingClick.Reset();
		if (Scenario->IsReady() && Scenario->GetBattle()->GetSessionRevision() == PendingSession)
		{
			PickDestination(Screen);
			if (!Scenario.IsValid())
			{
				return;
			}
		}
	}

	// 只记录明显慢帧，每秒最多一次。墙钟仅用于诊断，不参与仿真步长或军令裁决。
	if (DeltaSeconds >= 0.05f && Scenario->IsReady() && FPlatformTime::Seconds() - LastSlowFrame >= 1.0)
	{
		LastSlowFrame = FPlatformTime::Seconds();
		UE_LOG(LogWSFSandbox, Display, TEXT("行军慢帧 | 帧 %lld | 帧间隔 %.1f ms | 路线 %d"),
			Scenario->GetBattle()->GetStepAccumulator().CurrentTickIndex, DeltaSeconds * 1000.0f, Scenario->Revision);
	}

	// 以指针所在的地面格为缩放中心，退到全景后恢复原构图。镜头不参与逻辑推进。
	const bool bIn = WasInputKeyJustPressed(EKeys::MouseScrollUp);
	const bool bOut = WasInputKeyJustPressed(EKeys::MouseScrollDown);
	if (bIn || bOut)
	{
		bTracking = false;
		const float NextZoom = FMath::Clamp(Zoom * (bIn ? 1.35f : 1.0f / 1.35f), 1.0f, 4.0f);
		float X, Y;
		FIntPoint Cell;
		if (bIn && GetMousePosition(X, Y) && ResolveCell(FVector2D(X, Y), Cell))
		{
			const auto& Field = Scenario->GetBattle()->GetSimulation().GetBattleField();
			const FVector2f Point = Field.CellToWorldCenter(Cell.X, Cell.Y);
			const FVector2f Center = Field.Origin2D + FVector2f(Field.GridWidth, Field.GridHeight) * Field.CellSize * 0.5f;
			const FVector Focus(Point.X - Center.X, Point.Y - Center.Y, Field.SampleGroundHeight(Point) - GroundBase);
			Offset = FMath::Lerp(Offset, Focus, 1 - Zoom / NextZoom);
		}
		else if (bOut)
		{
			Offset *= (NextZoom - 1) / FMath::Max(Zoom - 1, 0.001f);
		}
		Zoom = NextZoom;
		LastSize = FIntPoint::ZeroValue;
	}
	FitView(DeltaSeconds);

	using WSFMarchSandbox::EAction;
	static const TPair<FKey, EAction> Bindings[] = {
		{ EKeys::SpaceBar, EAction::March }, { EKeys::N, EAction::Step }, { EKeys::R, EAction::Reset },
		{ EKeys::Hyphen, EAction::FewerMembers }, { EKeys::Equals, EAction::MoreMembers },
		{ EKeys::Subtract, EAction::FewerMembers }, { EKeys::Add, EAction::MoreMembers },
		{ EKeys::F3, EAction::Flow }, { EKeys::T, EAction::Troop }, { EKeys::B, EAction::Radius },
		{ EKeys::X, EAction::Slope }, { EKeys::E, EAction::Narrow }, { EKeys::C, EAction::Cost },
		{ EKeys::G, EAction::Ground }, { EKeys::V, EAction::Speed },
		{ EKeys::Q, EAction::Inspect }, { EKeys::F, EAction::Formation },
		{ EKeys::L, EAction::ToggleLeader }, { EKeys::K, EAction::NextLeader }, { EKeys::J, EAction::Capability },
		{ EKeys::H, EAction::Focus }, { EKeys::Enter, EAction::Combat }
	};
	for (const auto& Pair : Bindings)
	{
		if (WasInputKeyJustPressed(Pair.Key) && (Pair.Value != EAction::Combat
			|| (Scenario->IsReady() && Scenario->GetActivePreset()->TacticalContactDistance <= 0.0f)))
		{
			ExecuteAction(Pair.Value);
		}
	}

	// 数字键依照场景定义顺序控制前九扇门，更多活动门可通过场地标记逐个操作。
	static const FKey Keys[] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five,
		EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };
	for (int32 I = 0; I < UE_ARRAY_COUNT(Keys); ++I)
	{
		if (WasInputKeyJustPressed(Keys[I]))
		{
			ExecuteAction(EAction::ToggleGate, I);
		}
	}
}

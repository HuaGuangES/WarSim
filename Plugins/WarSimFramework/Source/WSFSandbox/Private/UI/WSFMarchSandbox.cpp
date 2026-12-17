// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchSandbox.h"

#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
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

bool AWSFMarchSandboxController::AwaitingDestination() const
{
	const auto* Entry = Scenario.Get();
	if (!Entry || !Entry->IsReady() || !Entry->GetActivePreset()->bPauseOnArrival || !Entry->GetBattle()->IsBattlePaused())
	{
		return false;
	}

	// 主军团先到时，其他军团仍应允许继续行军。空白场景没有下令也不等同于已经到达。
	bool bArrived = false;
	for (const auto& Squad : Entry->GetBattle()->GetSimulation().GetSquads())
	{
		const auto Status = Entry->GetMarchProgress(Squad.SquadId).Status;
		if (Status == EWSFMarchStatus::Marching || Status == EWSFMarchStatus::Blocked)
		{
			return false;
		}
		bArrived |= Status == EWSFMarchStatus::Arrived;
	}
	return bArrived;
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
	const auto Progress = Entry->GetMarchProgress(Entry->GetPrimarySquad());
	UE_LOG(LogWSFSandbox, Display,
		TEXT("行军实验 | %s | 种子 %d | 输入帧 %lld | %s | %s | 当前帧 %lld | %s %.1fx | %s | 半径 %.0f | 坡度 %.1f | 门宽 %.0f | 地表 %.2f | 归一 %d | F3 %d | 路线 %d | 到达 %d/%d | 受阻 %d | %s"),
		*Entry->GetActivePreset()->GetName(), Entry->GetActivePreset()->RandomSeed, InputFrame, *Command, bAccepted ? TEXT("已受理") : TEXT("已拒绝"),
		State.Battle.GetStepAccumulator().CurrentTickIndex, State.Battle.IsBattlePaused() ? TEXT("暂停") : TEXT("行军"),
		State.Battle.GetUserBattleTimeScale(), *Entry->GetTroopName().ToString(), State.Navigation.Body.Radius, Slope,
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
		TEXT("选择兵种"), TEXT("开关门")
	};
	static_assert(UE_ARRAY_COUNT(Commands) == static_cast<int32>(EAction::ToggleGate) + 1);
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
		Zoom = 1.0f;
		Offset = FVector::ZeroVector;
		LastSize = FIntPoint::ZeroValue;
		bAccepted = Entry->RestartScenario(Setup);
		return;
	}
	if (!Entry->IsReady())
	{
		return;
	}

	auto* Battle = Entry->GetBattle();
	if ((Action == EAction::March || Action == EAction::Step) && AwaitingDestination())
	{
		LocalFeedback = TEXT("已到达，请先选择新目标");
		return;
	}
	switch (Action)
	{
	case EAction::March:
		Battle->ToggleBattlePaused();
		LocalFeedback = Battle->IsBattlePaused() ? TEXT("已暂停，可单帧推进") : TEXT("行军中，点击场地可改目标");
		bAccepted = true;
		return;
	case EAction::Step:
		bAccepted = Entry->StepOnce();
		return;
	case EAction::Speed:
	{
		const float Scale = Battle->GetUserBattleTimeScale();
		Battle->SetBattleTimeScale(Scale == 1.0f ? 2.0f : Scale == 2.0f ? 0.5f : 1.0f, false);
		LocalFeedback = FString::Printf(TEXT("行军倍率 %.1f"), Battle->GetUserBattleTimeScale());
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

	// 改变半径、地表或门宽后从同一预设重新部署，场景负责整体验证与失败反馈。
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
		const bool bAccepted = Scenario->RequestMarch(Scenario->GetPrimarySquad(), Goal);
		RecordInput(FString::Printf(TEXT("指定目标格 (%d, %d)，坐标 (%.0f, %.0f)"), Cell.X, Cell.Y, Goal.X, Goal.Y), Frame, bAccepted);
	}
}

void AWSFMarchSandboxController::FitView()
{
	FIntPoint Size;
	GetViewportSize(Size.X, Size.Y);
	if (!Scenario.IsValid() || !Scenario->IsReady() || !Camera.IsValid() || Size.X <= 0 || Size.Y <= 0)
	{
		return;
	}
	const auto* Battle = Scenario->GetBattle();
	const auto& Field = Battle->GetSimulation().GetBattleField();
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
	else if (Size == LastSize)
	{
		return;
	}
	LastSize = Size;
	const FVector2f Extent(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize);
	const FVector2f Center = Field.Origin2D + Extent * 0.5f;
	const float Aspect = static_cast<float>(Size.X) / Size.Y;
	const float Width = FMath::Max(Extent.X * 1.175f, Extent.Y * 1.38f * Aspect);
	auto* Lens = Camera->GetCameraComponent();
	Lens->bOverrideAspectRatioAxisConstraint = true;
	Lens->SetAspectRatioAxisConstraint(EAspectRatioAxisConstraint::AspectRatio_MaintainXFOV);
	const float HalfFov = FMath::DegreesToRadians(FMath::Clamp(Lens->FieldOfView * 0.5f, 1.0f, 85.0f));
	const double Distance = Width * 0.5 / Zoom / FMath::Tan(HalfFov);
	const FVector Focus(Center.X, Center.Y + Extent.Y * 0.0735f / Zoom,
		GroundBase + FMath::Max(0.0, GroundRange + Field.CellSize + Camera->GetActorForwardVector().Z * Distance));
	Camera->SetActorLocation(Focus + Offset - Camera->GetActorForwardVector() * Distance);
}

void AWSFMarchSandboxController::PlayerTick(float DeltaSeconds)
{
	Super::PlayerTick(DeltaSeconds);
	if (!Scenario.IsValid())
	{
		return;
	}

	// 以指针所在的地面格为缩放中心，退到全景后恢复原构图。镜头不参与逻辑推进。
	const bool bIn = WasInputKeyJustPressed(EKeys::MouseScrollUp);
	const bool bOut = WasInputKeyJustPressed(EKeys::MouseScrollDown);
	if (bIn || bOut)
	{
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
	FitView();

	using WSFMarchSandbox::EAction;
	static const TPair<FKey, EAction> Bindings[] = {
		{ EKeys::SpaceBar, EAction::March }, { EKeys::N, EAction::Step }, { EKeys::R, EAction::Reset },
		{ EKeys::F3, EAction::Flow }, { EKeys::T, EAction::Troop }, { EKeys::B, EAction::Radius },
		{ EKeys::S, EAction::Slope }, { EKeys::W, EAction::Narrow }, { EKeys::C, EAction::Cost },
		{ EKeys::G, EAction::Ground }, { EKeys::V, EAction::Speed }
	};
	for (const auto& Pair : Bindings)
	{
		if (WasInputKeyJustPressed(Pair.Key))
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

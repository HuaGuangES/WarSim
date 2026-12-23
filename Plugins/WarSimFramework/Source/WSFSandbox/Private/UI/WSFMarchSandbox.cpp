// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchSandbox.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Weather/WSFWeatherSystem.h"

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

	InitialOptions = Scenario->Options;
	bBallistics = Scenario->IsReady() && Scenario->GetActivePreset()->bCombatInspection;
	// 光照对照默认固定阵位，消除双方移动对视距的干扰。仍可在布阵时切回自由交战。
	bFixedDeployment = bBallistics && !Scenario->GetActivePreset()->InspectionLightCells.IsEmpty();
	RefreshSelection();
	RefreshObservation();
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

FWSFSquadId AWSFMarchSandboxController::GetFocusSquad() const
{
	if (!Scenario.IsValid() || !Scenario->IsReady())
	{
		return {};
	}
	return SelectionSession == Scenario->GetBattle()->GetSessionRevision() && !Selection.IsEmpty()
		? Selection[0] : Scenario->GetPrimarySquad();
}

FWSFFactionId AWSFMarchSandboxController::GetCommandFaction() const
{
	if (!Scenario.IsValid() || !Scenario->IsReady())
	{
		return {};
	}
	const auto& Squads = Scenario->GetBattle()->GetSimulation().GetSquads();
	const auto Primary = Opponent.IsValid() ? Opponent : Scenario->GetPrimarySquad();
	const auto* OwnerSquad = Squads.FindByPredicate([Primary](const auto& Item) { return Item.SquadId == Primary; });
	return OwnerSquad ? OwnerSquad->FactionId : FWSFFactionId{};
}

void AWSFMarchSandboxController::GetFriendlySquads(TArray<FWSFSquadId>& Out) const
{
	Out.Reset();
	const auto Faction = GetCommandFaction();
	if (Faction.IsValid())
	{
		for (const auto& Squad : Scenario->GetBattle()->GetSimulation().GetSquads())
		{
			if (Squad.FactionId == Faction && Squad.AliveCount > 0)
			{
				Out.Add(Squad.SquadId);
			}
		}
	}
}

bool WSFMarchSandbox::RequestApproach(AWSFBattleScenario& Scene, FWSFSquadId Defender, FString& Feedback)
{
	if (!Scene.IsReady() || Scene.GetBattle()->GetSimulation().GetPhase() != EWSFBattlePhase::CombatActive)
	{
		Feedback = TEXT("请先按 Enter 开战");
		return false;
	}
	const auto& Squads = Scene.GetBattle()->GetSimulation().GetSquads();
	const auto* Line = Squads.FindByPredicate([Defender](const auto& Row) { return Row.SquadId == Defender; });
	if (!Line || Line->AliveCount <= 0)
	{
		Feedback = TEXT("请选择在场军团");
		return false;
	}
	const FWSFSquadRuntime* Nearest = nullptr;
	float Best = MAX_flt;
	for (const auto& Row : Squads)
	{
		if (Row.FactionId == Line->FactionId || Row.AliveCount <= 0 || Row.bIsRouting)
		{
			continue;
		}
		const float Distance = FVector2f::DistSquared(Row.AnchorPos2D, Line->AnchorPos2D);
		if (Distance < Best)
		{
			Nearest = &Row;
			Best = Distance;
		}
	}
	// 预留九米供普通近战索敌与冲锋。已经接近时不倒退蓄力，也不强制写入攻击目标。
	constexpr float Approach = 900.0f;
	if (!Nearest || Best <= Approach * Approach)
	{
		Feedback = Nearest ? TEXT("对手已接近") : TEXT("没有可出动的对手");
		return false;
	}
	const FVector2f Forward = (Line->AnchorPos2D - Nearest->AnchorPos2D).GetSafeNormal();
	const FVector2D Goal(Line->AnchorPos2D - Forward * Approach);
	const int32 Number = Nearest->SquadId.GetIndex();
	const auto* Battle = Scene.GetBattle();
	const bool bOpponent = Nearest->FactionId == Battle->GetSimulation().GetRightFactionId();
	const uint64 Session = Battle->GetSessionRevision();
	const bool bAccepted = Scene.RequestFacingMarch({ Nearest->SquadId }, Goal, FVector2D(Forward))
		&& Scene.IsReady() && Scene.GetBattle()->GetSessionRevision() == Session
		&& (!bOpponent || Scene.SetOpponentManualControl(true));
	Feedback = bAccepted ? FString::Printf(TEXT("%d 队前出接敌"), Number) : Scene.LastMessage;
	return bAccepted;
}

void AWSFMarchSandboxController::SwitchSide()
{
	if (!bMultipleSquads || !Scenario.IsValid() || !Scenario->IsReady())
	{
		return;
	}
	const auto& Squads = Scenario->GetBattle()->GetSimulation().GetSquads();
	const auto Primary = Scenario->GetPrimarySquad();
	const auto* HomeSquad = Squads.FindByPredicate([Primary](const auto& Item) { return Item.SquadId == Primary; });
	if (!HomeSquad)
	{
		return;
	}

	// 按装配顺序选取第一个仍有成员的对手。切换时清空原选区，防止跨阵营追加。
	if (!Opponent.IsValid())
	{
		const auto* Other = Squads.FindByPredicate([HomeSquad](const auto& Item)
		{
			return Item.FactionId != HomeSquad->FactionId && Item.AliveCount > 0;
		});
		if (!Other)
		{
			return;
		}
		Opponent = Other->SquadId;
	}
	else
	{
		Opponent = {};
	}
	DragStart.Reset();
	ApplySelection({});
	RefreshSelection();
}

void AWSFMarchSandboxController::ApplySelection(TArray<FWSFSquadId> Next)
{
	if (Selection != Next)
	{
		// 观察对象和上次失败的阵型下标只对当时的军团有意义。取消尚未消费的点击，避免误发给新选择。
		ObservedMember = INDEX_NONE;
		FailedFormation = INDEX_NONE;
		PendingClick.Reset();
		OrderStart.Reset();
		OrderEnd.Reset();
		ClickUntil = 0.0;
		Selection = MoveTemp(Next);
		if (bMultipleSquads)
		{
			const FString Numbers = FString::JoinBy(Selection, TEXT(","), [](FWSFSquadId Id) { return FString::FromInt(Id.GetIndex()); });
			UE_LOG(LogWSFSandbox, Display, TEXT("行军选队 | 帧 %lld | 军团 %s"),
				Scenario->GetBattle()->GetStepAccumulator().CurrentTickIndex, *Numbers);
		}
	}
}

void AWSFMarchSandboxController::RefreshSelection()
{
	if (!Scenario.IsValid() || !Scenario->IsReady())
	{
		return;
	}
	const uint64 Session = Scenario->GetBattle()->GetSessionRevision();
	const auto& Squads = Scenario->GetBattle()->GetSimulation().GetSquads();
	if (Session == SelectionSession && !Selection.IsEmpty() && !Selection.ContainsByPredicate([&](FWSFSquadId Id)
	{
		return !Squads.ContainsByPredicate([Id](const auto& Row) { return Row.SquadId == Id && Row.AliveCount > 0; });
	}))
	{
		return;
	}

	if (Session != SelectionSession)
	{
		Tool.Reset();
		LeveeStart.Reset();
		Opponent = {};
		OrderStart.Reset();
		SmokePoint.Reset();
		SurfaceSample.Reset();
		OrderEnd.Reset();
		PendingClick.Reset();
	}
	TArray<FWSFSquadId> Friends;
	GetFriendlySquads(Friends);
	if (Session != SelectionSession)
	{
		SelectionSession = Session;
		ApplySelection({});
		DragStart.Reset();
		bMultipleSquads = Friends.Num() > 1 || Scenario->GetActivePreset()->bCombatInspection
			|| !Scenario->GetActivePreset()->WaterRegions.IsEmpty();
	}
	TArray<FWSFSquadId> Next = Selection;
	Next.RemoveAll([&](FWSFSquadId Id) { return !Friends.Contains(Id); });
	if (Next.IsEmpty() && !Friends.IsEmpty())
	{
		Next.Add(Friends.Contains(Scenario->GetPrimarySquad()) ? Scenario->GetPrimarySquad() : Friends[0]);
	}
	ApplySelection(MoveTemp(Next));
}

void AWSFMarchSandboxController::SelectSquad(FWSFSquadId Id, bool bToggle)
{
	// 暂停重开时，HUD 点击可能早于新战局的第一次 PlayerTick。先同步战局与所属阵营，
	// 避免新选区沿用上一局的版本号，被焦点读取或下一次刷新当成过期输入。
	RefreshSelection();
	TArray<FWSFSquadId> Friends;
	GetFriendlySquads(Friends);
	if (!Friends.Contains(Id))
	{
		return;
	}
	TArray<FWSFSquadId> Next;
	if (bToggle)
	{
		Next = Selection;
	}
	if (Next.Contains(Id) && Next.Num() > 1)
	{
		Next.Remove(Id);
	}
	else
	{
		Next.AddUnique(Id);
	}
	ApplySelection(MoveTemp(Next));
}

bool AWSFMarchSandboxController::GetSelectionBox(FVector2D& Start, FVector2D& End) const
{
	float X, Y;
	if (!DragStart.IsSet() || !GetMousePosition(X, Y))
	{
		return false;
	}
	Start = DragStart.GetValue();
	End = FVector2D(X, Y);
	return (End - Start).SizeSquared() > 36.0;
}

void AWSFMarchSandboxController::SelectArea(FVector2D Start, FVector2D End, bool bAdd)
{
	if (!Scenario.IsValid() || !Scenario->IsReady())
	{
		return;
	}
	// 点击取最近的友方单位，框选只要覆盖一名存活队员就选中整个军团。全程不改变单兵目标。
	const bool bBox = (End - Start).SizeSquared() > 36.0;
	const FBox2D Box(Start.ComponentMin(End), Start.ComponentMax(End));
	const auto& Sim = Scenario->GetBattle()->GetSimulation();
	const auto& Units = Sim.GetUnits();
	TArray<FWSFSquadId> Friends;
	GetFriendlySquads(Friends);
	TArray<FWSFSquadId> Next;
	if (bAdd)
	{
		Next = Selection;
	}
	FWSFSquadId Nearest;
	double Best = 24.0 * 24.0;
	for (const auto& Squad : Sim.GetSquads())
	{
		if (!Friends.Contains(Squad.SquadId))
		{
			continue;
		}
		for (int32 Unit : Squad.MemberUnitIndices)
		{
			if (!Units.bAlive[Unit])
			{
				continue;
			}
			const auto P = Units.Pos2D[Unit];
			FVector2D Pixel;
			if (!ProjectWorldLocationToScreen(FVector(P.X, P.Y, Sim.GetBattleField().SampleGroundHeight(P) + 80.0f), Pixel, true))
			{
				continue;
			}
			if (bBox && Box.IsInsideOrOn(Pixel))
			{
				Next.AddUnique(Squad.SquadId);
				break;
			}
			const double Distance = (Pixel - End).SizeSquared();
			if (!bBox && Distance < Best)
			{
				Best = Distance;
				Nearest = Squad.SquadId;
			}
		}
	}
	if (Nearest.IsValid())
	{
		SelectSquad(Nearest, bAdd);
	}
	else if (!Next.IsEmpty())
	{
		ApplySelection(MoveTemp(Next));
	}
}

const FString& AWSFMarchSandboxController::GetFeedback() const
{
	const auto* Entry = Scenario.Get();
	return Entry && (LocalFeedback.IsEmpty() || Entry->LastMessage != LastSceneMessage)
		? Entry->LastMessage : LocalFeedback;
}

void AWSFMarchSandboxController::RecordInput(FString Command, int64 InputFrame, bool bAccepted)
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
	// 键盘、面板和场地输入都记录模式，单看一次右键也能区分定位拒绝与导航失败。
	if (Entry->GetActivePreset()->bCombatInspection)
	{
		Command += FString::Printf(TEXT(" 队%d 弹道%d 散布%d 定位%d F4=%d"), GetFocusSquad().GetIndex(),
			static_cast<int32>(Entry->Options.TrajectoryOverride), !Entry->Options.bDisableScatter, bFixedDeployment, bBallistics);
	}
	const WSFMarchSandbox::FReadout State(*Entry, INDEX_NONE, GetFocusSquad());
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
	const auto Progress = Entry->GetMarchProgress(GetFocusSquad());
	UE_LOG(LogWSFSandbox, Display,
		TEXT("行军实验 | %s | 种子 %d | 输入帧 %lld | %s | %s | 当前帧 %lld | %s %.1fx | %s | 编制 %d | 半径 %.0f | 坡度 %.1f | 门宽 %.0f | 地表 %.2f | 归一 %d | F3 %d | 路线 %d | 到达 %d/%d | 受阻 %d | %s"),
		*Entry->GetActivePreset()->GetName(), Entry->GetActivePreset()->RandomSeed, InputFrame, *Command, bAccepted ? TEXT("已受理") : TEXT("已拒绝"),
		State.Battle.GetStepAccumulator().CurrentTickIndex, Status,
		State.Battle.GetUserBattleTimeScale(), *Entry->GetSquadTroop(GetFocusSquad()).ToString(), WSFMarchSandbox::ActiveMemberCount(*Entry, GetFocusSquad()), State.Navigation.Body.Radius, Slope,
		Gates.IsEmpty() ? 0.0f : Gates[0].Width, Costs.IsValidIndex(Index) ? Costs[Index] : -1.0f, Entry->Options.bUniformCost,
		bFlow, Entry->Revision, Progress.Arrived, Progress.Total, Progress.Stranded, *GetFeedback());
}

void AWSFMarchSandboxController::RefreshObservation()
{
	if (!Scenario.IsValid() || !Scenario->IsReady())
	{
		return;
	}
	auto& Sim = Scenario->GetBattle()->GetSimulation();
	int32 Index = INDEX_NONE;
	if (bBallistics)
	{
		const FWSFSquadId Id = GetFocusSquad();
		const auto* Squad = Sim.GetSquads().FindByPredicate([Id](const auto& Item) { return Item.SquadId == Id; });
		if (Squad)
		{
			const int32 Number = GetObservedMember();
			Index = Squad->MemberUnitIndices.IsValidIndex(Number) ? Squad->MemberUnitIndices[Number] : INDEX_NONE;
			if (!Sim.GetUnits().bAlive.IsValidIndex(Index) || !Sim.GetUnits().bAlive[Index])
			{
				const auto* Alive = Squad->MemberUnitIndices.FindByPredicate([&](int32 Unit) { return Sim.GetUnits().bAlive[Unit] != 0; });
				Index = Alive ? *Alive : INDEX_NONE;
			}
		}
	}
	Sim.ObserveCombat(Index);
}

bool AWSFMarchSandboxController::RestartComparison(TFunctionRef<bool()> Restart)
{
	if (!Scenario->GetActivePreset()->bCombatInspection)
	{
		return Restart();
	}
	// 已选障碍与兵种参数一起重试。每个开关重新走净空检查，不把旧障碍句柄带进下一局。
	const auto Gates = Scenario->GetGates();
	if (!Restart() || !Scenario.IsValid() || !Scenario->IsReady())
	{
		return false;
	}
	const uint64 Session = Scenario->GetBattle()->GetSessionRevision();
	for (const auto& Gate : Gates)
	{
		if (!Scenario->SetGateClosed(Gate.Key, Gate.bClosed) || !Scenario.IsValid() || !Scenario->IsReady()
			|| Scenario->GetBattle()->GetSessionRevision() != Session)
		{
			LocalFeedback = TEXT("已重新布阵，部分障碍未能恢复");
			return false;
		}
	}
	LocalFeedback = TEXT("已按当前参数重新布阵");
	return true;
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
		TEXT("卸任或任命领袖"), TEXT("轮换领袖"), TEXT("切换能力"), TEXT("切换跟拍"), TEXT("开战"),
		TEXT("主兵种弹道"), TEXT("随机散布"), TEXT("交战位移"), TEXT("施放浓烟"), TEXT("战斗诊断"),
		TEXT("抬升地表"), TEXT("筑堤"), TEXT("降温"), TEXT("回暖"), TEXT("重击冰面"),
		TEXT("选择昼夜"), TEXT("切换浓雾"), TEXT("开关固定光源"), TEXT("夜视调试层"),
		TEXT("切换风向"), TEXT("切换风力"), TEXT("选择铺油"), TEXT("选择点火"), TEXT("切换降雨")
	};
	static_assert(UE_ARRAY_COUNT(Commands) == static_cast<int32>(EAction::Count));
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
		RefreshSelection();
		RefreshObservation();
		RecordInput(MoveTemp(Command), InputFrame, bAccepted);
	};

	auto Setup = Entry->Options;
	if (Action == EAction::Reset)
	{
		ResetView();
		if (bMultipleSquads && (IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift)))
		{
			Command = TEXT("恢复初始剧本");
			bAccepted = Entry->RestartScenario(InitialOptions);
			// 普通重置沿用所选模式。恢复原剧本失败时旧战局仍在，不能提前解除输入限制。
			if (bAccepted)
			{
				bFixedDeployment = Entry->GetActivePreset()->bCombatInspection && !Entry->GetActivePreset()->InspectionLightCells.IsEmpty();
			}
			return;
		}
		bAccepted = Entry->IsReady() ? RestartComparison([&]() { return Entry->RestartScenario(Setup); })
			: Entry->RestartScenario(Setup);
		return;
	}
	if (!Entry->IsReady())
	{
		return;
	}

	auto* Battle = Entry->GetBattle();
	if (Action >= EAction::DayNight)
	{
		const auto& Preset = *Entry->GetActivePreset();
		if (!Preset.bCombatInspection || Preset.InspectionLightCells.IsEmpty()) { return; }

		auto& Sim = Battle->GetSimulation();
		const auto& State = Sim.GetEnvironment();
		if (Action == EAction::Illumination)
		{
			bIllumination = !bIllumination;
			bAccepted = true;
			return;
		}
		if (Sim.GetPhase() == EWSFBattlePhase::Settlement) { return; }
		if (Action == EAction::Oil || Action == EAction::Ignite)
		{
			if (Sim.GetPhase() != EWSFBattlePhase::CombatActive)
			{
				LocalFeedback = TEXT("开战后可铺油、点火");
				return;
			}
			if (IsTool(Action)) { Tool.Reset(); }
			else { Tool = Action; }
			LocalFeedback = Tool.IsSet() ? TEXT("右键选择地表格") : TEXT("已取消落笔");
		}
		else if (Action == EAction::WindDirection || Action == EAction::WindStrength)
		{
			// 风向指向火势受助的一侧。旋转只改方向，风力独立在静风、半强和满强之间循环。
			FVector2f Direction = State.WindDirection;
			float Strength = State.WindStrength;
			if (Action == EAction::WindDirection)
			{
				if (Direction.IsNearlyZero()) { Direction = FVector2f(1, 0); }
				else { Direction = FVector2f(-Direction.Y, Direction.X); }
			}
			else { Strength = Strength < .5f ? .5f : Strength < 1 ? 1 : 0; }
			Sim.SandboxSetWeatherAndWind(State.WeatherTag, Direction, Strength, State.AmbientWetness, State.AmbientColdness);
			Command += FString::Printf(TEXT(" 方向 (%.2f, %.2f) 风力 %.2f"), State.WindDirection.X, State.WindDirection.Y, State.WindStrength);
			LocalFeedback = Strength > 0 ? TEXT("风场已更新") : TEXT("静风 · 调高风力后生效");
		}
		else if (Action == EAction::DayNight)
		{
			if (Sim.GetPhase() != EWSFBattlePhase::PreBattleDeployment)
			{
				LocalFeedback = TEXT("时辰已锁定，按 R 重新布阵后调整");
				return;
			}
			Sim.SandboxSetTimeOfDayNormalized(State.IsNightBattle() ? 0.5f : 0.0f);
			LocalFeedback = State.IsNightBattle() ? TEXT("子夜开战") : TEXT("白昼开战");
		}
		else if (Action == EAction::Fog || Action == EAction::Rain)
		{
			// 这里是互斥天气预设。先从晴天基线推导温湿度，避免由雨转雾时残留上一种天气的湿度。
			const FGameplayTag Wanted = Action == EAction::Rain ? WSFTags::Weather::HeavyRain : WSFTags::Weather::DenseFog;
			const bool bClear = State.WeatherTag.MatchesTag(Wanted);
			FWSFBattleEnvironmentState Preview = State;
			FWSFWeatherSystem::ApplyWeatherTagTransition(Preview, WSFTags::Weather::Clear);
			if (!bClear) { FWSFWeatherSystem::ApplyWeatherTagTransition(Preview, Wanted); }
			Sim.SandboxSetWeatherAndWind(Preview.WeatherTag, State.WindDirection, State.WindStrength,
				Preview.AmbientWetness, Preview.AmbientColdness);
			// 浓雾转夜雨时旧视距可能更短。沿用固定时辰，按新的天气重新求值。
			if (State.GlobalVisionMultiplier != Preview.GlobalVisionMultiplier)
			{
				Sim.SandboxSetTimeOfDayNormalized(State.FixedTimeOfDayNormalized);
			}
			LocalFeedback = bClear ? TEXT("已放晴") : Action == EAction::Rain ? TEXT("暴雨 · 燃料消耗加快") : TEXT("浓雾压缩基础视距");
		}
		else if (Action == EAction::Campfire)
		{
			// 成组切换一次，最后统一更新可见性。暂停时没有环境步，沿用原时辰刷新光源版本。
			const bool bEnable = !Sim.GetCellElement(Preset.InspectionLightCells[0]).bStaticLightSource;
			for (const FIntPoint Cell : Preset.InspectionLightCells)
			{
				Sim.GetEnvironmentSimulator().SetStaticLightSource(Sim.GetBattleField(), Cell.X, Cell.Y, bEnable);
			}
			Sim.SandboxSetTimeOfDayNormalized(State.FixedTimeOfDayNormalized);
			LocalFeedback = bEnable ? TEXT("固定光源已点亮") : TEXT("固定光源已熄灭");
		}
		bAccepted = true;
		return;
	}
	if (Action >= EAction::RaiseBed)
	{
		if (Entry->GetActivePreset()->WaterRegions.IsEmpty()
			|| Battle->GetSimulation().GetPhase() != EWSFBattlePhase::CombatActive)
		{
			LocalFeedback = TEXT("请在有水区的战斗中使用");
			return;
		}
		LeveeStart.Reset();
		if (Action == EAction::Freeze || Action == EAction::Thaw)
		{
			Tool.Reset();
			auto& Sim = Battle->GetSimulation();
			const auto& State = Sim.GetEnvironment();
			const bool bCold = Action == EAction::Freeze;
			Sim.SandboxSetWeatherAndWind(bCold ? WSFTags::Weather::FreezingSnow : WSFTags::Weather::Clear,
				State.WindDirection, State.WindStrength, State.AmbientWetness, bCold ? 1.0f : 0.0f);
			LocalFeedback = bCold ? TEXT("已降温，下一环境步结冰") : TEXT("已回暖，下一环境步化冰");
			bAccepted = true;
			return;
		}
		if (IsTool(Action)) { Tool.Reset(); }
		else { Tool = Action; }
		bAccepted = true;
		return;
	}
	if (Action == EAction::Ballistics)
	{
		bBallistics = !bBallistics;
		bInspector = true;
		LastSize = FIntPoint::ZeroValue;
		bAccepted = true;
		return;
	}
	if (Action == EAction::Smoke)
	{
		auto& Sim = Battle->GetSimulation();
		const int32 Source = Sim.GetCombatTrace().Source;
		const auto& Units = Sim.GetUnits();
		const int32 Target = WSFMarchSandbox::ReferenceEnemy(Units, Source);
		if (Target == INDEX_NONE || Sim.GetPhase() != EWSFBattlePhase::CombatActive)
		{
			LocalFeedback = TEXT("请在交战时开启 F4 并选择观察对象");
			return;
		}
		const auto Mid = (Units.Pos2D[Source] + Units.Pos2D[Target]) * 0.5f;
		const auto& Field = Sim.GetBattleField();
		Sim.ApplySurfaceElementCircle(Mid, Field.CellSize * 1.5f, EWSFBuiltinElementType::DenseSmoke, 15);
		bAccepted = Sim.GetCellElement(Field.WorldToCell(Mid)).IsSmokeObscured();
		SmokePoint = Mid;
		Command += FString::Printf(TEXT(" 中心 (%.1f, %.1f) 持续 15 环境步"), Mid.X, Mid.Y);
		LocalFeedback = bAccepted ? TEXT("烟幕已生效") : TEXT("未产生遮蔽，请检查地表反应");
		return;
	}
	if (Action == EAction::Trajectory || Action == EAction::Scatter || Action == EAction::Motion)
	{
		if (!Entry->GetActivePreset()->bCombatInspection)
		{
			return;
		}
		if (Action == EAction::Motion)
		{
			if (Battle->GetSimulation().GetPhase() != EWSFBattlePhase::PreBattleDeployment)
			{
				LocalFeedback = TEXT("重置后可选择交战位移");
				return;
			}
			// 单人对照从初始剧本重开。保持原有 M 的纯模式切换，避免改人数时悄悄覆盖玩家布阵。
			if (IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift))
			{
				Command = TEXT("重开主队单人定位");
				auto Single = InitialOptions;
				Single.PrimarySquadSize = 1;
				bAccepted = Entry->RestartScenario(Single);
				if (bAccepted)
				{
					ResetView();
					bFixedDeployment = true;
					LocalFeedback = TEXT("主队单人定位 · M 切自由交战 · Shift+R 恢复初始剧本");
				}
				return;
			}
			bFixedDeployment = !bFixedDeployment;
			LocalFeedback = bFixedDeployment ? TEXT("定位交战 · 开战后禁止移动") : TEXT("自由交战 · 开战后可移动");
			bAccepted = true;
			return;
		}
		if (Action == EAction::Trajectory)
		{
			Setup.TrajectoryOverride = Setup.TrajectoryOverride == EWSFProjectileTrajectory::DirectFlat
				? EWSFProjectileTrajectory::ParabolicArc : EWSFProjectileTrajectory::DirectFlat;
		}
		else
		{
			Setup.bDisableScatter = !Setup.bDisableScatter;
		}
		bAccepted = RestartComparison([&]() { return Entry->RestartScenario(Setup); });
		return;
	}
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
	// 地形对照项使用全局或主队配置，多军团界面隐藏这些入口时也一并屏蔽快捷键。
	if (bMultipleSquads && (Action == EAction::Slope || Action == EAction::Radius || Action == EAction::Ground || Action == EAction::Cost))
	{
		LocalFeedback = TEXT("多军团场景未启用地形对照");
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
			Index = (Names.IndexOfByKey(Entry->GetSquadTroop(GetFocusSquad())) + 1) % Names.Num();
		}
		if (!Names.IsValidIndex(Index))
		{
			return;
		}
		Command += TEXT(" ") + Names[Index].ToString();
		const auto Id = GetFocusSquad();
		const bool bOther = IsOpponent();
		bAccepted = RestartComparison([&]() { return Entry->SetSquadTroop(Id, Names[Index]); });
		if (bAccepted && Scenario.IsValid() && Scenario->IsReady())
		{
			RefreshSelection();
			if (bOther)
			{
				SwitchSide();
			}
			SelectSquad(Scenario->GetSquadByNumber(Id.GetIndex()), false);
		}
		return;
	}
	case EAction::FewerMembers:
	case EAction::MoreMembers:
	case EAction::DefaultMembers:
	{
		const int32 Count = WSFMarchSandbox::ActiveMemberCount(*Entry, GetFocusSquad());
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
		bAccepted = Entry->SetSquadSize(GetFocusSquad(), Target);
		return;
	}
	case EAction::Radius:
		Setup.CollisionRadius = Setup.CollisionRadius >= 0 ? -1 : Mode->ComparisonRadius;
		break;
	case EAction::Slope:
		Setup.MaxSlopeDegrees = Setup.MaxSlopeDegrees >= 0 ? -1 : Mode->ComparisonSlope;
		break;
	case EAction::Narrow:
		if (Entry->GetActivePreset()->WaterRegions.ContainsByPredicate([](const auto& R) { return !R.DamGate.IsNone(); }))
		{
			LocalFeedback = TEXT("坝口宽度随场地格固定");
			return;
		}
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

bool AWSFMarchSandboxController::IsFixedCombat() const
{
	return bFixedDeployment && Scenario.IsValid() && Scenario->IsReady() && Scenario->GetActivePreset()->bCombatInspection
		&& Scenario->GetBattle()->GetSimulation().GetPhase() == EWSFBattlePhase::CombatActive;
}

bool AWSFMarchSandboxController::GetOrderDrag(FVector2D& Start, FVector2D& End) const
{
	float X, Y;
	if (!OrderStart.IsSet() || IsFixedCombat() || !GetMousePosition(X, Y))
	{
		return false;
	}
	Start = OrderStart.GetValue();
	End = FVector2D(X, Y);
	return FVector2D::Distance(Start, End) >= 12.0;
}

void AWSFMarchSandboxController::UseSurfaceTool(FIntPoint Cell)
{
	using WSFMarchSandbox::EAction;
	auto& Battle = *Scenario->GetBattle();
	auto& Sim = Battle.GetSimulation();
	const auto& Field = Sim.GetBattleField();
	if (Sim.GetPhase() != EWSFBattlePhase::CombatActive || Battle.GetSessionRevision() != SelectionSession)
	{
		Tool.Reset();
		LeveeStart.Reset();
		return;
	}
	if (IsTool(EAction::Oil) || IsTool(EAction::Ignite))
	{
		// 点火的持续参数为零，优先走配置的元素反应，否则由地表燃料决定。
		// 每次落笔只覆盖目标格心，邻格蔓延必须等待环境步。记录反应后的实际状态。
		const bool bOil = IsTool(EAction::Oil);
		Tool.Reset();
		SurfaceSample = Cell;
		// 点火工具只请求起燃。已燃烧时不再次覆盖元素，避免重置燃料或缩短油料寿命。
		// 需要补充燃料时使用铺油，技能指定持续时长的行为保持不变。
		const auto& Existing = Sim.GetCellElement(Cell);
		if (!bOil && Existing.HasActiveElement() && Existing.ElementIndex == uint8(EWSFBuiltinElementType::Fire))
		{
			LocalFeedback = TEXT("已在燃烧 · 铺油可补充燃料");
			RecordInput(FString::Printf(TEXT("点火 格 (%d,%d) 已燃烧"), Cell.X, Cell.Y), Battle.GetStepAccumulator().CurrentTickIndex, false);
			return;
		}
		const uint32 Before = Sim.GetTerrainRenderRevision();
		Sim.ApplySurfaceElementCircle(Field.CellToWorldCenter(Cell), Field.CellSize * .45f,
			bOil ? EWSFBuiltinElementType::FlammableOil : EWSFBuiltinElementType::Fire, bOil ? 100 : 0);
		const auto& Result = Sim.GetCellElement(Cell);
		const bool bChanged = Sim.GetTerrainRenderRevision() != Before;
		const auto Type = static_cast<EWSFBuiltinElementType>(Result.ElementIndex);
		if (bChanged && Type == EWSFBuiltinElementType::DenseSmoke)
		{
			// 复用烟幕读数，标出最近一次实际产生蒸汽的落点和剩余环境步。
			SmokePoint = Field.CellToWorldCenter(Cell);
		}
		LocalFeedback = !bChanged ? TEXT("该格未发生反应")
			: Type == EWSFBuiltinElementType::Fire ? TEXT("地表燃烧")
			: Type == EWSFBuiltinElementType::FlammableOil ? TEXT("已铺油")
			: Type == EWSFBuiltinElementType::DenseSmoke ? TEXT("产生烟雾") : TEXT("地表反应");
		RecordInput(FString::Printf(TEXT("%s 格 (%d,%d) 结果 %d 剩余 %d"), bOil ? TEXT("铺油") : TEXT("点火"),
			Cell.X, Cell.Y, int32(Result.ElementIndex), int32(Result.RemainingTicks)), Battle.GetStepAccumulator().CurrentTickIndex, bChanged);
		return;
	}
	if (IsTool(EAction::Impact))
	{
		Tool.Reset();
		const int64 Frame = Battle.GetStepAccumulator().CurrentTickIndex;
		const float Depth = Sim.GetEnvironmentSimulator().GetWaterDepth(Field.GetCellIndex(Cell));
		const bool bBroken = Sim.ShatterIceCircle(Field.CellToWorldCenter(Cell), Field.CellSize * 0.85f);
		// 严寒下下一环境步可能再次冻结。保留破口这一帧供检查，绝不暗改温度或冻结时长。
		if (bBroken) { Battle.SetBattlePaused(true); }
		LocalFeedback = bBroken ? FString::Printf(TEXT("破冰 %.1f cm · 已暂停"), Depth) : TEXT("该格无冰");
		RecordInput(FString::Printf(TEXT("重击 (%d,%d)"), Cell.X, Cell.Y), Frame, bBroken);
		return;
	}
	const bool bLevee = IsTool(EAction::Levee);
	if (bLevee && !LeveeStart.IsSet())
	{
		LeveeStart = Cell;
		LocalFeedback = TEXT("右键选择堤坝终点");
		return;
	}
	const auto Start = LeveeStart.Get(Cell);
	Tool.Reset();
	LeveeStart.Reset();
	const int64 Frame = Battle.GetStepAccumulator().CurrentTickIndex;
	// 沿鼠标位移较大的轴对齐到格心，确保堤身四邻接且每格只抬升一次。
	const FIntPoint Diff = Cell - Start;
	if (FMath::Abs(Diff.X) >= FMath::Abs(Diff.Y)) { Cell.Y = Start.Y; }
	else { Cell.X = Start.X; }
	const int32 Length = FMath::Abs(Cell.X - Start.X) + FMath::Abs(Cell.Y - Start.Y);
	const FIntPoint Dir(FMath::Sign(Cell.X - Start.X), FMath::Sign(Cell.Y - Start.Y));
	TArray<FVector2f, TInlineAllocator<32>> Centers;
	for (int32 I = 0; I <= Length; ++I) { Centers.Add(Field.CellToWorldCenter(Start + Dir * I)); }
	const bool bOk = Sim.DeformTerrainCircles(Centers, Field.CellSize * (bLevee ? 0.9f : 2.5f),
		Field.CellSize * (bLevee ? 3.0f : 1.5f));
	LocalFeedback = !bOk ? TEXT("地表未改变") : bLevee ? TEXT("堤坝已筑成") : TEXT("河床已抬升");
	RecordInput(FString::Printf(TEXT("%s (%d,%d) → (%d,%d)"), bLevee ? TEXT("筑堤") : TEXT("抬升"),
		Start.X, Start.Y, Cell.X, Cell.Y), Frame, bOk);
}

void AWSFMarchSandboxController::PickDestination(FVector2D Screen, TOptional<FVector2D> DragEnd)
{
	FIntPoint Cell;
	if (ResolveCell(Screen, Cell))
	{
		if (Tool.IsSet())
		{
			UseSurfaceTool(Cell);
			return;
		}
		const auto& Field = Scenario->GetBattle()->GetSimulation().GetBattleField();
		const FVector2D Goal(Field.CellToWorldCenter(Cell.X, Cell.Y));
		const int64 Frame = Scenario->GetBattle()->GetStepAccumulator().CurrentTickIndex;
		LocalFeedback.Reset();
		const uint64 Session = Scenario->GetBattle()->GetSessionRevision();
		const double Start = FPlatformTime::Seconds();
		FVector2D From = FVector2D::ZeroVector, To = FVector2D::ZeroVector;
		const bool bFacing = DragEnd.IsSet() && Scenario->PickGround(this, Screen, From)
			&& Scenario->PickGround(this, DragEnd.GetValue(), To);
		bool bAccepted = false;
		// 模式限制先于寻路和军令发布。拒绝也走统一的点击标记、反馈和日志，不改变时钟。
		if (IsFixedCombat())
		{
			LocalFeedback = TEXT("定位禁止移动 · R 重置后按 M 切换");
		}
		else if (DragEnd.IsSet() && !bFacing)
		{
			LocalFeedback = TEXT("请在场地内拖出正面方向");
		}
		else
		{
			bAccepted = bFacing ? Scenario->RequestFacingMarch(Selection, Goal, To - From)
				: Selection.Num() > 1 ? Scenario->RequestSquadsMarch(Selection, Goal)
				: Scenario->RequestNearbyMarch(GetFocusSquad(), Goal);
		}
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
		FString Command = FString::Printf(TEXT("指定目标格 (%d, %d)，坐标 (%.0f, %.0f)"), Cell.X, Cell.Y, Goal.X, Goal.Y);
		if (bFacing)
		{
			Command += FString::Printf(TEXT("，朝向向量 (%.3f, %.3f)"), To.X - From.X, To.Y - From.Y);
		}
		RecordInput(MoveTemp(Command), Frame, bAccepted);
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
	return Scenario->GetTacticalStatus(GetFocusSquad(), ObservedMember, Status) && Status.bAlive
		? ObservedMember : INDEX_NONE;
}

bool AWSFMarchSandboxController::IsSuppressed(FGameplayTag Capability) const
{
	const auto* Disabled = Suppressed.Find(GetFocusSquad());
	return Disabled && Scenario.IsValid() && Scenario->IsReady()
		&& CapabilitySession == Scenario->GetBattle()->GetSessionRevision() && Disabled->Contains(Capability);
}

bool AWSFMarchSandboxController::ExecuteTactic(WSFMarchSandbox::EAction Action, int32 Index, AWSFBattleScenario& Entry)
{
	using namespace WSFMarchSandbox;
	const auto Id = GetFocusSquad();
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
		const uint64 Session = Entry.GetBattle()->GetSessionRevision();
		const auto SameBattle = [&]()
		{
			return Scenario.Get() == &Entry && Entry.IsReady() && Entry.GetBattle()->GetSessionRevision() == Session;
		};
		if (Preset.TacticalContactDistance > 0.0f || !Entry.BeginCombat() || !SameBattle())
		{
			return false;
		}
		if (Preset.bCombatInspection)
		{
			// 先允许自由布阵，正式开战后才用已有能力账本固定站位。受击和物理推挤仍然有效。
			Entry.GetBattle()->SetBattlePaused(true);
			Entry.SetOpponentManualControl(true);
			if (bFixedDeployment)
			{
				// 能力变更会派发蓝图事件。先快照句柄，再逐次核实场次，避免事件重开后使用失效引用。
				TArray<FWSFSquadId, TInlineAllocator<8>> Squads;
				for (const auto& Squad : Entry.GetBattle()->GetSimulation().GetSquads())
				{
					if (Entry.GetBehaviorProfile(Squad.SquadId))
					{
						Squads.Add(Squad.SquadId);
					}
				}
				for (const auto Squad : Squads)
				{
					if (!Entry.ChangeCapability(Squad, INDEX_NONE, WSFTags::Capability::Move, EWSFCapabilityChange::Disable)
						|| !SameBattle() || (Squad != Entry.GetPrimarySquad()
							&& (!Entry.ChangeCapability(Squad, INDEX_NONE, WSFTags::Capability::Turn, EWSFCapabilityChange::Disable)
								|| !SameBattle())))
					{
						LocalFeedback = TEXT("开战后未能固定全部编队，请检查能力配置");
						return false;
					}
				}
			}
			LocalFeedback = bFixedDeployment ? TEXT("定位禁移 · N 单步或空格继续") : TEXT("自由交战 · N 单步或空格继续");
		}
		return true;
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

	const FTacticalView View(Entry, GetObservedMember(), Id);
	const auto* Focus = View.Focus();
	if (!Focus)
	{
		LocalFeedback = TEXT("当前军团没有可操作的在场成员");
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
		Suppressed.FindOrAdd(Id).Remove(Ability.Tag);
	}
	else
	{
		Suppressed.FindOrAdd(Id).Add(Ability.Tag);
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
		const FWSFSquadId Id = GetFocusSquad();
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
	const float Reserved = bInspector && Scenario->GetBehaviorProfile(GetFocusSquad())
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
	if (bMultipleSquads && Scenario.IsValid() && Scenario->IsReady())
	{
		if (Params.Key == EKeys::P && Params.Event == IE_Pressed)
		{
			const int64 Frame = Scenario->GetBattle()->GetStepAccumulator().CurrentTickIndex;
			const bool bFixed = IsFixedCombat();
			if (bFixed)
			{
				LocalFeedback = TEXT("定位禁止移动 · R 重置后按 M 切换");
			}
			const bool bAccepted = !bFixed && WSFMarchSandbox::RequestApproach(*Scenario, GetFocusSquad(), LocalFeedback);
			RecordInput(TEXT("对手前出"), Frame, bAccepted);
			return true;
		}
		if (Params.Key == EKeys::Y && Params.Event == IE_Pressed)
		{
			SwitchSide();
			return true;
		}
		if (Params.Key == EKeys::Tab && Params.Event == IE_Pressed)
		{
			TArray<FWSFSquadId> Friends;
			GetFriendlySquads(Friends);
			if (!Friends.IsEmpty())
			{
				SelectSquad(Friends[(Friends.IndexOfByKey(GetFocusSquad()) + 1) % Friends.Num()], false);
			}
			return true;
		}
		if (Params.Key == EKeys::LeftMouseButton)
		{
			float X, Y;
			if (GetHUD() && GetMousePosition(X, Y))
			{
				const FVector2D Screen(X, Y);
				const auto* Hit = GetHUD()->GetHitBoxAtCoordinates(Screen, true);
				if (Params.Event == IE_Pressed && Hit && Hit->GetName() == TEXT("Field"))
				{
					DragStart = Screen;
				}
				if (Params.Event == IE_Released && DragStart.IsSet() && SelectionSession == Scenario->GetBattle()->GetSessionRevision())
				{
					SelectArea(DragStart.GetValue(), Screen, IsInputKeyDown(EKeys::LeftShift) || IsInputKeyDown(EKeys::RightShift));
				}
			}
			if (Params.Event == IE_Released)
			{
				DragStart.Reset();
			}
		}
	}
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
				if (bMultipleSquads)
				{
					OrderStart = Screen;
				}
				else
				{
					PendingClick = Screen;
				}
				PendingSession = Scenario->GetBattle()->GetSessionRevision();
			}
		}
	}
	if (Params.Key == EKeys::RightMouseButton && Params.Event == IE_Released && OrderStart.IsSet())
	{
		float X, Y;
		if (GetMousePosition(X, Y))
		{
			PendingClick = OrderStart;
			OrderEnd.Reset();
			if (FVector2D::Distance(OrderStart.GetValue(), FVector2D(X, Y)) >= 12.0)
			{
				OrderEnd = FVector2D(X, Y);
			}
		}
		OrderStart.Reset();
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

	RefreshSelection();
	if (bBallistics)
	{
		RefreshObservation();
	}
	if (PendingClick.IsSet())
	{
		const FVector2D Screen = PendingClick.GetValue();
		PendingClick.Reset();
		if (Scenario->IsReady() && Scenario->GetBattle()->GetSessionRevision() == PendingSession)
		{
			const auto End = OrderEnd;
			OrderEnd.Reset();
			PickDestination(Screen, End);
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
		{ EKeys::F4, EAction::Ballistics }, { EKeys::Z, EAction::Trajectory },
		{ EKeys::I, EAction::Scatter }, { EKeys::M, EAction::Motion },
		{ EKeys::F5, EAction::Illumination }, { EKeys::Comma, EAction::DayNight },
		{ EKeys::LeftBracket, EAction::WindDirection }, { EKeys::RightBracket, EAction::WindStrength },
		{ EKeys::Period, EAction::Fog }, { EKeys::Slash, EAction::Campfire },
		{ EKeys::O, EAction::Smoke }, { EKeys::U, EAction::RaiseBed },
		{ EKeys::Q, EAction::Inspect }, { EKeys::F, EAction::Formation },
		{ EKeys::L, EAction::ToggleLeader }, { EKeys::K, EAction::NextLeader }, { EKeys::J, EAction::Capability },
		{ EKeys::H, EAction::Focus }, { EKeys::Enter, EAction::Combat }
	};
	for (const auto& Pair : Bindings)
	{
		if (Pair.Value >= EAction::DayNight && (!Scenario->IsReady() || Scenario->GetActivePreset()->InspectionLightCells.IsEmpty()))
		{
			continue;
		}
		if (Pair.Value >= EAction::RaiseBed && Pair.Value <= EAction::Impact
			&& (!Scenario->IsReady() || Scenario->GetActivePreset()->WaterRegions.IsEmpty() || Scenario->GetActivePreset()->bCombatInspection))
		{
			continue;
		}
		if (Pair.Value >= EAction::Trajectory && Pair.Value < EAction::Ballistics
			&& (!Scenario->IsReady() || !Scenario->GetActivePreset()->bCombatInspection))
		{
			continue;
		}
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

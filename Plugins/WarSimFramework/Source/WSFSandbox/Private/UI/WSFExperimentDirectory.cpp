// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFExperimentDirectory.h"
#include "Algo/AllOf.h"
#include "Battle/WSFBattleScenario.h"
#include "WSFBattleWorldSubsystem.h"
#include "Engine/GameInstance.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "EngineUtils.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "WSFMapScenario.h"
#include "GameFramework/HUD.h"
#include "Kismet/GameplayStatics.h"
#include "Widgets/Input/SEditableTextBox.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFExperimentDirectory)

namespace WSFExperiment
{
	/** PIE 会给包名加实例前缀。匹配完整包路径，避免同名地图之间串用参数。 */
	static FString Package(const UWorld& World)
	{
		return UWorld::RemovePIEPrefix(World.GetOutermost()->GetName());
	}

	static FString Path(const FWSFExperimentEntry& Item)
	{
		return UWorld::RemovePIEPrefix(Item.Map.ToSoftObjectPath().GetLongPackageName());
	}
}

int32 FWSFExperimentList::FindPackage(const FString& Package) const
{
	const FString Target = UWorld::RemovePIEPrefix(Package);
	if (Target.IsEmpty()) { return INDEX_NONE; }
	return Entries.IndexOfByPredicate([&](const FWSFExperimentEntry& Item)
	{
		return WSFExperiment::Path(Item) == Target;
	});
}

bool FWSFExperimentList::ValidateUniqueMaps(FString& Error) const
{
	Error.Reset();
	// 同图的多组起点应添加到同一条目的 Presets。未填地图保持原来逐项提示的行为。
	TSet<FName> Seen;
	for (const auto& Item : Entries)
	{
		const FString Path = WSFExperiment::Path(Item);
		if (Path.IsEmpty()) { continue; }
		bool bDuplicate = false;
		Seen.Add(FName(*Path), &bDuplicate);
		if (bDuplicate)
		{
			Error = FString::Printf(TEXT("目录地图重复，请合并到同一条目的预设中  %s"), *Path);
			return false;
		}
	}
	return true;
}

UWSFExperimentSession* UWSFExperimentWorld::Session() const
{
	auto* Instance = GetWorld()->GetGameInstance();
	return Instance ? Instance->GetSubsystem<UWSFExperimentSession>() : nullptr;
}

void UWSFExperimentWorld::OnWorldBeginPlay(UWorld& World)
{
	Super::OnWorldBeginPlay(World);
	auto* State = Session();
	if (!State || World.GetNetMode() != NM_Standalone) { return; }
	const FString Here = WSFExperiment::Package(World);
	// 一次性消费请求。即使外部切换去了别的地图，下一次直接进入也不能应用旧参数。
	const bool bRequested = !State->PendingMap.IsEmpty() && State->PendingMap == Here;
	State->PendingMap.Reset();
	const bool bInternal = !State->ActiveRoot.IsEmpty() && State->ActiveRoot == IWSFMapScenario::IncomingOrigin(World);
	if (!bInternal) { State->ActiveRoot = bRequested && State->bMapDefaults ? Here : FString(); }
	if (bRequested || bInternal)
	{
		Prepare(*State);
	}
	else
	{
		for (TActorIterator<AWSFExperimentDirectory> It(&World); It; ++It)
		{
			Menu = *It;
			break;
		}
		if (!Menu.IsValid()) { return; }
		if (State->Home != Here)
		{
			State->Home = Here;
			State->Selected.Reset();
			State->Drafts.Reset();
		}
		const int32 Previous = State->Selected.IsEmpty() ? INDEX_NONE : Menu->Settings.FindPackage(State->Selected);
		Select(Previous == INDEX_NONE ? 0 : Previous);
	}
	// 先让正式模式装配战局和原有输入，再把界面放到本世界的视口。
	World.OnWorldBeginPlay.AddUObject(this, &UWSFExperimentWorld::Show);
}

void UWSFExperimentWorld::Prepare(UWSFExperimentSession& State)
{
	bMapDefaults = State.bMapDefaults;
	if (bMapDefaults) { return; }
	auto* Scene = AWSFBattleScenario::Find(this);
	if (!Scene) { Feedback = TEXT("目标地图缺少唯一的战术入口"); return; }
	// 在场景 BeginPlay 之前应用，不启动一次默认局再重开。拒绝时不静默换回默认条件。
	Scene->bAutoStart = false;
	const auto& Request = State.Requested;
	if (!Scene->Preset) { Feedback = TEXT("目标地图缺少剧本"); return; }
	if (!Request.Troop.IsNone() && !Scene->GetTroopNames().Contains(Request.Troop))
	{
		Feedback = TEXT("剧本不支持所选兵种");
		return;
	}
	if (Request.Hour < -1 || Request.Hour > 23 || (Request.Count != INDEX_NONE && Request.Count <= 0)
		|| Request.Trajectory > EWSFProjectileTrajectory::ParabolicArc)
	{
		Feedback = TEXT("时辰、人数或弹道设置无效");
		return;
	}
	auto* Preset = NewObject<UWSFBattleScenarioAsset>(Scene, Scene->Preset->GetClass(), NAME_None, RF_Transient, Scene->Preset.Get());
	if (!Request.HeroRow.IsNone() || Request.HeroNumber != INDEX_NONE)
	{
		auto* Hero = Preset->Heroes.FindByPredicate([&](const auto& H) { return H.HeroId.GetIndex() == Request.HeroNumber; });
		if (!Hero || Request.HeroNumber < 1 || !Preset->HeroTable
			|| !Preset->HeroTable->FindRow<FWSFHeroTableRow>(Request.HeroRow, TEXT("Experiment"), false))
		{
			Feedback = TEXT("参战武将编号或模板无效");
			return;
		}
		Hero->HeroRowName = Request.HeroRow;
		Hero->EquippedSkillIds.Reset();
	}
	if (!Request.Gate.IsNone())
	{
		FWSFScenarioGate* Gate = nullptr;
		for (TActorIterator<AWSFScenarioBarrier> It(GetWorld()); It; ++It)
		{
			for (auto& Candidate : It->Gates)
			{
				if (Candidate.Key != Request.Gate) { continue; }
				if (Gate) { Feedback = TEXT("关口标识重复"); return; }
				Gate = &Candidate;
			}
		}
		if (!Gate) { Feedback = TEXT("找不到预设指定的关口"); return; }
		if (!Request.bClosed && Preset->WaterRegions.ContainsByPredicate([&](const auto& R) { return R.DamGate == Gate->Key; }))
		{
			Feedback = TEXT("蓄水区坝口开局必须关闭，请进入后再开坝");
			return;
		}
		// 当前游戏世界里的摆放实例随地图销毁，不写入关卡包。
		Gate->bClosed = Request.bClosed;
	}
	Preset->RandomSeed = State.RequestedSeed;
	if (Request.Hour != INDEX_NONE) { Preset->Environment.FixedTimeOfDayNormalized = Request.Hour / 24.f; }
	if (Request.Count != INDEX_NONE) { Scene->Options.PrimarySquadSize = Request.Count; }
	if (Request.Trajectory != EWSFProjectileTrajectory::None) { Scene->Options.TrajectoryOverride = Request.Trajectory; }
	Scene->Preset = Preset;
	if (!Request.Troop.IsNone()) { Scene->Options.TroopRow = Request.Troop; }
	Scene->bAutoStart = true;
}

void UWSFExperimentWorld::Show()
{
	auto* World = GetWorld();
	Viewport = World->GetGameViewport();
	if (!Viewport.IsValid() || Panel) { return; }
	if (Menu.IsValid())
	{
		Panel = BuildMenu();
	}
	else if (bMapDefaults)
	{
		// 独立地图通过当前玩家的入口回报真实初始化结果，沙盒无需了解具体仿真模块。
		const auto* PC = World->GetFirstPlayerController();
		const auto* Scene = PC ? Cast<IWSFMapScenario>(PC->GetPawn()) : nullptr;
		bFailed = !Scene || !Scene->IsMapReady();
		Feedback = bFailed ? FString(TEXT("地图入口未就绪，请检查初态和玩家控制权")) : Scene->DescribeMap();
		Panel = BuildReturn();
	}
	else
	{
		// 采用真实装配结果生成快照，战中换装、开门等操作不改写本次初始条件。
		const auto* Scene = AWSFBattleScenario::Find(World);
		bFailed = !Feedback.IsEmpty() || !Scene || !Scene->IsReady();
		if (Feedback.IsEmpty()) { Feedback = Readback(); }
		Panel = BuildReturn();
	}
	Viewport->AddViewportWidgetContent(Panel.ToSharedRef(), 100);
	// 装配失败时只允许返回。正常战场保留控制器自己的游戏与 UI 输入模式。
	if (auto* Player = World->GetFirstPlayerController(); Player && (Menu.IsValid() || bFailed))
	{
		// 失败页不能同时显示原场景的快捷重开提示，避免绕过本次装配校验。
		if (bFailed && Player->GetHUD()) { Player->GetHUD()->bShowHUD = false; }
		Player->bShowMouseCursor = true;
		Player->SetInputMode(FInputModeUIOnly().SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock)
			.SetWidgetToFocus(SeedField));
	}
}

FString UWSFExperimentWorld::Readback() const
{
	const auto* Scene = AWSFBattleScenario::Find(this);
	if (!Scene || !Scene->IsReady() || !Scene->GetActivePreset())
	{
		return Scene && !Scene->LastMessage.IsEmpty() ? Scene->LastMessage : TEXT("战局未能启动");
	}
	FString Text = FString::Printf(TEXT("开局  ·  种子 %d"), Scene->GetActivePreset()->RandomSeed);
	const auto& Request = Session()->Requested;
	const auto& Sim = Scene->GetBattle()->GetSimulation();
	const auto* Squad = Sim.GetSquads().FindByPredicate([&](const auto& S) { return S.SquadId == Scene->GetPrimarySquad(); });
	if (Squad)
	{
		if (!Request.Troop.IsNone()) { Text += TEXT("  ·  ") + Squad->DisplayName.ToString(); }
		if (Request.Count != INDEX_NONE) { Text += FString::Printf(TEXT("  ·  主队 %d 人"), Squad->InitialCount); }
		if (Request.Trajectory != EWSFProjectileTrajectory::None)
		{
			Text += Squad->TrajectoryType == EWSFProjectileTrajectory::ParabolicArc ? TEXT("  ·  抛射")
				: Squad->TrajectoryType == EWSFProjectileTrajectory::DirectFlat ? TEXT("  ·  平射") : TEXT("  ·  无远程方式");
		}
	}
	if (Request.Hour != INDEX_NONE)
	{
		Text += FString::Printf(TEXT("  ·  %02d:00"), FMath::RoundToInt(Sim.GetEnvironment().FixedTimeOfDayNormalized * 24.f));
	}
	if (Request.HeroNumber != INDEX_NONE)
	{
		const auto* Hero = Sim.GetHeroes().FindByPredicate([&](const auto& H) { return H.HeroId.GetIndex() == Request.HeroNumber; });
		if (Hero) { Text += TEXT("  ·  ") + Hero->DisplayName.ToString(); }
	}
	for (const auto& Gate : Scene->GetGates())
	{
		if (Gate.Key == Request.Gate)
		{
			Text += TEXT("  ·  ") + Gate.Label.ToString() + (Gate.bClosed ? TEXT("关闭") : TEXT("开启"));
		}
	}
	return Text;
}

void UWSFExperimentWorld::ReleaseView()
{
	if (GEngine && TravelFailure.IsValid()) { GEngine->OnTravelFailure().Remove(TravelFailure); TravelFailure.Reset(); }
	GetWorld()->OnWorldBeginPlay.RemoveAll(this);
	if (Panel && Viewport.IsValid()) { Viewport->RemoveViewportWidgetContent(Panel.ToSharedRef()); }
	Panel.Reset();
	SeedField.Reset();
	Viewport.Reset();
}

void UWSFExperimentWorld::OnWorldEndPlay(UWorld& World)
{
	// 在下一张地图接管视口前拆除旧控件，不能依赖 GC 触发析构的时间。
	ReleaseView();
	Super::OnWorldEndPlay(World);
}

void UWSFExperimentWorld::Deinitialize()
{
	ReleaseView();
	Super::Deinitialize();
}

const FWSFExperimentEntry* UWSFExperimentWorld::Entry() const
{
	return Menu.IsValid() && Menu->Settings.Entries.IsValidIndex(Selection) ? &Menu->Settings.Entries[Selection] : nullptr;
}

const FWSFExperimentDraft& UWSFExperimentWorld::Draft() const
{
	return Session()->Drafts.FindChecked(Session()->Selected);
}

bool UWSFExperimentWorld::Select(int32 Index)
{
	if (bLeaving || !Menu.IsValid() || !Menu->Settings.Entries.IsValidIndex(Index)) { return false; }
	if (!Menu->Settings.ValidateUniqueMaps(Feedback)) { return false; }
	Selection = Index;
	auto& State = *Session();
	State.Selected = WSFExperiment::Path(*Entry());
	if (!State.Drafts.Contains(State.Selected)) { ResetDraft(); }
	Feedback.Reset();
	SyncSeed();
	return true;
}

void UWSFExperimentWorld::ResetDraft()
{
	if (bLeaving || !Entry()) { return; }
	auto& State = *Session();
	State.Drafts.Add(State.Selected, FWSFExperimentDraft{FString::FromInt(Entry()->Seed), 0});
	Feedback.Reset();
	SyncSeed();
}

void UWSFExperimentWorld::Cycle()
{
	if (bLeaving || !Entry() || Entry()->Presets.Num() < 2) { return; }
	auto& State = *Session();
	auto& Config = State.Drafts.FindChecked(State.Selected);
	Config.Preset = (Config.Preset + 1) % Entry()->Presets.Num();
	Feedback.Reset();
}

void UWSFExperimentWorld::SyncSeed()
{
	if (SeedField && Entry()) { SeedField->SetText(FText::FromString(Draft().Seed)); }
}

void UWSFExperimentWorld::EditSeed(const FString& Text)
{
	if (bLeaving || !Entry()) { return; }
	auto& State = *Session();
	State.Drafts.FindChecked(State.Selected).Seed = Text;
	Feedback.Reset();
}

bool UWSFExperimentWorld::Enter()
{
	if (bLeaving || !Entry()) { return false; }
	if (!Menu->Settings.ValidateUniqueMaps(Feedback)) { return false; }
	const auto& Config = Draft();
	if (!Entry()->Presets.IsValidIndex(Config.Preset)) { Feedback = TEXT("未配置有效的开局预设"); return false; }
	if (Entry()->bMapDefaults)
	{
		const auto& Request = Entry()->Presets[Config.Preset];
		if (Entry()->Presets.Num() != 1 || !Request.Troop.IsNone() || !Request.Gate.IsNone() || Request.bClosed
			|| Request.Count != INDEX_NONE || Request.Hour != INDEX_NONE || Request.HeroNumber != INDEX_NONE
			|| !Request.HeroRow.IsNone() || Request.Trajectory != EWSFProjectileTrajectory::None)
		{
			Feedback = TEXT("地图自行装配时只允许一组无战术参数的默认条件");
			return false;
		}
	}
	else if (Config.Seed.IsEmpty() || Config.Seed.Len() > 10
		|| !Algo::AllOf(Config.Seed, [](TCHAR C) { return C >= '0' && C <= '9'; })
		|| FCString::Atoi64(*Config.Seed) > MAX_int32)
	{
		Feedback = TEXT("种子须为 0 到 2147483647 的整数");
		return false;
	}
	auto& State = *Session();
	const FString Path = WSFExperiment::Path(*Entry());
	if (Path.IsEmpty() || Path == State.Home || Path != State.Selected)
	{
		Feedback = TEXT("地图缺失或指向当前目录");
		return false;
	}
	State.Requested = Entry()->Presets[Config.Preset];
	State.bMapDefaults = Entry()->bMapDefaults;
	State.RequestedSeed = State.bMapDefaults ? 0 : FCString::Atoi(*Config.Seed);
	return Travel(Path, true);
}

bool UWSFExperimentWorld::Retry()
{
	auto* State = Session();
	if (bLeaving || Menu.IsValid() || !Panel || !State || (State->Selected != WSFExperiment::Package(*GetWorld()) && State->Selected != State->ActiveRoot)) { return false; }
	// 重载关卡可以同时重置关口、视口和战局，重复使用原始请求，不从战中快照反推配置。
	return !bFailed && Travel(State->Selected, true);
}

bool UWSFExperimentWorld::Return()
{
	const auto* State = Session();
	return !bLeaving && !Menu.IsValid() && Panel && State && Travel(State->Home, false);
}

bool UWSFExperimentWorld::Travel(const FString& Map, bool bApply)
{
	const auto* PC = GetWorld()->GetFirstPlayerController();
	const auto* Scene = PC ? Cast<IWSFMapScenario>(PC->GetPawn()) : nullptr;
	if (Scene && Scene->IsMapLeaving()) { return false; }
	FString Filename;
	if (!FPackageName::IsValidLongPackageName(Map) || !FPackageName::DoesPackageExist(Map, &Filename)
		|| !Filename.EndsWith(FPackageName::GetMapPackageExtension()))
	{
		Feedback = TEXT("目标地图缺失或不是关卡资源");
		return false;
	}
	// 仅跳转期间监听本世界的错误。加载失败不能锁死按钮或向后续独立启动传递旧请求。
	if (!TravelFailure.IsValid())
	{
		TravelFailure = GEngine->OnTravelFailure().AddWeakLambda(this, [this](UWorld* From, ETravelFailure::Type, const FString& Reason)
		{
			if (From != GetWorld() || !bLeaving) { return; }
			Session()->PendingMap.Reset();
			bLeaving = false;
			Feedback = TEXT("切图失败  ") + Reason.Left(80);
		});
	}
	if (bApply) { Session()->PendingMap = Map; }
	bLeaving = true;
	UGameplayStatics::OpenLevel(this, FName(*Map), true);
	return bLeaving;
}

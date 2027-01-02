// Copyright WarSim Team. All Rights Reserved.

#include "Water/WSFWaterPreviewActor.h"

#include "Battle/WSFBattleScenario.h"
#include "Camera/CameraTypes.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Terrain/WSFTerrainActor.h"
#include "Water/SWSFWaterPreview.h"
#include "WSFEnvironmentSimulator.h"
#include "Battle/WSFScenarioAssets.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFSandboxModule.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFWaterPreviewActor)

namespace WSFWaterPreview
{
	// 全图始终按环境 5 Hz 运行。只压缩气象时长，明水和边界流量仍按真实仿真秒推进。
	constexpr int32 RainEnd = 30;
	constexpr int32 FillEnd = RainEnd + 35;
	constexpr int32 ReleaseEnd = FillEnd + 10;
	constexpr int32 DrainEnd = ReleaseEnd + 40;
	constexpr int32 DryEnd = DrainEnd + 40;
	constexpr int32 CycleEnd = DryEnd + 15;

	EWSFWaterPreviewCommand PhaseAt(int32 Step)
	{
		using E = EWSFWaterPreviewCommand;
		if (Step < RainEnd) { return E::Rain; }
		if (Step < FillEnd) { return E::Inject; }
		if (Step < ReleaseEnd) { return E::Cycle; }
		if (Step < DrainEnd) { return E::Drain; }
		if (Step < DryEnd) { return E::Dry; }
		return E::Reset;
	}
}

AWSFWaterPreviewActor::AWSFWaterPreviewActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("WaterSource")));
#if WITH_EDITORONLY_DATA
	// 演示入口只保留在开发关卡中，打包时不让地图依赖 Shipping 排除的沙盒模块。
	bIsEditorOnlyActor = true;
#endif
}

bool AWSFWaterPreviewActor::CanPreview() const
{
	if (!GetWorld() || !GetWorld()->IsGameWorld()
		|| (IsValid(Scenario) && (Scenario->GetLevel() != GetLevel() || Scenario->bAutoStart))) { return false; }
	const auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	return !Battle || !Battle->IsBattleActive();
}

void AWSFWaterPreviewActor::BeginPlay()
{
	Super::BeginPlay();
	if (!CanPreview() || GetNetMode() == NM_DedicatedServer)
	{
		SetActorTickEnabled(false);
		return;
	}
	// 只在游戏视口挂载调试层，不改变鼠标捕获和焦点。
	if (UGameViewportClient* Client = GetWorld()->GetGameViewport())
	{
		Panel = SNew(SWSFWaterPreview);
		Viewport = Client;
		Client->AddViewportWidgetContent(Panel.ToSharedRef(), 10);
	}
	HintSeconds = 6.f;
	bStartPending = bAutoPreview;
	if (bAutoPreview)
	{
		// 地形已装配时在第一个 Tick 之前建立回退点，首次着色耗时不能额外抽一刻井水。
		// 流式加载顺序相反时仍等待地形完成 BeginPlay，避免抢先创建水文会话。
		bool bAmbiguous = false;
		const auto* Map = AWSFTerrainActor::FindInLevel(GetLevel(), bAmbiguous);
		if (Map && Map->ReadMapEnvironment() && StartPreview())
		{
			bStartPending = false;
			RefreshPanel();
		}
	}
}

bool AWSFWaterPreviewActor::StartPreview()
{
	if (!CanPreview() || bPreviewActive) { return false; }
	bool bAmbiguous = false;
	Terrain = AWSFTerrainActor::FindInLevel(GetLevel(), bAmbiguous);
	if (!Terrain.IsValid() || !Terrain->BeginWaterControl(this))
	{
		UE_LOG(LogWSFSandbox, Warning, TEXT("水体演示需要同关卡唯一地形，并启用地图水循环。"));
		return false;
	}
	bPreviewActive = true;
	Mode = EWSFWaterPreviewCommand::Cycle;
	Applied = EWSFWaterPreviewCommand::Reset;
	StepInCycle = 0;
	bPaused = false;
	Remainder = 0.;
	RefreshWater();
	return true;
}

void AWSFWaterPreviewActor::StopPreview()
{
	RestoreView();
	ClearTour();
	if (Terrain.IsValid()) { Terrain->EndWaterControl(this); }
	Terrain.Reset();
	bPreviewActive = false;
	RiseCm = FloodedM2 = SoilPercent = 0.f;
	MuddyCells = 0;
	Budget = {};
	bPaused = false;
	Mode = EWSFWaterPreviewCommand::Reset;
	HintSeconds = 3.f;
}

// 调试只向原有边界列表追加圆形试验区内的河床断面。按行合并相同水位的格，不改写水柱。
bool AWSFWaterPreviewActor::ApplyForcing(EWSFWaterPreviewCommand Phase)
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterPreviewPorts);
	using E = EWSFWaterPreviewCommand;
	const auto* Before = Terrain->GetWaterBaseline(this);
	if (!Before) { return false; }
	auto Ports = Before->Config.Boundaries;
	const auto& Field = Terrain->FieldAsset->Field;
	FWSFWaterWeather Weather;
	if (Phase == E::Rain)
	{
		Weather.RainMmPerHour = 30.f;
		Weather.TimeScale = 600.f;
	}
	else if (Phase == E::Dry)
	{
		Weather.EvaporationMmPerHour = .4f;
		Weather.TimeScale = 16200.f;
	}
	else if (Phase == E::Inject || Phase == E::Drain)
	{
		const FVector Point = GetActorLocation();
		const FVector2f Center(float(Point.X), float(Point.Y));
		const bool bDrain = Phase == E::Drain;
		const float FlowPerCell = FMath::Square(Field.CellSize * .01f) * .8f;
		// 包围盒只缩小候选范围，最终仍按原来的浮点格心距离和固定行序合并断面。
		// 两端各保留一个格距，覆盖格心恰落圆周及格号换算的舍入偏差。
		const FVector2f Extent(FMath::Abs(RadiusCm), FMath::Abs(RadiusCm));
		const FIntPoint Low = Field.WorldToCell(Center - Extent);
		const FIntPoint High = Field.WorldToCell(Center + Extent);
		const int32 X0 = FMath::Max(0, FMath::Clamp(Low.X, 0, Field.GridWidth) - 1);
		const int32 Y0 = FMath::Max(0, FMath::Clamp(Low.Y, 0, Field.GridHeight) - 1);
		const int32 X1 = FMath::Min(Field.GridWidth, FMath::Clamp(High.X, 0, Field.GridWidth) + 2);
		const int32 Y1 = FMath::Min(Field.GridHeight, FMath::Clamp(High.Y, 0, Field.GridHeight) + 2);
		Ports.Reserve(Ports.Num() + FMath::Max(0, Y1 - Y0));
		for (int32 Y = Y0; Y < Y1; ++Y)
		{
			FWSFWaterBoundary* Run = nullptr;
			for (int32 X = X0; X < X1; ++X)
			{
				const int32 I = Field.GetCellIndex(X, Y);
				if (Before->DepthCm[I] <= 0.f || (Field.CellToWorldCenter(X, Y) - Center).SizeSquared() > RadiusCm * RadiusCm) { continue; }
				const float Level = Field.Cells[I].BaseHeight + Before->DepthCm[I] + (bDrain ? 0.f : MaxRiseCm);
				if (!Run || Run->Last.X + 1 != X || Run->WaterLevelCm != Level)
				{
					Run = &Ports.AddDefaulted_GetRef();
					Run->First = FIntPoint(X, Y);
					Run->WaterLevelCm = Level;
					Run->bLimitLevel = true;
					Run->bOutlet = bDrain;
				}
				Run->Last = FIntPoint(X, Y);
				Run->FlowM3PerSecond += FlowPerCell;
			}
		}
	}
	if (!Terrain->SetControlledWaterForcing(this, Weather, Ports)) { return false; }
	Applied = Phase;
	return true;
}

void AWSFWaterPreviewActor::EndPlay(const EEndPlayReason::Type Reason)
{
	StopPreview();
	if (Viewport.IsValid() && Panel.IsValid()) { Viewport->RemoveViewportWidgetContent(Panel.ToSharedRef()); }
	Panel.Reset();
	Viewport.Reset();
	Super::EndPlay(Reason);
}

void AWSFWaterPreviewActor::CalcCamera(float DeltaTime, FMinimalViewInfo& OutResult)
{
	const auto* Shot = Observation();
	const FVector Offset = Shot && !Shot->Offset.IsNearlyZero() ? Shot->Offset : ViewOffset;
	OutResult.Location = (Shot ? Shot->Focus : GetActorLocation()) + Offset;
	OutResult.Rotation = (-Offset).Rotation();
	OutResult.FOV = 68.f;
}

void AWSFWaterPreviewActor::RestoreView()
{
	if (PreviousView.IsValid() && GetWorld())
	{
		APlayerController* PC = GetWorld()->GetFirstPlayerController();
		if (PC && PC->GetViewTarget() == this) { PC->SetViewTarget(PreviousView.Get()); }
	}
	PreviousView.Reset();
}

void AWSFWaterPreviewActor::WaterCommand(EWSFWaterPreviewCommand Command)
{
	using ECommand = EWSFWaterPreviewCommand;
	if (Command == ECommand::Toggle)
	{
		if (bPreviewActive) { StopPreview(); }
		else if (!StartPreview()) { return; }
		RefreshPanel();
		return;
	}
	if (!bPreviewActive || !CanPreview() || !Terrain.IsValid()) { return; }
	if (Command == ECommand::View)
	{
		if (APlayerController* PC = GetWorld()->GetFirstPlayerController())
		{
			if (PC->GetViewTarget() == this) { RestoreView(); }
			else { Observe(); }
		}
		return;
	}
	if (Command >= ECommand::Groundwater && !Tour.bEnabled) { return; }
	// 仅切换观察镜头无需取消；暂停、复位或换指令都不能发布旧指令的预计算。
	Terrain->CancelControlledWater(this);
	if (Command == ECommand::Pause)
	{
		if (bTourComplete) { WaterCommand(Mode); return; }
		if (Mode == ECommand::Reset) { Mode = ECommand::Cycle; }
		else { bPaused = !bPaused; }
	}
	else
	{
		const bool bWasTour = Observation() != nullptr;
		ClearTour();
		Mode = Command;
		bPaused = false;
		Remainder = 0.;
		StepInCycle = 0;
		if (bWasTour || Observation() || Mode == ECommand::Reset || Mode == ECommand::Cycle)
		{
			if (!Terrain->ResetControlledWater(this, true)) { StopPreview(); return; }
			Applied = ECommand::Reset;
			if (Observation())
			{
				LastOutflow = Terrain->ReadMapEnvironment()->GetWaterBudget().OutflowM3;
				if (!PrepareTourStep())
				{
					UE_LOG(LogWSFSandbox, Warning, TEXT("流域演示配置不完整，请核对地形水循环和演示观察点。"));
					WaterCommand(ECommand::Reset);
					return;
				}
				Observe();
			}
			else if (bWasTour) { RestoreView(); }
			RefreshWater();
		}
	}
	RefreshPanel();
}

void AWSFWaterPreviewActor::HandleKeys(APlayerController& Controller)
{
	using ECommand = EWSFWaterPreviewCommand;
	if (Controller.WasInputKeyJustPressed(EKeys::H)) { WaterCommand(ECommand::Toggle); }
	else if (bPreviewActive)
	{
		if (Controller.WasInputKeyJustPressed(EKeys::One)) { WaterCommand(ECommand::Inject); }
		else if (Controller.WasInputKeyJustPressed(EKeys::Two)) { WaterCommand(ECommand::Drain); }
		else if (Controller.WasInputKeyJustPressed(EKeys::Three)) { WaterCommand(ECommand::Cycle); }
		else if (Controller.WasInputKeyJustPressed(EKeys::Four)) { WaterCommand(ECommand::Rain); }
		else if (Controller.WasInputKeyJustPressed(EKeys::Five)) { WaterCommand(ECommand::Dry); }
		else if (Tour.bEnabled && Controller.WasInputKeyJustPressed(EKeys::Six)) { WaterCommand(ECommand::Groundwater); }
		else if (Tour.bEnabled && Controller.WasInputKeyJustPressed(EKeys::Seven)) { WaterCommand(ECommand::Reservoir); }
		else if (Tour.bEnabled && Controller.WasInputKeyJustPressed(EKeys::Eight)) { WaterCommand(ECommand::Winter); }
		else if (Tour.bEnabled && Controller.WasInputKeyJustPressed(EKeys::Nine)) { WaterCommand(ECommand::Farming); }
		else if (Tour.bEnabled && Controller.WasInputKeyJustPressed(EKeys::Zero)) { WaterCommand(ECommand::River); }
		else if (Controller.WasInputKeyJustPressed(EKeys::P)) { WaterCommand(ECommand::Pause); }
		else if (Controller.WasInputKeyJustPressed(EKeys::R)) { WaterCommand(ECommand::Reset); }
		else if (Controller.WasInputKeyJustPressed(EKeys::V)) { WaterCommand(ECommand::View); }
	}
}

void AWSFWaterPreviewActor::RefreshWater()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterPreviewStats);
	const auto* Before = Terrain->GetWaterBaseline(this);
	if (!Before) { return; }
	const auto& Env = *Terrain->ReadMapEnvironment();
	Budget = Env.GetWaterBudget();
	MuddyCells = Env.GetMuddyCellCount();
	const auto Depth = Env.GetWaterDepthCells();
	const float Area = FMath::Square(Before->CellSize * .01f);
	const double MaxSoil = double(Area) * Depth.Num() * Before->Config.SoilCapacityMm * .001;
	SoilPercent = MaxSoil > 0. ? float(100. * Budget.SoilM3 / MaxSoil) : 0.f;
	int32 Flooded = 0;
	RiseCm = 0.f;
	// 两个指标都只取当前有正水深的格。每步从零归约，最高水位回落、旧河段退干都不会残留。
	Env.VisitWaterCellRanges([&](int32 Begin, int32 End)
	{
		for (int32 I = Begin; I < End; ++I)
		{
			if (Before->DepthCm[I] > 0.f) { RiseCm = FMath::Max(RiseCm, Depth[I] - Before->DepthCm[I]); }
			else if (Depth[I] >= 1.f) { ++Flooded; }
		}
	});
	FloodedM2 = Flooded * Area;
	if (Observation()) { RefreshTour(); }
}

void AWSFWaterPreviewActor::RefreshPanel()
{
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_WaterPreviewPanel);
	using E = EWSFWaterPreviewCommand;
	if (!Panel) { return; }
	Panel->SetVisibility(EVisibility::HitTestInvisible);
	if (!bPreviewActive) { Panel->ShowHint(); return; }
	if (Observation())
	{
		Panel->ShowPreview(Stage, RiseCm, FloodedM2, bPaused, Readout, true);
		return;
	}
	const E Active = Mode == E::Cycle ? WSFWaterPreview::PhaseAt(StepInCycle) : Mode;
	FString Phase = Mode == E::Cycle ? TEXT("自动 · ") : TEXT("");
	switch (Active)
	{
	case E::Rain: Phase += TEXT("降雨 30 mm/h ×600"); break;
	case E::Dry: Phase += TEXT("蒸散 0.4 mm/h ×16200"); break;
	case E::Inject: Phase += TEXT("局部注水"); break;
	case E::Drain: Phase += TEXT("局部退水"); break;
	case E::Cycle: Phase += TEXT("漫滩"); break;
	default: Phase += Mode == E::Cycle ? TEXT("雨后观察") : TEXT("已复位"); break;
	}
	const FString Stats = FString::Printf(TEXT("累计 m³    降雨 %.0f    来水 %.0f    外排 %.0f    蒸散 %.0f    差额 %.3f    |    土壤 %.1f%%    泥泞 %d 格"),
		Budget.RainM3, Budget.InflowM3, Budget.OutflowM3 + Budget.DrainageM3, Budget.EvaporationM3,
		Budget.ResidualM3, SoilPercent, MuddyCells);
	Panel->ShowPreview(Phase, RiseCm, FloodedM2, bPaused, Stats, Tour.bEnabled);
}

void AWSFWaterPreviewActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	using namespace WSFWaterPreview;
	using E = EWSFWaterPreviewCommand;
	if (!CanPreview() || (bPreviewActive && (!Terrain.IsValid() || !Terrain->HasWaterControl(this))))
	{
		if (bPreviewActive) { StopPreview(); }
		if (Panel) { Panel->SetVisibility(EVisibility::Collapsed); }
		return;
	}
	if (bStartPending)
	{
		bStartPending = false;
		if (!bPreviewActive) { WaterCommand(E::Toggle); }
	}
	if (APlayerController* PC = GetWorld()->GetFirstPlayerController()) { HandleKeys(*PC); }
	if (!bPreviewActive)
	{
		if (Panel && HintSeconds > 0.f)
		{
			HintSeconds -= DeltaSeconds;
			if (HintSeconds <= 0.f) { Panel->SetVisibility(EVisibility::Collapsed); }
		}
		return;
	}
	if (bPaused || Mode == E::Reset) { return; }
	Remainder += FMath::Clamp(double(DeltaSeconds), 0., .2);
	if (Mode == E::Cycle && StepInCycle == CycleEnd)
	{
		if (Remainder < .2) { return; }
		WaterCommand(E::Cycle);
		return;
	}
	const E Phase = Mode == E::Cycle ? PhaseAt(StepInCycle) : Mode;
	if (Observation())
	{
		if (!PrepareTourStep()) { WaterCommand(E::Reset); return; }
	}
	else if (Phase != Applied && !ApplyForcing(Phase)) { StopPreview(); RefreshPanel(); return; }
	const float Wetness = Phase == E::Rain ? 1.f : 0.f;
	if (Remainder < .2)
	{
		Terrain->PrepareControlledWater(this, Remainder, Wetness);
		return;
	}
	Remainder -= .2;
	if (!Terrain->StepControlledWater(this, 1, Wetness, true))
	{
		StopPreview();
		RefreshPanel();
		return;
	}
	++StepInCycle;
	if (Observation() && !FinishTourStep()) { WaterCommand(E::Reset); return; }
	// 手动气象按一次完整过程暂停。防止离开编辑器时持续放大雨强淹没全图。
	if ((Mode == E::Rain && StepInCycle == RainEnd) || (Mode == E::Dry && StepInCycle == DryEnd - DrainEnd))
	{
		StepInCycle = 0;
		bPaused = true;
	}
	RefreshWater();
	RefreshPanel();
}

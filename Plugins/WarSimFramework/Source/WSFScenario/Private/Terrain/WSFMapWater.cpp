// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainActor.h"

#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFCampaignScenario.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFMapWaterPipeline.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFEnvironmentSimulator.h"
#include "WSFScenarioModule.h"

/** 仅空场景需要独立时钟。地形数据由关卡持有，城建、战斗和预演读取同一张格心图。 */
struct FWSFMapWaterSession
{
	FWSFEnvironmentSimulator Environment;
	// 复用战术场地的地表编译规则。纯底图只借用原场地，混合地表才持有运行时副本。
	FWSFMapWaterPipeline::FGroundVersion Compiled;
	const FWSFBattleField25D& Grid(const UWSFBattleFieldAsset& Asset) const { return Compiled ? *Compiled : Asset.Field; }
	FWSFBattleEnvironmentState Climate;
	FWSFDeterministicRng Random{1};
	double Remainder = 0.;
	TWeakObjectPtr<UObject> Controller;
	TOptional<FWSFWaterCheckpoint> BeforeControl;
	// 同帧多个请求只呈现最终状态。只记录帧号和过渡时长，不跨帧借用可变图层。
	TOptional<uint64> PendingDisplay;
	float PendingBlend = 0.f;
	double RetireShoreAfter = 0.;
	// 游戏时钟停顿不会导致频繁重配。演示暂停或静水持续五秒后归还后台工作区。
	double RetireWorkAfter = 0.;
	bool bFollowingBattle = false;
	uint32 Revision = 0;
	// 最后声明，确保析构时先收回只读借用，再释放环境。
	FWSFMapWaterPipeline Pipeline;
};

FWSFEnvironmentSimulator* AWSFTerrainActor::GetMapEnvironment() const
{
	if (MapWater) { MapWater->Pipeline.Cancel(true); }
	return MapWater ? &MapWater->Environment : nullptr;
}

const FWSFEnvironmentSimulator* AWSFTerrainActor::ReadMapEnvironment() const
{
	return MapWater ? &MapWater->Environment : nullptr;
}

UWSFWaterSurfaceComponent* AWSFTerrainActor::GetWaterSurface() const
{
	return WaterSurface.Get();
}

const FWSFWaterState* AWSFTerrainActor::GetWaterBaseline(const UObject* ControlOwner) const
{
	return HasWaterControl(ControlOwner) ? &MapWater->BeforeControl->GetState() : nullptr;
}

bool AWSFTerrainActor::CaptureMapWater(FWSFWaterState& Out) const
{
	if (!MapWater) { return false; }
	// 临时调试的加速天气和注排指令不会混入战局。预检和实际部署都取借用前的水情。
	if (MapWater->BeforeControl)
	{
		Out = MapWater->BeforeControl->GetState();
		return true;
	}
	return MapWater->Environment.CaptureWaterState(Out);
}

bool AWSFTerrainActor::StartMapWater()
{
	if (!FieldAsset || !FieldAsset->WaterCycle.bEnabled)
	{
		ReleaseWaterSurface();
		MapWater.Reset();
		return false;
	}
	if (MapWater) { return UpdateMapWater(MapWater->Grid(*FieldAsset), &MapWater->Environment); }
	// 战略拥有的城市只接受战略时钟送来的快照，避免流送地形在交接的首帧额外推进天气。
	for (TActorIterator<AWSFCampaignScenario> It(GetWorld()); It; ++It) { return false; }

	FWSFScenarioPlan Plan;
	FWSFBattleEnvironmentState Climate;
	for (TActorIterator<AWSFBattleScenario> It(GetWorld()); It; ++It)
	{
		if (It->GetLevel() == GetLevel() && IsValid(It->Preset))
		{
			Climate = It->Preset->Environment;
			Plan.WaterRegions = It->Preset->WaterRegions;
			break;
		}
	}
	FString Error;
	auto NewSession = MakeShared<FWSFMapWaterSession>();
	if (FieldAsset->NeedsSurfaceCompilation())
	{
		auto Compiled = MakeShared<FWSFBattleField25D, ESPMode::ThreadSafe>(FieldAsset->Field);
		if (!FieldAsset->Layers.CompileSurfaces(*Compiled, Error))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("地图水文无法解析主地表：%s"), *Error);
			return false;
		}
		// 此后只持有 const 共享引用。战斗在自己的战场上形变，重新装配时才会获得新版本。
		NewSession->Compiled = MoveTemp(Compiled);
	}
	const FWSFBattleField25D& Field = NewSession->Grid(*FieldAsset);
	if (!Plan.BindWater(*FieldAsset, GetLevel(), Error) || !Plan.ApplyInitialWater(Field, NewSession->Environment, &Error))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("地图水文装配失败：%s"), *Error);
		return false;
	}
	NewSession->Climate = Climate;
	MapWater = MoveTemp(NewSession);
	UE_LOG(LogWSFScenario, Display, TEXT("地图水文就绪。格数 %d，初始水区 %d，边界 %d，地表水 %.2f m³"),
		Field.GetNumCells(), Plan.WaterRegions.Num(), Plan.WaterCycle.Boundaries.Num(), MapWater->Environment.GetWaterBudget().SurfaceM3);
	return UpdateMapWater(MapWater->Grid(*FieldAsset), &MapWater->Environment);
}

void AWSFTerrainActor::ReleaseWaterSurface()
{
	if (MapWater)
	{
		MapWater->Pipeline.Release();
		MapWater->PendingDisplay.Reset();
	}
	if (IsValid(WaterSurface)) { WaterSurface->DestroyComponent(); }
	WaterSurface = nullptr;
}

bool AWSFTerrainActor::UpdateMapWater(const FWSFBattleField25D& Field, const FWSFEnvironmentSimulator* Env,
	const FWSFWaterState* City, float BlendSeconds)
{
	if (!FieldAsset || bBattleActive || !SurfaceComponent.IsValid()) { return false; }
	if (MapWater) { MapWater->PendingDisplay.Reset(); }
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_MapWaterDisplay);
	const double Start = FPlatformTime::Seconds();
	if (City) { SurfaceComponent->UpdateSoilMoisture(Field, *City); }
	else
	{
		// 单个连续延迟步才允许使用上一步的湿色变化范围。跨源、瞬时复位和多步追赶走全量校验。
		SurfaceComponent->UpdateSoilMoisture(Field, Env, BlendSeconds,
			BlendSeconds > 0.f && MapWater && !MapWater->Pipeline.IsEscaped() && Env == &MapWater->Environment);
	}
	const double Soil = FPlatformTime::Seconds();
	if (!FieldAsset->WaterMaterial)
	{
		if (IsValid(WaterSurface)) { WaterSurface->DestroyComponent(); }
		WaterSurface = nullptr;
		return true;
	}
	if (!IsValid(WaterSurface))
	{
		WaterSurface = NewObject<UWSFWaterSurfaceComponent>(this, NAME_None, RF_Transient | RF_DuplicateTransient);
		WaterSurface->RegisterComponent();
	}
	if (!WaterSurface->IsRegistered()) { return false; }
	const float Duration = BlendSeconds > 0.f && UWSFWaterSurfaceComponent::SupportsInterpolation(FieldAsset->WaterMaterial)
		? BlendSeconds : 0.f;
	const bool bUpdated = City ? WaterSurface->Update(Field, City->DepthCm, FieldAsset->WaterMaterial, nullptr, City->Frozen, City->Season.IceCm)
		: Env && WaterSurface->UpdateEnvironment(Field, *Env, FieldAsset->WaterMaterial, nullptr, Duration,
			!MapWater || !MapWater->bFollowingBattle);
	if (MapWater && WaterSurface->HasPendingShoreline())
	{
		// 正常连续推进由下次呈现顺便回收。多留少许帧间抖动余量，避免在求解帧又做一次显示。
		MapWater->RetireShoreAfter = GetWorld()->GetTimeSeconds() + Duration + .05;
	}
	UE_LOG(LogWSFScenario, Verbose, TEXT("WaterDisplay soil_ms=%.4f surface_ms=%.4f blocks=%d triangles=%d blend=%.3f retiring=%d"),
		(Soil - Start) * 1000., (FPlatformTime::Seconds() - Soil) * 1000., WaterSurface->GetBlockCount(), WaterSurface->GetTriangleCount(),
		Duration, WaterSurface->HasPendingShoreline());
	return bUpdated;
}

bool AWSFTerrainActor::PresentMapWater(bool bDeferDisplay, float BlendSeconds)
{
	const auto& Grid = MapWater->Grid(*FieldAsset);
	// 只把空场景的大图显示移出求解帧。小图、未注册的手动驱动和需要即时反馈的调用仍然同步。
	// 同帧复位或多次手动推进只呈现最新权威状态，避免积压或旧水情回跳。
	if (bDeferDisplay && IsActorTickEnabled() && Grid.GetNumCells() >= 65536)
	{
		MapWater->PendingBlend = MapWater->PendingDisplay ? 0.f : BlendSeconds;
		MapWater->PendingDisplay = GFrameCounter;
		return true;
	}
	return UpdateMapWater(Grid, &MapWater->Environment, nullptr, BlendSeconds);
}

bool AWSFTerrainActor::ShowCityWater(const FWSFWaterState& State, FString& Error)
{
	if (!FieldAsset || !State.Validate(FieldAsset->Field, Error)) { return false; }
	if (GetNetMode() == NM_DedicatedServer) { return true; }
	if (!UpdateMapWater(FieldAsset->Field, nullptr, &State))
	{
		Error = TEXT("城建水面与地形数据不匹配");
		return false;
	}
	return true;
}

void AWSFTerrainActor::TickMapWater(float Seconds)
{
	if (!MapWater || !FieldAsset || !SurfaceComponent.IsValid()) { return; }
	// 自定义静态地面的战场不创建战时地形宿主。此时本组件只显示战局已经算好的水情。
	const auto* Battle = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (Battle && Battle->IsBattleActive())
	{
		MapWater->Pipeline.Release();
		MapWater->PendingDisplay.Reset();
		const auto& Sim = Battle->GetSimulation();
		if ((!MapWater->bFollowingBattle || MapWater->Revision != Sim.GetTerrainRenderRevision())
			&& Sim.GetBattleField().GetNumCells() == FieldAsset->Field.GetNumCells())
		{
			MapWater->Revision = Sim.GetTerrainRenderRevision();
			MapWater->bFollowingBattle = true;
			UpdateMapWater(Sim.GetBattleField(), &Sim.GetEnvironmentSimulator());
		}
		return;
	}
	if (MapWater->bFollowingBattle)
	{
		MapWater->bFollowingBattle = false;
		UpdateMapWater(MapWater->Grid(*FieldAsset), &MapWater->Environment);
	}
	if (MapWater->PendingDisplay && MapWater->PendingDisplay.GetValue() != GFrameCounter)
	{
		if (!PresentMapWater(false, MapWater->PendingBlend))
		{
			UE_LOG(LogWSFScenario, Warning, TEXT("无法提交地图水情显示，检查地形组件和水面材质。"));
		}
	}
	// 控制器暂停或水文休眠后没有下一个求解步。按游戏时钟仅收尾一次，地表颜色由 GPU 自行到达终点。
	if (!MapWater->PendingDisplay && IsValid(WaterSurface) && WaterSurface->HasPendingShoreline()
		&& GetWorld()->GetTimeSeconds() >= MapWater->RetireShoreAfter)
	{
		WaterSurface->UpdateEnvironment(MapWater->Grid(*FieldAsset), MapWater->Environment, FieldAsset->WaterMaterial,
			nullptr, 0.f, !MapWater->bFollowingBattle);
	}
	if (MapWater->Pipeline.HasStorage() && !MapWater->Pipeline.IsPending()
		&& GetWorld()->GetTimeSeconds() >= MapWater->RetireWorkAfter)
	{
		MapWater->Pipeline.Release();
	}
	if (MapWater->Controller.IsValid()) { return; }
	if (MapWater->BeforeControl) { EndWaterControl(nullptr); }
	MapWater->Remainder += FMath::Max(Seconds, 0.f);
	if (MapWater->Remainder < .2)
	{
		PrepareControlledWater(nullptr, MapWater->Remainder, MapWater->Climate.AmbientWetness);
		return;
	}
	const int32 Steps = FMath::Min(4, FMath::FloorToInt(MapWater->Remainder * 5.));
	MapWater->Remainder -= .2 * Steps;
	StepControlledWater(nullptr, Steps, MapWater->Climate.AmbientWetness, true);
}

bool AWSFTerrainActor::HasWaterControl(const UObject* ControlOwner) const
{
	return MapWater && MapWater->Controller.Get() == ControlOwner && MapWater->BeforeControl.IsSet();
}

bool AWSFTerrainActor::BeginWaterControl(UObject* ControlOwner)
{
	if (!IsValid(ControlOwner) || bBattleActive || !IsValid(FieldAsset)) { return false; }
	if (!MapWater && !StartMapWater()) { return false; }
	if (MapWater->BeforeControl) { return HasWaterControl(ControlOwner); }
	MapWater->Pipeline.Cancel();
	FString Error;
	if (!FieldAsset || !MapWater->Environment.CaptureWaterCheckpoint(MapWater->Grid(*FieldAsset), MapWater->BeforeControl.Emplace(), Error))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("建立地图水情回退点失败：%s"), *Error);
		MapWater->BeforeControl.Reset();
		return false;
	}
	MapWater->Controller = ControlOwner;
	return true;
}

bool AWSFTerrainActor::ResetControlledWater(UObject* ControlOwner, bool bDeferDisplay)
{
	if (!HasWaterControl(ControlOwner) || !IsValid(FieldAsset)) { return false; }
	TRACE_CPUPROFILER_EVENT_SCOPE(WSF_MapWaterRestore);
	const double Start = FPlatformTime::Seconds();
	MapWater->Pipeline.Cancel();
	FString Error;
	if (!MapWater->Environment.RestoreWaterCheckpoint(MapWater->Grid(*FieldAsset), MapWater->BeforeControl.GetValue(), Error))
	{
		UE_LOG(LogWSFScenario, Warning, TEXT("恢复地图水情失败：%s"), *Error);
		return false;
	}
	MapWater->PendingDisplay.Reset();
	UE_LOG(LogWSFScenario, Verbose, TEXT("WaterReset restore_ms=%.4f"), (FPlatformTime::Seconds() - Start) * 1000.);
	if (!bBattleActive && !MapWater->bFollowingBattle && SurfaceComponent.IsValid()) { return PresentMapWater(bDeferDisplay); }
	return true;
}

void AWSFTerrainActor::EndWaterControl(UObject* ControlOwner)
{
	if (!HasWaterControl(ControlOwner)) { return; }
	ResetControlledWater(ControlOwner);
	MapWater->Controller.Reset();
	MapWater->BeforeControl.Reset();
}

bool AWSFTerrainActor::SetControlledWaterForcing(UObject* ControlOwner, const FWSFWaterWeather& Weather,
	const TArray<FWSFWaterBoundary>& Ports)
{
	if (!HasWaterControl(ControlOwner) || bBattleActive || !IsValid(FieldAsset) || !Weather.IsValid()) { return false; }
	MapWater->Pipeline.ChangeForcing();
	auto& Env = MapWater->Environment;
	return Env.SetWaterBoundaries(MapWater->Grid(*FieldAsset), Ports) && Env.SetWaterWeather(Weather);
}

bool AWSFTerrainActor::EnableControlledSeason(UObject* ControlOwner)
{
	if (!IsValid(ControlOwner) || !HasWaterControl(ControlOwner) || bBattleActive || !IsValid(FieldAsset)) { return false; }
	MapWater->Pipeline.Cancel();
	FString Error;
	if (MapWater->Environment.EnableWaterSeason(MapWater->Grid(*FieldAsset), Error)) { return true; }
	UE_LOG(LogWSFScenario, Warning, TEXT("%s"), *Error);
	return false;
}

int32 AWSFTerrainActor::ShatterControlledIce(UObject* ControlOwner, FVector2f Center, float RadiusCm)
{
	if (!IsValid(ControlOwner) || !HasWaterControl(ControlOwner) || bBattleActive || !IsValid(FieldAsset)
		|| Center.ContainsNaN() || !FMath::IsFinite(RadiusCm) || RadiusCm <= 0.f) { return 0; }
	MapWater->Pipeline.Cancel();
	TArray<FIntPoint> Broken;
	if (!MapWater->Environment.ShatterFrozenIceCircle(MapWater->Grid(*FieldAsset), Center, RadiusCm, 0.f, Broken)) { return 0; }
	// 物理破冰只改变冰面与通行代价。结算脏块后，下一步仍能安全借用只读发布态。
	MapWater->Environment.RefreshHazardCosts(MapWater->Grid(*FieldAsset));
	PresentMapWater(true);
	return Broken.Num();
}

void AWSFTerrainActor::PrepareControlledWater(UObject* ControlOwner, double Elapsed, float WeatherWetness)
{
	if (!MapWater || !FieldAsset || bBattleActive || MapWater->bFollowingBattle || !SurfaceComponent.IsValid()
		|| MapWater->Controller.Get() != ControlOwner || !FMath::IsFinite(WeatherWetness) || !(Elapsed >= 0. && Elapsed < .2)) { return; }
	auto Climate = MapWater->Climate;
	Climate.AmbientWetness = FMath::Clamp(WeatherWetness, 0.f, 1.f);
	auto& Env = MapWater->Environment;
	const auto& Stats = Env.GetWaterWorkStats();
	// 静水且没有其他输入时仍按期运行完整同步入口，保留唤醒、冰情和地床变化检查。
	// 持续气象、土壤转移及边界输水不能只凭明水休眠提前退出。
	if (!MapWater->Pipeline.IsPending() && Env.IsWaterSleeping() && !Stats.bGlobalExchange
		&& Stats.WeatherCells == 0 && Env.GetWaterCycleConfig().Boundaries.IsEmpty()
		&& !Env.GetWaterCycleConfig().Season.IsEnabled() && Env.GetWaterCycleConfig().Supply.IsEmpty()
		&& Env.GetWaterCycleConfig().Works.IsEmpty()) { return; }
	MapWater->RetireWorkAfter = GetWorld()->GetTimeSeconds() + 5.;
	MapWater->Pipeline.Prime(Env, MapWater->Grid(*FieldAsset), Climate, Elapsed, MapWater->Compiled,
		MapWater->PendingDisplay ? nullptr : SurfaceComponent.Get());
}

void AWSFTerrainActor::CancelControlledWater(UObject* ControlOwner)
{
	if (HasWaterControl(ControlOwner)) { MapWater->Pipeline.Cancel(); }
}

bool AWSFTerrainActor::StepControlledWater(UObject* ControlOwner, int32 Steps, float WeatherWetness, bool bDeferDisplay)
{
	if (!MapWater || !FieldAsset || bBattleActive || !SurfaceComponent.IsValid() || MapWater->Controller.Get() != ControlOwner
		|| Steps <= 0 || Steps > 16 || !FMath::IsFinite(WeatherWetness)) { return false; }
	auto Climate = MapWater->Climate;
	Climate.AmbientWetness = FMath::Clamp(WeatherWetness, 0.f, 1.f);
	const double Start = FPlatformTime::Seconds();
	bool bRefresh = false;
	auto& Env = MapWater->Environment;
	FWSFEnvironmentStepResult Prepared;
	const bool bPrepared = Steps == 1 && bDeferDisplay &&
		MapWater->Pipeline.Commit(Env, MapWater->Grid(*FieldAsset), Climate.AmbientWetness, Prepared);
	if (bPrepared) { bRefresh = Prepared.bVisualChanged || !Env.IsWaterSleeping(); }
	else { MapWater->Pipeline.Cancel(); }
	for (int32 I = bPrepared ? 1 : 0; I < Steps; ++I)
	{
		const auto Result = Env.Step5Hz(MapWater->Grid(*FieldAsset), Climate, SurfaceComponent->OptionalTerrainPalette, MapWater->Random);
		bRefresh |= Result.bVisualChanged || !Env.IsWaterSleeping();
	}
	const double Solved = FPlatformTime::Seconds();
	// 只给连续的单个 5 Hz 步做过渡。追步、同步查询与显式复位直接落到最新水情。
	const bool bSuccess = !bRefresh || PresentMapWater(bDeferDisplay, bDeferDisplay && Steps == 1 ? .2f : 0.f);
	// 性能采样只记录已经完成的工作。实际步长仍完全由环境时钟控制。
	const auto& Stats = Env.GetWaterWorkStats();
	UE_LOG(LogWSFScenario, Verbose,
		TEXT("WaterStep steps=%d sleep=%d solve_ms=%.4f view_ms=%.4f blocks=%d triangles=%d rain=%.3f in=%.3f out=%.3f evap=%.3f error=%.6f mud=%d queued=%d prepared=%d weather_cells=%d runs=%d weather_jobs=%d flood_cells=%d bands=%d hazard_blocks=%d hazard_jobs=%d facility_bytes=%llu"),
		Steps, Env.IsWaterSleeping() ? 1 : 0, (Solved - Start) * 1000., (FPlatformTime::Seconds() - Solved) * 1000.,
		WaterSurface ? WaterSurface->GetBlockCount() : 0, WaterSurface ? WaterSurface->GetTriangleCount() : 0,
		Env.GetWaterBudget().RainM3, Env.GetWaterBudget().InflowM3, Env.GetWaterBudget().OutflowM3,
		Env.GetWaterBudget().EvaporationM3, Env.GetWaterBudget().ResidualM3, Env.GetMuddyCellCount(), MapWater->PendingDisplay.IsSet(),
		bPrepared, Stats.WeatherCells, Stats.WeatherRuns, Stats.WeatherJobs, Stats.FloodCells, Stats.FloodBands,
		Stats.HazardBlocks, Stats.HazardJobs, uint64(Stats.FacilityBytes));
	return bSuccess;
}

bool AWSFTerrainActor::SetMapGateOpening(int32 Id, float Opening, UObject* ControlOwner)
{
	if (!FMath::IsFinite(Opening) || Opening < 0.f || Opening > 1.f) { return false; }
	return ChangeMapWaterWork(Id, Opening, ControlOwner);
}

bool AWSFTerrainActor::BreachMapDam(int32 Id, UObject* ControlOwner)
{
	return ChangeMapWaterWork(Id, {}, ControlOwner);
}

bool AWSFTerrainActor::ChangeMapWaterWork(int32 Id, TOptional<float> Opening, UObject* ControlOwner)
{
	const UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || World->bIsTearingDown || !MapWater || !IsValid(FieldAsset)
		|| bBattleActive || MapWater->bFollowingBattle || !SurfaceComponent.IsValid()) { return false; }
	// 静态战场同样接管水文，在地形下次 Tick 之前也不能修改战前状态。战略城市不创建地图水文会话。
	const auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	if (Battle && Battle->IsBattleActive()) { return false; }
	// 弱指针失效到下一帧归还时钟之间仍持有回退点，拒绝空指针冒充控制者。
	if (MapWater->BeforeControl ? !IsValid(ControlOwner) || !HasWaterControl(ControlOwner) : ControlOwner != nullptr)
	{
		return false;
	}
	auto& Env = MapWater->Environment;
	const auto& Works = Env.GetWaterCycleConfig().Works;
	const auto* Item = Works.Items.FindByPredicate([Id](const auto& Work) { return Work.Id == Id; });
	if (!Item || (Opening ? Item->Kind != EWSFWaterWorkKind::Gate || Item->Opening == Opening.GetValue()
		: Item->Kind != EWSFWaterWorkKind::Dam || Item->bBreached)) { return false; }
	// 无效和重复指令不打断预测。真正写入前先收回只读借用，等待下一步按原时钟计算，不在此处挪水。
	MapWater->Pipeline.ChangeForcing();
	return Opening ? Env.SetGateOpening(Id, Opening.GetValue()) : Env.BreachDam(Id);
}

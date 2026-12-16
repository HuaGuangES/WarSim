// Copyright WarSim Team. All Rights Reserved.

#include "Demo/WSFDemoBattleGameMode.h"

#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Components/LightComponent.h"
#include "Components/SkyLightComponent.h"
#include "Demo/WSFDemoBattleScenarioBuilder.h"
#include "Engine/DirectionalLight.h"
#include "Engine/SkyLight.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Time/WSFFixedTickClock.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFDemoBattleGameMode)

AWSFDemoBattleGameMode::AWSFDemoBattleGameMode()
{
	DefaultPawnClass = AWSFBattlePawn::StaticClass();
	PlayerControllerClass = AWSFBattlePlayerController::StaticClass();
	HUDClass = AWSFBattleSandboxHUD::StaticClass();
}

void AWSFDemoBattleGameMode::StartPlay()
{
	EnsureFallbackWorldLighting();
	EnsurePresentationActors();

	// Initialize the 1,600-unit battle session before Super::StartPlay() dispatches BeginPlay() to presentation actors
	LaunchOrResetDemoScenario();

	Super::StartPlay();

	// Snap commander camera onto the central Bowang River Ford and bind [再来一局] replay delegate
	BindAndFocusPlayerCommander(FVector2f::ZeroVector);
}

void AWSFDemoBattleGameMode::EnsureFallbackWorldLighting()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	bool bHasDirectionalLight = false;
	for (TActorIterator<ADirectionalLight> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			bHasDirectionalLight = true;
			break;
		}
	}

	if (!bHasDirectionalLight)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		// Primary warm sunlight casting crisp tactical cliff & crowd shadows
		ADirectionalLight* KeySunLight = World->SpawnActor<ADirectionalLight>(
			FVector(0.0f, 0.0f, 3200.0f),
			FRotator(-48.0f, -36.0f, 0.0f),
			SpawnParams);
		if (KeySunLight && KeySunLight->GetLightComponent())
		{
			ULightComponent* LightComp = KeySunLight->GetLightComponent();
			LightComp->SetMobility(EComponentMobility::Movable);
			LightComp->SetIntensity(6.5f);
			LightComp->SetLightColor(FLinearColor(1.0f, 0.96f, 0.89f));
			LightComp->SetCastShadows(true);
		}

		// Secondary shadowless cool sky-fill so completely empty levels without a SkyAtmosphere never have pitch-black shadow backsides
		ADirectionalLight* SkyFillLight = World->SpawnActor<ADirectionalLight>(
			FVector(0.0f, 0.0f, 2800.0f),
			FRotator(-34.0f, 144.0f, 0.0f),
			SpawnParams);
		if (SkyFillLight && SkyFillLight->GetLightComponent())
		{
			ULightComponent* FillComp = SkyFillLight->GetLightComponent();
			FillComp->SetMobility(EComponentMobility::Movable);
			FillComp->SetIntensity(1.85f);
			FillComp->SetLightColor(FLinearColor(0.72f, 0.84f, 1.0f));
			FillComp->SetCastShadows(false);
		}
	}

	bool bHasSkyLight = false;
	for (TActorIterator<ASkyLight> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			bHasSkyLight = true;
			break;
		}
	}

	if (!bHasSkyLight)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

		ASkyLight* SkyLight = World->SpawnActor<ASkyLight>(
			FVector(0.0f, 0.0f, 2400.0f),
			FRotator::ZeroRotator,
			SpawnParams);
		if (SkyLight && SkyLight->GetLightComponent())
		{
			USkyLightComponent* SkyComp = SkyLight->GetLightComponent();
			SkyComp->SetMobility(EComponentMobility::Movable);
			SkyComp->bLowerHemisphereIsBlack = false;
			SkyComp->SetIntensity(1.25f);
			SkyComp->RecaptureSky();
		}
	}
}

void AWSFDemoBattleGameMode::EnsurePresentationActors()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	ActiveTerrainActor = nullptr;
	for (TActorIterator<AWSFDynamicBattleTerrainActor> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			ActiveTerrainActor = *It;
			break;
		}
	}

	if (!ActiveTerrainActor)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ActiveTerrainActor = World->SpawnActor<AWSFDynamicBattleTerrainActor>(
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			SpawnParams);
	}

	ActiveCrowdRendererActor = nullptr;
	for (TActorIterator<AWSFBattleCrowdRendererActor> It(World); It; ++It)
	{
		if (IsValid(*It))
		{
			ActiveCrowdRendererActor = *It;
			break;
		}
	}

	if (!ActiveCrowdRendererActor)
	{
		FActorSpawnParameters SpawnParams;
		SpawnParams.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ActiveCrowdRendererActor = World->SpawnActor<AWSFBattleCrowdRendererActor>(
			FVector::ZeroVector,
			FRotator::ZeroRotator,
			SpawnParams);
	}
}

void AWSFDemoBattleGameMode::LaunchOrResetDemoScenario()
{
	UWorld* World = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem)
	{
		return;
	}

	EnsurePresentationActors();

	FWSFDemoScenarioPackage ScenarioPkg;
	const int32 ActiveSeed = BaseScenarioSeed + (ScenarioLaunchCounter++);
	FWSFDemoBattleScenarioBuilder::BuildBowangRiverValleyScenario(this, ScenarioPkg, ActiveSeed);

	if (!BattleSubsystem->StartNewBattleSession(
		ScenarioPkg.InitContext,
		ScenarioPkg.BattleField,
		ScenarioPkg.TroopTable,
		ScenarioPkg.HeroTable,
		ScenarioPkg.ReactionMatrix))
	{
		return;
	}

	RootedScenarioAssets = ScenarioPkg.CreatedAssets;

	if (ActiveTerrainActor)
	{
		ActiveTerrainActor->OptionalTerrainPalette = ScenarioPkg.InitContext.TerrainPalette;
	}

	FWSFDemoBattleScenarioBuilder::ApplyBowangEnvironmentSetup(BattleSubsystem->GetSimulation());
	BattleSubsystem->SetBattleTimeScale(1.0f, /*bAutoUnpause=*/true);

	BattleSubsystem->GetSimulation().AnnounceBanner(
		FText::FromString(TEXT("博望河谷 · 水火决战 — 战前布阵与军师奇策")),
		3.5f);

	if (ActiveTerrainActor)
	{
		ActiveTerrainActor->ForceRebuildTerrain();
	}

	BindAndFocusPlayerCommander(ScenarioPkg.CentralFordWorld2D);
}

void AWSFDemoBattleGameMode::BindAndFocusPlayerCommander(FVector2f FocusCenter2D)
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	UWSFBattleWorldSubsystem* BattleSubsystem = World->GetSubsystem<UWSFBattleWorldSubsystem>();

	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		AWSFBattlePlayerController* BattlePC = Cast<AWSFBattlePlayerController>(It->Get());
		if (!BattlePC)
		{
			continue;
		}

		BattlePC->CancelSkillAiming();
		BattlePC->OnRequestRestartScenario.RemoveAll(this);
		BattlePC->OnRequestRestartScenario.AddUObject(this, &AWSFDemoBattleGameMode::HandleRestartScenarioRequested);

		// Default-select the player's central vanguard squad for immediate PreBattle formation/deployment playability
		if (BattleSubsystem && BattleSubsystem->IsBattleActive())
		{
			const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
			const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
			for (const FWSFSquadRuntime& Squad : Sim.GetSquads())
			{
				if (Squad.FactionId == LeftFaction && Squad.AliveCount > 0)
				{
					BattlePC->SetSelectedSquadId(Squad.SquadId);
					break;
				}
			}
		}

		if (AWSFBattlePawn* BattlePawn = Cast<AWSFBattlePawn>(BattlePC->GetPawn()))
		{
			BattlePawn->FocusWorldPosition2D(FocusCenter2D, /*bInstantSnap=*/true);
		}
	}
}

void AWSFDemoBattleGameMode::HandleRestartScenarioRequested()
{
	LaunchOrResetDemoScenario();
}

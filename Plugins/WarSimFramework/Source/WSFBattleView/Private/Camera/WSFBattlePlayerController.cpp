// Copyright WarSim Team. All Rights Reserved.

#include "Camera/WSFBattlePlayerController.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/WSFBattlePawn.h"
#include "Components/InputComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattlePlayerController)

AWSFBattlePlayerController::AWSFBattlePlayerController()
{
	bShowMouseCursor = true;
	bEnableClickEvents = true;
	bEnableMouseOverEvents = true;
	DefaultMouseCursor = EMouseCursor::Default;
}

void AWSFBattlePlayerController::BeginPlay()
{
	Super::BeginPlay();

	bShowMouseCursor = true;

	FInputModeGameAndUI InputMode;
	InputMode.SetHideCursorDuringCapture(false);
	InputMode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
	SetInputMode(InputMode);
}

void AWSFBattlePlayerController::SetupInputComponent()
{
	Super::SetupInputComponent();

	if (!InputComponent)
	{
		return;
	}

	InputComponent->BindKey(EKeys::SpaceBar, IE_Pressed, this, &AWSFBattlePlayerController::TogglePauseBattle).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::One, IE_Pressed, this, &AWSFBattlePlayerController::HandleSpeed1x).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::Two, IE_Pressed, this, &AWSFBattlePlayerController::HandleSpeed2x).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::Three, IE_Pressed, this, &AWSFBattlePlayerController::HandleSpeed4x).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::Tab, IE_Pressed, this, &AWSFBattlePlayerController::HandleFocusNextHero).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::Escape, IE_Pressed, this, &AWSFBattlePlayerController::CancelSkillAiming).bExecuteWhenPaused = true;

	// F1~F5 Live Tactical Visual Telemetry Hotkeys
	FInputKeyBinding& BindF1 = InputComponent->BindKey(EKeys::F1, IE_Pressed, this, &AWSFBattlePlayerController::HandleToggleDebugF1);
	BindF1.bExecuteWhenPaused = true;
	BindF1.bConsumeInput = true;

	FInputKeyBinding& BindF2 = InputComponent->BindKey(EKeys::F2, IE_Pressed, this, &AWSFBattlePlayerController::HandleToggleDebugF2);
	BindF2.bExecuteWhenPaused = true;
	BindF2.bConsumeInput = true;

	FInputKeyBinding& BindF3 = InputComponent->BindKey(EKeys::F3, IE_Pressed, this, &AWSFBattlePlayerController::HandleToggleDebugF3);
	BindF3.bExecuteWhenPaused = true;
	BindF3.bConsumeInput = true;

	FInputKeyBinding& BindF4 = InputComponent->BindKey(EKeys::F4, IE_Pressed, this, &AWSFBattlePlayerController::HandleToggleDebugF4);
	BindF4.bExecuteWhenPaused = true;
	BindF4.bConsumeInput = true;

	FInputKeyBinding& BindF5 = InputComponent->BindKey(EKeys::F5, IE_Pressed, this, &AWSFBattlePlayerController::HandleToggleDebugF5);
	BindF5.bExecuteWhenPaused = true;
	BindF5.bConsumeInput = true;

	InputComponent->BindKey(EKeys::LeftMouseButton, IE_Pressed, this, &AWSFBattlePlayerController::HandleLeftMousePressed).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::RightMouseButton, IE_Pressed, this, &AWSFBattlePlayerController::HandleRightMousePressed).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::RightMouseButton, IE_Released, this, &AWSFBattlePlayerController::HandleRightMouseReleased).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::MiddleMouseButton, IE_Pressed, this, &AWSFBattlePlayerController::HandleMiddleMousePressed).bExecuteWhenPaused = true;
	InputComponent->BindKey(EKeys::MiddleMouseButton, IE_Released, this, &AWSFBattlePlayerController::HandleMiddleMouseReleased).bExecuteWhenPaused = true;

	InputComponent->BindAxisKey(EKeys::MouseWheelAxis, this, &AWSFBattlePlayerController::HandleMouseWheel).bExecuteWhenPaused = true;
}

void AWSFBattlePlayerController::ToggleDebugLayer(EWSFBattleDebugLayerFlags LayerFlag)
{
	const uint8 Bit = static_cast<uint8>(LayerFlag);
	if (Bit == 0)
	{
		ActiveDebugLayerMask = 0;
		return;
	}
	ActiveDebugLayerMask ^= Bit;
}

bool AWSFBattlePlayerController::IsDebugLayerEnabled(EWSFBattleDebugLayerFlags LayerFlag) const
{
	const uint8 Bit = static_cast<uint8>(LayerFlag);
	return Bit != 0 && (ActiveDebugLayerMask & Bit) != 0;
}

UWSFBattleWorldSubsystem* AWSFBattlePlayerController::GetBattleSubsystem() const
{
	UWorld* CurrentWorld = GetWorld();
	return CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
}

void AWSFBattlePlayerController::EnsureDefaultSelectedSquad()
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
	const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();

	if (SelectedSquadId.IsValid())
	{
		for (const FWSFSquadRuntime& Squad : Squads)
		{
			if (Squad.SquadId == SelectedSquadId && Squad.FactionId == LeftFaction && Squad.AliveCount > 0)
			{
				return;
			}
		}
	}

	SelectedSquadId.Invalidate();
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == LeftFaction && Squad.AliveCount > 0)
		{
			SelectedSquadId = Squad.SquadId;
			break;
		}
	}
}

void AWSFBattlePlayerController::PlayerTick(float DeltaTime)
{
	Super::PlayerTick(DeltaTime);

	EnsureDefaultSelectedSquad();

	AWSFBattlePawn* BattlePawn = Cast<AWSFBattlePawn>(GetPawn());
	if (BattlePawn)
	{
		float RightPan = 0.0f;
		float UpPan = 0.0f;

		if (IsInputKeyDown(EKeys::D) || IsInputKeyDown(EKeys::Right))
		{
			RightPan += 1.0f;
		}
		if (IsInputKeyDown(EKeys::A) || IsInputKeyDown(EKeys::Left))
		{
			RightPan -= 1.0f;
		}
		if (IsInputKeyDown(EKeys::W) || IsInputKeyDown(EKeys::Up))
		{
			UpPan += 1.0f;
		}
		if (IsInputKeyDown(EKeys::S) || IsInputKeyDown(EKeys::Down))
		{
			UpPan -= 1.0f;
		}

		if (!FMath::IsNearlyZero(RightPan) || !FMath::IsNearlyZero(UpPan))
		{
			BattlePawn->AddBroadsidePanInput(RightPan, UpPan);
		}

		if (bIsDragPanning)
		{
			if (!IsInputKeyDown(EKeys::MiddleMouseButton) && !IsInputKeyDown(EKeys::RightMouseButton))
			{
				bIsDragPanning = false;
			}
			else
			{
				FVector CurrentPlaneHit = FVector::ZeroVector;
				if (ProjectCursorOntoHorizontalPlane(DragReferencePlaneZ, CurrentPlaneHit))
				{
					// Move focus opposite to cursor world delta so grabbed ground stays locked beneath the cursor
					const FVector2D DragDeltaXY(
						LastDragPlanePoint.X - CurrentPlaneHit.X,
						LastDragPlanePoint.Y - CurrentPlaneHit.Y);
					BattlePawn->AddWorldDragOffset(DragDeltaXY);

					// Re-sample reference point after focus shift setup
					ProjectCursorOntoHorizontalPlane(DragReferencePlaneZ, LastDragPlanePoint);
				}
			}
		}
	}

	if (bIsSkillAiming)
	{
		UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
		if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
		{
			CancelSkillAiming();
			return;
		}

		const EWSFBattlePhase Phase = BattleSubsystem->GetSimulation().GetPhase();
		if (Phase == EWSFBattlePhase::Settlement || Phase == EWSFBattlePhase::None)
		{
			CancelSkillAiming();
			return;
		}

		FVector2f Ground2D = AimWorldPos2D;
		FVector Ground3D = AimWorldPos3D;
		if (TraceCursorToBattleGround(Ground2D, Ground3D))
		{
			AimWorldPos2D = Ground2D;
			AimWorldPos3D = Ground3D;
		}
	}
}

bool AWSFBattlePlayerController::ProjectCursorOntoHorizontalPlane(float PlaneZ, FVector& OutHitPoint) const
{
	FVector WorldOrigin = FVector::ZeroVector;
	FVector WorldDir = FVector::ZeroVector;
	if (!DeprojectMousePositionToWorld(WorldOrigin, WorldDir))
	{
		return false;
	}

	if (FMath::Abs(WorldDir.Z) < 1e-4)
	{
		return false;
	}

	const double RayT = (static_cast<double>(PlaneZ) - WorldOrigin.Z) / WorldDir.Z;
	if (RayT <= 0.0 || RayT > 150000.0)
	{
		return false;
	}

	OutHitPoint = WorldOrigin + WorldDir * RayT;
	return true;
}

bool AWSFBattlePlayerController::TraceCursorToBattleGround(FVector2f& OutWorldPos2D, FVector& OutWorldPos3D) const
{
	// 1. Exact complex-mesh trace against AWSFDynamicBattleTerrainActor::GroundMeshComponent (ECC_Visibility)
	FHitResult HitResult;
	if (GetHitResultUnderCursor(ECC_Visibility, /*bTraceComplex=*/true, HitResult) && HitResult.bBlockingHit)
	{
		OutWorldPos3D = HitResult.ImpactPoint;
		OutWorldPos2D = FVector2f(static_cast<float>(OutWorldPos3D.X), static_cast<float>(OutWorldPos3D.Y));
		return true;
	}

	// 2. Iterative analytical heightfield ray fallback against FWSFBattleField25D
	const UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	float ApproxPlaneZ = 0.0f;
	const FWSFBattleField25D* FieldPtr = nullptr;
	if (BattleSubsystem && BattleSubsystem->IsBattleActive() && BattleSubsystem->GetSimulation().GetBattleField().IsValidGrid())
	{
		FieldPtr = &BattleSubsystem->GetSimulation().GetBattleField();
	}

	FVector HitPoint = FVector::ZeroVector;
	for (int32 Iter = 0; Iter < 3; ++Iter)
	{
		if (!ProjectCursorOntoHorizontalPlane(ApproxPlaneZ, HitPoint))
		{
			return false;
		}
		if (!FieldPtr)
		{
			break;
		}
		ApproxPlaneZ = FieldPtr->SampleGroundHeight(FVector2f(static_cast<float>(HitPoint.X), static_cast<float>(HitPoint.Y)));
	}

	HitPoint.Z = ApproxPlaneZ;
	OutWorldPos3D = HitPoint;
	OutWorldPos2D = FVector2f(static_cast<float>(HitPoint.X), static_cast<float>(HitPoint.Y));
	return true;
}

const UWSFSkillDataAsset* AWSFBattlePlayerController::GetActiveAimingSkillAsset() const
{
	if (!bIsSkillAiming)
	{
		return nullptr;
	}

	const UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return nullptr;
	}

	for (const FWSFHeroBattleRuntime& Hero : BattleSubsystem->GetSimulation().GetHeroes())
	{
		if (Hero.HeroId == AimingHeroId && Hero.Skills.IsValidIndex(AimingSkillSlotIndex))
		{
			return Hero.Skills[AimingSkillSlotIndex];
		}
	}
	return nullptr;
}

bool AWSFBattlePlayerController::ArmSkillAiming(FWSFHeroId InHeroId, int32 InSkillSlotIndex)
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return false;
	}

	// Clicking an already-armed skill toggles aiming off cleanly
	if (bIsSkillAiming && AimingHeroId == InHeroId && AimingSkillSlotIndex == InSkillSlotIndex)
	{
		CancelSkillAiming();
		return false;
	}

	FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	FString FailReason;
	if (!Sim.CanCastHeroSkill(InHeroId, InSkillSlotIndex, &FailReason))
	{
		if (!FailReason.IsEmpty())
		{
			Sim.AnnounceBanner(FText::FromString(FailReason), 1.8f);
		}
		return false;
	}

	bIsSkillAiming = true;
	AimingHeroId = InHeroId;
	AimingSkillSlotIndex = InSkillSlotIndex;

	if (!TraceCursorToBattleGround(AimWorldPos2D, AimWorldPos3D))
	{
		const FWSFUnitSoA& Units = Sim.GetUnits();
		for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
		{
			if (Hero.HeroId == InHeroId && Hero.UnitSoAIndex >= 0 && Hero.UnitSoAIndex < Units.NumUnits)
			{
				AimWorldPos2D = Units.Pos2D[Hero.UnitSoAIndex] + FVector2f(400.0f, 0.0f);
				const float GroundZ = Sim.GetBattleField().IsValidGrid() ? Sim.GetBattleField().SampleGroundHeight(AimWorldPos2D) : 0.0f;
				AimWorldPos3D = FVector(AimWorldPos2D.X, AimWorldPos2D.Y, GroundZ);
				break;
			}
		}
	}

	// Automatically engage 0.1x Tactical Bullet-Time while aiming!
	BattleSubsystem->SetTacticalAimingSlowMo(true);
	return true;
}

void AWSFBattlePlayerController::CancelSkillAiming()
{
	if (!bIsSkillAiming)
	{
		return;
	}

	bIsSkillAiming = false;
	AimingHeroId.Invalidate();
	AimingSkillSlotIndex = INDEX_NONE;

	if (UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem())
	{
		BattleSubsystem->SetTacticalAimingSlowMo(false);
	}
}

void AWSFBattlePlayerController::HandleLeftMousePressed()
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	FVector2f GroundPos2D = FVector2f::ZeroVector;
	FVector GroundPos3D = FVector::ZeroVector;
	const bool bHitGround = TraceCursorToBattleGround(GroundPos2D, GroundPos3D);

	// 1. Execute armed Hero Skill / Advisor Stratagem and exit 0.1x Tactical Bullet-Time
	if (bIsSkillAiming)
	{
		if (bHitGround)
		{
			AimWorldPos2D = GroundPos2D;
			AimWorldPos3D = GroundPos3D;
		}

		FVector2f TargetCastPos2D = AimWorldPos2D;

		// Clamp directional target to caster's CastRange when finite so directional clicks never fail by a few centimeters
		const UWSFSkillDataAsset* SkillAsset = GetActiveAimingSkillAsset();
		if (SkillAsset && !SkillAsset->bInfiniteCastRange && SkillAsset->CastRange > 1.0f)
		{
			const FWSFUnitSoA& Units = Sim.GetUnits();
			for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
			{
				if (Hero.HeroId == AimingHeroId
					&& Hero.UnitSoAIndex >= 0
					&& Hero.UnitSoAIndex < Units.NumUnits
					&& Units.bAlive[Hero.UnitSoAIndex] != 0)
				{
					const FVector2f CasterPos = Units.Pos2D[Hero.UnitSoAIndex];
					const FVector2f ToTarget = TargetCastPos2D - CasterPos;
					const float Dist = ToTarget.Size();
					if (Dist > SkillAsset->CastRange)
					{
						TargetCastPos2D = CasterPos + (ToTarget / Dist) * (SkillAsset->CastRange * 0.98f);
					}
					break;
				}
			}
		}

		const FWSFHeroId CastHero = AimingHeroId;
		const int32 CastSlot = AimingSkillSlotIndex;
		FString FailReason;
		const bool bCastSucceeded = Sim.TryCastHeroSkill(CastHero, CastSlot, TargetCastPos2D, &FailReason);

		// Restore normal battle speed upon casting
		CancelSkillAiming();

		if (!bCastSucceeded && !FailReason.IsEmpty())
		{
			Sim.AnnounceBanner(FText::FromString(FailReason), 1.8f);
		}
		return;
	}

	if (!bHitGround)
	{
		return;
	}

	const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
	const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();

	// Find nearest alive player squad to click point
	FWSFSquadId NearestPlayerSquadId;
	float NearestDistSq = TNumericLimits<float>::Max();
	for (const FWSFSquadRuntime& Squad : Squads)
	{
		if (Squad.FactionId == LeftFaction && Squad.AliveCount > 0)
		{
			const float DistSq = FVector2f::DistSquared(Squad.AnchorPos2D, GroundPos2D);
			if (DistSq < NearestDistSq)
			{
				NearestDistSq = DistSq;
				NearestPlayerSquadId = Squad.SquadId;
			}
		}
	}

	// 2. Pre-Battle Deployment: click squad to select, or click inside Left deployment zone to reposition
	if (Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		constexpr float DirectSelectRadiusSq = 280.0f * 280.0f;
		if (NearestPlayerSquadId.IsValid() && NearestDistSq <= DirectSelectRadiusSq && NearestPlayerSquadId != SelectedSquadId)
		{
			SelectedSquadId = NearestPlayerSquadId;
			return;
		}

		if (SelectedSquadId.IsValid())
		{
			if (Sim.SetSquadDeploymentPosition(SelectedSquadId, GroundPos2D))
			{
				return;
			}
		}

		if (NearestPlayerSquadId.IsValid() && NearestDistSq <= 550.0f * 550.0f)
		{
			SelectedSquadId = NearestPlayerSquadId;
		}
		return;
	}

	// 3. CombatActive: allow selecting player squad for HUD inspection highlight
	if (NearestPlayerSquadId.IsValid() && NearestDistSq <= 420.0f * 420.0f)
	{
		SelectedSquadId = NearestPlayerSquadId;
	}
}

void AWSFBattlePlayerController::HandleRightMousePressed()
{
	if (bIsSkillAiming)
	{
		CancelSkillAiming();
		return;
	}

	HandleMiddleMousePressed();
}

void AWSFBattlePlayerController::HandleRightMouseReleased()
{
	if (!IsInputKeyDown(EKeys::MiddleMouseButton))
	{
		bIsDragPanning = false;
	}
}

void AWSFBattlePlayerController::HandleMiddleMousePressed()
{
	FVector2f Ground2D = FVector2f::ZeroVector;
	FVector Ground3D = FVector::ZeroVector;
	if (TraceCursorToBattleGround(Ground2D, Ground3D))
	{
		DragReferencePlaneZ = static_cast<float>(Ground3D.Z);
		if (ProjectCursorOntoHorizontalPlane(DragReferencePlaneZ, LastDragPlanePoint))
		{
			bIsDragPanning = true;
		}
	}
}

void AWSFBattlePlayerController::HandleMiddleMouseReleased()
{
	if (!IsInputKeyDown(EKeys::RightMouseButton))
	{
		bIsDragPanning = false;
	}
}

void AWSFBattlePlayerController::HandleMouseWheel(float WheelAxisValue)
{
	if (!FMath::IsNearlyZero(WheelAxisValue))
	{
		if (AWSFBattlePawn* BattlePawn = Cast<AWSFBattlePawn>(GetPawn()))
		{
			BattlePawn->AddCameraZoomStep(WheelAxisValue);
		}
	}
}

void AWSFBattlePlayerController::HandleFocusNextHero()
{
	if (AWSFBattlePawn* BattlePawn = Cast<AWSFBattlePawn>(GetPawn()))
	{
		BattlePawn->CycleFollowPlayerHero();
	}
}

void AWSFBattlePlayerController::TogglePauseBattle()
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem)
	{
		return;
	}

	if (BattleSubsystem->GetBattleSpeedPreset() == EWSFBattleSpeedPreset::Paused)
	{
		BattleSubsystem->SetBattleSpeedPreset(LastNonPausedSpeed);
	}
	else
	{
		const EWSFBattleSpeedPreset Current = BattleSubsystem->GetBattleSpeedPreset();
		if (Current != EWSFBattleSpeedPreset::Paused && Current != EWSFBattleSpeedPreset::TacticalSlowMo)
		{
			LastNonPausedSpeed = Current;
		}
		BattleSubsystem->SetBattleSpeedPreset(EWSFBattleSpeedPreset::Paused);
	}
}

void AWSFBattlePlayerController::ApplySpeedPreset(EWSFBattleSpeedPreset NewPreset)
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem)
	{
		return;
	}

	if (bIsSkillAiming && NewPreset != EWSFBattleSpeedPreset::TacticalSlowMo)
	{
		CancelSkillAiming();
	}

	if (NewPreset != EWSFBattleSpeedPreset::Paused && NewPreset != EWSFBattleSpeedPreset::TacticalSlowMo)
	{
		LastNonPausedSpeed = NewPreset;
	}

	BattleSubsystem->SetBattleSpeedPreset(NewPreset);
}

void AWSFBattlePlayerController::RequestRestartScenario()
{
	if (bIsSkillAiming)
	{
		CancelSkillAiming();
	}

	OnRequestRestartScenario.Broadcast();
}

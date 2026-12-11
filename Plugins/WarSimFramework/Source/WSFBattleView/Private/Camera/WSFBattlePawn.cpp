// Copyright WarSim Team. All Rights Reserved.

#include "Camera/WSFBattlePawn.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/CameraComponent.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "GameFramework/SpringArmComponent.h"
#include "Misc/App.h"
#include "Simulation/WSFBattleSimulation.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattlePawn)

AWSFBattlePawn::AWSFBattlePawn()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;

	bUseControllerRotationPitch = false;
	bUseControllerRotationYaw = false;
	bUseControllerRotationRoll = false;

	FocusRootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("FocusRootComponent"));
	SetRootComponent(FocusRootComponent);

	SpringArmComponent = CreateDefaultSubobject<USpringArmComponent>(TEXT("SpringArmComponent"));
	SpringArmComponent->SetupAttachment(FocusRootComponent);
	SpringArmComponent->bDoCollisionTest = false;
	SpringArmComponent->bUsePawnControlRotation = false;
	SpringArmComponent->bInheritPitch = false;
	SpringArmComponent->bInheritYaw = false;
	SpringArmComponent->bInheritRoll = false;
	SpringArmComponent->bEnableCameraLag = false;
	SpringArmComponent->TargetArmLength = DesiredArmLength;

	CameraComponent = CreateDefaultSubobject<UCameraComponent>(TEXT("CameraComponent"));
	CameraComponent->SetupAttachment(SpringArmComponent, USpringArmComponent::SocketName);
	CameraComponent->bUsePawnControlRotation = false;
	CameraComponent->FieldOfView = 55.0f;
}

void AWSFBattlePawn::BeginPlay()
{
	Super::BeginPlay();

	const FVector InitLoc = GetActorLocation();
	DesiredFocusPos2D = FVector2f(static_cast<float>(InitLoc.X), static_cast<float>(InitLoc.Y));
	CurrentFocusPos2D = DesiredFocusPos2D;
	CurrentFocusGroundZ = static_cast<float>(InitLoc.Z);
	CurrentArmLength = FMath::Clamp(DesiredArmLength, MinZoomArmLength, MaxZoomArmLength);
	DesiredArmLength = CurrentArmLength;
}

void AWSFBattlePawn::AddBroadsidePanInput(float RightAxis, float UpAxis)
{
	PendingPanInput.X += RightAxis;
	PendingPanInput.Y += UpAxis;

	if (!FMath::IsNearlyZero(RightAxis) || !FMath::IsNearlyZero(UpAxis))
	{
		FollowedHeroId.Invalidate();
	}
}

void AWSFBattlePawn::AddWorldDragOffset(const FVector2D& WorldDeltaXY)
{
	if (!WorldDeltaXY.IsNearlyZero())
	{
		FollowedHeroId.Invalidate();
		DesiredFocusPos2D.X += static_cast<float>(WorldDeltaXY.X);
		DesiredFocusPos2D.Y += static_cast<float>(WorldDeltaXY.Y);
	}
}

void AWSFBattlePawn::AddCameraZoomStep(float WheelDelta)
{
	if (!FMath::IsNearlyZero(WheelDelta))
	{
		DesiredArmLength = FMath::Clamp(
			DesiredArmLength - WheelDelta * ZoomWheelStepSize,
			MinZoomArmLength,
			MaxZoomArmLength);
	}
}

void AWSFBattlePawn::FocusWorldPosition2D(FVector2f TargetWorldPos2D, bool bInstantSnap)
{
	FollowedHeroId.Invalidate();
	DesiredFocusPos2D = TargetWorldPos2D;
	if (bInstantSnap)
	{
		CurrentFocusPos2D = TargetWorldPos2D;
	}
}

FWSFHeroId AWSFBattlePawn::CycleFollowPlayerHero()
{
	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		FollowedHeroId.Invalidate();
		return FollowedHeroId;
	}

	const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
	const TArray<FWSFHeroBattleRuntime>& Heroes = Sim.GetHeroes();
	const FWSFUnitSoA& Units = Sim.GetUnits();

	TArray<FWSFHeroId> AlivePlayerHeroes;
	for (const FWSFHeroBattleRuntime& Hero : Heroes)
	{
		if (Hero.FactionId == LeftFaction
			&& Hero.UnitSoAIndex >= 0
			&& Hero.UnitSoAIndex < Units.NumUnits
			&& Units.bAlive[Hero.UnitSoAIndex] != 0)
		{
			AlivePlayerHeroes.Add(Hero.HeroId);
		}
	}

	if (AlivePlayerHeroes.IsEmpty())
	{
		FollowedHeroId.Invalidate();
		return FollowedHeroId;
	}

	int32 CurrentIdx = AlivePlayerHeroes.IndexOfByKey(FollowedHeroId);
	const int32 NextIdx = (CurrentIdx == INDEX_NONE) ? 0 : ((CurrentIdx + 1) % AlivePlayerHeroes.Num());
	FollowedHeroId = AlivePlayerHeroes[NextIdx];
	return FollowedHeroId;
}

void AWSFBattlePawn::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);

	// Use real frame delta time so camera stays responsive during 0x Pause and 0.1x Tactical Bullet-Time
	const float RealDt = FMath::Clamp(static_cast<float>(FApp::GetDeltaTime()), 0.0005f, 0.1f);
	ShakePhaseTime += RealDt;

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;

	// Compute horizontal broadside axes directly from locked BroadsideYawDegrees (-90 deg -> Right = +X, Forward = -Y)
	const FRotationMatrix YawMatrix(FRotator(0.0f, BroadsideYawDegrees, 0.0f));
	const FVector CamForward3D = YawMatrix.GetScaledAxis(EAxis::X);
	const FVector CamRight3D = YawMatrix.GetScaledAxis(EAxis::Y);
	const FVector2f BroadsideRight2D(static_cast<float>(CamRight3D.X), static_cast<float>(CamRight3D.Y));
	const FVector2f BroadsideUp2D(static_cast<float>(CamForward3D.X), static_cast<float>(CamForward3D.Y));

	if (!PendingPanInput.IsNearlyZero())
	{
		const FVector2f ClampedPan = PendingPanInput.GetClampedToMaxSize(1.0f);
		const float ZoomSpeedScale = FMath::Lerp(0.55f, 1.85f,
			FMath::Clamp((CurrentArmLength - MinZoomArmLength) / FMath::Max(1.0f, MaxZoomArmLength - MinZoomArmLength), 0.0f, 1.0f));
		const float StepDist = BasePanSpeed * ZoomSpeedScale * RealDt;

		DesiredFocusPos2D += (BroadsideRight2D * ClampedPan.X + BroadsideUp2D * ClampedPan.Y) * StepDist;
		PendingPanInput = FVector2f::ZeroVector;
	}

	float FeelZoomDelta = 0.0f;
	float FeelShakeIntensity = 0.0f;
	float TargetGroundZ = CurrentFocusGroundZ;

	if (BattleSubsystem && BattleSubsystem->IsBattleActive())
	{
		const FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
		const FWSFBattleField25D& Field = Sim.GetBattleField();
		const FWSFBattleFeelFeedback& Feel = Sim.GetFeelFeedback();

		FeelZoomDelta = Feel.CameraZoomDelta;
		FeelShakeIntensity = Feel.CameraShakeIntensity;

		if (Field.IsValidGrid())
		{
			const FVector2f FieldMin = Field.Origin2D;
			const FVector2f FieldSize(
				static_cast<float>(Field.GridWidth) * Field.CellSize,
				static_cast<float>(Field.GridHeight) * Field.CellSize);
			const FVector2f FieldMax = FieldMin + FieldSize;

			if (!bHasAutoCenteredOnField
				|| LastCenteredFieldWidth != static_cast<uint32>(Field.GridWidth)
				|| LastCenteredFieldHeight != static_cast<uint32>(Field.GridHeight))
			{
				DesiredFocusPos2D = FieldMin + FieldSize * 0.5f;
				CurrentFocusPos2D = DesiredFocusPos2D;
				bHasAutoCenteredOnField = true;
				LastCenteredFieldWidth = static_cast<uint32>(Field.GridWidth);
				LastCenteredFieldHeight = static_cast<uint32>(Field.GridHeight);
			}

			// Hero follow-lock tracking
			if (FollowedHeroId.IsValid())
			{
				bool bFoundAliveHero = false;
				const FWSFUnitSoA& Units = Sim.GetUnits();
				const float Alpha = FMath::Clamp(BattleSubsystem->GetRenderInterpolationAlpha(), 0.0f, 1.0f);
				for (const FWSFHeroBattleRuntime& Hero : Sim.GetHeroes())
				{
					if (Hero.HeroId == FollowedHeroId
						&& Hero.UnitSoAIndex >= 0
						&& Hero.UnitSoAIndex < Units.NumUnits
						&& Units.bAlive[Hero.UnitSoAIndex] != 0)
					{
						DesiredFocusPos2D = Units.GetInterpolatedPos2D(Hero.UnitSoAIndex, Alpha);
						bFoundAliveHero = true;
						break;
					}
				}
				if (!bFoundAliveHero)
				{
					FollowedHeroId.Invalidate();
				}
			}

			constexpr float Margin = 400.0f;
			DesiredFocusPos2D.X = FMath::Clamp(DesiredFocusPos2D.X, FieldMin.X - Margin, FieldMax.X + Margin);
			DesiredFocusPos2D.Y = FMath::Clamp(DesiredFocusPos2D.Y, FieldMin.Y - Margin, FieldMax.Y + Margin);

			TargetGroundZ = Field.SampleGroundHeight(CurrentFocusPos2D);
		}
	}

	CurrentFocusPos2D.X = FMath::FInterpTo(CurrentFocusPos2D.X, DesiredFocusPos2D.X, RealDt, FocusInterpSpeed);
	CurrentFocusPos2D.Y = FMath::FInterpTo(CurrentFocusPos2D.Y, DesiredFocusPos2D.Y, RealDt, FocusInterpSpeed);
	CurrentFocusGroundZ = FMath::FInterpTo(CurrentFocusGroundZ, TargetGroundZ, RealDt, FocusInterpSpeed * 0.75f);

	SetActorLocation(FVector(CurrentFocusPos2D.X, CurrentFocusPos2D.Y, CurrentFocusGroundZ));

	CurrentArmLength = FMath::FInterpTo(CurrentArmLength, DesiredArmLength, RealDt, ZoomInterpSpeed);
	const float ZoomAlpha = FMath::Clamp(
		(CurrentArmLength - MinZoomArmLength) / FMath::Max(1.0f, MaxZoomArmLength - MinZoomArmLength),
		0.0f,
		1.0f);
	const float CoupledPitch = FMath::Lerp(NearZoomPitchDegrees, FarZoomPitchDegrees, ZoomAlpha);

	if (SpringArmComponent)
	{
		SpringArmComponent->SetWorldRotation(FRotator(CoupledPitch, BroadsideYawDegrees, 0.0f));
		SpringArmComponent->TargetArmLength = FMath::Clamp(CurrentArmLength + FeelZoomDelta, 1100.0f, 10500.0f);
	}

	if (CameraComponent)
	{
		if (FeelShakeIntensity > 0.01f)
		{
			const float Amp = FMath::Clamp(FeelShakeIntensity, 0.0f, 2.5f) * 38.0f;
			const FVector ShakeOffset(
				0.0f,
				FMath::Sin(ShakePhaseTime * 43.0f) * Amp,
				FMath::Cos(ShakePhaseTime * 57.0f) * Amp * 0.85f);
			CameraComponent->SetRelativeLocation(ShakeOffset);
		}
		else
		{
			CameraComponent->SetRelativeLocation(
				FMath::VInterpTo(CameraComponent->GetRelativeLocation(), FVector::ZeroVector, RealDt, 18.0f));
		}
	}
}

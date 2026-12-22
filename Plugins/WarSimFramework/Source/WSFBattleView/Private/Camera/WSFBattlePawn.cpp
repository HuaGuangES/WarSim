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

/**
 * @file WSFBattlePawn.cpp
 * @brief 横轴战场镜头的平移、缩放、跟随与反馈。
 */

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
	// 横轴偏航与缩放俯角均为世界角。仅关闭继承会让弹簧臂在计算目标时改读局部角，
	// 导致带旋转的出生点抵消战场偏航，镜头方向与平移、地表拾取的坐标系不一致。
	SpringArmComponent->SetUsingAbsoluteRotation(true);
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
	if (!bPendingExplicitFocus)
	{
		DesiredFocusPos2D = FVector2f(InitLoc.X, InitLoc.Y);
		CurrentFocusPos2D = DesiredFocusPos2D;
	}

	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->OnBattlePhaseChanged.AddWeakLambda(this, [this](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::PreBattleDeployment)
			{
				// 新局可能复用相同的主将编号与地图，清理旧跟随并等待宿主指定初始焦点。
				FollowedHeroId.Invalidate();
				bHasAutoCenteredOnField = false;
				bPendingExplicitFocus = false;
				PendingPanInput = FVector2f::ZeroVector;
			}
		});
	}

	CurrentFocusGroundZ = static_cast<float>(InitLoc.Z);
	CurrentArmLength = FMath::Clamp(DesiredArmLength, MinZoomArmLength, MaxZoomArmLength);
	DesiredArmLength = CurrentArmLength;
}

void AWSFBattlePawn::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (UWSFBattleWorldSubsystem* Subsystem = GetWorld()->GetSubsystem<UWSFBattleWorldSubsystem>())
	{
		Subsystem->OnBattlePhaseChanged.RemoveAll(this);
	}
	Super::EndPlay(EndPlayReason);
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

void AWSFBattlePawn::DragGroundAnchor(const FVector& Anchor, const FVector& CursorPoint)
{
	// 偏差是当前镜头距离目标的剩余位移，叠加到上一帧目标会重复计算尚未完成的插值。
	const FVector2f RemainingOffset(Anchor.X - CursorPoint.X, Anchor.Y - CursorPoint.Y);
	FocusWorldPosition2D(CurrentFocusPos2D + RemainingOffset);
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
	bPendingExplicitFocus = true;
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

	// 镜头采用真实帧间隔，战斗暂停和战术慢放期间仍可移动。
	const float RealDt = FMath::Clamp(static_cast<float>(FApp::GetDeltaTime()), 0.0005f, 0.1f);
	ShakePhaseTime += RealDt;

	UWorld* CurrentWorld = GetWorld();
	UWSFBattleWorldSubsystem* BattleSubsystem = CurrentWorld ? CurrentWorld->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;

	// 从横轴偏航角构造屏幕基向量，默认向右为世界正 X，向上为负 Y。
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

			const bool bNewField = !bHasAutoCenteredOnField || LastFieldOrigin != FieldMin || LastFieldSize != FieldSize;
			LastFieldOrigin = FieldMin;
			LastFieldSize = FieldSize;
			bHasAutoCenteredOnField = true;

			// 跟随存活主将的插值位置，目标失效后解除锁定。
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

			// 首帧前的显式聚焦和有效跟随都优先于自动居中。
			if (bNewField && !bPendingExplicitFocus && !FollowedHeroId.IsValid())
			{
				DesiredFocusPos2D = FieldMin + FieldSize * 0.5f;
				CurrentFocusPos2D = DesiredFocusPos2D;
			}
			bPendingExplicitFocus = false;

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

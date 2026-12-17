// Copyright WarSim Team. All Rights Reserved.

#include "Camera/WSFBattlePlayerController.h"

#include "BattleField/WSFBattleField25D.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattleGroundPicking.h"
#include "Camera/WSFBattleTerrainPicking.h"
#include "Components/InputComponent.h"
#include "Engine/EngineTypes.h"
#include "Engine/World.h"
#include "InputCoreTypes.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Skills/WSFSkillDataAsset.h"
#include "WSFBattleWorldSubsystem.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFBattlePlayerController)

/**
 * @file WSFBattlePlayerController.cpp
 * @brief 战场输入、战前部署和战术瞄准控制。
 */

namespace
{
	/** 玩家指令只接受己方主将。仿真层同时服务双方，不能用通用施法资格替代阵营判定。 */
	bool IsPlayerHero(const FWSFBattleSimulation& Simulation, FWSFHeroId HeroId)
	{
		for (const FWSFHeroBattleRuntime& Hero : Simulation.GetHeroes())
		{
			if (Hero.HeroId == HeroId)
			{
				return Hero.FactionId == Simulation.GetLeftFactionId();
			}
		}
		return false;
	}
}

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

void AWSFBattlePlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	// 控制器可在战局继续运行时退场。趁世界子系统仍可访问，解除阶段委托并释放瞄准慢放。
	CancelSkillAiming();
	Super::EndPlay(EndPlayReason);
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

	// 调试热键只切换图层标记，具体绘制由沙盒负责。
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

		if (PendingMarchClick.IsSet() && (!IsInputKeyDown(EKeys::RightMouseButton) || !IsMarchClick()))
		{
			PendingMarchClick.Reset();
		}
		if (bIsDragPanning && !PendingMarchClick.IsSet())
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
					// 始终以按下时抓住的地面点为锚，镜头插值引起的位移只修正剩余距离。
					BattlePawn->DragGroundAnchor(DragAnchor, CurrentPlaneHit);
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

		// 武将离场、规则热改或宿主直接切换阶段时，瞄准与实际施法使用同一份资格判定。
		if (!BattleSubsystem->IsTacticalAimingSlowMo()
			|| !IsPlayerHero(BattleSubsystem->GetSimulation(), AimingHeroId)
			|| !BattleSubsystem->GetSimulation().CanCastHeroSkill(AimingHeroId, AimingSkillSlotIndex))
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
	float X, Y;
	return GetMousePosition(X, Y) && TraceScreenToBattleGround(FVector2D(X, Y), OutWorldPos2D, OutWorldPos3D);
}

bool AWSFBattlePlayerController::TraceScreenToBattleGround(FVector2D Screen, FVector2f& OutWorldPos2D, FVector& OutWorldPos3D) const
{
	const UWSFBattleWorldSubsystem* Subsystem = GetBattleSubsystem();
	if (!Subsystem || !Subsystem->IsBattleActive() || Screen.ContainsNaN())
	{
		return false;
	}

	const FWSFBattleField25D& Field = Subsystem->GetSimulation().GetBattleField();
	FHitResult Hit;
	// 场景入口与蓝图、实验模式共用仿真地表，静态地板和装饰物不参与求交。
	// 原生宿主保留可见性遮挡规则，命中非地面组件时仍拒绝穿过该组件发令。
	if (!OnSubmitScenarioMarch.IsBound()
		&& GetHitResultAtScreenPosition(Screen, ECC_Visibility, /*bTraceComplex=*/true, Hit) && Hit.bBlockingHit)
	{
		if (!WSFBattleGroundPicking::IsGroundHit(Field, Hit))
		{
			return false;
		}
		OutWorldPos3D = Hit.ImpactPoint;
		OutWorldPos2D = FVector2f(Hit.ImpactPoint.X, Hit.ImpactPoint.Y);
		return true;
	}

	FVector Start, Direction;
	if (!DeprojectScreenPositionToWorld(Screen.X, Screen.Y, Start, Direction)
		|| !WSFBattleGroundPicking::IntersectHeightField(Field, Start, Direction, OutWorldPos3D))
	{
		return false;
	}
	OutWorldPos2D = FVector2f(OutWorldPos3D.X, OutWorldPos3D.Y);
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

	FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	if (!IsPlayerHero(Sim, InHeroId))
	{
		return false;
	}

	// 再次点击同一技能时退出瞄准。
	if (bIsSkillAiming && AimingHeroId == InHeroId && AimingSkillSlotIndex == InSkillSlotIndex)
	{
		CancelSkillAiming();
		return false;
	}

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

	// 阶段通知发生在固定步之间。立即撤销瞄准，使本帧剩余时间按恢复后的倍率重新结算。
	if (!AimingPhaseHandle.IsValid())
	{
		AimingPhaseHandle = BattleSubsystem->OnBattlePhaseChanged.AddWeakLambda(this, [this](EWSFBattlePhase)
		{
			CancelSkillAiming();
		});
	}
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
		BattleSubsystem->OnBattlePhaseChanged.Remove(AimingPhaseHandle);
		BattleSubsystem->SetTacticalAimingSlowMo(false);
	}
	AimingPhaseHandle.Reset();
}

bool AWSFBattlePlayerController::SubmitDeploymentTarget(FVector2f GroundPos2D)
{
	UWSFBattleWorldSubsystem* Subsystem = GetBattleSubsystem();
	if (!Subsystem || !Subsystem->IsBattleActive() || bIsSkillAiming)
	{
		return false;
	}

	auto& Sim = Subsystem->GetSimulation();
	if ((Sim.GetPhase() != EWSFBattlePhase::PreBattleDeployment
			&& !(bDeploymentMarchEnabled && Sim.GetPhase() == EWSFBattlePhase::CombatActive))
		|| !Sim.GetSquads().ContainsByPredicate([this, &Sim](const FWSFSquadRuntime& Squad)
		{
			return Squad.SquadId == SelectedSquadId && Squad.FactionId == Sim.GetLeftFactionId() && Squad.AliveCount > 0;
		}))
	{
		return false;
	}

	if (!bDeploymentMarchEnabled)
	{
		return Sim.SetSquadDeploymentPosition(SelectedSquadId, GroundPos2D);
	}

	// 场景统一管理军令修订、拒绝原因与状态通知。即使场景拒绝，也不能再绕过入口向战局补发。
	if (OnSubmitScenarioMarch.IsBound())
	{
		return OnSubmitScenarioMarch.Execute(SelectedSquadId, FVector2D(GroundPos2D));
	}

	FString Reason;
	const bool bAccepted = Sim.RequestSquadMarch(SelectedSquadId, GroundPos2D, &Reason);
	if (!bAccepted)
	{
		Sim.AnnounceBanner(FText::FromString(Reason), 1.8f);
	}
	return bAccepted;
}

void AWSFBattlePlayerController::HandleLeftMousePressed()
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem || !BattleSubsystem->IsBattleActive())
	{
		return;
	}

	FWSFBattleSimulation& Sim = BattleSubsystem->GetSimulation();
	// 输入回调可能先于本帧的资格刷新，提交前再次核对阵营。
	if (bIsSkillAiming && !IsPlayerHero(Sim, AimingHeroId))
	{
		CancelSkillAiming();
		return;
	}

	FVector2f GroundPos2D = FVector2f::ZeroVector;
	FVector GroundPos3D = FVector::ZeroVector;
	// 预览位置可能来自上一帧或默认朝向。点击未命中时保留瞄准，不提交旧落点。
	if (!TraceCursorToBattleGround(GroundPos2D, GroundPos3D))
	{
		return;
	}

	if (bIsSkillAiming)
	{
		AimWorldPos2D = GroundPos2D;
		AimWorldPos3D = GroundPos3D;

		// 由战斗执行器统一裁剪落点，控制器不再将超距点击额外缩短到射程的 98%。
		const FWSFHeroId CastHero = AimingHeroId;
		const int32 CastSlot = AimingSkillSlotIndex;
		FString FailReason;
		const bool bCastSucceeded = Sim.TryCastHeroSkill(CastHero, CastSlot, AimWorldPos2D, &FailReason);

		// 提交后退出瞄准，恢复玩家先前选择的战斗倍率。
		CancelSkillAiming();

		if (!bCastSucceeded && !FailReason.IsEmpty())
		{
			Sim.AnnounceBanner(FText::FromString(FailReason), 1.8f);
		}
		return;
	}

	const FWSFFactionId LeftFaction = Sim.GetLeftFactionId();
	const TArray<FWSFSquadRuntime>& Squads = Sim.GetSquads();

	// 查找离点击位置最近的己方存活军团。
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

	// 未启用行军时保留原有的左键即时布阵。启用后左键仅选军，移动统一由右键发出。
	if (!bDeploymentMarchEnabled && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment)
	{
		constexpr float DirectSelectRadiusSq = 280.0f * 280.0f;
		if (NearestPlayerSquadId.IsValid() && NearestDistSq <= DirectSelectRadiusSq && NearestPlayerSquadId != SelectedSquadId)
		{
			SelectedSquadId = NearestPlayerSquadId;
			return;
		}

		EnsureDefaultSelectedSquad();
		if (SelectedSquadId.IsValid() && SubmitDeploymentTarget(GroundPos2D))
		{
			return;
		}

		if (NearestPlayerSquadId.IsValid() && NearestDistSq <= 550.0f * 550.0f)
		{
			SelectedSquadId = NearestPlayerSquadId;
		}
		return;
	}

	// 点击空地不清除当前选军，便于连续改令。
	if (NearestPlayerSquadId.IsValid() && NearestDistSq <= 420.0f * 420.0f)
	{
		SelectedSquadId = NearestPlayerSquadId;
	}
}

bool AWSFBattlePlayerController::IsMarchClick() const
{
	FVector2D Screen;
	return PendingMarchClick.IsSet() && GetMousePosition(Screen.X, Screen.Y)
		&& FVector2D::DistSquared(Screen, PendingMarchClick.GetValue()) <= 25.0;
}

void AWSFBattlePlayerController::HandleRightMousePressed()
{
	PendingMarchClick.Reset();
	if (bIsSkillAiming)
	{
		CancelSkillAiming();
		return;
	}

	// 右键按下时记录抓地锚点，移动超过五像素后才拖动镜头。瞄准取消和中键拖动都不发令。
	HandleMiddleMousePressed();
	FVector2D Screen;
	if (bDeploymentMarchEnabled && !IsInputKeyDown(EKeys::MiddleMouseButton) && bIsDragPanning
		&& GetMousePosition(Screen.X, Screen.Y))
	{
		PendingMarchClick = Screen;
	}
}

void AWSFBattlePlayerController::HandleRightMouseReleased()
{
	const bool bSubmit = bDeploymentMarchEnabled && !bIsSkillAiming && !IsInputKeyDown(EKeys::MiddleMouseButton)
		&& IsMarchClick();
	PendingMarchClick.Reset();
	if (bSubmit)
	{
		FVector2f Point;
		FVector Hit;
		auto* Battle = GetBattleSubsystem();
		if (Battle && TraceCursorToBattleGround(Point, Hit))
		{
			EnsureDefaultSelectedSquad();
			const uint64 Session = Battle->GetSessionRevision();
			if (SubmitDeploymentTarget(Point) && Battle->IsBattleActive() && Battle->GetSessionRevision() == Session)
			{
				Battle->SetBattlePaused(false);
			}
		}
	}
	if (!IsInputKeyDown(EKeys::MiddleMouseButton))
	{
		bIsDragPanning = false;
	}
}

void AWSFBattlePlayerController::HandleMiddleMousePressed()
{
	PendingMarchClick.Reset();
	FVector2f Ground2D = FVector2f::ZeroVector;
	FVector Ground3D = FVector::ZeroVector;
	if (TraceCursorToBattleGround(Ground2D, Ground3D))
	{
		DragReferencePlaneZ = static_cast<float>(Ground3D.Z);
		if (ProjectCursorOntoHorizontalPlane(DragReferencePlaneZ, DragAnchor))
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
	if (UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem())
	{
		BattleSubsystem->ToggleBattlePaused();
	}
}

void AWSFBattlePlayerController::SetBattlePaused(bool bInPaused)
{
	if (UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem())
	{
		BattleSubsystem->SetBattlePaused(bInPaused);
	}
}

void AWSFBattlePlayerController::ApplyBattleTimeScale(float NewTimeScale)
{
	UWSFBattleWorldSubsystem* BattleSubsystem = GetBattleSubsystem();
	if (!BattleSubsystem)
	{
		return;
	}

	if (NewTimeScale <= KINDA_SMALL_NUMBER)
	{
		BattleSubsystem->SetBattlePaused(true);
		return;
	}

	if (bIsSkillAiming)
	{
		CancelSkillAiming();
	}

	BattleSubsystem->SetBattleTimeScale(NewTimeScale, /*bAutoUnpause=*/true);
}

void AWSFBattlePlayerController::RequestRestartScenario()
{
	if (bIsSkillAiming)
	{
		CancelSkillAiming();
	}

	OnRequestRestartScenario.Broadcast();
}

// Copyright WarSim Team. All Rights Reserved.

#include "UI/WSFMarchSandboxMode.h"
#include "Battle/WSFBattleScenario.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "WSFSandboxModule.h"
#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFMarchSandboxMode)

AWSFMarchSandboxMode::AWSFMarchSandboxMode()
{
	DefaultPawnClass = AWSFBattlePawn::StaticClass();
	PlayerControllerClass = AWSFBattlePlayerController::StaticClass();
	HUDClass = AWSFBattleSandboxHUD::StaticClass();
}

void AWSFMarchSandboxMode::StartPlay()
{
	Super::StartPlay();
	auto* PC = GetWorld()->GetFirstPlayerController();
	auto* Scene = AWSFBattleScenario::Find(this);
	if (!PC || !PC->IsLocalController() || !Scene) { return; }
	EnableInput(PC);
	if (!InputComponent) { return; }

	// 按需重开，四种对照共享同一条参数路径。只保留初始值，其他参数沿用当前已通过校验的配置。
	const auto Bind = [this, Scene](FKey Key, float Value, float FWSFScenarioOptions::* Field)
	{
		const float Original = Scene->Options.*Field;
		auto& Binding = InputComponent->KeyBindings.Emplace_GetRef(FInputChord(Key, false, true, false, false), IE_Pressed);
		Binding.KeyDelegate.GetDelegateForManualSet().BindWeakLambda(Scene, [Scene, Field, Original, Value]()
		{
			if (!Scene->IsReady()) { return; }
			auto Next = Scene->Options;
			Next.*Field = Next.*Field == Value ? Original : Value;
			if (!Scene->RestartScenario(Next))
			{
				UE_LOG(LogWSFSandbox, Warning, TEXT("行军参数未能通过场景校验，保留当前部署"));
			}
		});
	};
	Bind(EKeys::B, ComparisonRadius, &FWSFScenarioOptions::CollisionRadius);
	Bind(EKeys::S, ComparisonSlope, &FWSFScenarioOptions::MaxSlopeDegrees);
	Bind(EKeys::W, ComparisonGateWidth, &FWSFScenarioOptions::GateWidth);
	Bind(EKeys::C, ComparisonCost, &FWSFScenarioOptions::TerrainCost);
}

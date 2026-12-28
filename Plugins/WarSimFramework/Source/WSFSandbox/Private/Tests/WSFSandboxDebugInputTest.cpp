// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Camera/WSFBattlePlayerController.h"
#include "Components/InputComponent.h"
#include "Engine/World.h"
#include "GameFramework/PlayerInput.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/ScopeExit.h"
#include "UI/WSFBattleSandboxHUD.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSandboxDebugInputTest, "WarSim.M2.Sandbox.DebugInput",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFSandboxDebugInputTest::RunTest(const FString&)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	ON_SCOPE_EXIT { World->DestroyWorld(false); };
	auto* First = World->SpawnActor<AWSFBattlePlayerController>();
	auto* Second = World->SpawnActor<AWSFBattlePlayerController>();
	First->PlayerInput = NewObject<UPlayerInput>(First);
	First->SetupInputComponent();
	auto* Host = First->FindComponentByClass<UInputComponent>();
	if (!TestNotNull(TEXT("建立宿主输入"), Host))
	{
		return false;
	}

	// 仅禁用临时玩家的控制台命令，避免 F1 等键同时切换引擎调试视图。
	First->PlayerInput->DebugExecBindings.Reset();
	auto Send = [First](FKey Key, EInputEvent Event)
	{
		First->PlayerInput->InputKey(FInputKeyEventArgs::CreateSimulated(Key, Event, Event == IE_Released ? 0.f : 1.f));
		// 零步长让控制器以暂停状态处理真实输入栈，覆盖跨组件的按键消费。
		First->PlayerTick(0.f);
	};
	auto Tap = [&Send](FKey Key)
	{
		Send(Key, IE_Pressed);
		Send(Key, IE_Released);
	};
	auto TapShiftF1 = [&Send, &Tap]()
	{
		Send(EKeys::LeftShift, IE_Pressed);
		Tap(EKeys::F1);
		Send(EKeys::LeftShift, IE_Released);
	};

	// 宿主在控制器上分别监听 F1 按下、松开及 Shift+F1。三者也允许暂停时触发。
	int32 Presses = 0, Releases = 0, ShiftPresses = 0;
	auto Watch = [Host](FInputChord Chord, EInputEvent Event, int32& Count)
	{
		auto& Binding = Host->KeyBindings.Emplace_GetRef(Chord, Event);
		Binding.bExecuteWhenPaused = true;
		Binding.KeyDelegate.GetDelegateForManualSet().BindLambda([&Count]() { ++Count; });
	};
	Watch(EKeys::F1, IE_Pressed, Presses);
	Watch(EKeys::F1, IE_Released, Releases);
	Watch(FInputChord(EKeys::F1, EModifierKey::Shift), IE_Pressed, ShiftPresses);
	const int32 HostKeyCount = Host->KeyBindings.Num();

	FActorSpawnParameters Spawn;
	Spawn.Owner = First;
	auto* HUD = World->SpawnActor<AWSFBattleSandboxHUD>(Spawn);
	int32 Forwarded = 0;
	HUD->OnRequestRestartScenario.AddLambda([&Forwarded]() { ++Forwarded; });
	HUD->DispatchBeginPlay();
	HUD->SetOwner(First);
	auto* Debug = HUD->FindComponentByClass<UInputComponent>();
	if (!TestNotNull(TEXT("HUD 持有独立组件"), Debug)
		|| !TestTrue(TEXT("同一玩家重复挂载只留五个绑定"), First->IsInputComponentInStack(Debug)
			&& !Debug->bBlockInput && Debug->KeyBindings.Num() == 5))
	{
		return false;
	}

	using ELayer = EWSFBattleDebugLayerFlags;
	auto CheckLayer = [this, First, &Send, &Tap](FKey Key, ELayer Layer)
	{
		Send(Key, IE_Pressed);
		TestTrue(FString::Printf(TEXT("暂停时按下 %s 切换对应图层"), *Key.ToString()),
			First->GetActiveDebugLayerMask() == static_cast<uint8>(Layer));
		Send(Key, IE_Released);
		TestTrue(TEXT("松开不会再次切换图层"), First->GetActiveDebugLayerMask() == static_cast<uint8>(Layer));
		Tap(Key);
		TestTrue(TEXT("再次按下关闭"), First->GetActiveDebugLayerMask() == 0);
	};
	CheckLayer(EKeys::F1, ELayer::F1_CollisionAndMass);
	CheckLayer(EKeys::F2, ELayer::F2_FormationAndSlots);
	CheckLayer(EKeys::F3, ELayer::F3_FlowFieldAndCliffs);
	CheckLayer(EKeys::F4, ELayer::F4_BallisticsAndSight);
	CheckLayer(EKeys::F5, ELayer::F5_NightIllumination);
	TapShiftF1();
	TestTrue(TEXT("沙盒挂载时 Shift+F1 仍切换第一层"), First->IsDebugLayerEnabled(ELayer::F1_CollisionAndMass));
	TestTrue(TEXT("低优先级宿主的按下、松开与组合键绑定均不响应"), !Presses && !Releases && !ShiftPresses);
	First->ToggleDebugLayer(ELayer::None);
	First->RequestRestartScenario();
	TestTrue(TEXT("重开仅转发一次"), Forwarded == 1 && Debug->KeyBindings.Num() == 5);

	const auto Queued = Debug->KeyBindings[0].KeyDelegate;
	HUD->SetOwner(Second);
	if (!TestTrue(TEXT("转交时卸下旧组件并使已排队回调失效"), !First->IsInputComponentInStack(Debug)
		&& !Queued.IsBound() && Second->IsInputComponentInStack(Debug) && Debug->KeyBindings.Num() == 5))
	{
		return false;
	}
	Debug->KeyBindings[0].KeyDelegate.Execute(Debug->KeyBindings[0].Chord.Key);
	TestTrue(TEXT("调试输入仅影响新玩家"), !First->GetActiveDebugLayerMask() && Second->GetActiveDebugLayerMask());
	First->RequestRestartScenario();
	Second->RequestRestartScenario();
	TestEqual(TEXT("只有新玩家仍能转发重开"), Forwarded, 2);

	HUD->SetOwner(nullptr);
	TestTrue(TEXT("暂时没有玩家也释放输入"), !Second->IsInputComponentInStack(Debug) && Debug->KeyBindings.IsEmpty());
	HUD->SetOwner(First);
	TestTrue(TEXT("重新挂载后只有一套热键"), First->IsInputComponentInStack(Debug) && Debug->KeyBindings.Num() == 5);
	HUD->EndPlay(EEndPlayReason::Destroyed);
	TestTrue(TEXT("退出沙盒时卸下输入"), !First->IsInputComponentInStack(Debug) && Debug->KeyBindings.IsEmpty());
	TestEqual(TEXT("不修改宿主绑定"), Host->KeyBindings.Num(), HostKeyCount);
	Tap(EKeys::F1);
	TestTrue(TEXT("卸载后宿主恢复 F1 按下与松开"), Presses == 1 && Releases == 1 && !ShiftPresses);
	TapShiftF1();
	TestTrue(TEXT("宿主恢复组合键且调试图层不再变化"), ShiftPresses == 1 && !First->GetActiveDebugLayerMask());
	First->RequestRestartScenario();
	TestEqual(TEXT("已退出的 HUD 不再转发重开"), Forwarded, 2);
	return true;
}

#endif

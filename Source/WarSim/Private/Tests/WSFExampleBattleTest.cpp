// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Animation/AnimInstance.h"
#include "Animation/AnimMontage.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Demo/WSFExampleBattleGameMode.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/Character.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFExampleBattleTest.cpp
 * @brief 用实际数据表和表现资源启动宿主范例，验证战局、实例自定义数据和武将动画通知的衔接。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFExampleBattleTest, "WarSim.M3.Examples.LiveBattle",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

bool FWSFExampleBattleTest::RunTest(const FString& Parameters)
{
	UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(World);
		World->DestroyWorld(false);
	};
	World->InitializeActorsForPlay(FURL());
	auto* StandIn = World->SpawnActor<AActor>();
	StandIn->Tags.Add(TEXT("WSF.Preview"));
	auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
	auto* Crowd = AWSFExampleBattleGameMode::StartExample(*World);
	if (!TestTrue(TEXT("启动后隐藏陈列而保留实战角色"), Crowd && Battle && StandIn->IsHidden()))
	{
		return false;
	}
	TestNull(TEXT("实战入口不能重置已有战局"), AWSFExampleBattleGameMode::StartExample(*World));
	TestFalse(TEXT("非法技能槽不会触发动作"), AWSFExampleBattleGameMode::CastExampleSkill(*World, -1));
	Crowd->DispatchBeginPlay();
	TActorIterator<AWSFExampleBattleStage> Stage(World);
	if (!TestTrue(TEXT("舞台已创建"), !!Stage))
	{
		return false;
	}
	auto& Sim = Battle->GetSimulation();
	TestEqual(TEXT("双方各有四支部队和一名主将"), Sim.GetUnits().Pos2D.Num(), 118);
	TestTrue(TEXT("战前允许起风"), AWSFExampleBattleGameMode::CastExampleSkill(*World, 2));
	TestFalse(TEXT("战前不能施放引燃"), AWSFExampleBattleGameMode::CastExampleSkill(*World, 1));
	TestTrue(TEXT("结束布阵"), Battle->BeginCombatPhase());
	Sim.IssueMacroCommand(Sim.GetLeftFactionId(), EWSFMacroCommandType::AllOutCharge);
	Sim.IssueMacroCommand(Sim.GetRightFactionId(), EWSFMacroCommandType::AllOutCharge);
	constexpr float Step = 1.0f / 30.0f;
	Crowd->Tick(Step);
	TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Crowd);
	int32 Soldiers = 0;
	int32 Batches = 0;
	for (const auto* Batch : Components)
	{
		if (Batch->NumCustomDataFloats != 4 || !Batch->GetInstanceCount())
		{
			continue;
		}
		++Batches;
		Soldiers += Batch->GetInstanceCount();
		TestEqual(TEXT("每名士兵具备四个实例通道"), Batch->PerInstanceSMCustomData.Num(), Batch->GetInstanceCount() * 4);
	}
	TestEqual(TEXT("四种兵种独立提交"), Batches, 4);
	TestEqual(TEXT("士兵均使用实例化网格"), Soldiers, 116);

	// 暂停只阻止逻辑推进，仍可刷新表现；恢复后允许随交战距离变化重新判定技能。
	Battle->SetBattlePaused(true);
	const auto Before = Sim.GetUnits().Pos2D;
	Battle->Tick(Step * 3);
	TestTrue(TEXT("暂停期间不移动"), Before == Sim.GetUnits().Pos2D);
	TestFalse(TEXT("暂停期间不提交新技能"), AWSFExampleBattleGameMode::CastExampleSkill(*World, 1));
	Battle->SetBattlePaused(false);
	bool bCast = false;
	bool bMoving = false;
	for (int32 I = 0; I < 120 && !bCast; ++I)
	{
		Battle->Tick(Step);
		Stage->Tick(Step);
		for (TActorIterator<ACharacter> It(World); It; ++It)
		{
			auto* Instance = It->GetMesh()->GetAnimInstance();
			bMoving |= Instance && Instance->GetCurrentActiveMontage() != nullptr;
		}
		bCast = I > 15 && AWSFExampleBattleGameMode::CastExampleSkill(*World, 1);
	}
	TestTrue(TEXT("主将行军时播放移动循环"), bMoving);
	TestTrue(TEXT("恢复后军阵移动"), Before != Sim.GetUnits().Pos2D);
	TestTrue(TEXT("自动选择最近敌军施放引燃"), bCast);
	for (int32 I = 0; I < 18; ++I)
	{
		Battle->Tick(Step);
		Stage->Tick(Step);
	}
	TInlineComponentArray<UInstancedStaticMeshComponent*> Effects(*Stage);
	int32 FireCount = 0;
	for (auto* Batch : Effects)
	{
		if (Batch->GetFName() == TEXT("Flames"))
		{
			FireCount += Batch->GetInstanceCount();
		}
	}
	TestTrue(TEXT("引燃后按格显示火焰"), FireCount > 0);
	Crowd->Tick(Step);
	int32 Visible = 0;
	int32 Attacking = 0;
	for (TActorIterator<ACharacter> It(World); It; ++It)
	{
		if (It->GetOwner() == Crowd && !It->IsHidden())
		{
			++Visible;
			auto* Instance = It->GetMesh()->GetAnimInstance();
			if (Instance && Instance->Montage_GetCurrentSection() == TEXT("Attack"))
			{
				++Attacking;
			}
		}
	}
	TestEqual(TEXT("两名武将均为独立角色"), Visible, 2);
	TestEqual(TEXT("仅施法者进入攻击段落"), Attacking, 1);
	return true;
}

#endif

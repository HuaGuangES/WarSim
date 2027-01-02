// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include <limits>

#include "Camera/WSFBattleGroundPicking.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Camera/WSFBattleTerrainPicking.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InputComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/SceneComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMesh.h"
#include "GameFramework/Character.h"
#include "Misc/ScopedCVar.h"
#include "Components/SkeletalMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "GameFramework/PlayerInput.h"
#include "Misc/App.h"
#include "Misc/ScopeExit.h"
#include "Rendering/IWSFSoldierRenderBackend.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tags/WSFUnitTags.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFBattleViewRegressionTest.cpp
 * @brief 在独立游戏世界验证表现层的重开、几何刷新、动作时钟和输入契约。
 */

namespace WSFBattleViewTests
{
	static constexpr EAutomationTestFlags Flags = EAutomationTestFlags::EditorContext
		| EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter;

	/** 同一场景复用世界和表现对象，仅通过子系统替换战局，避免宿主主动重建掩盖缓存问题。 */
	struct FScene
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		UWSFBattleWorldSubsystem* Sub = World->GetSubsystem<UWSFBattleWorldSubsystem>();
		FWSFBattleField25D Field;
		FWSFBattleInitContext Context;
		TMap<FName, FWSFHeroTableRow> Heroes;

		FScene()
		{
			Field.Initialize(32, 16, 100.0f, FVector2f(-1600.0f, -800.0f));
			Context.LeftSideFactionId = FWSFFactionId(1);
			Context.RightSideFactionId = FWSFFactionId(2);
			Context.Environment.FixedTimeOfDayNormalized = 0.0f;

			FWSFHeroInstance& Hero = Context.ParticipatingHeroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(9);
			Hero.FactionId = Context.LeftSideFactionId;
			Hero.HeroRowName = TEXT("TestHero");
			auto* Skill = NewObject<UWSFSkillDataAsset>();
			Skill->ManaCost = 0.0f;
			Skill->CooldownSeconds = 5.0f;
			Heroes.FindOrAdd(Hero.HeroRowName).InitialSkills.Emplace(Skill);
		}

		~FScene()
		{
			World->DestroyWorld(false);
		}

		bool Reset()
		{
			return Sub && Sub->StartNewBattleSession(Context, Field, {}, Heroes);
		}

		/** 双方保持距离，避免首步直接结算或受击停顿干扰授时。 */
		bool Fight()
		{
			Context.ParticipatingSquads.Add({ FWSFSquadId(11), Context.LeftSideFactionId,
				TEXT("Troop"), 1, FVector2f(-1000.0f, 0.0f), 0.0f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(22), Context.RightSideFactionId,
				TEXT("Troop"), 1, FVector2f(1000.0f, 0.0f), 180.0f });
			TMap<FName, FWSFTroopTableRow> Troops;
			Troops.Add(TEXT("Troop"), FWSFTroopTableRow());
			return Sub && Sub->StartNewBattleSession(Context, Field, Troops, Heroes) && Sub->BeginCombatPhase();
		}

		/** 左侧固定一名观察者，右侧可调整队形纵深和阵心距离，排除主将近身视野的影响。 */
		bool Deploy(const FWSFTroopTableRow& Left, const FWSFTroopTableRow& Right, int32 Count, float RightX)
		{
			Context.ParticipatingHeroes.Reset();
			Context.ParticipatingSquads.Reset();
			Context.ParticipatingSquads.Add({ FWSFSquadId(11), Context.LeftSideFactionId,
				TEXT("Left"), 1, FVector2f(-400.0f, 0.0f), 0.0f });
			Context.ParticipatingSquads.Add({ FWSFSquadId(22), Context.RightSideFactionId,
				TEXT("Right"), Count, FVector2f(RightX, 0.0f), 180.0f });
			TMap<FName, FWSFTroopTableRow> Rows;
			Rows.Add(TEXT("Left"), Left);
			Rows.Add(TEXT("Right"), Right);
			return Sub && Sub->StartNewBattleSession(Context, Field, Rows, {});
		}

		template<typename T>
		T* Spawn()
		{
			T* Actor = World->SpawnActor<T>();
			Actor->DispatchBeginPlay();
			return Actor;
		}
	};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewTerrainRestartTest,
	"WarSim.M2.BattleView.TerrainRestart", WSFBattleViewTests::Flags)

bool FWSFViewTerrainRestartTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}

	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();

	// 无头环境不创建场景代理，直接检查地表和水面均持有材质且不走全局调试覆盖。
	for (const auto* Component : { Terrain->GetGroundMeshComponent(), Terrain->GetWaterMeshComponent() })
	{
		TestTrue(TEXT("动态网格持有顶点色材质"), Component->GetMaterial(0) != nullptr);
		TestTrue(TEXT("场景代理不查询全局顶点色覆盖"), Component->GetColorOverrideMode() == EDynamicMeshComponentColorOverrideMode::None);
	}
	for (auto& Cell : Scene.Field.Cells)
	{
		Cell.BaseHeight = 400.0f;
	}
	Scene.Field.Origin2D.X += 100.0f;
	if (!TestTrue(TEXT("相同网格尺寸重开"), Scene.Reset()))
	{
		return false;
	}
	Terrain->Tick(0.5f);
	const FVector3d Vertex = Terrain->GetGroundMeshComponent()->GetMesh()->GetVertex(0);
	TestEqual(TEXT("采用新局原点"), Vertex.X, -1500.0);
	TestEqual(TEXT("采用新局高程"), Vertex.Z, 400.0);

	// 使用与鼠标拾取相同的复杂碰撞通道，确认命中高度与可见网格一致。
	FHitResult Hit;
	FCollisionQueryParams Query;
	Query.bTraceComplex = true;
	const bool bHit = Scene.World->LineTraceSingleByChannel(Hit, FVector(25.0, 35.0, 800.0),
		FVector(25.0, 35.0, -100.0), ECC_Visibility, Query);
	TestTrue(TEXT("拾取命中新地面"), bHit && FMath::IsNearlyEqual(Hit.ImpactPoint.Z, 400.0, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewWaterSnapshotTest,
	"WarSim.M2.BattleView.WaterSnapshot", WSFBattleViewTests::Flags)

bool FWSFViewWaterSnapshotTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}

	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	auto& Env = Scene.Sub->GetSimulation().GetEnvironmentSimulator();
	auto SetDepth = [&](float Depth)
	{
		for (int32 Index = 0; Index < Scene.Field.Cells.Num(); ++Index)
		{
			Env.SetWaterDepth(Index, Depth);
		}
		Terrain->Tick(0.5f);
	};
	auto* Mesh = Terrain->GetWaterMeshComponent()->GetMesh();
	SetDepth(40.0f);
	SetDepth(40.25f);
	TestEqual(TEXT("单次微小变化不更新顶点"), Mesh->GetVertex(0).Z, 40.0);
	SetDepth(40.5f);
	SetDepth(40.75f);
	TestEqual(TEXT("累计超过容差后刷新"), Mesh->GetVertex(0).Z, 40.75);
	SetDepth(0.9f);
	SetDepth(1.1f);
	TestTrue(TEXT("即使未超过容差，初次漫水也必须浮出地面"), Mesh->GetVertex(0).Z > 0.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewBackendResetTest,
	"WarSim.M2.BattleView.BackendReset", WSFBattleViewTests::Flags)

bool FWSFViewBackendResetTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}

	struct FBackend final : IWSFSoldierRenderBackend
	{
		int32 Resets = 0;

		virtual void InitializeBackend(AActor*) override {}
		virtual void SyncBattleFrame(const FWSFBattleSimulation&, float, float) override {}
		virtual void ResetBackend() override { ++Resets; }
	};

	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	auto Backend = MakeShared<FBackend>();
	Crowd->SetRenderBackend(Backend);
	TestTrue(TEXT("重开布阵"), Scene.Reset());
	TestEqual(TEXT("新局首帧之前清理一次"), Backend->Resets, 1);
	Scene.Sub->BeginCombatPhase();
	Crowd->Tick(0.01f);
	TestEqual(TEXT("普通阶段变化不重复清理"), Backend->Resets, 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewBackendSwitchTest,
	"WarSim.M2.BattleView.BackendSwitch", WSFBattleViewTests::Flags)

bool FWSFViewBackendSwitchTest::RunTest(const FString&)
{
	// 两类宿主都复用默认组件。一类只重置自身，另一类在回调中主动清理实例。
	struct FBackend final : IWSFSoldierRenderBackend
	{
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> Owner;
		int32 Resets = 0;
		int32 Initializations = 0;
		bool bClearInstances = false;
		bool bStartedEmpty = true;

		virtual void InitializeBackend(AActor* Actor) override
		{
			Owner = CastChecked<AWSFBattleCrowdRendererActor>(Actor);
			++Initializations;
			bStartedEmpty = bStartedEmpty && Owner->LeftHeroISM->GetInstanceCount() == 0;
		}

		virtual void SyncBattleFrame(const FWSFBattleSimulation& Sim, float Alpha, float DeltaSeconds) override
		{
			Owner->SyncBuiltinISMFrame(Sim, Alpha, DeltaSeconds);
		}

		virtual void ResetBackend() override
		{
			++Resets;
			if (bClearInstances && Owner.IsValid())
			{
				Owner->ClearAllISMs();
			}
		}
	};

	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("后端切换前开局"), Scene.Reset()))
	{
		return false;
	}
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	auto* HeroBatch = Crowd->LeftHeroISM.Get();
	auto Original = Crowd->GetRenderBackend();
	if (!TestTrue(TEXT("开局获得默认组件和内置后端"), HeroBatch && Original.IsValid()))
	{
		return false;
	}
	Crowd->Tick(0.01f);
	TestEqual(TEXT("切换前内置后端已提交实例"), HeroBatch->GetInstanceCount(), 1);

	TSharedPtr<FBackend> External = MakeShared<FBackend>();
	uint32 Before = Crowd->GetBuiltinClearCount();
	Crowd->SetRenderBackend(External);
	TestEqual(TEXT("内置后端退场只清理一次"), Crowd->GetBuiltinClearCount(), Before + 1u);
	TestTrue(TEXT("外部后端在旧实例清空后初始化"), External->bStartedEmpty && External->Initializations == 1);
	Crowd->Tick(0.01f);
	Original->ResetBackend();
	TestEqual(TEXT("已退场的内置后端不能清除现役实例"), HeroBatch->GetInstanceCount(), 1);

	Before = Crowd->GetBuiltinClearCount();
	Crowd->SetRenderBackend(External);
	TestTrue(TEXT("重复安装同一后端仍按先重置再初始化处理"),
		External->Resets == 1 && External->Initializations == 2 && External->bStartedEmpty);
	TestEqual(TEXT("宿主未清理时由表现对象补齐一次"), Crowd->GetBuiltinClearCount(), Before + 1u);

	External->bClearInstances = true;
	Crowd->Tick(0.01f);
	Before = Crowd->GetBuiltinClearCount();
	Scene.Sub->EndBattleSession();
	Crowd->Tick(0.01f);
	Crowd->Tick(0.01f);
	TestEqual(TEXT("连续空闲帧只通知宿主一次"), External->Resets, 2);
	TestEqual(TEXT("宿主已主动清空时不重复清理"), Crowd->GetBuiltinClearCount(), Before + 1u);
	if (!TestTrue(TEXT("空闲后重新开局"), Scene.Reset()))
	{
		return false;
	}
	TestEqual(TEXT("新会话仍在首帧前重置后端"), External->Resets, 3);
	Crowd->Tick(0.01f);
	Before = Crowd->GetBuiltinClearCount();
	Crowd->SetRenderBackend(nullptr);
	auto Restored = Crowd->GetRenderBackend();
	if (!TestTrue(TEXT("外部退场一次并恢复内置后端"), External->Resets == 4 && Restored.IsValid()
		&& Restored.Get() != External.Get() && Crowd->GetBuiltinClearCount() == Before + 1u && HeroBatch->GetInstanceCount() == 0))
	{
		return false;
	}
	Crowd->Tick(0.01f);
	Restored->ResetBackend();
	Restored->ResetBackend();
	TestEqual(TEXT("重复重置后无残留实例"), HeroBatch->GetInstanceCount(), 0);
	Crowd->Tick(0.01f);
	TestTrue(TEXT("重复重置不销毁默认组件，下一帧仍可显示"), Crowd->LeftHeroISM.Get() == HeroBatch
		&& HeroBatch->GetInstanceCount() == 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewHeroTorchTest,
	"WarSim.M2.BattleView.HeroTorch", WSFBattleViewTests::Flags)

bool FWSFViewHeroTorchTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}

	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->Tick(0.01f);
	TestEqual(TEXT("主将正常显示"), Crowd->LeftHeroISM->GetInstanceCount(), 1);
	TestEqual(TEXT("无持火标记的主将不生成火焰"), Crowd->TorchFlameISM->GetInstanceCount(), 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewAnimationClockTest,
	"WarSim.M2.BattleView.AnimationClock", WSFBattleViewTests::Flags)

bool FWSFViewAnimationClockTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Fight()))
	{
		return false;
	}

	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->PlayBuiltinSkillAnimation(FWSFHeroId(9), 1.0f);
	auto Advance = [&](float Seconds)
	{
		Scene.Sub->Tick(Seconds);
		Crowd->Tick(Seconds);
		FTransform Pose;
		TestTrue(TEXT("读取主将姿态"), Crowd->LeftHeroISM->GetInstanceTransform(0, Pose));
		return Pose.Rotator().Pitch;
	};
	Scene.Sub->SetBattleTimeScale(0.1f);
	const double Pitch = Advance(0.1f);
	TestTrue(TEXT("慢放只推进百分之一秒"), FMath::IsNearlyEqual(Pitch, -28.0 * FMath::Sin(UE_DOUBLE_PI / 35.0), 0.01));
	Scene.Sub->SetBattlePaused(true);
	TestTrue(TEXT("暂停时保留动作"), FMath::IsNearlyEqual(Advance(0.5f), Pitch, 0.001));
	Scene.Sub->SetBattleTimeScale(4.0f, true);
	TestTrue(TEXT("四倍速继续推进动作"), FMath::Abs(Advance(0.025f)) > 20.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewDeploymentMarchTest,
	"WarSim.M2.BattleView.DeploymentMarch", WSFBattleViewTests::Flags)

bool FWSFViewDeploymentMarchTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	for (int32 I = 0; I < Scene.Field.Cells.Num(); ++I)
	{
		Scene.Field.Cells[I].BaseHeight = static_cast<float>(I % Scene.Field.GridWidth) * 10.0f;
	}
	if (!TestTrue(TEXT("初始化坡面场景"), Scene.Deploy({}, {}, 1, 1200)))
	{
		return false;
	}

	auto* PC = Scene.World->SpawnActor<AWSFBattlePlayerController>();
	const FWSFSquadId First(11);
	PC->SetSelectedSquadId(First);
	const auto& Sim = Scene.Sub->GetSimulation();
	const FVector2f Start(-900, 0);
	TestFalse(TEXT("默认沿用即时布阵"), PC->IsDeploymentMarchEnabled());
	TestTrue(TEXT("空地点选直接部署"), PC->SubmitDeploymentTarget(Start) && Sim.GetUnits().Pos2D[0] == Start);
	PC->SetDeploymentMarchEnabled(true);
	TestFalse(TEXT("拒绝越界目标"), PC->SubmitDeploymentTarget(FVector2f(2000, 0)));
	TestFalse(TEXT("显示拒绝原因"), Sim.GetFeelFeedback().LastBannerAnnouncement.IsEmpty());
	TestTrue(TEXT("启用行军后点选对岸"), PC->SubmitDeploymentTarget(FVector2f(900, 0)));
	TestTrue(TEXT("发令不瞬移"), Sim.GetSquadMarch(First) && Sim.GetUnits().Pos2D[0] == Start);
	PC->SetSelectedSquadId(FWSFSquadId(22));
	TestFalse(TEXT("不能代敌方下令"), PC->SubmitDeploymentTarget(Start));

	// 通过正式渲染器检查位置、脚底高程与动画通道，暂停单步和运行时插值使用同一对快照。
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	auto* Visual = NewObject<UWSFTroopVisualAsset>();
	Visual->VATStaticMesh = Crowd->LeftInfantryISM->GetStaticMesh();
	Visual->VATMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	auto* Batch = Crowd->BindTroopVisual(TEXT("Left"), *Visual);
	if (!TestNotNull(TEXT("绑定行军批次"), Batch))
	{
		return false;
	}
	const float Dt = Scene.Sub->GetStepAccumulator().FixedDeltaSeconds;
	Scene.Sub->Tick(1.5f * Dt);
	for (int32 Step = 0; Step < 3; ++Step)
	{
		if (Step == 1)
		{
			Scene.Sub->SetBattlePaused(true);
		}
		if (Step == 2)
		{
			TestTrue(TEXT("暂停下单步推进"), Scene.Sub->StepPausedBattle());
		}
		Crowd->Tick(Dt);
		FTransform Pose;
		if (!TestTrue(TEXT("单兵位置与动画均已提交"), Batch->GetInstanceTransform(0, Pose) && Batch->PerInstanceSMCustomData.Num() == 4))
		{
			return false;
		}
		const auto Position = Sim.GetUnits().GetInterpolatedPos2D(0, Step == 0 ? 0.5f : 1.0f);
		const FVector Expected(Position.X, Position.Y, Scene.Field.SampleGroundHeight(Position));
		TestTrue(TEXT("单步与插值都贴合同一坡面"), Pose.GetLocation().Equals(Expected, 0.01));
		const float Time = Step == 0 ? 0.5f * Dt : Step * Dt;
		TestEqual(TEXT("动作与位移时钟一致"), Batch->PerInstanceSMCustomData[0], Time, 0.00001f);
		TestEqual(TEXT("行军动作不被布阵重置"), Batch->PerInstanceSMCustomData[1], static_cast<float>(EWSFUnitAnimState::March));
	}
	PC->SetSelectedSquadId(First);
	TestTrue(TEXT("切入交战"), Scene.Sub->BeginCombatPhase());
	TestTrue(TEXT("交战允许己方整队移动"), PC->SubmitDeploymentTarget(Start) && Sim.GetSquadMarch(First));
	PC->SetDeploymentMarchEnabled(false);
	TestFalse(TEXT("关闭行军时战中不能瞬移"), PC->SubmitDeploymentTarget(Start));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewScenarioMarchTest,
	"WarSim.M2.BattleView.ScenarioMarch", WSFBattleViewTests::Flags)

bool FWSFViewScenarioMarchTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化布阵场景"), Scene.Deploy({}, {}, 1, 1200)))
	{
		return false;
	}

	auto* PC = Scene.World->SpawnActor<AWSFBattlePlayerController>();
	const auto& Sim = Scene.Sub->GetSimulation();
	const FWSFSquadId First(11);
	const FVector2f Goal(800.25f, -120.5f);
	int32 Calls = 0;
	bool bAccept = false;
	auto Submit = [&](FWSFSquadId Squad, FVector2D Point)
	{
		++Calls;
		TestTrue(TEXT("原样转交己方军团与连续坐标"), Squad == First && Point == FVector2D(Goal));
		return bAccept;
	};
	PC->OnSubmitScenarioMarch.BindLambda(Submit);
	PC->SetSelectedSquadId(First);
	TestTrue(TEXT("即时布阵不调用行军入口"), PC->SubmitDeploymentTarget(FVector2f(-900, 0)) && Calls == 0);
	PC->SetDeploymentMarchEnabled(true);
	PC->SetSelectedSquadId(FWSFSquadId(22));
	TestFalse(TEXT("敌方军团不能发令"), PC->SubmitDeploymentTarget(Goal));
	TestEqual(TEXT("转发前已校验阵营"), Calls, 0);

	// 委托只记录参数并返回结果，便于发现控制器在转发前后重复提交的军令。
	PC->SetSelectedSquadId(First);
	TestFalse(TEXT("遵守场景拒绝结果"), PC->SubmitDeploymentTarget(Goal));
	TestTrue(TEXT("被拒绝的军令不直达战局"), Calls == 1 && !Sim.GetSquadMarch(First));
	bAccept = true;
	TestTrue(TEXT("受理后也只调用一次入口"), PC->SubmitDeploymentTarget(Goal) && Calls == 2 && !Sim.GetSquadMarch(First));
	PC->OnSubmitScenarioMarch.Unbind();
	TestTrue(TEXT("解绑后恢复原生行军"), PC->SubmitDeploymentTarget(Goal) && Sim.GetSquadMarch(First));

	PC->OnSubmitScenarioMarch.BindLambda(Submit);
	TestTrue(TEXT("切入交战"), Scene.Sub->BeginCombatPhase());
	TestTrue(TEXT("交战也由场景接管军令"), PC->SubmitDeploymentTarget(Goal));
	TestTrue(TEXT("交战只转发一次，不绕过场景"), Calls == 3 && !Sim.GetSquadMarch(First));
	PC->OnSubmitScenarioMarch.Unbind();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewDefaultInputTest,
	"WarSim.M2.BattleView.DefaultInput", WSFBattleViewTests::Flags)

bool FWSFViewDefaultInputTest::RunTest(const FString&)
{
	WSFBattleViewTests::FScene Scene;
	auto* PC = Scene.World->SpawnActor<AWSFBattlePlayerController>();
	PC->PlayerInput = NewObject<UPlayerInput>(PC);
	PC->SetupInputComponent();
	const auto* Input = PC->FindComponentByClass<UInputComponent>();
	if (!TestNotNull(TEXT("默认控制器创建输入组件"), Input))
	{
		return false;
	}

	auto HasKey = [Input](FKey Key)
	{
		return Input->KeyBindings.ContainsByPredicate([Key](const FInputKeyBinding& Binding)
		{
			return Binding.Chord.Key == Key;
		});
	};
	for (const FKey& Key : {EKeys::F1, EKeys::F2, EKeys::F3, EKeys::F4, EKeys::F5})
	{
		TestFalse(FString::Printf(TEXT("默认控制器不占用 %s"), *Key.ToString()), HasKey(Key));
	}
	TestTrue(TEXT("保留战斗、选将和鼠标操作"), HasKey(EKeys::SpaceBar) && HasKey(EKeys::One)
		&& HasKey(EKeys::Two) && HasKey(EKeys::Three) && HasKey(EKeys::Tab) && HasKey(EKeys::Escape)
		&& HasKey(EKeys::LeftMouseButton) && HasKey(EKeys::RightMouseButton) && HasKey(EKeys::MiddleMouseButton));

	// 旧蓝图和自定义 UI 仍能直接控制图层标记，不要求引入沙盒模块。
	PC->ToggleDebugLayer(EWSFBattleDebugLayerFlags::F1_CollisionAndMass);
	TestTrue(TEXT("宿主仍可独立开启图层"), PC->IsDebugLayerEnabled(EWSFBattleDebugLayerFlags::F1_CollisionAndMass));
	PC->ToggleDebugLayer(EWSFBattleDebugLayerFlags::None);
	TestTrue(TEXT("仍可一次清空所有图层"), PC->GetActiveDebugLayerMask() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewAimMissTest,
	"WarSim.M2.BattleView.AimMiss", WSFBattleViewTests::Flags)

bool FWSFViewAimMissTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Fight()))
	{
		return false;
	}

	// 无本地视口时投影必定失败，走实际左键绑定，确认不会消费预览落点。
	auto* PC = Scene.World->SpawnActor<AWSFBattlePlayerController>();
	PC->PlayerInput = NewObject<UPlayerInput>(PC);
	PC->SetupInputComponent();
	auto* Input = PC->FindComponentByClass<UInputComponent>();
	const FWSFHeroId Id(9);
	if (!TestNotNull(TEXT("输入组件"), Input) || !TestTrue(TEXT("进入瞄准"), PC->ArmSkillAiming(Id, 0)))
	{
		return false;
	}
	bool bClicked = false;
	for (const FInputKeyBinding& Binding : Input->KeyBindings)
	{
		if (Binding.Chord.Key == EKeys::LeftMouseButton && Binding.KeyEvent == IE_Pressed)
		{
			Binding.KeyDelegate.Execute(EKeys::LeftMouseButton);
			bClicked = true;
			break;
		}
	}
	TestTrue(TEXT("触发左键"), bClicked);
	TestTrue(TEXT("保留瞄准和慢放"), PC->IsSkillAiming() && Scene.Sub->IsTacticalAimingSlowMo());
	TestTrue(TEXT("技能未进入冷却"), Scene.Sub->GetSimulation().CanCastHeroSkill(Id, 0));
	PC->CancelSkillAiming();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewDragAnchorTest,
	"WarSim.M2.BattleView.DragAnchor", WSFBattleViewTests::Flags)

bool FWSFViewDragAnchorTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}

	auto* Pawn = Scene.Spawn<AWSFBattlePawn>();
	Pawn->Tick(0.01f);
	const FVector Anchor(100.0, 0.0, 0.0);
	Pawn->FocusInterpSpeed = 1.0f;
	Pawn->DragGroundAnchor(Anchor, FVector::ZeroVector);
	Pawn->Tick(0.01f);
	const double PartialX = Pawn->GetActorLocation().X;
	TestTrue(TEXT("镜头尚在插值"), PartialX > 0.0 && PartialX < 100.0);
	// 鼠标保持静止，投影点只随相机平移。剩余位移不能再次加到上次目标上。
	Pawn->DragGroundAnchor(Anchor, FVector(PartialX, 0.0, 0.0));
	Pawn->FocusInterpSpeed = 3000.0f;
	Pawn->Tick(0.01f);
	TestTrue(TEXT("静止后仍对准原抓取点"), FMath::IsNearlyEqual(Pawn->GetActorLocation().X, 100.0, 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewCenterHeightTest,
	"WarSim.M2.BattleView.CenterHeight", WSFBattleViewTests::Flags)

bool FWSFViewCenterHeightTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	Scene.Field.GetCellMutable(16, 8).BaseHeight = 400.0f;
	if (!TestTrue(TEXT("初始化单格隆起"), Scene.Reset()))
	{
		return false;
	}

	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	const auto* Mesh = Terrain->GetGroundMeshComponent()->GetMesh();
	TestEqual(TEXT("左下角补齐半格"), Mesh->GetVertex(0).X, -1600.0);
	TestEqual(TEXT("右上角补齐半格"), Mesh->GetVertex((Scene.Field.GridWidth + 2) * (Scene.Field.GridHeight + 2) - 1).X, 1600.0);

	FCollisionQueryParams Query;
	Query.bTraceComplex = true;
	for (double X : { 0.0, 50.0, 100.0, 1599.0 })
	{
		FHitResult Hit;
		const bool bHit = Scene.World->LineTraceSingleByChannel(Hit, FVector(X, 50.0, 800.0),
			FVector(X, 50.0, -100.0), ECC_Visibility, Query);
		const double Height = Scene.Field.SampleGroundHeight(FVector2f(X, 50.0));
		TestTrue(TEXT("格心、坡面及边缘的拾取高度与仿真一致"), bHit && FMath::IsNearlyEqual(Hit.ImpactPoint.Z, Height, 0.01));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewBannerVisibilityTest,
	"WarSim.M2.BattleView.BannerVisibility", WSFBattleViewTests::Flags)

bool FWSFViewBannerVisibilityTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("布置夜战方阵"), Scene.Deploy({}, {}, 36, 450.0f)))
	{
		return false;
	}

	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->Tick(0.01f);
	const auto& Sim = Scene.Sub->GetSimulation();
	const auto& Enemy = Sim.GetSquads()[1];
	TestTrue(TEXT("前排进入视野，阵心仍在暗处"), Enemy.bVisibleToEnemy
		&& !Sim.IsPositionVisibleToFaction(Enemy.AnchorPos2D, Scene.Context.LeftSideFactionId));
	TestTrue(TEXT("前排可见"), Crowd->RightInfantryISM->GetInstanceCount() > 0);
	TestEqual(TEXT("不泄露阵心"), Crowd->RightBannerFlagISM->GetInstanceCount(), 0);
	TestEqual(TEXT("只保留己方旗杆"), Crowd->BannerPoleISM->GetInstanceCount(), 1);

	TestTrue(TEXT("第一次渲染读取夜战视野"), Crowd->GetLastVisibilityQueries() > 0);
	Crowd->Tick(0.01f);
	TestEqual(TEXT("同一快照不重复扫描阵营"), Crowd->GetLastVisibilityQueries(), 0);
	TestEqual(TEXT("复用后不泄露军旗"), Crowd->RightBannerFlagISM->GetInstanceCount(), 0);
	Scene.Sub->GetSimulation().SandboxSetTimeOfDayNormalized(0.5f);
	Crowd->Tick(0.01f);
	TestEqual(TEXT("暂停切换白天立即显示"), Crowd->RightBannerFlagISM->GetInstanceCount(), 1);
	Scene.Sub->GetSimulation().SandboxSetTimeOfDayNormalized(0.f);
	Crowd->Tick(0.01f);
	TestTrue(TEXT("暂停切回夜间重算个人和军旗"), Crowd->GetLastVisibilityQueries() > 0
		&& Crowd->RightBannerFlagISM->GetInstanceCount() == 0);
	TestTrue(TEXT("敌军阵心进入视野"), Scene.Deploy({}, {}, 36, 250.0f));
	Crowd->Tick(0.01f);
	TestEqual(TEXT("阵心可见时恢复军旗"), Crowd->RightBannerFlagISM->GetInstanceCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewTerrainRayTest,
	"WarSim.M2.BattleView.TerrainRay", WSFBattleViewTests::Flags)

bool FWSFViewTerrainRayTest::RunTest(const FString& Parameters)
{
	using WSFBattleGroundPicking::IntersectHeightField;
	FWSFBattleField25D Field;
	Field.Initialize(2, 2, 100.0f, FVector2f::ZeroVector);
	Field.GetCellMutable(1, 0).BaseHeight = 100.0f;
	Field.GetCellMutable(0, 1).BaseHeight = 100.0f;
	FVector Hit;
	TestTrue(TEXT("垂直视线命中双线性曲面"), IntersectHeightField(Field, FVector(100, 100, 8003.25),
		FVector(0, 0, -1), Hit) && Hit.Equals(FVector(100, 100, 50), 0.001));
	TestTrue(TEXT("负向进入时跨越格心且边缘半格保持高度"), IntersectHeightField(Field,
		FVector(250, 50, 210), FVector(-1, 0, -1), Hit) && Hit.Equals(FVector(40, 50, 0), 0.001));

	// 沿两格中心连线，地表高度是 200t(1-t)，射线高度是 60.48-20t。
	// 两个交点相距不足三厘米，按半格步进会同时错过两个交点。
	TestTrue(TEXT("两个交点取较近的一个"), IntersectHeightField(Field, FVector(50, 50, 60.48),
		FVector(100, 100, -20), Hit) && Hit.Equals(FVector(104, 104, 49.68), 0.001));
	TestTrue(TEXT("反向穿越格心交点也取首根"), IntersectHeightField(Field, FVector(150, 150, 60.48),
		FVector(-100, -100, -20), Hit) && Hit.Equals(FVector(96, 96, 49.68), 0.001));
	TestTrue(TEXT("相切时不能漏掉接触点"), IntersectHeightField(Field, FVector(50, 50, 60.5),
		FVector(100, 100, -20), Hit) && Hit.Equals(FVector(105, 105, 49.5), 0.001));
	TestFalse(TEXT("掠过峰顶不误判"), IntersectHeightField(Field, FVector(50, 50, 60.52), FVector(100, 100, -20), Hit));
	TestFalse(TEXT("上边界不在网格内"), IntersectHeightField(Field, FVector(200, 100, 150), FVector(0, 0, -1), Hit));
	TestFalse(TEXT("地表下方不接受背面命中"), IntersectHeightField(Field, FVector(100, 100, 30), FVector(0, 0, -1), Hit));
	TestFalse(TEXT("向上的视线不发令"), IntersectHeightField(Field, FVector(100, 100, 150), FVector(0, 0, 1), Hit));

	// 沿 X 方向掠过窄脊。第一个交点满足 445-X=2(X-150)，跳过峰顶会误选背后的 X=445。
	Field.Initialize(6, 5, 100.0f, FVector2f::ZeroVector);
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		Field.GetCellMutable(2, Y).BaseHeight = 200.0f;
	}
	TestTrue(TEXT("窄脊取正面的首次命中"), IntersectHeightField(Field, FVector(25, 350, 420),
		FVector(1, 0, -1), Hit) && Hit.Equals(FVector(745.0 / 3.0, 350, 590.0 / 3.0), 0.001));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewGroundPickingTest,
	"WarSim.M2.BattleView.GroundPicking", WSFBattleViewTests::Flags)

bool FWSFViewGroundPickingTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}

	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	FHitResult Hit;
	Hit.bBlockingHit = true;
	Hit.Component = Terrain->GetGroundMeshComponent();
	Hit.ImpactPoint = FVector(-1600.0, -800.0, 0.0);
	TestTrue(TEXT("起始边界属于网格"), WSFBattleGroundPicking::IsGroundHit(Scene.Field, Hit));
	Hit.Component = Terrain->GetWaterMeshComponent();
	TestFalse(TEXT("非地面组件不能提供施法落点"), WSFBattleGroundPicking::IsGroundHit(Scene.Field, Hit));
	Hit.Component = Terrain->GetGroundMeshComponent();
	for (const FVector& Point : { FVector(1600, 0, 0), FVector(-1601, 0, 0), FVector(0, 800, 0), FVector(0, -801, 0) })
	{
		Hit.ImpactPoint = Point;
		TestFalse(TEXT("越界碰撞无效"), WSFBattleGroundPicking::IsGroundHit(Scene.Field, Hit));
		TestFalse(TEXT("越界投影无效"), WSFBattleGroundPicking::IsInsideField(Scene.Field, Point));
	}
	FVector Invalid = FVector::ZeroVector;
	Invalid.Z = std::numeric_limits<double>::quiet_NaN();
	TestFalse(TEXT("拒绝非有限高度"), WSFBattleGroundPicking::IsInsideField(Scene.Field, Invalid));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewTorchCoverageTest,
	"WarSim.M2.BattleView.TorchCoverage", WSFBattleViewTests::Flags)

bool FWSFViewTorchCoverageTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	FWSFTroopTableRow Right;
	Right.bCarriesTorchAtNight = true;
	if (!TestTrue(TEXT("布置孤立的持火士兵"), Scene.Deploy({}, Right, 1, 1200.0f)))
	{
		return false;
	}

	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->Tick(0.01f);
	const auto& Sim = Scene.Sub->GetSimulation();
	TestTrue(TEXT("编号为一的持火士兵照亮自身"), Sim.IsWorldPosIlluminated(Sim.GetUnits().Pos2D[1]));
	TestEqual(TEXT("孤立光源不被抽样丢弃"), Crowd->TorchFlameISM->GetInstanceCount(), 1);
	TestTrue(TEXT("改为整队持火"), Scene.Deploy({}, Right, 6, 800.0f));
	Crowd->Tick(0.01f);
	TestEqual(TEXT("每个可见持火单位都有火焰"), Crowd->TorchFlameISM->GetInstanceCount(), 6);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewSquadStyleTest,
	"WarSim.M2.BattleView.SquadStyle", WSFBattleViewTests::Flags)

bool FWSFViewSquadStyleTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	FWSFTroopTableRow Left;
	Left.TroopCategoryTag = WSFTags::Troop::Infantry;
	Left.UnitMass = 170.0f;
	FWSFTroopTableRow Right;
	Right.bIsMountedCavalry = true;
	Right.TrajectoryType = EWSFProjectileTrajectory::ParabolicArc;
	if (!TestTrue(TEXT("布置重步兵与远程骑兵"), Scene.Deploy(Left, Right, 1, 200.0f)))
	{
		return false;
	}
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->Tick(0.01f);
	TestEqual(TEXT("重步兵仍为步行外观"), Crowd->LeftInfantryISM->GetInstanceCount(), 1);
	TestEqual(TEXT("高质量不额外生成坐骑"), Crowd->LeftCavalryMountISM->GetInstanceCount(), 0);
	TestEqual(TEXT("骑乘能力保留坐骑"), Crowd->RightCavalryMountISM->GetInstanceCount(), 1);
	TestEqual(TEXT("远程骑手使用远程批次"), Crowd->RightRangedISM->GetInstanceCount(), 1);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewDisplayGroundContactTest,
	"WarSim.M2.BattleView.DisplayGroundContact", WSFBattleViewTests::Flags)

bool FWSFViewDisplayGroundContactTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	FWSFTroopTableRow Rider;
	Rider.bIsMountedCavalry = true;
	if (!TestTrue(TEXT("部署步兵和骑兵"), Scene.Deploy(FWSFTroopTableRow(), Rider, 1, 500.f))) { return false; }
	auto* Ground = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	// 旧图的正负视觉偏移保证两种采样有明确差值，避免平坦测试世界掩盖逻辑高度回退。
	FWSFTerrainLayers Layers;
	Layers.DetailWidth = Layers.DetailHeight = 1;
	Layers.DetailLimitCm = 9.f;
	auto Verify = [&](float Expected)
	{
		Crowd->Tick(.01f);
		for (auto* Mesh : { Crowd->LeftInfantryISM.Get(), Crowd->RightCavalryMountISM.Get(), Crowd->BannerPoleISM.Get() })
		{
			FTransform T;
			if (!TestTrue(TEXT("兵、马和军旗各有实例"), Mesh && Mesh->GetInstanceTransform(0, T))) { continue; }
			TestTrue(TEXT("兵、马和军旗的根部共用视觉地面"),
				FMath::IsNearlyEqual(T.GetLocation().Z - 50. * T.GetScale3D().Z, double(Expected), .01));
			TestEqual(TEXT("显示偏移不回写战斗高度"), Scene.Sub->GetSimulation().GetBattleField().SampleGroundHeight(
				FVector2f(T.GetLocation().X, T.GetLocation().Y)), 0.f);
		}
	};
	Crowd->BindDisplayGround(Ground);
	for (float Offset : { 9.f, -9.f })
	{
		Layers.DetailCm = { Offset };
		Ground->SetTerrainLayers(Layers);
		Ground->ForceRebuildTerrain();
		Verify(Offset);
	}
	// 水位变化不要求地面换档。保持地床负偏移，区分涉水、冰上行走与破冰落回地面。
	auto& Sim = Scene.Sub->GetSimulation();
	auto SetWater = [&](float Depth, bool bFrozen)
	{
		const auto& Field = Sim.GetBattleField();
		for (int32 Y = 0; Y < Field.GridHeight; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(X, Y), Depth);
				Sim.GetCellElementMutable(X, Y).bFrozenSurface = bFrozen;
			}
		}
		Ground->Tick(.5f);
	};
	SetWater(18.f, false);
	Verify(-9.f);
	SetWater(18.f, true);
	Verify(18.f);
	SetWater(31.f, true);
	Verify(31.f);
	// 让战时冰面保留在同一世界，同时模拟关卡宿主先于显示组件就绪。兵群只采样已绑定的宿主，
	// 待组件撤下和重建后仍能取得新的显示高度，不缓存上一帧指针，也不误用战时水网。
	auto* Host = Scene.World->SpawnActor<AActor>();
	auto* Root = NewObject<USceneComponent>(Host);
	Host->SetRootComponent(Root);
	Root->RegisterComponent();
	int32 Resolutions = 0;
	Crowd->BindDisplayGround(Host, AWSFBattleCrowdRendererActor::FResolveDisplayGround::CreateLambda([Host, &Resolutions]()
	{
		++Resolutions;
		return Host->FindComponentByClass<UWSFTerrainSurfaceComponent>();
	}));
	Verify(0.f);
	for (float Offset : { 6.f, -4.f })
	{
		auto* Surface = NewObject<UWSFTerrainSurfaceComponent>(Host, NAME_None, RF_Transient);
		Surface->RegisterComponent();
		Layers.DetailCm = { Offset };
		Surface->SetTerrainLayers(Layers);
		Surface->PreviewField(Scene.Field, {});
		Verify(Offset);
		Surface->DestroyComponent();
		Verify(0.f);
	}
	TestEqual(TEXT("每帧只为整支兵群解析一次显示组件"), Resolutions, 5);
	Crowd->BindDisplayGround(Ground);
	Verify(31.f);
	// 水面在平地仍沿固定对角线剖分。棋盘式水深在对角线附近与双线性插值差异最明显。
	const auto& Field = Sim.GetBattleField();
	for (int32 Y = 0; Y < Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Field.GridWidth; ++X)
		{
			Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(X, Y), ((X + Y) & 1) ? 30.f : 10.f);
		}
	}
	Ground->Tick(.5f);
	Crowd->Tick(.01f);
	FTransform Foot;
	if (Crowd->LeftInfantryISM->GetInstanceTransform(0, Foot))
	{
		const FVector Position = Foot.GetLocation();
		const auto Grid = (FVector2f(Position.X, Position.Y) - Field.Origin2D) / Field.CellSize - FVector2f(.5f, .5f);
		const int32 X = FMath::FloorToInt(Grid.X), Y = FMath::FloorToInt(Grid.Y);
		const float Cross = FMath::Abs((Grid.X - X) - (Grid.Y - Y));
		const float Ice = ((X + Y) & 1) ? 30.f - 20.f * Cross : 10.f + 20.f * Cross;
		TestTrue(TEXT("不均匀冰面使用可见三角形的高度"),
			FMath::IsNearlyEqual(Position.Z - 50. * Foot.GetScale3D().Z, double(Ice), .01));
	}
	SetWater(31.f, false);
	Verify(-9.f);
	Crowd->BindDisplayGround(nullptr);
	Verify(0.f);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewFocusPriorityTest,
	"WarSim.M2.BattleView.FocusPriority", WSFBattleViewTests::Flags)

bool FWSFViewFocusPriorityTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}
	auto* Pawn = Scene.Spawn<AWSFBattlePawn>();
	Pawn->FocusInterpSpeed = 3000.0f;
	Pawn->FocusWorldPosition2D(FVector2f(500.0f, 0.0f), true);
	Pawn->Tick(0.01f);
	TestEqual(TEXT("首帧保留宿主焦点"), Pawn->GetActorLocation().X, 500.0);
	TestTrue(TEXT("进入主将跟随"), Pawn->CycleFollowPlayerHero().IsValid());

	Scene.Field.Origin2D.X += 1200.0f;
	TestTrue(TEXT("相同尺寸改变原点"), Scene.Reset());
	Pawn->Tick(0.01f);
	TestFalse(TEXT("新局不继承旧主将编号"), Pawn->GetFollowedHeroId().IsValid());
	TestEqual(TEXT("焦点跟随新战场中心"), Pawn->GetActorLocation().X, 1200.0);
	Scene.Field.CellSize = 150.0f;
	TestTrue(TEXT("改变格长"), Scene.Reset());
	Pawn->Tick(0.01f);
	TestEqual(TEXT("按世界尺寸重新居中"), Pawn->GetActorLocation().X, 2000.0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewPaletteOrderTest,
	"WarSim.M2.BattleView.PaletteOrder", WSFBattleViewTests::Flags)

bool FWSFViewPaletteOrderTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}
	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	auto* Plain = NewObject<UWSFTerrainProfile>();
	Plain->bFlammable = true;
	auto* Forest = NewObject<UWSFTerrainProfile>();
	Forest->TerrainTag = WSFTags::Terrain::Forest;
	Terrain->OptionalTerrainPalette = { Plain, Plain, Plain, Forest };
	auto Sample = [&](uint8 Slot)
	{
		Scene.Sub->GetSimulation().GetBattleFieldMutable().GetCellMutable(0, 0).TerrainPaletteIndex = Slot;
		Terrain->Tick(0.5f);
		float Height;
		FVector4f Tint;
		FVector3f Normal;
		Terrain->InspectDisplayPoint(Scene.Sub->GetSimulation().GetBattleField(), FVector2f(.5f, .5f), Height, Tint, Normal);
		return Tint;
	};
	const FVector4f Base = Sample(0);
	TestTrue(TEXT("同一平地配置调至第一或第二号槽仍保持原色"), Sample(1) == Base && Sample(2) == Base);
	TestTrue(TEXT("缺少配置时回退到通用地貌"), Sample(7) == Base);
	TestTrue(TEXT("可燃平地与林地分开着色"), Sample(3) != Base);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewGeometryRefreshTest,
	"WarSim.M2.BattleView.GeometryRefresh", WSFBattleViewTests::Flags)

bool FWSFViewGeometryRefreshTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化战局"), Scene.Reset()))
	{
		return false;
	}
	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	auto* Ground = Terrain->GetGroundMeshComponent()->GetMesh();
	auto* Water = Terrain->GetWaterMeshComponent()->GetMesh();
	Ground->SetShapeChangeStampEnabled(true);
	Water->SetShapeChangeStampEnabled(true);
	const uint32 InitialGround = Ground->GetShapeChangeStamp();
	const uint32 InitialWater = Water->GetShapeChangeStamp();
	auto& Sim = Scene.Sub->GetSimulation();
	Sim.ApplySurfaceElementCircle(FVector2f(50.0f, 50.0f), 120.0f, EWSFBuiltinElementType::Fire, 12);
	Terrain->Tick(0.5f);
	TestEqual(TEXT("元素更新不改写地面"), Ground->GetShapeChangeStamp(), InitialGround);
	TestEqual(TEXT("元素更新不改写水面"), Water->GetShapeChangeStamp(), InitialWater);
	Sim.GetEnvironmentSimulator().SetWaterDepth(0, 40.0f);
	Terrain->Tick(0.5f);
	TestTrue(TEXT("涨水只改写水面"), Water->GetShapeChangeStamp() != InitialWater
		&& Ground->GetShapeChangeStamp() == InitialGround);
	// 同一格在晴昼下取样，消除夜间光源熄灭引起的明暗差，只比较烟色和几何。
	Sim.SandboxSetTimeOfDayNormalized(.5f);
	Terrain->Tick(.5f);
	const uint32 WetStamp = Water->GetShapeChangeStamp();
	const auto WaterColor = [&]() { return Water->Attributes()->PrimaryColors()->GetElement(0); };
	const auto Clear = WaterColor();
	const FVector2f WetCenter = Sim.GetBattleField().CellToWorldCenter(0, 0);
	Sim.ApplySurfaceElementCircle(WetCenter, 45, EWSFBuiltinElementType::Fire, 12);
	Terrain->Tick(.5f);
	const auto Steam = WaterColor();
	TestTrue(TEXT("水中点火立即呈现蒸汽色并保持透明度"), Sim.GetCellElement(0, 0).IsSmokeObscured()
		&& Steam.X > Clear.X + .1f && Steam.W == Clear.W);
	Sim.ApplySurfaceElementCircle(WetCenter, 45, EWSFBuiltinElementType::None, 0);
	Terrain->Tick(.5f);
	TestTrue(TEXT("蒸汽清除后回到水色，不改变水面几何"), FMath::Abs(WaterColor().X - Clear.X) < .02f
		&& Water->GetShapeChangeStamp() == WetStamp);
	Sim.GetBattleFieldMutable().GetCellMutable(0, 0).BaseHeight += 50.0f;
	Terrain->Tick(0.5f);
	TestTrue(TEXT("地面形变刷新几何"), Ground->GetShapeChangeStamp() != InitialGround);
	TestEqual(TEXT("河床抬升带动水面"), Water->GetVertex(0).Z, 90.0);

	const uint32 RaisedWater = Water->GetShapeChangeStamp();
	Sim.GetCellElementMutable(0, 0).bHydraulicWall = 1;
	Terrain->Tick(0.5f);
	TestEqual(TEXT("水工墙叠加独立的表现高度"), Ground->GetVertex(0).Z, 235.0);
	TestEqual(TEXT("实体阻挡不抬高水面"), Water->GetShapeChangeStamp(), RaisedWater);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewTerrainDirtyBlocksTest,
	"WarSim.M2.BattleView.TerrainDirtyBlocks", WSFBattleViewTests::Flags)

bool FWSFViewTerrainDirtyBlocksTest::RunTest(const FString&)
{
	WSFBattleViewTests::FScene Scene;
	Scene.Context.ParticipatingHeroes.Reset();
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	Scene.Field.Initialize(194, 70, 100.f);
	if (!TestTrue(TEXT("初始化含尾块的战场"), Scene.Reset())) { return false; }
	auto& Sim = Scene.Sub->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	auto& Eyes = Scene.World->ViewLocationsRenderedLastFrame;
	Eyes = { FVector(3200., 3200., 90000.) };
	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	auto* Water = Terrain->GetWaterMeshComponent();
	auto* Ground = Terrain->GetGroundMeshComponent();
	auto Step = [&]()
	{
		const uint64 Before = Terrain->GetSyncedTerrainVertices();
		Terrain->Tick(.25f);
		return Terrain->GetSyncedTerrainVertices() - Before;
	};
	auto Tint = [&](int32 X, int32 Y)
	{
		float Z;
		FVector3f Normal;
		FVector4f Color;
		Terrain->InspectDisplayPoint(Field, FVector2f(X + .5f, Y + .5f), Z, Color, Normal);
		return Color;
	};
	auto Vertex = [&](int32 X, int32 Y) { return (Y + 1) * (Field.GridWidth + 2) + X + 1; };
	if (!TestTrue(TEXT("静止干地跳过整图着色与碰撞同步"), Step() == 0
		&& Terrain->GetDisplayLODLevels().Num() == 8 && Terrain->GetDisplayLODLevels()[0] == 4)) { return false; }
	Eyes[0].Z = 500.;
	TestTrue(TEXT("周期检查同帧移镜仍能换档"), Step() == 0 && Terrain->GetDisplayLODLevels()[0] == 0);

	// 保留可写引用，后续修改没有新的战局修订号。尾块只有 2×6 格，另含右侧和上侧半格。
	auto& Corner = Sim.GetCellElementMutable(193, 69);
	auto& Local = Sim.GetCellElementMutable(64, 4);
	Corner.bFrozenSurface = true;
	Step();
	const int32 LastVertex = (Field.GridWidth + 2) * (Field.GridHeight + 2) - 1;
	if (!TestTrue(TEXT("纯冰首次建网，静止时无需刷新"), Water->IsVisible()
		&& Water->GetMesh()->IsVertex(LastVertex) && Water->GetMesh()->GetVertex(LastVertex).Z == 6. && Step() == 0))
	{
		return false;
	}
	Local.bHydraulicWall = true;
	TestTrue(TEXT("结构改动只更新所在块，远端冰面继续可见"), Step() == 64 * 65
		&& Ground->GetMesh()->GetVertex(Vertex(64, 4)).Z == 185. && Water->IsVisible());
	Local.bHydraulicWall = false;
	Step();
	auto Depth = Sim.GetEnvironmentSimulator().GetWaterDepthCellsMutable();
	Depth.Last() = 21.f;
	Corner.bFrozenSurface = false;
	TestTrue(TEXT("融冰只更新尾块和半格"), Step() == 3 * 7 && Water->GetMesh()->GetVertex(LastVertex).Z == 21.);
	auto WaterColor = [&]() { return Water->GetMesh()->Attributes()->PrimaryColors()->GetElement(LastVertex); };
	const auto Ripple = WaterColor();
	TestTrue(TEXT("水深不变也保留波纹节奏"), Step() == 3 * 7 && WaterColor() != Ripple);
	Depth.Last() = 0.f;
	TestTrue(TEXT("完全退水后水面隐藏并停止刷新"), Step() == 3 * 7 && !Water->IsVisible() && Step() == 0);

	Local.ElementIndex = uint8(EWSFBuiltinElementType::Fire);
	Local.Intensity = 255;
	Local.RemainingTicks = 12;
	Step();
	const auto Flame = Tint(64, 4);
	TestTrue(TEXT("只有火焰所在块继续闪烁"), Step() == 64 * 65 && Tint(64, 4) != Flame);
	Local = {};
	Step();
	const auto Dry = Tint(0, 0);
	Sim.SandboxSetWeatherAndWind({}, FVector2f(1.f, 0.f), 0.f, .8f, 0.f);
	TestTrue(TEXT("湿度改变时更新完整地表"), Step() == uint64(LastVertex + 1) && Tint(0, 0) != Dry);
	Sim.SandboxSetTimeOfDayNormalized(0.f);
	Step();
	const auto Dark = Tint(64, 4);
	Sim.GetEnvironmentSimulator().SetStaticLightSource(Field, 63, 4, true);
	Sim.SandboxSetTimeOfDayNormalized(0.f);
	Step();
	TestTrue(TEXT("光源邻块仅照明改变也更新，静止后结束刷新"),
		Sim.GetCellLight(Field.GetCellIndex(64, 4)) > 0.f && Tint(64, 4) != Dark && Step() == 0);
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewTerrainWaterGroupsTest,
	"WarSim.M2.BattleView.TerrainWaterGroups", WSFBattleViewTests::Flags)

bool FWSFViewTerrainWaterGroupsTest::RunTest(const FString&)
{
	WSFBattleViewTests::FScene Scene;
	Scene.Context.ParticipatingHeroes.Reset();
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	Scene.Field.Initialize(256, 32, 100.f);
	// 第 63 列格心正落在两组共边。两处 50 cm 高点各使周围四个面片增加一个细分点。
	Scene.Field.GetCellMutable(63, 12).BaseHeight = 50.f;
	Scene.Field.GetCellMutable(205, 12).BaseHeight = 50.f;
	if (!TestTrue(TEXT("创建分组水面战局"), Scene.Reset())) { return false; }
	auto& Sim = Scene.Sub->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	const int32 Pool = Field.GetCellIndex(63, 12);
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 20.f);
	auto* Terrain = Scene.World->SpawnActor<AWSFDynamicBattleTerrainActor>();
	FWSFTerrainLayers Layers;
	Layers.DetailWidth = Field.GridWidth;
	Layers.DetailHeight = 1;
	Layers.DetailLimitCm = 10.f;
	Layers.DetailCm.Init(10.f, Field.GridWidth);
	Terrain->SetTerrainLayers(Layers);
	Terrain->DispatchBeginPlay();
	const auto* Mesh = Terrain->GetWaterMeshComponent()->GetMesh();
	const int32 GridPoints = (Field.GridWidth + 2) * (Field.GridHeight + 2);
	if (!TestTrue(TEXT("初建含四个缓冲组及两处细分面"),
		Mesh->VertexCount() == GridPoints + 8 && Terrain->GetSubmittedWaterGroups() == 4)) { return false; }
	const auto InitialTint = Mesh->Attributes()->PrimaryColors()->GetElement(GridPoints);
	const auto InitialPatches = Terrain->GetSyncedPatchVertices();
	Terrain->Tick(.25f);
	TestTrue(TEXT("波纹跨共边，只更新相接的两组与四个细分点"),
		Terrain->GetSubmittedWaterGroups() == 6 && Terrain->GetSyncedPatchVertices() == InitialPatches + 4
		&& Mesh->Attributes()->PrimaryColors()->GetElement(GridPoints) != InitialTint);

	// 提高一格的水位，比较全部格心、共边、细分点及其邻接法线。强制重建不推进波纹时钟。
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 48.f);
	Terrain->Tick(.25f);
	TestEqual(TEXT("水位和法线更新仅提交共边两组"), Terrain->GetSubmittedWaterGroups(), uint64(8));
	TArray<FVector3d> Positions;
	TArray<FVector3f> Normals;
	TArray<FVector4f> Colors;
	for (int32 Id = 0; Id < Mesh->VertexCount(); ++Id)
	{
		Positions.Add(Mesh->GetVertex(Id));
		Normals.Add(Mesh->Attributes()->PrimaryNormals()->GetElement(Id));
		Colors.Add(Mesh->Attributes()->PrimaryColors()->GetElement(Id));
	}
	Terrain->ForceRebuildTerrain();
	if (!TestEqual(TEXT("重建不改变水网布局"), Mesh->VertexCount(), Positions.Num())) { return false; }
	for (int32 Id = 0; Id < Positions.Num(); ++Id)
	{
		if (Positions[Id] != Mesh->GetVertex(Id) || Colors[Id] != Mesh->Attributes()->PrimaryColors()->GetElement(Id)
			|| !Normals[Id].Equals(Mesh->Attributes()->PrimaryNormals()->GetElement(Id), 1.e-4f))
		{
			AddError(FString::Printf(TEXT("局部水面与重建结果在顶点 %d 不一致"), Id));
			return false;
		}
	}

	// 正式形变会重建坡度屏障。没有实体形状变化时，远处没有水火或形变的块不应重新着色。
	const auto Before = Terrain->GetSyncedTerrainVertices();
	Sim.DeformTerrainCircle(Field.CellToWorldCenter(205, 12), 90.f, 10.f);
	Terrain->Tick(.25f);
	TestTrue(TEXT("真实形变保持细分档位时跳过远处干地"), Field.GetCell(205, 12).BaseHeight == 60.f
		&& Terrain->GetSyncedTerrainVertices() - Before < uint64(GridPoints));

	// 最后一格退水恰逢另一块的拓扑变化，原湿格也必须补传湿度，恢复原有的 10 cm 残差。
	const FVector2f Center = Field.CellToWorldCenter(63, 12);
	TestEqual(TEXT("退水前按水线限制正残差"), Terrain->SampleDisplayGround(Field, Center), 54.f);
	const auto Stats = Terrain->GetTerrainRenderStats();
	Sim.GetEnvironmentSimulator().SetWaterDepth(Pool, 0.f);
	Sim.DeformTerrainCircle(Field.CellToWorldCenter(205, 12), 90.f, -60.f);
	Terrain->Tick(.25f);
	TestTrue(TEXT("同步恢复原湿格和远端变形格，水网清空"), !Mesh->VertexCount()
		&& Terrain->SampleDisplayGround(Field, Center) == 60.f
		&& (!Stats.bGPU || Terrain->GetTerrainRenderStats().HeightBytes == Stats.HeightBytes + 2 * sizeof(float)));
	return !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewInstanceGrowthTest,
	"WarSim.M2.BattleView.InstanceGrowth", WSFBattleViewTests::Flags)

bool FWSFViewInstanceGrowthTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("部署首支军团"), Scene.Deploy({}, {}, 1, 400.0f)))
	{
		return false;
	}
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->Tick(0.01f);
	auto& Sim = Scene.Sub->GetSimulation();
	for (int32 Index = 0; Index < 2; ++Index)
	{
		const FVector2f Center(-1000.0f, Index == 0 ? 400.0f : -400.0f);
		const FWSFSquadId Id = Sim.SpawnSquad({ FWSFSquadId(30 + Index), Scene.Context.LeftSideFactionId,
			TEXT("Left"), 2, Center, 0.0f }, FWSFTroopTableRow());
		if (!TestTrue(TEXT("增援成功"), Id.IsValid()))
		{
			return false;
		}
		Crowd->Tick(0.01f);
		TestEqual(TEXT("步兵批次保留前缀并追加尾部"), Crowd->LeftInfantryISM->GetInstanceCount(), 3 + Index * 2);
		TestEqual(TEXT("军旗批次复用另一段尾部"), Crowd->LeftBannerFlagISM->GetInstanceCount(), 2 + Index);
		FTransform First;
		TestTrue(TEXT("首个实例未被尾部覆盖"), Crowd->LeftInfantryISM->GetInstanceTransform(0, First)
			&& FMath::IsNearlyEqual(First.GetLocation().X, -400.0, 0.01));
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewCrowdIncrementalTest,
	"WarSim.M2.BattleView.CrowdIncremental", WSFBattleViewTests::Flags)

bool FWSFViewCrowdIncrementalTest::RunTest(const FString&)
{
	WSFBattleViewTests::FScene Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	if (!TestTrue(TEXT("白昼部署两军"), Scene.Deploy({}, {}, 1, 1100.f))) { return false; }
	Scene.Sub->SetBattlePaused(true);
	auto& Sim = Scene.Sub->GetSimulation();
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	// 非零宿主位置可区分世界变换与组件内部保存的局部矩阵。
	Crowd->SetActorLocation(FVector(37., -19., 5.));
	auto* Visual = NewObject<UWSFTroopVisualAsset>();
	Visual->VATStaticMesh = Crowd->LeftInfantryISM->GetStaticMesh();
	Visual->VATMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	auto* Batch = Crowd->BindTroopVisual(TEXT("Left"), *Visual);
	auto* Plain = Crowd->RightInfantryISM.Get();
	if (!TestTrue(TEXT("顶点动画与内置步兵组件均已注册"), Batch && Batch->IsRegistered() && Plain->IsRegistered())) { return false; }
	Crowd->Tick(.01f);
	TestEqual(TEXT("首帧只含首队"), Batch->GetInstanceCount(), 1);
	for (int32 I = 0; I < 2; ++I)
	{
		const auto Id = Sim.SpawnSquad({ FWSFSquadId(30 + I), Scene.Context.LeftSideFactionId,
			TEXT("Left"), 1, FVector2f(-1000.f, I == 0 ? 400.f : -400.f), 0.f }, FWSFTroopTableRow());
		if (!TestTrue(TEXT("增援军团进入同一动画批次"), Id.IsValid())) { return false; }
	}
	Crowd->Tick(.01f);
	// 右军占据仿真下标 1，检查追加、局部移动和纯动画帧都没有用实例槽号冒充单位编号。
	auto CheckBatch = [&](float Seconds)
	{
		if (!TestTrue(TEXT("实例数与四通道数据同步"), Batch->GetInstanceCount() == 3
			&& Batch->PerInstanceSMCustomData.Num() == 12)) { return false; }
		const auto& Units = Sim.GetUnits();
		for (int32 Slot = 0; Slot < 3; ++Slot)
		{
			const int32 Index = Slot == 0 ? 0 : Slot + 1;
			const FVector2f XY = Units.Pos2D[Index];
			const float* Data = Batch->PerInstanceSMCustomData.GetData() + 4 * Slot;
			FTransform Pose;
			if (!TestTrue(TEXT("世界位置、动作秒、动作、阵营和编号对应同一名士兵"),
				Batch->GetInstanceTransform(Slot, Pose, true) && Pose.GetLocation().Equals(FVector(XY.X, XY.Y, 0.), .01)
				&& FMath::IsNearlyEqual(Data[0], Seconds) && Data[1] == float(Units.AnimState[Index])
				&& Data[2] == 0.f && Data[3] == float(Index))) { return false; }
		}
		return true;
	};
	if (!CheckBatch(0.f)) { return false; }

	// 清掉注册、首帧和增员产生的重建请求。只读引擎本身的帧末标记，避免用耗时推断提交次数。
	const bool bRendered = FApp::CanEverRender() && Scene.World->Scene;
	if (bRendered)
	{
		Scene.World->SendAllEndOfFrameUpdates();
		if (!TestTrue(TEXT("可渲染世界已创建两个批次的渲染状态"),
			Batch->IsRenderStateCreated() && Plain->IsRenderStateCreated())) { return false; }
	}
	else
	{
		AddInfo(TEXT("无渲染场景，仅核对实例数据，实例脏标记需在有渲染场景时验证。"));
	}
	auto CheckSubmission = [&](bool bBatchChanged, bool bPlainChanged)
	{
		if (!bRendered) { return; }
		TestFalse(TEXT("等数更新不重建动画批次的渲染状态"), Batch->IsRenderStateDirty());
		TestFalse(TEXT("等数更新不重建内置步兵的渲染状态"), Plain->IsRenderStateDirty());
		TestEqual(TEXT("动画批次只在变换或动画变更时提交"), Batch->IsRenderInstancesDirty(), bBatchChanged);
		TestEqual(TEXT("内置批次只在变换变更时提交"), Plain->IsRenderInstancesDirty(), bPlainChanged);
		Scene.World->SendAllEndOfFrameUpdates();
	};
	FTransform FlagBefore, FlagAfter;
	if (!TestTrue(TEXT("首队旗面可见"), Crowd->LeftBannerFlagISM->GetInstanceTransform(0, FlagBefore))) { return false; }
	Crowd->Tick(.1f);
	CheckSubmission(false, false);
	TestTrue(TEXT("暂停冻结士兵，旗面装饰仍按渲染时间摆动"),
		Crowd->LeftBannerFlagISM->GetInstanceTransform(0, FlagAfter) && !FlagAfter.Equals(FlagBefore, .001));

	// 等数、只改中间一名士兵。首尾位置和实例数据均须保留。
	const auto InitialData = Batch->PerInstanceSMCustomData;
	if (!TestTrue(TEXT("暂停中单独移动第二队"), Sim.SetSquadDeploymentPosition(FWSFSquadId(30), {-1250.f, 350.f}))) { return false; }
	Crowd->Tick(.01f);
	CheckSubmission(true, false);
	if (!CheckBatch(0.f)) { return false; }
	TestTrue(TEXT("只改位置不扰动动画数据"), Batch->PerInstanceSMCustomData == InitialData);
	if (!TestTrue(TEXT("暂停中改变内置步兵位置"), Sim.SetSquadDeploymentPosition(FWSFSquadId(22), {900.f, 100.f}))) { return false; }
	Crowd->Tick(.01f);
	CheckSubmission(false, true);
	FTransform Right;
	TestTrue(TEXT("内置步兵使用新位置"), Plain->GetInstanceTransform(0, Right, true)
		&& FMath::IsNearlyEqual(Right.GetLocation().X, 900., .01) && FMath::IsNearlyEqual(Right.GetLocation().Y, 100., .01));

	// 布阵期没有行军令，单步只推进动画时钟。紧接着的暂停帧不可再次提交。
	if (!TestTrue(TEXT("暂停单步推进"), Scene.Sub->StepPausedBattle())) { return false; }
	Crowd->Tick(.01f);
	CheckSubmission(true, false);
	const float Dt = Scene.Sub->GetStepAccumulator().FixedDeltaSeconds;
	if (!CheckBatch(Dt)) { return false; }
	Crowd->Tick(.3f);
	CheckSubmission(false, false);
	return CheckBatch(Dt) && !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewCrowdPausedRefreshTest,
	"WarSim.M2.BattleView.CrowdPausedRefresh", WSFBattleViewTests::Flags)

bool FWSFViewCrowdPausedRefreshTest::RunTest(const FString&)
{
	WSFBattleViewTests::FScene Scene;
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	// 从白昼切到子夜会重算夜间视距倍率。两军阵心相距 850 厘米，观察者夜间有效视距
	// 1800 × 0.45 = 810 厘米，足以看到前排，同时让阵心和后排留在视野之外。
	FWSFTroopTableRow Observer;
	Observer.NightVisionRadius = 1800.f;
	if (!TestTrue(TEXT("部署白昼可见、夜间部分可见的敌军"), Scene.Deploy(Observer, {}, 36, 450.f))) { return false; }
	Scene.Sub->SetBattlePaused(true);
	auto& Sim = Scene.Sub->GetSimulation();
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	auto* Visual = NewObject<UWSFTroopVisualAsset>();
	Visual->VATStaticMesh = Crowd->RightInfantryISM->GetStaticMesh();
	Visual->VATMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	auto* Batch = Crowd->BindTroopVisual(TEXT("Right"), *Visual);
	if (!TestNotNull(TEXT("绑定右军顶点动画"), Batch)) { return false; }
	// 同一逻辑帧内改变可见成员，实例收缩时必须同步压紧自定义数据。恢复时检查所有空槽重填。
	auto Refresh = [&]()
	{
		Crowd->Tick(.1f);
		const auto& Units = Sim.GetUnits();
		int32 Slot = 0;
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			const auto XY = Units.Pos2D[I];
			if (Units.FactionId[I] != Scene.Context.RightSideFactionId
				|| !Sim.IsPositionVisibleToFaction(XY, Scene.Context.LeftSideFactionId)) { continue; }
			FTransform Pose;
			const auto& Data = Batch->PerInstanceSMCustomData;
			if (!TestTrue(TEXT("可见成员位置、缩放与动画通道按仿真顺序匹配"),
				Batch->GetInstanceTransform(Slot, Pose, true) && Pose.GetLocation().Equals(FVector(XY.X, XY.Y, 0.), .01)
				&& Pose.GetScale3D().Equals(FVector(Visual->MeshScale), .001) && Data.IsValidIndex(4 * Slot + 3)
				&& Data[4 * Slot] == 0.f && Data[4 * Slot + 1] == float(Units.AnimState[I])
				&& Data[4 * Slot + 2] == 1.f && Data[4 * Slot + 3] == float(I))) { return false; }
			++Slot;
		}
		return TestTrue(TEXT("不残留隐藏单位、空数据或内置替身"),
			Batch->GetInstanceCount() == Slot && Batch->PerInstanceSMCustomData.Num() == 4 * Slot
			&& Crowd->RightInfantryISM->GetInstanceCount() == 0);
	};
	if (!Refresh() || !TestEqual(TEXT("白昼全部可见"), Batch->GetInstanceCount(), 36)) { return false; }
	Sim.SandboxSetTimeOfDayNormalized(0.f);
	if (!Refresh() || !TestTrue(TEXT("暂停切夜只保留可见前排"),
		Batch->GetInstanceCount() > 0 && Batch->GetInstanceCount() < 36
		&& !Sim.IsPositionVisibleToFaction(Sim.GetSquads()[1].AnchorPos2D, Scene.Context.LeftSideFactionId))) { return false; }
	if (!TestTrue(TEXT("观察者远离"), Sim.SetSquadDeploymentPosition(FWSFSquadId(11), {-1300.f, 0.f}))
		|| !Refresh() || !TestEqual(TEXT("全部离开视野后清空"), Batch->GetInstanceCount(), 0)) { return false; }
	Sim.SandboxSetTimeOfDayNormalized(.5f);
	if (!Refresh() || !TestEqual(TEXT("恢复白昼重填批次"), Batch->GetInstanceCount(), 36)) { return false; }
	Visual->MeshScale = .75f;
	Batch = Crowd->BindTroopVisual(TEXT("Right"), *Visual);
	if (!TestNotNull(TEXT("暂停中重绑同一行"), Batch) || !Refresh()) { return false; }
	if (!TestTrue(TEXT("同编制重开清除上局临时批次"), Scene.Deploy(Observer, {}, 36, 450.f) && !IsValid(Batch))) { return false; }
	Scene.Sub->SetBattlePaused(true);
	Crowd->Tick(.1f);
	TestEqual(TEXT("新局未绑定时内置批次立即恢复"), Crowd->RightInfantryISM->GetInstanceCount(), 36);
	Batch = Crowd->BindTroopVisual(TEXT("Right"), *Visual);
	return TestNotNull(TEXT("新局复用行名可再次绑定"), Batch) && Refresh() && !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewCrowdBatchesTest,
	"WarSim.M2.BattleView.CrowdBatches", WSFBattleViewTests::Flags)

bool FWSFViewCrowdBatchesTest::RunTest(const FString&)
{
	// 第一队刚好填满一批，观察者占据逻辑编号 0。第二队留在远处，便于检验前队减员后的跨批压紧。
	constexpr int32 Limit = 128;
	FScopedCVar<int32> FixedSlots(TEXT("wsf.Crowd.FixedSlots"), 0);
	FScopedCVar<int32> BatchSize(TEXT("wsf.Crowd.BatchSize"), Limit);
	const FName Row(TEXT("Right"));
	WSFBattleViewTests::FScene Scene;
	Scene.Field.Initialize(160, 96, 100.f, FVector2f(-8000.f, -4800.f));
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	FWSFTroopTableRow Observer;
	Observer.NightVisionRadius = 5000.f;
	if (!TestTrue(TEXT("部署观察者和首个满批"), Scene.Deploy(Observer, {}, Limit, 1800.f))) { return false; }
	Scene.Sub->SetBattlePaused(true);
	auto& Sim = Scene.Sub->GetSimulation();
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->SetActorLocation(FVector(37., -19., 5.));
	auto* Visual = NewObject<UWSFTroopVisualAsset>();
	Visual->VATStaticMesh = Crowd->RightInfantryISM->GetStaticMesh();
	Visual->VATMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!TestTrue(TEXT("绑定分批兵模"), Crowd->BindTroopVisualBatches(Row, *Visual))) { return false; }

	TArray<TWeakObjectPtr<UInstancedStaticMeshComponent>> Seen;
	TArray<UInstancedStaticMeshComponent*> Active;
	float Seconds = 0.f;
	auto Check = [&](int32 ExpectedCount, bool bSingle = false)
	{
		Crowd->Tick(.01f);
		const auto& Units = Sim.GetUnits();
		TArray<int32> Visible;
		for (int32 I = 0; I < Units.NumUnits; ++I)
		{
			if (!Units.bAlive[I] || Units.AnimState[I] == EWSFUnitAnimState::Dead
				|| Sim.GetSquads()[Units.SquadIndex[I]].TroopRowName != Row) { continue; }
			if (Units.FactionId[I] == Sim.GetLeftFactionId()
				|| Sim.IsPositionVisibleToFaction(Units.Pos2D[I], Sim.GetLeftFactionId())) { Visible.Add(I); }
		}
		if (!TestTrue(TEXT("逻辑可见人数符合场景"), ExpectedCount == INDEX_NONE
			? Visible.Num() > 0 && Visible.Num() < Limit * 2 - 1 : Visible.Num() == ExpectedCount)) { return false; }

		// Actor 的组件集合没有遍历顺序保证。仅按每批首个逻辑编号排批，批内逐槽对照，不对实际成员重排。
		Active.Reset();
		TInlineComponentArray<UInstancedStaticMeshComponent*> Components(Crowd);
		for (auto* Component : Components)
		{
			if (Component->NumCustomDataFloats != 4) { continue; }
			Seen.AddUnique(Component);
			const int32 Count = Component->GetInstanceCount();
			if (!TestTrue(TEXT("每批实例与四通道同步收缩"), Component->PerInstanceSMCustomData.Num() == Count * 4)) { return false; }
			if (Count == 0) { continue; }
			if (!TestTrue(TEXT("分批沿用同一网格、材质与无碰撞设置"), Component->IsRegistered()
				&& Component->GetStaticMesh() == Visual->VATStaticMesh.Get() && Component->GetMaterial(0) == Visual->VATMaterial.Get()
				&& !Component->IsCollisionEnabled() && !Component->CanEverAffectNavigation())) { return false; }
			Active.Add(Component);
		}
		Active.Sort([](const UInstancedStaticMeshComponent& A, const UInstancedStaticMeshComponent& B)
		{
			return A.PerInstanceSMCustomData[3] < B.PerInstanceSMCustomData[3];
		});
		const int32 Capacity = bSingle ? FMath::Max(1, Visible.Num()) : Limit;
		if (!TestTrue(TEXT("只在越界时增加可见批次，内置步兵不重复绘制"),
			Active.Num() == FMath::DivideAndRoundUp(Visible.Num(), Capacity)
			&& Crowd->LeftInfantryISM->GetInstanceCount() == 1 && Crowd->RightInfantryISM->GetInstanceCount() == 0)) { return false; }
		int32 Cursor = 0;
		for (auto* Component : Active)
		{
			if (!TestEqual(TEXT("除尾批外其余批次始终满员"), Component->GetInstanceCount(),
				FMath::Min(Capacity, Visible.Num() - Cursor))) { return false; }
			for (int32 Slot = 0; Slot < Component->GetInstanceCount(); ++Slot)
			{
				const int32 I = Visible[Cursor++];
				const FVector2f XY = Units.Pos2D[I];
				const FQuat Facing = FRotator(0., FMath::RadiansToDegrees(Units.FacingRad[I]), 0.).Quaternion();
				const float* Data = &Component->PerInstanceSMCustomData[Slot * 4];
				FTransform Pose;
				if (!TestTrue(TEXT("每名可见士兵的世界姿态与逻辑秒、动作、阵营和编号一一对应"),
					Component->GetInstanceTransform(Slot, Pose, true) && Pose.GetLocation().Equals(FVector(XY.X, XY.Y, 0.), .01)
					&& Pose.GetRotation().Equals(Facing, .001) && Pose.GetScale3D().Equals(FVector(Visual->MeshScale), .001)
					&& FMath::IsNearlyEqual(Data[0], Seconds) && Data[1] == float(Units.AnimState[I])
					&& Data[2] == (Units.FactionId[I] == Sim.GetLeftFactionId() ? 0.f : 1.f) && Data[3] == float(I))) { return false; }
			}
		}
		return true;
	};

	if (!Check(Limit) || !TestEqual(TEXT("单批规模只创建一个动画组件"), Seen.Num(), 1)) { return false; }
	// 运行中关闭分批不应改变现有绑定，只对下次成功绑定生效。
	FScopedCVar<int32> WholeRow(TEXT("wsf.Crowd.BatchSize"), 0, TEXT("WSFWholeRow"));
	auto* First = Active[0];
	FString Error;
	if (!TestTrue(TEXT("增援一人跨入第二批"), Sim.ChangeSquadStrength(FWSFSquadId(22), 1, Error))
		|| !Check(Limit + 1) || !TestTrue(TEXT("原满批组件保持不变"), Active[0] == First)) { return false; }
	const auto Reinforcement = Sim.SpawnSquad({ FWSFSquadId(30), Sim.GetRightFactionId(), Row, Limit,
		FVector2f(5200.f, 0.f), 150.f }, FWSFTroopTableRow());
	if (!TestTrue(TEXT("后队增援跨入第三批"), Reinforcement.IsValid()) || !Check(2 * Limit + 1)) { return false; }
	auto* Second = Active[1];
	auto* Third = Active[2];
	const bool bRendered = FApp::CanEverRender() && Scene.World->Scene;
	if (bRendered) { Scene.World->SendAllEndOfFrameUpdates(); }
	if (!TestTrue(TEXT("前队减员后移除空尾批"), Sim.ChangeSquadStrength(FWSFSquadId(22), -2, Error))
		|| !Check(2 * Limit - 1) || !TestTrue(TEXT("跨批补位仍复用原有组件"), Active[0] == First && Active[1] == Second)) { return false; }
	if (bRendered)
	{
		TestTrue(TEXT("前排减员后已补满的首批只更新实例，不重建代理"),
			First->IsRenderStateCreated() && !First->IsRenderStateDirty() && First->IsRenderInstancesDirty());
	}
	if (!TestTrue(TEXT("单步更新全部批次的动画时钟"), Scene.Sub->StepPausedBattle())) { return false; }
	Seconds = Scene.Sub->GetStepAccumulator().FixedDeltaSeconds;
	if (!Check(2 * Limit - 1)) { return false; }

	Sim.SandboxSetTimeOfDayNormalized(0.f);
	if (!Check(INDEX_NONE) || !TestTrue(TEXT("观察者后撤"), Sim.SetSquadDeploymentPosition(FWSFSquadId(11), {-5600.f, 0.f}))
		|| !Check(0)) { return false; }
	Sim.SandboxSetTimeOfDayNormalized(.5f);
	if (!Check(2 * Limit - 1)) { return false; }
	const auto Ally = Sim.SpawnSquad({ FWSFSquadId(31), Sim.GetLeftFactionId(), Row, 3,
		FVector2f(-3000.f, 0.f), 15.f }, FWSFTroopTableRow());
	const int32 Total = 2 * Limit + 2;
	if (!TestTrue(TEXT("同兵种友军追加到末批"), Ally.IsValid()) || !Check(Total)) { return false; }
	TestTrue(TEXT("退出视野再恢复和增援都复用已有批次"), Active[0] == First && Active[1] == Second && Active[2] == Third);

	auto* Invalid = NewObject<UWSFTroopVisualAsset>();
	if (!TestFalse(TEXT("无效资源重绑保留各批"), Crowd->BindTroopVisualBatches(Row, *Invalid)) || !Check(Total)) { return false; }
	if (!TestTrue(TEXT("关闭分批后重新绑定为整行单批"), Crowd->BindTroopVisualBatches(Row, *Visual))
		|| !Check(Total, true) || !TestTrue(TEXT("退掉旧尾批"), !IsValid(Second) && !IsValid(Third))) { return false; }
	FScopedCVar<int32> ResumeBatches(TEXT("wsf.Crowd.BatchSize"), Limit, TEXT("WSFResumeBatches"));
	Visual->MeshScale = .75f;
	Visual->VATStaticMesh = Crowd->HeroBeaconISM->GetStaticMesh();
	if (!TestTrue(TEXT("同一行全部换装"), Crowd->BindTroopVisualBatches(Row, *Visual)) || !Check(Total)) { return false; }
	auto* Single = Crowd->BindTroopVisual(Row, *Visual);
	if (!TestNotNull(TEXT("旧单组件入口仍可用"), Single) || !Check(Total, true)
		|| !TestTrue(TEXT("返回组件含全员"), Active[0] == Single)) { return false; }
	if (!TestTrue(TEXT("恢复分批绘制"), Crowd->BindTroopVisualBatches(Row, *Visual)) || !Check(Total)) { return false; }
	if (!TestTrue(TEXT("同名兵种重开"), Scene.Deploy(Observer, {}, 3, 1800.f))) { return false; }
	for (const auto& Old : Seen)
	{
		TestFalse(TEXT("上局所有动画批次均已销毁"), Old.IsValid());
	}
	Crowd->Tick(.01f);
	return TestEqual(TEXT("新局未绑外观时恢复内置步兵"), Crowd->RightInfantryISM->GetInstanceCount(), 3) && !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewCrowdFixedSlotsTest,
	"WarSim.M2.BattleView.CrowdFixedSlots", WSFBattleViewTests::Flags)

bool FWSFViewCrowdFixedSlotsTest::RunTest(const FString&)
{
	FScopedCVar<int32> FixedSlots(TEXT("wsf.Crowd.FixedSlots"), 1);
	FScopedCVar<int32> BatchSize(TEXT("wsf.Crowd.BatchSize"), 128);

	// 同一兵种右侧两队、左侧一队。大队超过连续分批上限，另留一人队验证全灭回收。
	WSFBattleViewTests::FScene Scene;
	Scene.Field.Initialize(160, 96, 100.f, FVector2f(-8000.f, -4800.f));
	Scene.Context.Environment.FixedTimeOfDayNormalized = .5f;
	if (!TestTrue(TEXT("白昼部署大队"), Scene.Deploy({}, {}, 130, 2400.f))) { return false; }
	Scene.Sub->SetBattlePaused(true);
	auto& Sim = Scene.Sub->GetSimulation();
	const FName Row(TEXT("Right"));
	const auto Ally = Sim.SpawnSquad({ FWSFSquadId(30), Sim.GetLeftFactionId(), Row, 3, {-3200.f, 0.f}, 15.f }, {});
	const auto Rear = Sim.SpawnSquad({ FWSFSquadId(31), Sim.GetRightFactionId(), Row, 1, {5300.f, 0.f}, 180.f }, {});
	if (!TestTrue(TEXT("同兵种友军和后队入场"), Ally.IsValid() && Rear.IsValid())) { return false; }
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	Crowd->SetActorLocation(FVector(37., -19., 5.));
	auto* Visual = NewObject<UWSFTroopVisualAsset>();
	Visual->VATStaticMesh = Crowd->RightInfantryISM->GetStaticMesh();
	Visual->VATMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	if (!TestTrue(TEXT("按队绑定兵模"), Crowd->BindTroopVisualBatches(Row, *Visual))) { return false; }
	Crowd->Tick(.01f);

	// 不依赖组件集合遍历顺序，按首名成员的逻辑编号找到所属组件。后续直接核对同一组件的原槽。
	using FBatch = UInstancedStaticMeshComponent;
	auto Find = [Crowd](int32 Unit) -> FBatch*
	{
		TInlineComponentArray<FBatch*> Components(Crowd);
		for (auto* Batch : Components)
		{
			const auto& Data = Batch->PerInstanceSMCustomData;
			if (Batch->NumCustomDataFloats == 4 && Data.Num() >= 4 && Data[3] == float(Unit)) { return Batch; }
		}
		return nullptr;
	};
	auto Check = [&](FBatch* Batch, TConstArrayView<int32> Slots, bool bHidden = false)
	{
		if (!TestTrue(TEXT("本队独占组件，实例数和四通道容量相符"), IsValid(Batch) && Batch->IsRegistered()
			&& Batch->GetStaticMesh() == Visual->VATStaticMesh.Get() && Batch->GetMaterial(0) == Visual->VATMaterial.Get()
			&& Batch->GetInstanceCount() == Slots.Num() && Batch->PerInstanceSMCustomData.Num() == 4 * Slots.Num())) { return false; }
		const auto& Units = Sim.GetUnits();
		// 暂停单步没有渲染时钟余量。切入战斗本身不会推进第一步，直到单步才增加逻辑秒。
		const float Seconds = static_cast<float>(Scene.Sub->GetStepAccumulator().GetElapsedLogicSeconds());
		bool bAnyVisible = false;
		for (int32 Slot = 0; Slot < Slots.Num(); ++Slot)
		{
			const int32 I = Slots[Slot];
			const float* Data = &Batch->PerInstanceSMCustomData[4 * Slot];
			FTransform Pose;
			if (!TestTrue(TEXT("读取固定槽世界姿态"), Batch->GetInstanceTransform(Slot, Pose, true))) { return false; }
			if (bHidden || !Units.bAlive[I])
			{
				if (!TestTrue(TEXT("死亡或迷雾占位必须触发零缩放隐藏"), Data[3] == -1.f
					&& Data[0] == 0.f && Data[1] == 0.f && Data[2] == 0.f && Pose.GetScale3D().IsZero())) { return false; }
				continue;
			}
			const FVector2f XY = Units.Pos2D[I];
			bAnyVisible = true;
			const FTransform Expected(FRotator(0., FMath::RadiansToDegrees(Units.FacingRad[I]), 0.),
				FVector(XY.X, XY.Y, 0.), FVector(Visual->MeshScale));
			const float Side = Units.FactionId[I] == Sim.GetLeftFactionId() ? 0.f : 1.f;
			if (!Pose.GetLocation().Equals(Expected.GetLocation(), .01) || !Pose.GetRotation().Equals(Expected.GetRotation(), .001)
				|| !Pose.GetScale3D().Equals(Expected.GetScale3D(), .001) || !FMath::IsNearlyEqual(Data[0], Seconds)
				|| Data[1] != float(Units.AnimState[I]) || Data[2] != Side || Data[3] != float(I))
			{
				AddError(FString::Printf(TEXT("原槽 %d 姿态或四通道错位，实测 %s [%f %f %f %f]，预期 %s [%f %d %f %d]"),
					Slot, *Pose.ToString(), Data[0], Data[1], Data[2], Data[3], *Expected.ToString(), Seconds,
					int32(Units.AnimState[I]), Side, I));
				return false;
			}
		}
		return TestEqual(TEXT("整队隐藏时撤下组件，恢复首名可见成员时重新显示"), Batch->IsVisible(), bAnyVisible);
	};

	TArray<int32> MainSlots = Sim.GetSquads()[1].MemberUnitIndices;
	const auto AllySlots = Sim.GetSquads()[2].MemberUnitIndices;
	const auto RearSlots = Sim.GetSquads()[3].MemberUnitIndices;
	auto* Main = Find(MainSlots[0]);
	auto* Friendly = Find(AllySlots[0]);
	auto* Last = Find(RearSlots[0]);
	if (!Check(Main, MainSlots) || !Check(Friendly, AllySlots) || !Check(Last, RearSlots)) { return false; }
	const bool bRendered = FApp::CanEverRender() && Scene.World->Scene;
	if (bRendered) { Scene.World->SendAllEndOfFrameUpdates(); }
	FString Error;
	if (!TestTrue(TEXT("减员保留原编号"), Sim.ChangeSquadStrength(FWSFSquadId(22), -1, Error)
		&& !Sim.GetUnits().bAlive[MainSlots.Last()])) { return false; }
	Crowd->Tick(.01f);
	if (!Check(Main, MainSlots) || !Check(Friendly, AllySlots) || !Check(Last, RearSlots)) { return false; }
	if (bRendered)
	{
		TestTrue(TEXT("减员只更新本队实例"), Main->IsRenderInstancesDirty() && !Main->IsRenderStateDirty()
			&& !Friendly->IsRenderInstancesDirty() && !Last->IsRenderInstancesDirty());
	}
	if (!TestTrue(TEXT("增援填补本队死亡槽"), Sim.ChangeSquadStrength(FWSFSquadId(22), 1, Error))) { return false; }
	MainSlots.Last() = Sim.GetSquads()[1].MemberUnitIndices.Last();
	Crowd->Tick(.01f);
	if (!Check(Main, MainSlots)) { return false; }
	Sim.SandboxSetTimeOfDayNormalized(0.f);
	Crowd->Tick(.01f);
	if (!Check(Main, MainSlots, true) || !Check(Last, RearSlots, true) || !Check(Friendly, AllySlots)) { return false; }
	if (!TestTrue(TEXT("迷雾中继续补员"), Sim.ChangeSquadStrength(FWSFSquadId(22), 1, Error))) { return false; }
	MainSlots.Add(Sim.GetSquads()[1].MemberUnitIndices.Last());
	Crowd->Tick(.01f);
	Sim.SandboxSetTimeOfDayNormalized(.5f);
	Crowd->Tick(.01f);
	if (!Check(Main, MainSlots) || !Check(Last, RearSlots)) { return false; }

	// 关闭分批仍须按旧接口返回整行。再次选择固定槽并换装时，允许为新资源重新创建组件。
	FScopedCVar<int32> WholeRow(TEXT("wsf.Crowd.BatchSize"), 0, TEXT("WSFWholeRow"));
	if (!TestTrue(TEXT("切回整行绘制"), Crowd->BindTroopVisualBatches(Row, *Visual))) { return false; }
	Crowd->Tick(.01f);
	auto* Single = Find(MainSlots[0]);
	if (!TestTrue(TEXT("关闭分批后双方同兵种共用一批"), Single && Single->GetInstanceCount()
		== MainSlots.Num() + AllySlots.Num() + RearSlots.Num())) { return false; }
	FScopedCVar<int32> ResumeBatches(TEXT("wsf.Crowd.BatchSize"), 128, TEXT("WSFResumeBatches"));
	Visual->MeshScale = .75f;
	Visual->VATStaticMesh = Crowd->HeroBeaconISM->GetStaticMesh();
	if (!TestTrue(TEXT("换装后恢复按队分批"), Crowd->BindTroopVisualBatches(Row, *Visual))) { return false; }
	Crowd->Tick(.01f);
	Main = Find(MainSlots[0]);
	Friendly = Find(AllySlots[0]);
	Last = Find(RearSlots[0]);
	if (!Check(Main, MainSlots) || !Check(Friendly, AllySlots) || !Check(Last, RearSlots)) { return false; }

	// 编制调整只能从队尾扣人。局部破冰同时覆盖中段空洞和整队全灭，防止错误地把存活者向前补位。
	if (!TestTrue(TEXT("开始战斗"), Scene.Sub->BeginCombatPhase())) { return false; }
	auto Shatter = [&Sim](int32 Unit)
	{
		const auto& Field = Sim.GetBattleField();
		const FIntPoint Cell = Field.WorldToCell(Sim.GetUnits().Pos2D[Unit]);
		Sim.GetEnvironmentSimulator().SetWaterDepth(Field.GetCellIndex(Cell), 150.f);
		Sim.GetCellElementMutable(Cell.X, Cell.Y).bFrozenSurface = 1;
		return Sim.ShatterIceCircle(Field.CellToWorldCenter(Cell), 45.f) && !Sim.GetUnits().bAlive[Unit];
	};
	if (!TestTrue(TEXT("中段减员和后队全灭"), Shatter(MainSlots[MainSlots.Num() / 2]) && Shatter(RearSlots[0])
		&& Sim.GetSquads()[3].AliveCount == 0)) { return false; }
	Crowd->Tick(.01f);
	if (!Check(Main, MainSlots) || !Check(Last, RearSlots)) { return false; }
	// 暂停期间只走渲染时间，不应提前回收。
	Crowd->Tick(2.f);
	if (!Check(Last, RearSlots)) { return false; }
	for (int32 Step = 0; Step < 36; ++Step)
	{
		if (!TestTrue(TEXT("推进回收计时"), Scene.Sub->StepPausedBattle())) { return false; }
		Crowd->Tick(.01f);
		if (Step == 0 && !Check(Main, MainSlots)) { return false; }
	}
	TestTrue(TEXT("战斗时钟超过一秒后仅回收全灭批次"), (!IsValid(Last) || !Last->GetInstanceCount())
		&& IsValid(Main) && IsValid(Friendly));
	if (!TestTrue(TEXT("原兵种重开"), Scene.Deploy({}, {}, 3, 1800.f))) { return false; }
	if (!TestTrue(TEXT("重开销毁上局各队及空批次"), !IsValid(Main) && !IsValid(Friendly) && !IsValid(Last))) { return false; }

	// 外部仿真切换不会发出世界的换局通知。编号 2 在两场均存活，但从 22 队转到 30 队，原队仍有编号 1。
	FWSFBattleSimulation A, B;
	auto Context = Scene.Context;
	TMap<FName, FWSFTroopTableRow> Rows;
	Rows.Add(TEXT("Left"));
	Rows.Add(Row);
	Context.ParticipatingSquads[1].InitialSoldierCount = 2;
	if (!TestTrue(TEXT("外部仿真 A 绑定原队"), A.InitializeBattle(Context, Scene.Field, Rows, {})
		&& Crowd->BindTroopVisualBatches(Row, *Visual))) { return false; }
	Crowd->SyncBuiltinISMFrame(A, 1.f, .01f);
	auto* Original = Find(1);
	FTransform Before, Hidden, Current;
	if (!TestTrue(TEXT("原队第二槽显示编号 2"), Original && Original->GetInstanceTransform(1, Before, true)
		&& Original->PerInstanceSMCustomData.Num() == 8 && Original->PerInstanceSMCustomData[7] == 2.f)) { return false; }
	Context.ParticipatingSquads[1].InitialSoldierCount = 1;
	Context.ParticipatingSquads.Add({ FWSFSquadId(30), Context.RightSideFactionId, Row, 1, {5200.f, 0.f}, 180.f });
	if (!TestTrue(TEXT("外部仿真 B 复用存活编号"), B.InitializeBattle(Context, Scene.Field, Rows, {}))) { return false; }
	Crowd->SyncBuiltinISMFrame(B, 1.f, .01f);
	auto* Moved = Find(2);
	const FVector2f XY = B.GetUnits().Pos2D[2];
	TestTrue(TEXT("原队保留编号 1，第二槽清除旧编号和坐标"), Find(1) == Original
		&& Original->GetInstanceTransform(1, Hidden, true) && Original->PerInstanceSMCustomData.Num() == 8
		&& Original->PerInstanceSMCustomData[7] == -1.f
		&& Hidden.GetScale3D().IsZero() && !Hidden.GetLocation().Equals(Before.GetLocation(), .01));
	return TestTrue(TEXT("编号 2 仅由新队在新坐标显示"), Moved && Moved != Original
		&& Moved->GetInstanceCount() == 1 && Moved->GetInstanceTransform(0, Current, true)
		&& Current.GetLocation().Equals(FVector(XY.X, XY.Y, 0.), .01)) && !HasAnyErrors();
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewControllerExitTest,
	"WarSim.M2.BattleView.ControllerExit", WSFBattleViewTests::Flags)

bool FWSFViewControllerExitTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化交战场景"), Scene.Fight()))
	{
		return false;
	}

	// 引擎仅对已完成初始化的对象派发 EndPlay。这里走真实世界的销毁路径，不直接调用清理函数。
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(Scene.World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(Scene.World);
	};
	Scene.World->InitializeActorsForPlay(FURL());
	Scene.Sub->SetBattleTimeScale(4.0f);
	for (bool bManual : { false, true })
	{
		auto* PC = Scene.Spawn<AWSFBattlePlayerController>();
		PC->PlayerInput = NewObject<UPlayerInput>(PC);
		if (!TestTrue(TEXT("进入瞄准"), PC->ArmSkillAiming(FWSFHeroId(9), 0)))
		{
			return false;
		}
		Scene.Sub->SetManualSlowMo(bManual);
		Scene.Sub->SetBattlePaused(bManual);
		TestTrue(TEXT("交战中移除控制器"), PC->Destroy());
		TestFalse(TEXT("世界不再持有瞄准请求"), Scene.Sub->IsTacticalAimingSlowMo());
		TestEqual(TEXT("手动慢放独立保留"), Scene.Sub->IsSlowMoActive(), bManual);
		TestEqual(TEXT("不改变暂停状态"), Scene.Sub->IsBattlePaused(), bManual);
		Scene.Sub->SetBattlePaused(false);
		Scene.Sub->SetManualSlowMo(false);
		TestEqual(TEXT("恢复玩家原倍率"), Scene.Sub->GetEffectiveBattleTimeScale(), 4.0f);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewAimFactionTest,
	"WarSim.M2.BattleView.AimFaction", WSFBattleViewTests::Flags)

bool FWSFViewAimFactionTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	FWSFHeroInstance& Enemy = Scene.Context.ParticipatingHeroes.AddDefaulted_GetRef();
	Enemy.HeroId = FWSFHeroId(10);
	Enemy.HeroRowName = TEXT("TestHero");
	Enemy.FactionId = Scene.Context.RightSideFactionId;
	if (!TestTrue(TEXT("双方主将使用相同技能"), Scene.Fight()))
	{
		return false;
	}

	auto* PC = Scene.World->SpawnActor<AWSFBattlePlayerController>();
	PC->PlayerInput = NewObject<UPlayerInput>(PC);
	TestTrue(TEXT("仿真允许敌方自行施法"), Scene.Sub->GetSimulation().CanCastHeroSkill(Enemy.HeroId, 0));
	TestFalse(TEXT("玩家不能代替敌军瞄准"), PC->ArmSkillAiming(Enemy.HeroId, 0));
	TestFalse(TEXT("拒绝请求不触发慢放"), Scene.Sub->IsTacticalAimingSlowMo());
	TestTrue(TEXT("己方仍可瞄准"), PC->ArmSkillAiming(FWSFHeroId(9), 0));
	TestFalse(TEXT("不能切换到敌方技能"), PC->ArmSkillAiming(Enemy.HeroId, 0));
	TestTrue(TEXT("保留有效的己方瞄准"), PC->IsSkillAiming() && PC->GetAimingHeroId() == FWSFHeroId(9));
	PC->CancelSkillAiming();
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewRestartPickingTest,
	"WarSim.M2.BattleView.RestartPicking", WSFBattleViewTests::Flags)

bool FWSFViewRestartPickingTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化平地"), Scene.Reset()))
	{
		return false;
	}

	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	FCollisionQueryParams Query;
	Query.bTraceComplex = true;
	auto Pick = [&](FHitResult& Hit)
	{
		return Scene.World->LineTraceSingleByChannel(Hit, FVector(50, 50, 800), FVector(50, 50, -100),
			ECC_Visibility, Query);
	};
	FHitResult OldHit;
	TestTrue(TEXT("旧局地面可拾取"), Pick(OldHit));
	Scene.Field.GetCellMutable(16, 8).BaseHeight = 400.0f;
	if (!TestTrue(TEXT("保持尺寸重开"), Scene.Reset()))
	{
		return false;
	}

	FHitResult Hit;
	TestFalse(TEXT("首次更新前旧碰撞已退出查询"), Pick(Hit));
	TestFalse(TEXT("不能复用旧命中结果"), WSFBattleGroundPicking::IsGroundHit(Scene.Field, OldHit));
	const auto& Field = Scene.Sub->GetSimulation().GetBattleField();
	TestEqual(TEXT("高度场已切换到新局"), Field.SampleGroundHeight(FVector2f(50, 50)), 400.0f);
	Terrain->Tick(0.01f);
	TestTrue(TEXT("首次更新后恢复新碰撞"), Pick(Hit) && WSFBattleGroundPicking::IsGroundHit(Field, Hit)
		&& FMath::IsNearlyEqual(Hit.ImpactPoint.Z, 400.0, 0.01));
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewTerrainMeshBudgetTest,
	"WarSim.M2.BattleView.TerrainMeshBudget", WSFBattleViewTests::Flags)

bool FWSFViewTerrainMeshBudgetTest::RunTest(const FString& Parameters)
{
	using namespace WSFBattleGroundPatch;
	// 1024² 棋盘高差的无限制模板开销，检查真实模式和外圈，避免实际构建上亿个三角形。
	TArray<int32> Counts;
	Counts.Init(0, MaxLevel + 1);
	Counts[MaxLevel] = 1023 * 1023;
	TestEqual(TEXT("大图单份网格理论面数"), CountTriangles(1024, 1024, Counts, MaxLevel), int64(121405556));
	TestEqual(TEXT("按预算保留所有格心"), CountTriangles(1024, 1024, Counts, ChooseMeshLimit(1024, 1024, Counts)),
		int64(2101250));

	// 取刚超过三百万面的最小方图，走正式战斗路径，验证粗网格不能截获鼠标。
	WSFBattleViewTests::FScene Scene;
	Scene.Field.Initialize(162, 162, 1000.0f, FVector2f(-81000, -81000));
	for (int32 Y = 0; Y < Scene.Field.GridHeight; ++Y)
	{
		for (int32 X = 0; X < Scene.Field.GridWidth; ++X)
		{
			Scene.Field.GetCellMutable(X, Y).BaseHeight = ((X + Y) & 1) ? 400.0f : 0.0f;
		}
	}
	if (!TestTrue(TEXT("大高差地形可开战"), Scene.Reset())) { return false; }
	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	const auto* Ground = Terrain->GetGroundMeshComponent();
	const auto* Water = Terrain->GetWaterMeshComponent();
	TestEqual(TEXT("取预算内最高档"), Ground->GetMesh()->TriangleCount(), 161 * 161 * 28 + 4 * 324);
	TestFalse(TEXT("受限网格不拦截精确拾取"), Ground->IsQueryCollisionEnabled());
	TestEqual(TEXT("干地不分配水网"), Water->GetMesh()->VertexCount(), 0);
	auto& Sim = Scene.Sub->GetSimulation();
	for (auto& Cell : Sim.GetBattleFieldMutable().Cells) { Cell.BaseHeight = 0.0f; }
	Terrain->Tick(.5f);
	TestTrue(TEXT("地面平缓后恢复碰撞"), Ground->IsQueryCollisionEnabled());
	TestEqual(TEXT("形变后仍无冗余水网"), Water->GetMesh()->VertexCount(), 0);
	Sim.GetCellElementMutable(0, 0).bFrozenSurface = true;
	Terrain->Tick(.5f);
	TestTrue(TEXT("只有冰面也会初始化水网"), Water->IsVisible()
		&& Water->GetMesh()->TriangleCount() == Ground->GetMesh()->TriangleCount());
	if (!TestTrue(TEXT("相同尺寸新局"), Scene.Reset())) { return false; }
	Terrain->Tick(.5f);
	TestTrue(TEXT("干地重开卸下旧水网"), !Water->IsVisible() && Water->GetMesh()->VertexCount() == 0);
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFViewAdaptiveGroundTest,
	"WarSim.M2.BattleView.AdaptiveGround", WSFBattleViewTests::Flags)

bool FWSFViewAdaptiveGroundTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	if (!TestTrue(TEXT("初始化平地"), Scene.Reset()))
	{
		return false;
	}
	auto* Terrain = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	auto& Sim = Scene.Sub->GetSimulation();
	const auto* Ground = Terrain->GetGroundMeshComponent()->GetMesh();
	const auto* Water = Terrain->GetWaterMeshComponent()->GetMesh();
	const int32 BaseVertices = (Scene.Field.GridWidth + 2) * (Scene.Field.GridHeight + 2);
	TestEqual(TEXT("平地保持基础拓扑"), Ground->VertexCount(), BaseVertices);

	// 有水时必须在地形变化时重建两份一致的拓扑。
	Sim.GetEnvironmentSimulator().SetWaterDepth(0, 40.0f);
	// 依次覆盖三个档位和同档形变。边界只应包含地图外框，不允许在粗细交界处留下裂缝。
	FCollisionQueryParams Query;
	Query.bTraceComplex = true;
	for (float Height : { 100.0f, 400.0f, 480.0f, 800.0f, -400.0f, 0.0f })
	{
		Sim.GetBattleFieldMutable().GetCellMutable(16, 8).BaseHeight = Height;
		Terrain->Tick(0.5f);
		TestEqual(TEXT("水面与地面共享拓扑"), Water->TriangleCount(), Ground->TriangleCount());
		TestEqual(TEXT("局部隆起才增加顶点"), Ground->VertexCount() > BaseVertices, Height != 0.0f);
		int32 BoundaryEdges = 0;
		for (int32 Edge : Ground->BoundaryEdgeIndicesItr())
		{
			++BoundaryEdges;
		}
		TestEqual(TEXT("无内部断边"), BoundaryEdges, 2 * (Scene.Field.GridWidth + Scene.Field.GridHeight + 2));

		double WorstError = 0.0;
		for (int32 Y = 0; Y <= 8; ++Y)
		{
			for (int32 X = 0; X <= 8; ++X)
			{
				const FVector2f XY(50.0f + 12.5f * X, 50.0f + 12.5f * Y);
				FHitResult Hit;
				if (!Scene.World->LineTraceSingleByChannel(Hit, FVector(XY.X, XY.Y, 1200),
					FVector(XY.X, XY.Y, -800), ECC_Visibility, Query))
				{
					AddError(TEXT("细分区射线未命中地面"));
					return false;
				}
				const double Error = FMath::Abs(Hit.ImpactPoint.Z - Sim.GetBattleField().SampleGroundHeight(XY));
				if (X == 4 && Y == 4)
				{
					TestTrue(TEXT("原对角线中点与仿真吻合"), Error < 0.01);
				}
				WorstError = FMath::Max(WorstError, Error);
			}
		}
		TestTrue(TEXT("格内采样误差不超过十厘米"), WorstError <= 10.01);
	}
	return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFBattleViewMixedTest,
	"WarSim.M2.BattleView.MixedVisuals", WSFBattleViewTests::Flags)

bool FWSFBattleViewMixedTest::RunTest(const FString& Parameters)
{
	WSFBattleViewTests::FScene Scene;
	GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(Scene.World);
	ON_SCOPE_EXIT
	{
		GEngine->DestroyWorldContext(Scene.World);
	};
	Scene.World->InitializeActorsForPlay(FURL());
	Scene.Context.Environment.FixedTimeOfDayNormalized = 0.5f;
	if (!TestTrue(TEXT("白昼混合表现战场"), Scene.Fight()))
	{
		return false;
	}

	// 使用引擎公共网格验证绑定与实例通道，无需宿主提供已烘焙的动画纹理。
	auto* Crowd = Scene.Spawn<AWSFBattleCrowdRendererActor>();
	auto* Troop = NewObject<UWSFTroopVisualAsset>();
	const FName Row(TEXT("Troop"));
	TestNull(TEXT("缺少材质保留几何表现"), Crowd->BindTroopVisual(Row, *Troop));
	Troop->VATStaticMesh = Crowd->LeftInfantryISM->GetStaticMesh();
	Troop->VATMaterial = LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/BasicShapes/BasicShapeMaterial.BasicShapeMaterial"));
	auto* Batch = Crowd->BindTroopVisual(Row, *Troop);
	auto* Visual = NewObject<UWSFHeroVisualAsset>();
	Visual->HeroSkeletalMesh = LoadObject<USkeletalMesh>(nullptr, TEXT("/Engine/EngineMeshes/SkeletalCube.SkeletalCube"));
	auto* Character = Crowd->BindHeroVisual(FWSFHeroId(9), *Visual);
	if (!TestTrue(TEXT("两类资源绑定成功"), Batch && Character))
	{
		return false;
	}
	Crowd->Tick(0.1f);
	TestEqual(TEXT("双方同兵种共用一批"), Batch->GetInstanceCount(), 2);
	TestEqual(TEXT("不重复绘制主将"), Crowd->LeftHeroISM->GetInstanceCount(), 0);
	TestTrue(TEXT("骨骼角色可见且不参与碰撞"), !Character->IsHidden() && !Character->GetActorEnableCollision());
	const double InitialZ = Character->GetActorLocation().Z;
	auto* Ground = Scene.Spawn<AWSFDynamicBattleTerrainActor>();
	FWSFTerrainLayers Layers;
	Layers.DetailWidth = Layers.DetailHeight = 1;
	Layers.DetailCm = { 6.f };
	Ground->SetTerrainLayers(Layers);
	Ground->ForceRebuildTerrain();
	Crowd->BindDisplayGround(Ground);
	Crowd->Tick(.01f);
	FTransform Soldier;
	TestTrue(TEXT("骨骼角色胶囊底和顶点动画批次跟随同一可视地面"),
		FMath::IsNearlyEqual(Character->GetActorLocation().Z, InitialZ + 6., .01)
		&& Batch->GetInstanceTransform(0, Soldier) && FMath::IsNearlyEqual(Soldier.GetLocation().Z, 6., .01));
	Crowd->BindDisplayGround(nullptr);
	if (TestEqual(TEXT("每实例四个通道"), Batch->PerInstanceSMCustomData.Num(), 8))
	{
		TestTrue(TEXT("双方侧别和单位编号独立"), Batch->PerInstanceSMCustomData[2] != Batch->PerInstanceSMCustomData[6]
			&& Batch->PerInstanceSMCustomData[3] != Batch->PerInstanceSMCustomData[7]);
	}
	Scene.Sub->SetBattlePaused(true);
	Crowd->Tick(0.1f);
	TestEqual(TEXT("暂停同步至武将动画"), Character->GetMesh()->GlobalAnimRateScale, 0.0f);
	TestTrue(TEXT("新战局初始化"), Scene.Reset());
	TestTrue(TEXT("旧局销毁角色和实例组件"), !IsValid(Character) && !IsValid(Batch));
	Crowd->Tick(0.1f);
	TestEqual(TEXT("同编号新武将恢复内置表现"), Crowd->LeftHeroISM->GetInstanceCount(), 1);
	auto* Replacement = Crowd->BindHeroVisual(FWSFHeroId(9), *Visual);
	TestNotNull(TEXT("新战局允许重新绑定"), Replacement);
	Crowd->Destroy();
	TestFalse(TEXT("表现对象退场不遗留独立角色"), IsValid(Replacement));
	return true;
}

#endif

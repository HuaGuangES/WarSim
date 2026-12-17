// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFBattleScenario.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Tests/WSFScenarioTestObserver.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Skills/WSFSkillDataAsset.h"
#include "Terrain/WSFTerrainProfile.h"
#include "WSFBattleWorldSubsystem.h"

/**
 * @file WSFScenarioTest.cpp
 * @brief 从空世界与临时数据表搭建场景。用例不加载范例地图、沙盒模式或宿主类。
 */
namespace WSFScenarioTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	struct FScene
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AWSFBattleScenario* Entry = World->SpawnActor<AWSFBattleScenario>();
		AWSFSquadSpawner* Spawn = World->SpawnActor<AWSFSquadSpawner>();
		AWSFMarchTarget* Target = World->SpawnActor<AWSFMarchTarget>();
		AWSFScenarioBarrier* Wall = World->SpawnActor<AWSFScenarioBarrier>();

		FScene()
		{
			// 重开和接管都会销毁旧表现，保持上下文有效直到最后一次清理结束。
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			auto* Preset = NewObject<UWSFBattleScenarioAsset>(Entry);
			Entry->Preset = Preset;
			Preset->bStartPaused = true;
			Preset->bPauseOnArrival = true;
			Preset->bDynamicTerrain = false;
			Preset->bAllowFallbackVisuals = true;
			Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
			Preset->FieldAsset->Field.Initialize(40, 24, 100, FVector2f(-2000, -1200));
			Preset->FieldAsset->Palette.Add(NewObject<UWSFTerrainProfile>(Preset));
			Preset->TroopTable = NewObject<UDataTable>(Preset);
			Preset->TroopTable->RowStruct = FWSFTroopTableRow::StaticStruct();
			Preset->TroopTable->AddRow(TEXT("Column"), FWSFTroopTableRow());
			Spawn->TroopRow = TEXT("Column");
			Spawn->SquadNumber = 3;
			Spawn->SetActorLocation(FVector(-800, 0, 0));
			Spawn->InitialTarget = TEXT("East");
			Target->Key = Spawn->InitialTarget;
			Target->SetActorLocation(FVector(800, 0, 0));
			Wall->HalfLength = 1200;
			Wall->Gates.AddDefaulted_GetRef().Key = TEXT("Pass");
		}

		~FScene()
		{
			Entry->StopScenario();
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioLifetime, "WarSim.M2.Scenario.Lifetime", Flags)

	bool FScenarioLifetime::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		if (!TestTrue(TEXT("无沙盒的临时场景启动"), Entry.RestartScenario({})))
		{
			AddError(Entry.LastMessage);
			return false;
		}
		const auto Squad = Entry.GetPrimarySquad();
		auto* Battle = Entry.GetBattle();
		TestTrue(TEXT("使用场景编号和目标"), Squad == FWSFSquadId(3)
			&& Entry.GetMarchProgress(Squad).Goal == FVector2D(800, 0));
		TestTrue(TEXT("单步后仍然暂停"), Entry.StepOnce() && Battle->IsBattlePaused()
			&& Battle->GetStepAccumulator().CurrentTickIndex == 1);
		TestFalse(TEXT("越界行军拒绝"), Entry.RequestMarch(Squad, FVector2D(3500, 0)));
		TestTrue(TEXT("失败原因与旧目标同时保留"), !Entry.LastMessage.IsEmpty()
			&& Entry.GetMarchProgress(Squad).Goal == FVector2D(800, 0));
		TestTrue(TEXT("暂停关门立即反馈无路"), Entry.SetGateClosed(TEXT("Pass"), true)
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Blocked);
		TestTrue(TEXT("暂停开门恢复原令"), Entry.SetGateClosed(TEXT("Pass"), false)
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Marching);
		TestTrue(TEXT("取消与重新发令"), Entry.CancelMarch(Squad)
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Idle
			&& Entry.RequestMarch(Squad, FVector2D(800, 0)));

		Battle->SetBattleTimeScale(4);
		for (int32 I = 0; I < 80 && !Battle->IsBattlePaused(); ++I)
		{
			Battle->Tick(0.1f);
		}
		TestTrue(TEXT("多步时间预算在到达当步停下"), Battle->IsBattlePaused()
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Arrived);

		TWeakObjectPtr<AWSFBattleCrowdRendererActor> OldCrowd = Entry.GetCrowd();
		FWSFScenarioOptions Invalid;
		Invalid.TroopRow = TEXT("Absent");
		TestFalse(TEXT("缺行不允许隐式替代"), Entry.RestartScenario(Invalid));
		TestTrue(TEXT("静态校验失败保留现有局"), Entry.IsReady() && OldCrowd.Get() == Entry.GetCrowd());
		TestTrue(TEXT("重复启动替换表现并恢复初始时钟"), Entry.RestartScenario({})
			&& !OldCrowd.IsValid() && Entry.GetCrowd() && Battle->GetStepAccumulator().CurrentTickIndex == 0);
		Entry.StopScenario();
		Entry.StopScenario();
		TestTrue(TEXT("重复关闭不保留对象或命令"), !Entry.IsReady() && !Battle->IsBattleActive()
			&& !Entry.GetCrowd() && Entry.GetGates().IsEmpty() && Entry.GetMarchProgress(Squad).Total == 0);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioHero, "WarSim.M2.Scenario.Hero", Flags)

	bool FScenarioHero::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto* Preset = Entry.Preset.Get();
		Preset->HeroTable = NewObject<UDataTable>(Preset);
		Preset->HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
		Preset->HeroTable->AddRow(TEXT("Officer"), FWSFHeroTableRow());
		auto& Hero = Preset->Heroes.AddDefaulted_GetRef();
		Hero.HeroRowName = TEXT("Officer");
		Hero.FactionId = FWSFFactionId(1);
		auto* Skill = NewObject<UWSFSkillDataAsset>(Preset, TEXT("Order"));
		Hero.EquippedSkillIds = { FPrimaryAssetId(), Skill->GetPrimaryAssetId() };
		FString Error;
		TestFalse(TEXT("缺少装备技能时在预检阶段报告"), Entry.ValidateScenario(Error));
		Preset->ExtraSkills.Add(Skill);
		if (!TestTrue(TEXT("独立工程从剧本加载额外技能"), Entry.RestartScenario({})))
		{
			AddError(Entry.LastMessage);
			return false;
		}
		const auto& Heroes = Entry.GetBattle()->GetSimulation().GetHeroes();
		TestTrue(TEXT("显式技能和空槽顺序保留"), Heroes.Num() == 1 && Heroes[0].Skills.Num() == 2
			&& !Heroes[0].Skills[0] && Heroes[0].Skills[1] == Skill);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioOwnership, "WarSim.M2.Scenario.Ownership", Flags)

	bool FScenarioOwnership::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto* Battle = Entry.GetBattle();
		if (!TestTrue(TEXT("场景启动"), Entry.RestartScenario({})))
		{
			return false;
		}
		const auto Squad = Entry.GetPrimarySquad();
		const auto& Field = Entry.Preset->FieldAsset->Field;
		TestTrue(TEXT("宿主接管战局"), Battle->StartNewBattleSession({}, Field, {}, {}));
		TestFalse(TEXT("旧入口失效"), Entry.IsReady());
		TestFalse(TEXT("旧入口不能单步推进宿主战局"), Entry.StepOnce());
		TestFalse(TEXT("旧入口无法再次接管"), Entry.RestartScenario({}));
		Entry.StopScenario();
		TestTrue(TEXT("只清理场景自身的表现"), !Entry.GetCrowd() && Battle->IsBattleActive()
			&& !Battle->IsBattlePaused() && Entry.GetMarchProgress(Squad).Total == 0);
		Battle->EndBattleSession();
		TestTrue(TEXT("宿主释放后可重新启动"), Entry.RestartScenario({}));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioSessionBoundary, "WarSim.M2.Scenario.SessionBoundary", Flags)

	bool FScenarioSessionBoundary::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto* Battle = Entry.GetBattle();
		auto* Preset = Entry.Preset.Get();
		Preset->HeroTable = NewObject<UDataTable>(Preset);
		Preset->HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
		Preset->HeroTable->AddRow(TEXT("Leader"), FWSFHeroTableRow());
		auto& Hero = Preset->Heroes.AddDefaulted_GetRef();
		Hero.HeroRowName = TEXT("Leader");
		Hero.FactionId = FWSFFactionId(1);
		auto* Skill = NewObject<UWSFSkillDataAsset>(Preset, TEXT("StopOrder"));
		Skill->ManaCost = 0;
		Skill->AnimTrack.AddDefaulted_GetRef().TimeSeconds = 0;
		Hero.EquippedSkillIds.Add(Skill->GetPrimaryAssetId());
		Preset->ExtraSkills.Add(Skill);
		if (!TestTrue(TEXT("暂停战局可接受战前技能"), Entry.RestartScenario({})))
		{
			return false;
		}

		auto& Sim = Battle->GetSimulation();
		bool bPending = false;
		const auto Ticket = Sim.OnSkillAnimation.AddLambda([&](FWSFHeroId, const FWSFSkillAnimTrackKey&)
		{
			Entry.StopScenario();
			bPending = Entry.IsReady() && Entry.GetCrowd() && !Entry.RestartScenario({});
		});
		FString Error;
		const auto Revision = Battle->GetSessionRevision();
		const auto HeroId = Sim.GetHeroes()[0].HeroId;
		TestTrue(TEXT("技能回调中仍持有本局，退出时完成停止"), Sim.TryCastHeroSkill(HeroId, 0, FVector2f::ZeroVector, &Error)
			&& bPending && !Entry.IsReady() && !Battle->IsBattleActive() && !Entry.GetCrowd());
		Sim.OnSkillAnimation.Remove(Ticket);

		// 监听者在布阵通知内立即开战，必须已经能读取本次装配的初始命令。
		bool bDeployed = false;
		Skill->AnimTrack[0].TimeSeconds = 0.01f;
		const auto PhaseTicket = Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::PreBattleDeployment)
			{
				bDeployed = Sim.GetSquadMarch(Sim.GetSquads()[0].SquadId) && Battle->BeginCombatPhase();
			}
		});
		TestTrue(TEXT("重新启动后阶段回调不会打断部署"), Entry.RestartScenario({}) && bDeployed && Entry.IsReady());
		Battle->OnBattlePhaseChanged.Remove(PhaseTicket);
		TestTrue(TEXT("迟到的停止请求不影响新战局"), !Battle->RequestEndBattleSession(Revision) && Entry.IsReady());
		if (!Entry.IsReady() || Sim.GetHeroes().IsEmpty())
		{
			return false;
		}

		// 交战技能的非零时刻键在逻辑步中触发。回调结束后仍需等整步退出，不能继续向旧局派发步进事件。
		bool bInsideStep = false;
		int32 Steps = 0;
		const auto StepTicket = Battle->OnBattleStep.AddLambda([&Steps]() { ++Steps; });
		const auto StopTicket = Sim.OnSkillAnimation.AddLambda([&](FWSFHeroId, const FWSFSkillAnimTrackKey&)
		{
			Entry.StopScenario();
			bInsideStep = Entry.IsReady() && Battle->IsBattleActive();
		});
		TestTrue(TEXT("逻辑步内停止延后到整步退出"), Sim.TryCastHeroSkill(Sim.GetHeroes()[0].HeroId, 0, FVector2f::ZeroVector)
			&& !bInsideStep && Battle->StepPausedBattle() && bInsideStep && Steps == 0 && !Entry.IsReady() && !Battle->IsBattleActive());
		Sim.OnSkillAnimation.Remove(StopTicket);
		Battle->OnBattleStep.Remove(StepTicket);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioActivePreset, "WarSim.M2.Scenario.ActivePreset", Flags)

	bool FScenarioActivePreset::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		if (!TestTrue(TEXT("启动原预设"), Entry.RestartScenario({})))
		{
			return false;
		}
		const auto Squad = Entry.GetPrimarySquad();
		Entry.Preset->bAllowMarch = false;
		Entry.Preset->bPauseOnArrival = false;
		Entry.Preset = NewObject<UWSFBattleScenarioAsset>(&Entry);
		Entry.Preset->bAllowMarch = false;
		TestTrue(TEXT("候选缺场地且禁行军，原局仍接受命令"), !Entry.RestartScenario({})
			&& Entry.RequestMarch(Squad, FVector2D(600, 0)));
		Entry.Preset = nullptr;
		TestTrue(TEXT("空候选保留原局兵种、目标与暂停策略"), !Entry.RestartScenario({}) && Entry.IsReady()
			&& Entry.GetTroopNames().Contains(TEXT("Column")) && Entry.GetActivePreset()->bPauseOnArrival
			&& Entry.RequestMarch(Squad, FVector2D(800, 0)));
		auto* Battle = Entry.GetBattle();
		Battle->SetBattleTimeScale(4);
		for (int32 Index = 0; Index < 80 && !Battle->IsBattlePaused(); ++Index)
		{
			Battle->Tick(0.1f);
		}
		TestTrue(TEXT("实际到达时按原配置暂停"), Battle->IsBattlePaused()
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Arrived);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioController, "WarSim.M2.Scenario.Controller", Flags)

	bool FScenarioController::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		Scene.Spawn->InitialTarget = NAME_None;
		auto* Player = Scene.World->SpawnActor<AWSFBattlePlayerController>();
		Scene.World->AddController(Player);
		Player->SetSelectedSquadId(FWSFSquadId(91));
		auto* Observer = NewObject<UWSFScenarioTestObserver>(&Entry);
		Observer->Listen(Entry);
		if (!TestTrue(TEXT("正式控制器绑定场景"), Entry.RestartScenario({}) && Player->OnSubmitScenarioMarch.IsBoundToObject(&Entry)))
		{
			return false;
		}
		const auto Previous = Entry.GetPrimarySquad();
		TestTrue(TEXT("正式发令同步更新修订、提示和事件"), Player->SubmitDeploymentTarget(FVector2f(800, 0))
			&& Entry.Revision == 2 && Observer->Statuses.Num() == 1 && Entry.LastMessage.Contains(TEXT("800")));
		TestTrue(TEXT("越界输入只拒绝一次且保留目标"), !Player->SubmitDeploymentTarget(FVector2f(8000, 0))
			&& Observer->Rejections.Num() == 1 && Observer->Rejections[0] == Entry.LastMessage
			&& Entry.Revision == 2 && Entry.GetMarchProgress(Previous).Goal == FVector2D(800, 0));
		TestTrue(TEXT("重开后编号不变，上一局指令失效"), Entry.RestartScenario({})
			&& Entry.GetSquadByNumber(3) == Entry.GetPrimarySquad() && Previous != Entry.GetPrimarySquad()
			&& !Entry.RequestMarch(Previous, FVector2D(500, 0)) && Entry.Revision == 1);
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> Crowd = Entry.GetCrowd();
		TestTrue(TEXT("宿主接管立即清理旧表现并恢复输入"), Entry.GetBattle()->StartNewBattleSession({}, Entry.Preset->FieldAsset->Field, {}, {})
			&& !Crowd.IsValid() && Entry.GetGates().IsEmpty() && !Player->OnSubmitScenarioMarch.IsBound()
			&& !Player->IsDeploymentMarchEnabled() && Player->GetSelectedSquadId() == FWSFSquadId(91));
		Entry.GetBattle()->EndBattleSession();

		// 宿主原有接收者在场景退出后恢复。宿主中途安装新接收者时，旧入口不再拥有这些配置。
		Player->OnSubmitScenarioMarch.BindLambda([](FWSFSquadId, FVector2D) { return true; });
		TestTrue(TEXT("再次进入正式场景"), Entry.RestartScenario({}));
		Entry.StopScenario();
		TestTrue(TEXT("主动停止归还原处理函数"), Player->OnSubmitScenarioMarch.IsBound()
			&& Player->OnSubmitScenarioMarch.Execute(FWSFSquadId(91), FVector2D::ZeroVector));
		TestTrue(TEXT("接管前重新挂接"), Entry.RestartScenario({}));
		Player->OnSubmitScenarioMarch.BindLambda([](FWSFSquadId, FVector2D) { return false; });
		const auto NewHandler = Player->OnSubmitScenarioMarch.GetHandle();
		Player->SetSelectedSquadId(FWSFSquadId(92));
		Entry.StopScenario();
		TestTrue(TEXT("中途切换的处理函数和选择保持不变"), Player->OnSubmitScenarioMarch.GetHandle() == NewHandler
			&& Player->GetSelectedSquadId() == FWSFSquadId(92));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioNotifications, "WarSim.M2.Scenario.Notifications", Flags)

	bool FScenarioNotifications::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		Scene.Spawn->InitialTarget = NAME_None;
		auto* Observer = NewObject<UWSFScenarioTestObserver>(&Entry);
		Observer->Listen(Entry);
		Entry.OnReady.AddDynamic(Observer, &UWSFScenarioTestObserver::OrderOnReady);
		if (!TestTrue(TEXT("就绪回调发令，暂停下立即送达"), Entry.RestartScenario({}) && Observer->bAccepted
			&& Observer->Statuses.Num() == 1 && Observer->Statuses[0] == EWSFMarchStatus::Marching))
		{
			return false;
		}
		const auto Squad = Entry.GetPrimarySquad();
		TestTrue(TEXT("取消后恢复空闲"), Entry.CancelMarch(Squad) && Observer->Statuses.Num() == 2
			&& Observer->Statuses.Last() == EWSFMarchStatus::Idle);
		Observer->bReopen = true;
		TestTrue(TEXT("受阻回调内重新开门，通知与查询顺序一致"), Entry.RequestMarch(Squad, FVector2D(800, 0))
			&& Entry.SetGateClosed(TEXT("Pass"), true) && Observer->Gates.Num() == 2
			&& Observer->Gates[0] && !Observer->Gates[1] && !Entry.GetGates()[0].bClosed
			&& Observer->Statuses.Num() == 5 && Observer->Statuses[3] == EWSFMarchStatus::Blocked
			&& Observer->Statuses.Last() == Entry.GetMarchProgress(Squad).Status && Entry.GetBattle()->IsBattlePaused());
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioDeployment, "WarSim.M2.Scenario.Deployment", Flags)

	bool FScenarioDeployment::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto& Spawn = *Scene.Spawn;
		Spawn.InitialTarget = NAME_None;
		Spawn.Count = 2;
		Spawn.SlotSpacing = 70;
		Spawn.Formation = EWSFFormationType::LooseSkirmish;
		FString Error;
		if (!TestTrue(TEXT("疏阵按展开后的槽距验收"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})))
		{
			AddError(Error + Entry.LastMessage);
			return false;
		}
		const auto& Units = Entry.GetBattle()->GetSimulation().GetUnits();
		TestTrue(TEXT("两名士兵保持疏阵间距"), Units.NumUnits == 2
			&& FMath::IsNearlyEqual((Units.Pos2D[0] - Units.Pos2D[1]).Size(), 101.5f, 0.01f));
		Spawn.Formation = EWSFFormationType::CloseLine;
		TestTrue(TEXT("相同基础槽距的密阵发生重叠"), !Entry.ValidateScenario(Error) && !Entry.RestartScenario({}));
		Spawn.Count = 1;
		Spawn.SetActorLocation(FVector(-1990, 0, 0));
		TestTrue(TEXT("半径越过场地时预检和运行时均拒绝"), !Entry.ValidateScenario(Error) && !Entry.RestartScenario({}));
		Spawn.SetActorLocation(FVector(-1900, 0, 0));
		TestTrue(TEXT("移回场内后不再修正落点"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})
			&& Units.Pos2D[0] == FVector2f(-1900, 0));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioPassing, "WarSim.M2.Scenario.Passing", Flags)

	bool FScenarioPassing::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		Scene.Spawn->InitialTarget = NAME_None;
		Scene.Spawn->SetActorLocation(FVector(-350, 0, 0));
		auto* Second = Scene.World->SpawnActor<AWSFSquadSpawner>();
		Second->SquadNumber = 4;
		Second->TroopRow = Scene.Spawn->TroopRow;
		Second->SetActorLocation(FVector(350, 0, 0));
		Scene.Wall->SetActorLocation(FVector(1600, 0, 0));
		if (!TestTrue(TEXT("两支同质量军团迎面行军"), Entry.RestartScenario({})
			&& Entry.RequestMarch(Entry.GetSquadByNumber(3), FVector2D(800, 0))
			&& Entry.RequestMarch(Entry.GetSquadByNumber(4), FVector2D(-800, 0))))
		{
			return false;
		}
		const auto FirstId = Entry.GetSquadByNumber(3);
		const auto SecondId = Entry.GetSquadByNumber(4);
		const auto& Units = Entry.GetBattle()->GetSimulation().GetUnits();
		for (int32 Index = 0; Index < 900; ++Index)
		{
			if (!Entry.StepOnce() || (Units.Pos2D[0] - Units.Pos2D[1]).Size() < Units.Radius[0] + Units.Radius[1] - 0.1f)
			{
				AddError(TEXT("迎面让行未能保持净空"));
				return false;
			}
			if (Entry.GetMarchProgress(FirstId).Status == EWSFMarchStatus::Arrived
				&& Entry.GetMarchProgress(SecondId).Status == EWSFMarchStatus::Arrived)
			{
				return true;
			}
		}
		AddError(TEXT("开阔地迎面行军未能在三十秒内互相通过"));
		return false;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioComposition, "WarSim.M2.Scenario.Composition", Flags)

	bool FScenarioComposition::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		FString Error;
		auto* Second = Scene.World->SpawnActor<AWSFSquadSpawner>();
		Second->TroopRow = Scene.Spawn->TroopRow;
		Second->SetActorLocation(FVector(-800, 500, 0));
		Second->SquadNumber = 3;
		TestFalse(TEXT("重复编号拒绝启动"), Entry.ValidateScenario(Error));
		Second->SquadNumber = 2;
		TestTrue(TEXT("允许倒序摆放军团"), Entry.ValidateScenario(Error));
		if (!TestTrue(TEXT("启动多军团"), Entry.RestartScenario({})))
		{
			return false;
		}
		TestTrue(TEXT("按编号选择主军团"), Entry.GetPrimarySquad() == FWSFSquadId(2));
		TestTrue(TEXT("独立发令和换阵"), Entry.RequestMarch(FWSFSquadId(2), FVector2D(800, 500))
			&& Entry.SetFormation(FWSFSquadId(2), EWSFFormationType::ChargeWedge));
		Scene.Wall->Gates.AddDefaulted_GetRef().Key = TEXT("Another");
		TestFalse(TEXT("重叠开口拒绝启动"), Entry.ValidateScenario(Error));
		Scene.Wall->Gates[1].Offset = 500;
		TestTrue(TEXT("增加开口不依赖地图名称"), Entry.RestartScenario({}) && Entry.GetGates().Num() == 2);
		Scene.Wall->Gates[1].Key = TEXT("Pass");
		TestFalse(TEXT("开口标识不可重复"), Entry.ValidateScenario(Error));
		TestTrue(TEXT("预检不会改变运行中的门"), Entry.GetGates()[1].Key == TEXT("Another"));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioBlueprintSurface, "WarSim.M2.Scenario.Blueprint", Flags)

	bool FScenarioBlueprintSurface::RunTest(const FString&)
	{
		const UClass* Type = AWSFBattleScenario::StaticClass();
		for (const FName Name : { FName(TEXT("RestartScenario")), FName(TEXT("RequestMarch")), FName(TEXT("SetGateClosed")),
			FName(TEXT("GetMarchProgress")), FName(TEXT("StepOnce")), FName(TEXT("StopScenario")),
			FName(TEXT("GetActivePreset")), FName(TEXT("GetSquadByNumber")) })
		{
			const auto* Function = Type->FindFunctionByName(Name);
			TestTrue(*Name.ToString(), Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
		}
		for (const FName Name : { FName(TEXT("OnReady")), FName(TEXT("OnRejected")), FName(TEXT("OnGateChanged")),
			FName(TEXT("OnMarchChanged")), FName(TEXT("OnFinished")) })
		{
			const auto* Delegate = FindFProperty<FMulticastDelegateProperty>(Type, Name);
			TestTrue(*Name.ToString(), Delegate && Delegate->HasAnyPropertyFlags(CPF_BlueprintAssignable));
		}
		return true;
	}
}

#endif

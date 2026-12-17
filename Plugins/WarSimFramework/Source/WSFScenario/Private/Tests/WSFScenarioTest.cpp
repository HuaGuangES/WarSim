// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFBattleScenario.h"
#include "Engine/World.h"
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
			FName(TEXT("GetMarchProgress")), FName(TEXT("StepOnce")), FName(TEXT("StopScenario")) })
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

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

	/** 对照格只受工具预检约束。正式场地仍须校验水区，失败时保持已有会话。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInspectionIsolation, "WarSim.M2.Scenario.InspectionIsolation", Flags)

	bool FInspectionIsolation::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto& Preset = *Entry.Preset;
		FString Error;
		Preset.InspectionLightCells = { FIntPoint(-1, 0) };
		TestTrue(TEXT("显式预检定位越界对照格"), !Preset.ValidatePreset(Error) && Error.Contains(TEXT("照明对照格")));
		if (!TestTrue(TEXT("越界对照格不阻止正式开局"), Entry.RestartScenario({})))
		{
			return false;
		}

		const FIntPoint Cell(2, 3);
		Preset.InspectionLightCells = { Cell, Cell };
		TestFalse(TEXT("场景预检拒绝重复对照格"), Entry.ValidateScenario(Error));
		if (!TestTrue(TEXT("重复对照格不阻止正式重开"), Entry.RestartScenario({})))
		{
			return false;
		}

		const auto* Battle = Entry.GetBattle();
		const uint64 Revision = Battle->GetSessionRevision();
		TestFalse(TEXT("正式战局没有点亮对照格"), Battle->GetSimulation().GetCellElement(Cell).bStaticLightSource);
		auto& Water = Preset.WaterRegions.AddDefaulted_GetRef();
		Water.First = Cell;
		Water.Last = Cell;
		Water.Depth = -1.0f;
		TestFalse(TEXT("正式输入仍拒绝负水深"), Entry.RestartScenario({}));
		TestTrue(TEXT("水区校验失败保留已启动的会话"),
			Entry.IsReady() && Battle->GetSessionRevision() == Revision && Entry.LastMessage.Contains(TEXT("水区")));
		return true;
	}

	/** 检查光源格的资产边界。没有沙盒时，调试预设不得改变正式场景的照明。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInspectionLights, "WarSim.M2.Scenario.InspectionLights", Flags)

	bool FInspectionLights::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto& Lights = Entry.Preset->InspectionLightCells;
		FString Error;
		Lights.Add(FIntPoint(-1, 1));
		TestFalse(TEXT("拒绝越界光源"), Entry.ValidateScenario(Error));
		Lights[0] = FIntPoint(2, 3);
		Lights.Add(FIntPoint(2, 3));
		TestFalse(TEXT("拒绝重复光源"), Entry.ValidateScenario(Error));
		Lights[1] = FIntPoint(3, 3);
		if (!TestTrue(TEXT("合法光源预设可以装配"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})))
		{
			AddError(Error + Entry.LastMessage);
			return false;
		}
		const auto& Sim = Entry.GetBattle()->GetSimulation();
		for (const FIntPoint Cell : Lights)
		{
			TestFalse(TEXT("正式装配不自动点灯"), Sim.GetCellElement(Cell).bStaticLightSource);
		}
		return true;
	}

	/** 在没有关卡或手动控制器的场景中验证水区预检、开闸联动和重开隔离。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioWater, "WarSim.M2.Scenario.WaterRegions", Flags)

	bool FScenarioWater::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto& Regions = Entry.Preset->WaterRegions;
		FString Error;
		FWSFScenarioWaterRegion Pool;
		Pool.First = FIntPoint(3, 3);
		Pool.Last = FIntPoint(4, 4);
		Pool.Depth = 120;
		Regions.Add(Pool);
		FWSFScenarioWaterRegion Mouth;
		Mouth.First = FIntPoint(19, 11);
		Mouth.Last = FIntPoint(20, 12);
		Mouth.DamGate = TEXT("Missing");
		Regions.Add(Mouth);
		TestFalse(TEXT("未绑定实际门的坝口拒绝部署"), Entry.ValidateScenario(Error));
		Regions[1].DamGate = TEXT("Pass");
		TestFalse(TEXT("坝体不能引用初始打开的门"), Entry.ValidateScenario(Error));
		Scene.Wall->Gates[0].bClosed = true;
		Regions.Add(Pool);
		TestFalse(TEXT("水区重叠不允许重复蓄水"), Entry.ValidateScenario(Error));
		Regions.Pop();
		Regions[0].Depth = -1;
		TestFalse(TEXT("非法水深在写入前拒绝"), Entry.ValidateScenario(Error));
		Regions[0] = Pool;
		Regions[0].Last.X = 40;
		TestFalse(TEXT("越界区域不能截断后继续"), Entry.ValidateScenario(Error));
		Regions[0] = Pool;
		if (!TestTrue(TEXT("封坝开局"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})))
		{
			AddError(Error + Entry.LastMessage);
			return false;
		}
		auto* Battle = Entry.GetBattle();
		const auto& Sim = Battle->GetSimulation();
		const auto Session = Battle->GetSessionRevision();
		const auto& Env = Sim.GetEnvironmentSimulator();
		TestTrue(TEXT("正好达到深水线，包含矩形末端且不外扩"),
			Env.IsCellDeepLiquidWater(Sim.GetBattleField().GetCellIndex(4, 4))
			&& !Env.HasLiquidWater(Sim.GetBattleField().GetCellIndex(5, 4)) && Sim.GetCellElement(20, 12).bWaterDamBarrier);
		Regions[0].First = FIntPoint(10, 10);
		Regions[0].Last = FIntPoint(14, 14);
		TestTrue(TEXT("深水淹没起点时保留原局"), !Entry.RestartScenario({}) && Entry.IsReady()
			&& Battle->GetSessionRevision() == Session && Entry.GetGates()[0].bClosed);
		Regions[0] = Pool;
		Regions[1].DamGate = TEXT("Other");
		TestTrue(TEXT("沿用本局坝口引用，开门立即恢复原令"), Entry.SetGateClosed(TEXT("Pass"), false)
			&& !Sim.GetCellElement(19, 11).bWaterDamBarrier && !Sim.GetCellElement(20, 12).bWaterDamBarrier
			&& Entry.GetMarchProgress(Entry.GetPrimarySquad()).Status == EWSFMarchStatus::Marching);
		TestFalse(TEXT("不能在场上复建已冲开的坝体"), Entry.SetGateClosed(TEXT("Pass"), true));
		return true;
	}

	/** 两支军团共用初始表行。增员不重开，换兵重开后只保留按地图编号记录的配置。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioSquadOverrides, "WarSim.M2.Scenario.SquadOverrides", Flags)

	bool FScenarioSquadOverrides::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto* Second = Scene.World->SpawnActor<AWSFSquadSpawner>();
		Second->SquadNumber = 7;
		Second->TroopRow = Scene.Spawn->TroopRow;
		Second->SetActorLocation(FVector(-900, 700, 0));
		const FName Alternate(TEXT("Alternate"));
		Entry.Preset->TroopTable->AddRow(Alternate, FWSFTroopTableRow());
		if (!TestTrue(TEXT("部署两支同兵种军团"), Entry.RestartScenario({})))
		{
			return false;
		}

		const auto Primary = Entry.GetPrimarySquad();
		const auto Previous = Entry.GetSquadByNumber(7);
		TestTrue(TEXT("仅为第二军团增援，保留本局句柄与主军团默认人数"), Entry.SetSquadSize(Previous, 2)
			&& Entry.GetSquadByNumber(7) == Previous && Entry.Options.PrimarySquadSize == INDEX_NONE
			&& Entry.Options.SquadSizes.FindRef(7) == 2);
		TestTrue(TEXT("拒绝无效兵种并保留旧局"), !Entry.SetSquadTroop(Previous, TEXT("Missing"))
			&& Entry.GetPrimarySquad() == Primary && Entry.GetSquadTroop(Previous) == Second->TroopRow);
		if (!TestTrue(TEXT("换兵后重新部署"), Entry.SetSquadTroop(Previous, Alternate)))
		{
			return false;
		}
		const auto Current = Entry.GetSquadByNumber(7);
		TestTrue(TEXT("新局保留第二军团人数，主军团仍使用原表行"), Entry.GetSquadTroop(Current) == Alternate
			&& Entry.GetTroopName() == Scene.Spawn->TroopRow
			&& Entry.GetBattle()->GetSimulation().GetSquads()[1].AliveCount == 2);
		TestTrue(TEXT("旧局句柄不能查询或修改新局同号军团"), Entry.GetSquadTroop(Previous).IsNone()
			&& !Entry.SetSquadSize(Previous, 3) && !Entry.SetSquadTroop(Previous, NAME_None));
		auto Invalid = Entry.Options;
		Invalid.SquadSizes.Add(99, 1);
		TestTrue(TEXT("跨图残留的覆盖编号不会静默生效"), !Entry.RestartScenario(Invalid) && Entry.GetSquadByNumber(7) == Current);
		TestTrue(TEXT("人数和兵种可依次恢复摆放值"), Entry.SetSquadSize(Current, INDEX_NONE)
			&& Entry.Options.SquadSizes.IsEmpty() && Entry.SetSquadTroop(Current, NAME_None)
			&& Entry.Options.SquadTroops.IsEmpty() && Entry.GetSquadTroop(Entry.GetSquadByNumber(7)) == Second->TroopRow);
		return true;
	}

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

	/** 撤退在提交时取消行军。暂停期间必须立即通报变化，不能等下一次逻辑步补发。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioMacroCommands, "WarSim.M2.Scenario.MacroCommands", Flags)

	bool FScenarioMacroCommands::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		Scene.Spawn->InitialTarget = NAME_None;
		if (!TestTrue(TEXT("进入交战阶段"), Entry.RestartScenario({}) && Entry.BeginCombat()))
		{
			return false;
		}
		auto* Battle = Entry.GetBattle();
		Battle->SetBattlePaused(true);
		const auto Squad = Entry.GetPrimarySquad();
		if (!TestTrue(TEXT("暂停时已下达行军指令"), Entry.RequestMarch(Squad, FVector2D(-350, 0))
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Marching))
		{
			return false;
		}

		auto* Observer = NewObject<UWSFScenarioTestObserver>(&Entry);
		Observer->Listen(Entry);
		const auto& Sim = Battle->GetSimulation();
		const auto Side = Sim.GetLeftFactionId();
		const int32 Before = Entry.Revision;
		TestTrue(TEXT("撤退只提交一次并立即通知行军结束"), Entry.IssueCommand(Side, EWSFMacroCommandType::SoundRetreat)
			&& Entry.Revision == Before + 1 && Battle->IsBattlePaused()
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Idle
			&& Observer->Statuses.Num() == 1 && Observer->Statuses[0] == EWSFMarchStatus::Idle
			&& Observer->Rejections.IsEmpty());

		TestTrue(TEXT("冷却中仅通知一次拒绝，不改军令、修订号或行军状态"),
			!Entry.IssueCommand(Side, EWSFMacroCommandType::AdvanceAndEngage)
			&& Observer->Rejections.Num() == 1 && Observer->Rejections[0] == Entry.LastMessage
			&& Sim.GetFactionMacroCommand(Side) == EWSFMacroCommandType::SoundRetreat
			&& Entry.Revision == Before + 1 && Observer->Statuses.Num() == 1);
		return !HasAnyErrors();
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
		const auto Session = Entry.GetBattle()->GetSessionRevision();
		const auto Primary = Entry.GetPrimarySquad();
		const auto* Crowd = Entry.GetCrowd();
		const auto Positions = Units.Pos2D;
		const auto Preserved = [&]()
		{
			return Entry.IsReady() && Entry.GetBattle()->GetSessionRevision() == Session
				&& Entry.GetBattle()->IsBattlePaused() && Entry.GetPrimarySquad() == Primary
				&& Entry.GetCrowd() == Crowd && Units.Pos2D == Positions;
		};
		Spawn.Formation = EWSFFormationType::CloseLine;
		TestTrue(TEXT("相同基础槽距的密阵发生重叠"), !Entry.ValidateScenario(Error) && !Entry.RestartScenario({}));
		TestTrue(TEXT("重叠拒绝后旧战局仍可用"), Preserved());
		Spawn.Count = 1;
		Spawn.SetActorLocation(FVector(-1990, 0, 0));
		TestTrue(TEXT("半径越过场地时预检和运行时均拒绝"), !Entry.ValidateScenario(Error) && !Entry.RestartScenario({}));
		TestTrue(TEXT("越界拒绝后保留旧局表现与暂停"), Preserved());
		Spawn.SetActorLocation(FVector(-1900, 0, 0));
		TestTrue(TEXT("移回场内后不再修正落点"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})
			&& Units.Pos2D[0] == FVector2f(-1900, 0));
		return true;
	}

	/** 兵种、人数覆盖只允许调整局内重开的阵心。明确的错误起点和原始剧本仍须严格拒绝。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioRosterSlope, "WarSim.M2.Scenario.RosterSlope", Flags)

	bool FScenarioRosterSlope::RunTest(const FString&)
	{
		FScene Scene;
		auto& Entry = *Scene.Entry;
		auto& Spawn = *Scene.Spawn;
		Spawn.InitialTarget = NAME_None;
		Spawn.Count = 3;
		Spawn.SlotSpacing = 200;
		Spawn.TroopRow = TEXT("Climber");
		auto& Field = Entry.Preset->FieldAsset->Field;
		// y = -200 是横贯全图的六十厘米高差，三人横阵的第一个槽正压在边上。
		for (int32 Y = 0; Y < 10; ++Y)
		{
			for (int32 X = 0; X < Field.GridWidth; ++X)
			{
				Field.Cells[Y * Field.GridWidth + X].BaseHeight = 60;
			}
		}
		FWSFTroopTableRow Row;
		Row.MaxWalkableSlopeDegrees = 45;
		Entry.Preset->TroopTable->AddRow(Spawn.TroopRow, Row);
		Row.MaxWalkableSlopeDegrees = 20;
		const FName Limited(TEXT("Limited"));
		Entry.Preset->TroopTable->AddRow(Limited, Row);
		if (!TestTrue(TEXT("原兵种可跨坡部署"), Entry.RestartScenario({})))
		{
			AddError(Entry.LastMessage);
			return false;
		}
		const auto& Units = Entry.GetBattle()->GetSimulation().GetUnits();
		TestTrue(TEXT("初始位置不作调整"), Units.Pos2D[0] == FVector2f(-800, -200));
		if (!TestTrue(TEXT("换兵后整队在同侧重新落位"), Entry.SetSquadTroop(Entry.GetPrimarySquad(), Limited)))
		{
			AddError(Entry.LastMessage);
			return false;
		}
		const auto Positions = Units.Pos2D;
		TestTrue(TEXT("只平移一格，原始摆放、朝向和间距保持"), Positions.Num() == 3
			&& Positions[0] == FVector2f(-800, -100) && Positions[1] == FVector2f(-800, 100)
			&& Positions[2] == FVector2f(-800, 300) && Spawn.GetActorLocation() == FVector(-800, 0, 0));
		TestTrue(TEXT("相同覆盖重开不累计偏移"), Entry.RestartScenario(Entry.Options) && Units.Pos2D == Positions);
		const auto Kept = Entry.GetPrimarySquad();
		Spawn.SetActorLocation(FVector(-800, -200, 0));
		TestTrue(TEXT("起点自身非法时保留原局"), !Entry.RestartScenario(Entry.Options)
			&& Entry.GetPrimarySquad() == Kept && Units.Pos2D == Positions);
		Spawn.SetActorLocation(FVector(-800, 0, 0));
		Scene.Wall->SetActorLocation(FVector(-800, 0, 0));
		TestTrue(TEXT("同时压墙不能搬迁绕过"), !Entry.RestartScenario(Entry.Options)
			&& Entry.GetPrimarySquad() == Kept && Units.Pos2D == Positions);
		Scene.Wall->SetActorLocation(FVector::ZeroVector);
		Spawn.TroopRow = Limited;
		FString Error;
		TestTrue(TEXT("未覆盖的原始剧本继续拒绝压坡摆放"), !Entry.ValidateScenario(Error)
			&& !Entry.RestartScenario({}) && Entry.GetPrimarySquad() == Kept);
		Spawn.Count = 1;
		FWSFScenarioOptions Larger;
		Larger.PrimarySquadSize = 3;
		TestTrue(TEXT("仅改变编制时也能重开"), Entry.RestartScenario({}) && Entry.RestartScenario(Larger)
			&& Units.Pos2D == Positions);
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

	/** 军团按摆放编号入组。两个兵种各自拥有固定的战术行为，切换表行后自动重新装配。 */
	struct FTacticalScene : FScene
	{
		UWSFGroupDefinition* Group = NewObject<UWSFGroupDefinition>(Entry);
		UWSFBehaviorProfile* Escort = NewObject<UWSFBehaviorProfile>(Entry);
		UWSFBehaviorProfile* Assault = NewObject<UWSFBehaviorProfile>(Entry);
		UWSFFormationProfile* Ring = NewObject<UWSFFormationProfile>(Entry);
		UWSFFormationProfile* Column = NewObject<UWSFFormationProfile>(Entry);
		AWSFSquadSpawner* Opponent = World->SpawnActor<AWSFSquadSpawner>();

		FTacticalScene()
		{
			Spawn->Count = 4;
			Target->SetActorLocation(FVector(-550, 200, 0));
			Opponent->SetActorLocation(FVector(1350, 0, 0));
			Opponent->SquadNumber = 7;
			Opponent->TroopRow = Spawn->TroopRow;
			Opponent->bRightSide = true;

			Escort->SetupEscort();
			Assault->SetupAssault();
			FWSFTroopTableRow Foot;
			Foot.FormationSlotSpacing = 210;
			Foot.BehaviorProfile = Escort;
			Entry->Preset->TroopTable->AddRow(Spawn->TroopRow, Foot);
			FWSFTroopTableRow Mounted;
			Mounted.FormationSlotSpacing = 210;
			Mounted.bIsMountedCavalry = true;
			Mounted.BehaviorProfile = Assault;
			Entry->Preset->TroopTable->AddRow(TEXT("Mounted"), Mounted);

			Column->Layout = EWSFSlotLayout::Column;
			Group->LeaderSquadNumber = Spawn->SquadNumber;
			Group->LeaderMember = 0;
			auto& Member = Group->Squads.AddDefaulted_GetRef();
			Member.SquadNumber = Spawn->SquadNumber;
			Member.Formation = Ring;
			Entry->Preset->Groups = { Group };
			Entry->Preset->FormationChoices = { Ring, Column };
		}
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioTacticalValidation, "WarSim.M2.Scenario.TacticalValidation", Flags)

	bool FScenarioTacticalValidation::RunTest(const FString&)
	{
		FTacticalScene Scene;
		auto& Entry = *Scene.Entry;
		FString Error;
		if (!TestTrue(TEXT("剧本编组直接生效"), Entry.ValidateScenario(Error) && Entry.RestartScenario({})))
		{
			AddError(Error.IsEmpty() ? Entry.LastMessage : Error);
			return false;
		}
		const auto Initial = Entry.GetPrimarySquad();
		TestTrue(TEXT("不入组的对手保留普通战斗规则"), Entry.GetSquadByNumber(7).IsValid()
			&& Entry.GetBehaviorProfile(Initial) == Scene.Escort && !Entry.GetFormationProfile(Entry.GetSquadByNumber(7)));
		Scene.Group->LeaderMember = Scene.Spawn->Count;
		TestTrue(TEXT("编制外领袖在重开前即报告，保留旧局"), !Entry.ValidateScenario(Error)
			&& !Entry.RestartScenario({}) && Entry.GetPrimarySquad() == Initial && Entry.IsReady());
		Scene.Group->LeaderMember = 0;
		Entry.Preset->Groups.Add(DuplicateObject<UWSFGroupDefinition>(Scene.Group, &Entry));
		TestTrue(TEXT("同一军团不得跨组复用"), !Entry.Preset->ValidatePreset(Error) && Error.Contains(TEXT("多个编组")));
		Entry.Preset->Groups.Pop();
		Entry.Preset->FormationChoices.Add(Scene.Ring);
		TestTrue(TEXT("候选去重并报告数组下标"), !Entry.Preset->ValidatePreset(Error) && Error.Contains(TEXT("FormationChoices[2]")));
		Entry.Preset->FormationChoices.Pop();
		Scene.Column->RowSpacing = 0;
		TestFalse(TEXT("尚未采用的阵型也须合法"), Entry.ValidateScenario(Error));
		Scene.Column->RowSpacing = 210;
		Scene.Spawn->InitialTarget = TEXT("Missing");
		TestTrue(TEXT("缺少初始目标不影响原局"), !Entry.ValidateScenario(Error)
			&& !Entry.RestartScenario({}) && Entry.GetPrimarySquad() == Initial);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioTroopBehavior, "WarSim.M2.Scenario.TroopBehavior", Flags)

	bool FScenarioTroopBehavior::RunTest(const FString&)
	{
		FTacticalScene Scene;
		auto& Entry = *Scene.Entry;
		FWSFScenarioOptions Options;
		Options.CollisionRadius = 88;
		Options.GateWidth = 130;
		if (!TestTrue(TEXT("窄门和大半径允许编组部署"), Entry.RestartScenario(Options)))
		{
			AddError(Entry.LastMessage);
			return false;
		}
		const auto Initial = Entry.GetPrimarySquad();
		Options.TroopRow = TEXT("Mounted");
		auto* Table = Entry.Preset->TroopTable.Get();
		const auto Mounted = *Table->FindRow<FWSFTroopTableRow>(Options.TroopRow, TEXT("TroopBehavior"));
		FString Error;
		auto Invalid = Mounted;
		Invalid.BehaviorProfile = nullptr;
		Table->AddRow(Options.TroopRow, Invalid);
		TestTrue(TEXT("入组候选缺少行为时预检和换兵种均拒绝"), !Entry.ValidateScenario(Error)
			&& Error.Contains(TEXT("Mounted.BehaviorProfile")) && !Entry.RestartScenario(Options)
			&& Entry.GetPrimarySquad() == Initial && Entry.GetBehaviorProfile(Initial) == Scene.Escort);
		Invalid = Mounted;
		Invalid.bOverrideCapabilities = true;
		Invalid.Capabilities.AddTag(WSFTags::Capability::Melee);
		Table->AddRow(Options.TroopRow, Invalid);
		TestTrue(TEXT("坐骑不能替代显式撤去的冲锋能力"), !Entry.Preset->ValidatePreset(Error)
			&& Error.Contains(TEXT("Mounted.BehaviorProfile")) && !Entry.RestartScenario(Options)
			&& Entry.GetPrimarySquad() == Initial);
		Table->AddRow(Options.TroopRow, Mounted);
		TestTrue(TEXT("换兵种时随表行重新绑定行为，阵型独立"), Entry.RestartScenario(Options)
			&& Entry.GetBehaviorProfile(Entry.GetPrimarySquad()) == Scene.Assault
			&& Entry.GetFormationProfile(Entry.GetPrimarySquad()) == Scene.Ring && !Entry.GetBehaviorProfile(Initial));

		// 同一行先供较小编号的非编组军团使用，不能令后续入组军团漏检缺失引用。
		Scene.Group->LeaderSquadNumber = Scene.Group->Squads[0].SquadNumber = Scene.Opponent->SquadNumber;
		Table->AddRow(Scene.Spawn->TroopRow, FWSFTroopTableRow());
		TestTrue(TEXT("同一行用于普通和编组军团时仍要求行为"), !Entry.RestartScenario({})
			&& Entry.LastMessage.Contains(TEXT("Column.BehaviorProfile")));
		Entry.Preset->Groups.Reset();
		TestTrue(TEXT("移除编组后允许不配置行为"), Entry.RestartScenario({}) && !Entry.GetFormationProfile(Entry.GetPrimarySquad()));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioAutomaticContact, "WarSim.M2.Scenario.AutomaticContact", Flags)

	bool FScenarioAutomaticContact::RunTest(const FString&)
	{
		FTacticalScene Scene;
		auto& Entry = *Scene.Entry;
		Scene.Opponent->SetActorLocation(FVector(-1500, 0, 0));
		Entry.Preset->TacticalContactDistance = 1000;
		TestTrue(TEXT("配置接敌距离后开局即行进"), Entry.RestartScenario({}) && !Entry.GetBattle()->IsBattlePaused());
		TestTrue(TEXT("主军团实际接敌后自动进入交战，单步仍保持暂停"), Entry.StepOnce()
			&& Entry.GetBattle()->GetSimulation().GetPhase() == EWSFBattlePhase::CombatActive && Entry.GetBattle()->IsBattlePaused());
		Entry.Preset->Groups.Reset();
		TestTrue(TEXT("无编组时保持普通布阵暂停和手动开战"), Entry.RestartScenario({}) && Entry.GetBattle()->IsBattlePaused()
			&& Entry.StepOnce() && Entry.GetBattle()->GetSimulation().GetPhase() == EWSFBattlePhase::PreBattleDeployment);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioTacticalControl, "WarSim.M2.Scenario.TacticalControl", Flags)

	bool FScenarioTacticalControl::RunTest(const FString&)
	{
		FTacticalScene Scene;
		auto& Entry = *Scene.Entry;
		auto* Observer = NewObject<UWSFScenarioTestObserver>(&Entry);
		Observer->Listen(Entry);
		if (!TestTrue(TEXT("战术编组部署"), Entry.RestartScenario({})))
		{
			AddError(Entry.LastMessage);
			return false;
		}
		const auto Squad = Entry.GetPrimarySquad();
		FWSFTacticalStatus Status;
		TestTrue(TEXT("剧本摆放决定对手和行军目标"), Entry.GetSquadByNumber(7).IsValid()
			&& Entry.GetMarchProgress(Squad).Goal == FVector2D(-550, 200));
		TestTrue(TEXT("以初始编制内成员为领袖"), Entry.GetTacticalStatus(Squad, 0, Status) && Status.bLeaderSelf
			&& Entry.GetBehaviorProfile(Squad) == Scene.Escort && Entry.GetFormationProfile(Squad) == Scene.Ring);
		TestTrue(TEXT("暂停下解除并更换领袖"), Entry.SetLeader(Squad, INDEX_NONE)
			&& Entry.GetTacticalStatus(Squad, 1, Status) && Status.Leader == EWSFLeaderState::Unassigned
			&& Entry.SetLeader(Squad, 2) && Entry.GetTacticalStatus(Squad, 2, Status) && Status.bLeaderSelf);
		TestTrue(TEXT("无效成员与非候选资产不生效"), !Entry.SetLeader(Squad, 99) && !Entry.SetHeroLeader(Squad, FWSFHeroId(17))
			&& !Entry.SetFormationProfile(Squad, NewObject<UWSFFormationProfile>()));
		TestTrue(TEXT("调整阵型时保持兵种原有行为"), Entry.SetFormationProfile(Squad, Scene.Column)
			&& Entry.GetBehaviorProfile(Squad) == Scene.Escort
			&& Entry.GetFormationProfile(Squad) == Scene.Column && Entry.GetTroopName() == Scene.Spawn->TroopRow);
		const FGameplayTag Shield = WSFTags::Capability::Shield;
		TestTrue(TEXT("临时能力只授予指定成员，封禁和撤销独立"), !Entry.IsCapabilityEnabled(Squad, 1, Shield)
			&& Entry.ChangeCapability(Squad, 1, Shield, EWSFCapabilityChange::Grant)
			&& Entry.IsCapabilityEnabled(Squad, 1, Shield) && !Entry.IsCapabilityEnabled(Squad, 0, Shield)
			&& Entry.ChangeCapability(Squad, 1, Shield, EWSFCapabilityChange::Disable)
			&& Entry.HasCapability(Squad, 1, Shield) && !Entry.IsCapabilityEnabled(Squad, 1, Shield)
			&& Entry.ChangeCapability(Squad, 1, Shield, EWSFCapabilityChange::Enable)
			&& Entry.ChangeCapability(Squad, 1, Shield, EWSFCapabilityChange::Revoke)
			&& !Entry.IsCapabilityEnabled(Squad, 1, Shield));
		TestTrue(TEXT("只为成功指令派发一次事件"), Observer->Tactics.Num() == 7
			&& Observer->Tactics[2] == EWSFScenarioTacticChange::Formation && Observer->Leaders.Num() == 2
			&& Observer->Leaders[0] == EWSFLeaderState::Unassigned && Observer->Leaders[1] == EWSFLeaderState::Active);
		TestTrue(TEXT("开战解除暂停并清空行军，重复开战失败"), Entry.BeginCombat() && !Entry.GetBattle()->IsBattlePaused()
			&& Entry.GetMarchProgress(Squad).Status == EWSFMarchStatus::Idle && !Entry.BeginCombat() && Entry.StepOnce()
			&& Entry.GetBehaviorProfile(Squad) == Scene.Escort);
		TestTrue(TEXT("重开恢复原始配置，旧军团句柄不能改写新局"), Entry.RestartScenario({})
			&& !Entry.SetLeader(Squad, 1) && !Entry.GetTacticalStatus(Squad, 0, Status)
			&& !Entry.ChangeCapability(Squad, 1, Shield, EWSFCapabilityChange::Grant)
			&& Entry.GetBehaviorProfile(Entry.GetPrimarySquad()) == Scene.Escort);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FScenarioBlueprintSurface, "WarSim.M2.Scenario.Blueprint", Flags)

	bool FScenarioBlueprintSurface::RunTest(const FString&)
	{
		const UClass* Type = AWSFBattleScenario::StaticClass();
		for (const FName Name : { FName(TEXT("RestartScenario")), FName(TEXT("RequestMarch")), FName(TEXT("SetGateClosed")),
			FName(TEXT("GetMarchProgress")), FName(TEXT("StepOnce")), FName(TEXT("StopScenario")),
			FName(TEXT("GetActivePreset")), FName(TEXT("GetSquadByNumber")), FName(TEXT("BeginCombat")),
			FName(TEXT("SetLeader")), FName(TEXT("SetHeroLeader")), FName(TEXT("SetFormationProfile")),
			FName(TEXT("ChangeCapability")), FName(TEXT("HasCapability")), FName(TEXT("IsCapabilityEnabled")), FName(TEXT("GetTacticalStatus")),
			FName(TEXT("GetBehaviorProfile")), FName(TEXT("GetFormationProfile")) })
		{
			const auto* Function = Type->FindFunctionByName(Name);
			TestTrue(*Name.ToString(), Function && Function->HasAnyFunctionFlags(FUNC_BlueprintCallable));
		}
		for (const FName Name : { FName(TEXT("OnReady")), FName(TEXT("OnRejected")), FName(TEXT("OnGateChanged")),
			FName(TEXT("OnMarchChanged")), FName(TEXT("OnFinished")), FName(TEXT("OnTacticsChanged")),
			FName(TEXT("OnLeaderStateChanged")) })
		{
			const auto* Delegate = FindFProperty<FMulticastDelegateProperty>(Type, Name);
			TestTrue(*Name.ToString(), Delegate && Delegate->HasAnyPropertyFlags(CPF_BlueprintAssignable));
		}
		return true;
	}
}

#endif

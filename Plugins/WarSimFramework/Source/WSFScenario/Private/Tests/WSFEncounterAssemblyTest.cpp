// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "AI/WSFBattleAIDirector.h"
#include "Battle/WSFScenarioPlan.h"
#include "Campaign/WSFCampaignScenario.h"
#include "Campaign/WSFEncounterRoster.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/InputComponent.h"
#include "Engine/DataTable.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"
#include "Materials/Material.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFCampaignSimulation.h"

/** 无关卡的战略遭遇装配。以实际兵种表、玩家阵营和战略句柄验证战术输入及战报回写。 */
namespace WSFEncounterAssemblyTests
{
	constexpr auto Flags = EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ProductFilter;

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterTroopSource, "WarSim.M2.Scenario.EncounterTroopSource", Flags)

	bool FEncounterTroopSource::RunTest(const FString&)
	{
		FWSFScenarioPlan Plan;
		auto* Preset = NewObject<UWSFBattleScenarioAsset>();
		Plan.Retain(Preset);
		Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
		Preset->FieldAsset->Field.Initialize(32, 16, 100, FVector2f(-1600, -800));
		Preset->bAllowFallbackVisuals = true;
		const FName RowName(TEXT("Line"));
		Plan.Context.ParticipatingSquads.Add({FWSFSquadId(3), FWSFFactionId(8), RowName, 4});
		auto* TableA = NewObject<UDataTable>(Preset);
		TableA->RowStruct = FWSFTroopTableRow::StaticStruct();
		TableA->AddRow(RowName, FWSFTroopTableRow());
		Preset->TroopTable = TableA;
		auto* TableB = NewObject<UDataTable>(Preset);
		TableB->RowStruct = FWSFTroopTableRow::StaticStruct();

		FString Error;
		TestFalse(TEXT("未提供遭遇表时拒绝借用预设表"), Plan.ResolveEncounterTroops(nullptr, Preset, Error));
		TestTrue(TEXT("遭遇空表缺行时定位到该表"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()) && Error.Contains(RowName.ToString()));
		FWSFTroopTableRow Row;
		Row.CollisionRadius = 25.0f;
		TableB->AddRow(RowName, Row);
		TestTrue(TEXT("同名兵种只用遭遇表中的行"), Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Plan.Troops.FindChecked(RowName).CollisionRadius == 25.0f);

		Preset->bAllowFallbackVisuals = false;
		TestTrue(TEXT("预设要求正式表现时错误指向实际遭遇表"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()) && Error.Contains(TEXT("Line.VisualAsset")));
		Preset->TroopTable = nullptr;
		TestTrue(TEXT("预设表为空仍能报告表现错误"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()));
		Preset->bAllowFallbackVisuals = true;
		TestTrue(TEXT("预设无需重复提供战略兵种表"), Plan.ResolveEncounterTroops(TableB, Preset, Error));
		// 取大于战场宽度的半径，避免导表规范化最小半径后掩盖本应失败的地表兼容性检查。
		Row.CollisionRadius = 5000.0f;
		TableB->AddRow(TEXT("Invalid"), Row);
		Plan.Context.ParticipatingSquads.Add({FWSFSquadId(4), FWSFFactionId(9), TEXT("Invalid"), 2});
		TestTrue(TEXT("后一支军团非法时保留上次成功解析的名单"), !Plan.ResolveEncounterTroops(TableB, Preset, Error)
			&& Error.StartsWith(TableB->GetPathName()) && Error.Contains(TEXT("Invalid.CollisionRadius"))
			&& Plan.Troops.Num() == 1 && Plan.Troops.Contains(RowName));
		return true;
	}

	/** 只记录仿真实际调用的指挥阵营，避免依赖默认策略本步是否恰好发令。 */
	struct FOrderProbe final : IWSFBattleAIDirector
	{
		FWSFFactionId Controlled;
		virtual void EvaluateAndIssueOrders(FWSFBattleSimulation&, FWSFFactionId Faction, float) override
		{
			Controlled = Faction;
		}
	};

	static FWSFCampaignState MakeEncounter(FWSFArmyId PlayerArmy, FWSFArmyId EnemyArmy,
		FWSFFactionId Player, FWSFFactionId Enemy)
	{
		FWSFCampaignState State;
		State.Clock.PhaseOfDay = 0;
		FWSFGraphNode Node;
		Node.NodeId = FWSFGraphNodeId(1);
		Node.OwnerGroupId = Player.Value;
		State.Graph.AddOrUpdateNode(Node);
		auto& City = State.Cities.AddDefaulted_GetRef();
		City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
		City.Grid.Initialize(4, 4);
		for (const bool bPlayer : {true, false})
		{
			auto& Army = State.Armies.AddDefaulted_GetRef();
			Army.Id = bPlayer ? PlayerArmy : EnemyArmy;
			Army.Faction = bPlayer ? Player : Enemy;
			Army.Station = City.Id;
			Army.TroopRow = bPlayer ? TEXT("Home") : TEXT("Away");
			Army.Soldiers = bPlayer ? 8 : 5;
			auto& Hero = Army.Heroes.AddDefaulted_GetRef();
			Hero.HeroId = FWSFHeroId(bPlayer ? 20 : 30, 4);
			Hero.FactionId = Army.Faction;
			Hero.HeroRowName = TEXT("Leader");
		}
		return State;
	}

	/** 刻意不提供预设兵种表，避免用完整剧本校验替代战略场地校验。 */
	static UWSFBattleScenarioAsset* MakeFieldPreset()
	{
		auto* Preset = NewObject<UWSFBattleScenarioAsset>();
		Preset->FieldAsset = NewObject<UWSFBattleFieldAsset>(Preset);
		Preset->FieldAsset->Field.Initialize(40, 24, 100, FVector2f(-2000, -1200));
		Preset->FieldAsset->Palette.Add(NewObject<UWSFTerrainProfile>(Preset));
		Preset->bAllowFallbackVisuals = true;
		Preset->Environment.FixedTimeOfDayNormalized = 0.5f;
		Preset->Environment.WindDirection = FVector2f(0, -1);
		Preset->Environment.WindStrength = 0.75f;
		Preset->Rules = NewObject<UWSFBattleRuleConfig>(Preset);
		Preset->Rules->MaxBattleDurationSeconds = 53.0f;
		Preset->RandomSeed = 654;
		return Preset;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterFieldInputs, "WarSim.M2.Scenario.EncounterFieldInputs", Flags)

	bool FEncounterFieldInputs::RunTest(const FString&)
	{
		const FWSFFactionId Player(8, 4);
		FWSFCampaignSimulation Campaign;
		FWSFScenarioPlan Plan;
		FWSFEncounterRoster Roster;
		auto& Context = Plan.Context;
		if (!TestTrue(TEXT("准备带随军武将的战略交接"),
			Campaign.Initialize(MakeEncounter(FWSFArmyId(7, 6), FWSFArmyId(1, 2), Player, FWSFFactionId(3, 2)))
			&& Campaign.PrepareBattle(Context) && Roster.Expand(Context, {}, Player)))
		{
			return false;
		}

		const int32 CampaignSeed = Context.RandomSeed;
		const float CampaignTime = Context.Environment.FixedTimeOfDayNormalized;
		auto* Preset = MakeFieldPreset();
		Plan.Retain(Preset);
		Preset->HeroTable = NewObject<UDataTable>(Preset);
		Preset->HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
		Preset->HeroTable->AddRow(TEXT("Leader"), FWSFHeroTableRow());
		Preset->Heroes.AddDefaulted_GetRef().HeroRowName = TEXT("NotInCampaign");
		FString Error;
		auto& Region = Preset->WaterRegions.AddDefaulted_GetRef();
		Region.First = FIntPoint(2, 3);
		Region.Last = FIntPoint(40, 4);
		Region.Depth = 120;
		TestTrue(TEXT("战略入口拒绝越界水区"), !Plan.PrepareEncounterField(Preset, Error) && Error.Contains(TEXT("水区")));
		Region.Last.X = 4;
		Region.Depth = -1;
		TestFalse(TEXT("负水深不能截断为干地"), Plan.PrepareEncounterField(Preset, Error));
		Region.Depth = 0;
		Region.DamGate = TEXT("NoSuchGate");
		TestTrue(TEXT("战略入口无对应的门时拒绝坝口并报告标识"),
			!Plan.PrepareEncounterField(Preset, Error) && Error.Contains(TEXT("NoSuchGate")));
		Region.DamGate = NAME_None;
		Region.Depth = 120;
		if (!TestTrue(TEXT("场地不要求预设的参战名单或兵种表"),
			Plan.PrepareEncounterField(Preset, Error) && Plan.ResolveHeroes(Preset, Error)))
		{
			AddError(Error);
			return false;
		}
		TestTrue(TEXT("保留战略种子、时辰和两军身份"),
			Context.RandomSeed == CampaignSeed && Context.Environment.FixedTimeOfDayNormalized == CampaignTime
			&& Context.LeftSideFactionId == Player && Context.RightSideFactionId == FWSFFactionId(3, 2));
		TestTrue(TEXT("仅解析实际随军武将"), Context.ParticipatingHeroes.Num() == 2
			&& Context.ParticipatingHeroes[0].HeroId == FWSFHeroId(20, 4)
			&& Plan.Heroes.Num() == 1 && Plan.Heroes.Contains(TEXT("Leader")));
		TestTrue(TEXT("严格核对展开后的军团，保留世代且不添加预设行军命令"),
			Context.bStrictDeployment && Plan.Deployments.Num() == 2
			&& Plan.Deployments[0].Squad == FWSFSquadId(7, 6) && !Plan.Deployments[0].Goal
			&& Plan.Deployments[1].Squad == FWSFSquadId(1, 2) && !Plan.Deployments[1].Goal);
		return true;
	}

	/** 每个用例独占一个临时世界。确认、取消和重试都经战略场景的正式输入绑定。 */
	struct FEncounterWorld
	{
		UWorld* World = UWorld::CreateWorld(EWorldType::Game, false);
		AWSFCampaignScenario* Entry = nullptr;
		UWSFBattleWorldSubsystem* Battle = nullptr;
		UInputComponent* Input = nullptr;
		TStrongObjectPtr<UWSFBattleScenarioAsset> Preset{MakeFieldPreset()};
		TStrongObjectPtr<UDataTable> Table{NewObject<UDataTable>()};

		~FEncounterWorld()
		{
			GEngine->DestroyWorldContext(World);
			World->DestroyWorld(false);
		}

		bool Initialize(int32 SoldiersPerSide, bool bWithHeroes = false)
		{
			GEngine->CreateNewWorldContext(EWorldType::Game).SetCurrentWorld(World);
			Entry = World->SpawnActor<AWSFCampaignScenario>();
			auto* Controller = World->SpawnActor<APlayerController>();
			Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
			const FWSFFactionId Player(8, 4);
			auto State = MakeEncounter(FWSFArmyId(7, 6), FWSFArmyId(1, 2), Player, FWSFFactionId(3, 2));
			for (auto& Army : State.Armies)
			{
				if (!bWithHeroes)
				{
					Army.Heroes.Reset();
				}
				Army.Soldiers = SoldiersPerSide;
			}
			if (bWithHeroes)
			{
				Preset->HeroTable = NewObject<UDataTable>(Preset.Get());
				Preset->HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
				Preset->HeroTable->AddRow(TEXT("Leader"), FWSFHeroTableRow());
			}
			if (!Entry || !Controller || !Battle || !Entry->InitializeCampaign(MoveTemp(State), Player)
				|| !Entry->GetSimulation().HasEncounter())
			{
				return false;
			}
			Controller->Possess(Entry);
			Input = NewObject<UInputComponent>(Entry);
			Entry->SetupPlayerInputComponent(Input);
			Entry->Settings.EncounterPreset = Preset.Get();
			Table->RowStruct = FWSFTroopTableRow::StaticStruct();
			Table->AddRow(TEXT("Home"), FWSFTroopTableRow());
			Table->AddRow(TEXT("Away"), FWSFTroopTableRow());
			Entry->Settings.EncounterTroops = Table.Get();
			return true;
		}

		bool Press(FKey Key) const
		{
			for (const FInputKeyBinding& Binding : Input->KeyBindings)
			{
				if (Binding.Chord.Key == Key && Binding.KeyEvent == IE_Pressed)
				{
					Binding.KeyDelegate.Execute(Key);
					return true;
				}
			}
			return false;
		}
	};

	/** 战略入口和战术场景共用场地外观，取消后换用默认平原不能继承上一局材质。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterGroundAppearance, "WarSim.M2.Scenario.EncounterGroundAppearance", Flags)

	bool FEncounterGroundAppearance::RunTest(const FString&)
	{
		FEncounterWorld Fixture;
		if (!TestTrue(TEXT("准备无随军武将的遭遇"), Fixture.Initialize(1)))
		{
			return false;
		}
		auto* Material = UMaterial::GetDefaultMaterial(MD_Surface);
		Fixture.Preset->FieldAsset->GroundMaterial = Material;
		auto UsesMaterial = [&Fixture](UMaterialInterface* Expected)
		{
			TActorIterator<AWSFDynamicBattleTerrainActor> It(Fixture.World);
			return It && Expected && It->GetGroundMeshComponent()->GetMaterial(0) == Expected;
		};
		TestTrue(TEXT("战略预设材质在部署时生效"), Fixture.Press(EKeys::Enter) && UsesMaterial(Material));
		TestTrue(TEXT("取消遭遇移除动态地面"), Fixture.Press(EKeys::End) && !UsesMaterial(Material));
		Fixture.Entry->Settings.EncounterPreset.Reset();
		auto* DefaultMaterial = GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent()->GetMaterial(0);
		TestTrue(TEXT("换为默认平原使用默认材质"), Fixture.Press(EKeys::Enter)
			&& Material != DefaultMaterial && UsesMaterial(DefaultMaterial));
		Fixture.Press(EKeys::End);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterStageTerrain, "WarSim.M2.Scenario.EncounterStageTerrain", Flags)

	bool FEncounterStageTerrain::RunTest(const FString&)
	{
		FEncounterWorld Fixture;
		if (!TestTrue(TEXT("准备独立遭遇舞台"), Fixture.Initialize(1))) { return false; }
		Fixture.Entry->Settings.bEncounterStage = true;
		auto* Placed = Fixture.World->SpawnActor<AWSFTerrainActor>();
		auto* Field = Placed->AdoptFieldTemplate(*Fixture.Preset->FieldAsset);
		if (!TestNotNull(TEXT("舞台关卡有自己的地形"), Field)) { return false; }
		Field->Field.Initialize(48, 32, 100.f, FVector2f(-2400.f, -1600.f));
		Field->Field.GetCellMutable(9, 9).BaseHeight = 17.f;
		auto* Other = Fixture.World->SpawnActor<AWSFTerrainActor>();
		TestTrue(TEXT("关卡有两个地形时保留遭遇，不退回预设"), Fixture.Press(EKeys::Enter)
			&& !Fixture.Battle->IsBattleActive() && Fixture.Entry->GetSimulation().HasEncounter());
		Other->Destroy();
		if (!TestTrue(TEXT("独立舞台采用本关卡坐标和高度"), Fixture.Press(EKeys::Enter)
			&& Fixture.Battle->IsBattleActive()
			&& Fixture.Battle->GetSimulation().GetBattleField().GridWidth == 48
			&& Fixture.Battle->GetSimulation().GetBattleField().GetCell(9, 9).BaseHeight == 17.f
			&& Fixture.Preset->FieldAsset->Field.GridWidth == 40)) { return false; }
		if (!TestTrue(TEXT("结束后关卡仍持有原地形"), Fixture.Press(EKeys::End)
			&& !Fixture.Battle->IsBattleActive() && Placed->FieldAsset == Field && Placed->OwnsField())) { return false; }
		Fixture.Entry->Settings.bEncounterStage = false;
		return TestTrue(TEXT("同世界野战也优先读取入口关卡内嵌地形"), Fixture.Press(EKeys::Enter)
			&& Fixture.Battle->IsBattleActive()
			&& Fixture.Battle->GetSimulation().GetBattleField().GetCell(9, 9).BaseHeight == 17.f
			&& Fixture.Press(EKeys::End) && !Fixture.Battle->IsBattleActive());
	}

	/** 旧版同世界战略背景使用外部引用，装配中断、取消及外部关闭都必须归还原显示。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterPlacedTerrain, "WarSim.M2.Scenario.EncounterPlacedTerrain", Flags)

	bool FEncounterPlacedTerrain::RunTest(const FString&)
	{
		FEncounterWorld Fixture;
		if (!TestTrue(TEXT("准备战略遭遇"), Fixture.Initialize(1))) { return false; }
		auto* Battle = Fixture.Battle;
		auto* Field = NewObject<UWSFBattleFieldAsset>(Fixture.Preset.Get());
		Field->Field.Initialize(7, 5, 100.f, FVector2f(-350.f, -250.f));
		Field->Palette.Add(NewObject<UWSFTerrainProfile>(Field));
		auto Place = [&Fixture, Field]()
		{
			auto* Actor = Fixture.World->SpawnActor<AWSFTerrainActor>();
			Actor->SetFieldAsset(Field);
			Actor->DispatchBeginPlay();
			return Actor;
		};
		auto GroundCount = [&Fixture]()
		{
			int32 Count = 0;
			// 静态显示可以随流送恢复多份，战时则只有本局宿主保留地表组件。
			for (TActorIterator<AActor> It(Fixture.World); It; ++It)
			{
				TInlineComponentArray<UWSFTerrainSurfaceComponent*> Components(*It);
				Count += Components.Num();
			}
			return Count;
		};
		auto* Placed = Place();
		if (!TestTrue(TEXT("遭遇前只显示关卡地面"), Placed->GetTerrainSurfaceComponent() && GroundCount() == 1)) { return false; }

		// 首次通知发生在动态网格生成之前。此时流入的地形也应等待本次接管完成或撤销。
		AWSFTerrainActor* Late = nullptr;
		bool bSuppressed = false;
		const auto Abort = Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
		{
			if (Phase != EWSFBattlePhase::PreBattleDeployment) { return; }
			Late = Place();
			bSuppressed = !Placed->GetTerrainSurfaceComponent() && !Late->GetTerrainSurfaceComponent() && GroundCount() == 0;
			Battle->EndBattleSession();
		});
		Fixture.Press(EKeys::Enter);
		Battle->OnBattlePhaseChanged.Remove(Abort);
		if (!TestTrue(TEXT("首次通知中止后归还全部静态地面"), bSuppressed && !Battle->IsBattleActive()
			&& Placed->GetTerrainSurfaceComponent() && Late && Late->GetTerrainSurfaceComponent() && GroundCount() == 2)) { return false; }
		Late->Destroy();

		if (!TestTrue(TEXT("重试后只保留遭遇预设地面"), Fixture.Press(EKeys::Enter) && Battle->IsBattleActive()
			&& !Placed->GetTerrainSurfaceComponent() && GroundCount() == 1
			&& Battle->GetSimulation().GetBattleField().GridWidth == 40)) { return false; }
		Late = Place();
		TestTrue(TEXT("战中载入的地形不遮挡战局"), !Late->GetTerrainSurfaceComponent() && GroundCount() == 1);
		TestTrue(TEXT("主动取消恢复原场地及战中载入的地面"), Fixture.Press(EKeys::End) && !Battle->IsBattleActive()
			&& Placed->FieldAsset == Field && Placed->GetTerrainSurfaceComponent() && Late->GetTerrainSurfaceComponent() && GroundCount() == 2);

		// 旧调用栈返回时新局已经完成接管，旧局的失败清理不能提前恢复静态显示。
		TestTrue(TEXT("同关卡多个正式地形时拒绝重开"), Fixture.Press(EKeys::Enter)
			&& !Battle->IsBattleActive() && Fixture.Entry->GetSimulation().HasEncounter());
		Late->Destroy();
		Fixture.Entry->Settings.EncounterPreset.Reset();
		bool bRetried = false;
		const auto Replace = Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
		{
			if (Phase != EWSFBattlePhase::PreBattleDeployment || bRetried) { return; }
			bRetried = true;
			Battle->EndBattleSession();
			Fixture.Press(EKeys::Enter);
		});
		Fixture.Press(EKeys::Enter);
		Battle->OnBattlePhaseChanged.Remove(Replace);
		TestTrue(TEXT("回调重开默认平原后仍由新局独占地面"), bRetried && Battle->IsBattleActive()
			&& Battle->GetSimulation().GetBattleField().GridWidth == 48 && GroundCount() == 1
			&& !Placed->GetTerrainSurfaceComponent());
		Late = Place();
		Battle->EndBattleSession();
		TestTrue(TEXT("外部结束战局也恢复显示并保留遭遇"), Fixture.Entry->GetSimulation().HasEncounter()
			&& !Fixture.Entry->HasDynamicTerrain() && !Fixture.Entry->IsHidden() && Field->Field.GridWidth == 7
			&& Placed->GetTerrainSurfaceComponent() && Late->GetTerrainSurfaceComponent() && GroundCount() == 2);
		return true;
	}

	/** 入口或控制器可能在第一次布阵通知中离开。此时尚未登记战报，不能留下暂停的战局或隐藏原场地。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterEntryLifetime, "WarSim.M2.Scenario.EncounterEntryLifetime", Flags)

	bool FEncounterEntryLifetime::RunTest(const FString&)
	{
		for (bool bDestroy : {false, true})
		{
			FEncounterWorld Fixture;
			if (!TestTrue(TEXT("准备入口生命周期测试"), Fixture.Initialize(1))) { return false; }
			auto* Placed = Fixture.World->SpawnActor<AWSFTerrainActor>();
			Placed->SetFieldAsset(Fixture.Preset->FieldAsset);
			Placed->DispatchBeginPlay();
			auto* Entry = Fixture.Entry;
			auto* Battle = Fixture.Battle;
			auto* Controller = CastChecked<APlayerController>(Entry->GetController());
			bool bNotified = false;
			const auto Ticket = Battle->OnBattlePhaseChanged.AddLambda([&](EWSFBattlePhase Phase)
			{
				if (Phase != EWSFBattlePhase::PreBattleDeployment) { return; }
				bNotified = Entry->HasDynamicTerrain() && !Placed->GetTerrainSurfaceComponent();
				if (bDestroy) { Entry->Destroy(); }
				else { Controller->UnPossess(); }
			});
			Fixture.Press(EKeys::Enter);
			Battle->OnBattlePhaseChanged.Remove(Ticket);
			if (!TestTrue(TEXT("销毁入口或失去控制器时释放本局并恢复关卡地面"),
				bNotified && !Battle->IsBattleActive() && Placed->GetTerrainSurfaceComponent()
				&& !TActorIterator<AWSFBattleCrowdRendererActor>(Fixture.World))) { return false; }
			if (!bDestroy)
			{
				Controller->Possess(Entry);
				TestTrue(TEXT("重新接管后仍能从原遭遇入战并取消"), Entry->GetSimulation().HasEncounter()
					&& Fixture.Press(EKeys::Enter) && Battle->IsBattleActive() && Fixture.Press(EKeys::End)
					&& !Battle->IsBattleActive());
			}
		}
		return true;
	}

	/** 通过战略入口的真实绑定确认和取消，覆盖预检之后、首次阶段通知之前的部署回调。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterFieldSession, "WarSim.M2.Scenario.EncounterFieldSession", Flags)

	bool FEncounterFieldSession::RunTest(const FString&)
	{
		FEncounterWorld Fixture;
		if (!TestTrue(TEXT("临时世界中的战略入口已接敌"), Fixture.Initialize(1)))
		{
			return false;
		}
		auto* Entry = Fixture.Entry;
		auto* Battle = Fixture.Battle;
		auto* Preset = Fixture.Preset.Get();
		auto Press = [&Fixture](FKey Key) { return Fixture.Press(Key); };
		const auto& Campaign = Entry->GetSimulation();
		const auto Serial = Campaign.GetState().Encounter.Serial;
		const auto Revision = Battle->GetSessionRevision();
		int32 Notifications = 0;
		const auto Listener = Battle->OnBattlePhaseChanged.AddLambda([&Notifications](EWSFBattlePhase)
		{
			++Notifications;
		});
		ON_SCOPE_EXIT
		{
			Battle->OnBattlePhaseChanged.Remove(Listener);
		};

		// 深水完全覆盖左军阵心。水区自身合法，必须由绑定实际兵种后的出生净空校验拒绝。
		auto& Pool = Preset->WaterRegions.AddDefaulted_GetRef();
		Pool.First = FIntPoint(12, 10);
		Pool.Last = FIntPoint(16, 14);
		Pool.Depth = 180;
		AddExpectedMessage(TEXT("遭遇部署失败"), ELogVerbosity::Warning);
		if (!TestTrue(TEXT("拒绝部署时不发布会话、不发送阶段通知"), Press(EKeys::Enter)
			&& !Battle->IsBattleActive() && Battle->GetSessionRevision() == Revision && Notifications == 0
			&& Battle->GetSimulation().GetSquads().IsEmpty()))
		{
			return false;
		}
		TestTrue(TEXT("部署失败仍等待原遭遇，未扣减战略兵力"), Campaign.HasEncounter()
			&& Campaign.GetState().Encounter.Serial == Serial && Campaign.GetState().Armies[0].Soldiers == 1);

		Pool.First = FIntPoint(2, 3);
		Pool.Last = FIntPoint(4, 4);
		if (!TestTrue(TEXT("移开水区后同一遭遇可以重试"), Press(EKeys::Enter) && Battle->IsBattleActive()
			&& Battle->GetSessionRevision() == Revision + 1 && Notifications == 1))
		{
			return false;
		}
		const auto& Sim = Battle->GetSimulation();
		const auto& Field = Sim.GetBattleField();
		const auto& Env = Sim.GetEnvironmentSimulator();
		TestTrue(TEXT("使用预设的地表、规则和风场，时辰由战略锁定"),
			Field.GridWidth == 40 && Field.GridHeight == 24 && Sim.GetTerrainPalette() == Preset->FieldAsset->Palette
			&& Sim.GetRuleConfig() && Sim.GetRuleConfig()->MaxBattleDurationSeconds == 53.0f
			&& Sim.GetEnvironment().WindDirection == FVector2f(0, -1) && Sim.GetEnvironment().WindStrength == 0.75f
			&& Sim.GetEnvironment().FixedTimeOfDayNormalized == Campaign.GetState().Clock.GetNormalizedTimeOfDay());
		TestTrue(TEXT("部署前写入实际水深，包含末格且不残留失败时的水区"),
			Env.GetWaterDepth(Field, 4, 4) == 180 && Env.GetWaterDepth(Field, 5, 4) == 0
			&& Env.GetWaterDepth(Field, 14, 12) == 0);
		TestTrue(TEXT("取消战局不结算遭遇"), Press(EKeys::End) && !Battle->IsBattleActive() && Campaign.HasEncounter());

		// 宿主可以在部署通知内立即开战，战略入口恢复执行时须保留宿主选择。
		const auto StartImmediately = Battle->OnBattlePhaseChanged.AddLambda([Battle](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::PreBattleDeployment)
			{
				Battle->SetBattlePaused(false);
				Battle->BeginCombatPhase();
			}
		});
		Press(EKeys::Enter);
		Battle->OnBattlePhaseChanged.Remove(StartImmediately);
		TestTrue(TEXT("首次通知中已开战，战略入口不再强制暂停"),
			Sim.GetPhase() == EWSFBattlePhase::CombatActive && !Battle->IsBattlePaused());
		Press(EKeys::End);

		Entry->Settings.EncounterPreset.Reset();
		TestTrue(TEXT("明确不指定预设且无随军武将时保留默认平原入口"), Press(EKeys::Enter)
			&& Battle->IsBattleActive() && Sim.GetBattleField().GridWidth == 48 && Sim.GetBattleField().GridHeight == 32
			&& Sim.GetSquads().Num() == 2 && Env.GetWaterDepth(Sim.GetBattleField(), 4, 4) == 0);

		// 战场子系统对象跨局复用。旧开战指令必须核对版本，单看对象地址无法发现换局。
		const uint64 PreviousRevision = Battle->GetSessionRevision();
		const auto Retry = Battle->OnBattlePhaseChanged.AddLambda([&Press](EWSFBattlePhase Phase)
		{
			if (Phase == EWSFBattlePhase::CombatActive)
			{
				Press(EKeys::End);
				Press(EKeys::Enter);
			}
		});
		Press(EKeys::Enter);
		Battle->OnBattlePhaseChanged.Remove(Retry);
		TestTrue(TEXT("开战通知中重开，旧命令不解除新局的部署暂停"),
			Battle->GetSessionRevision() > PreviousRevision && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment
			&& Battle->IsBattlePaused());
		Press(EKeys::End);
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterFormationDepth, "WarSim.M2.Scenario.EncounterFormationDepth", Flags)

	bool FEncounterFormationDepth::RunTest(const FString&)
	{
		{
			FEncounterWorld Small;
			if (!TestTrue(TEXT("小编制沿用原阵心入战"), Small.Initialize(100) && Small.Press(EKeys::Enter)
				&& Small.Battle->IsBattleActive()))
			{
				return false;
			}
			const auto& Squads = Small.Battle->GetSimulation().GetSquads();
			TestTrue(TEXT("两军相距充足时保留原始快照"), Squads.Num() == 2
				&& Squads[0].AnchorPos2D == FVector2f(-600, 0) && Squads[1].AnchorPos2D == FVector2f(600, 0));
			Small.Press(EKeys::End);
		}

		// 默认 264 人排成 22 列 12 排。含半径的纵深为 1290 厘米，两军无法同时放进 2500 厘米宽的战场。
		FEncounterWorld Large;
		if (!TestTrue(TEXT("大编制战略遭遇已冻结"), Large.Initialize(264)))
		{
			return false;
		}
		const auto& Campaign = Large.Entry->GetSimulation();
		const auto Serial = Campaign.GetState().Encounter.Serial;
		const auto Revision = Large.Battle->GetSessionRevision();
		auto& Field = Large.Preset->FieldAsset->Field;
		Field.Initialize(25, 40, 100, FVector2f(-1250, -2000));
		AddExpectedMessage(TEXT("场地无法容纳双方默认阵型"), ELogVerbosity::Warning);
		if (!TestTrue(TEXT("空间不足不发布战局，保留原遭遇和双方兵力"), Large.Press(EKeys::Enter)
			&& !Large.Battle->IsBattleActive() && Large.Battle->GetSessionRevision() == Revision
			&& Campaign.HasEncounter() && Campaign.GetState().Encounter.Serial == Serial
			&& Campaign.GetState().Armies.Num() == 2 && Campaign.GetState().Armies[0].Soldiers == 264
			&& Campaign.GetState().Armies[1].Soldiers == 264))
		{
			return false;
		}

		// 恢复空旷场地后只改战场，不改阵型、兵力与战略快照。旧的 ±600 厘米会使两军前排相交。
		Field.Initialize(64, 40, 100, FVector2f(-3200, -2000));
		const auto& Sim = Large.Battle->GetSimulation();
		const auto Deploy = [&Large, &Sim]()
		{
			return Large.Press(EKeys::Enter) && Large.Battle->IsBattleActive()
				&& Sim.GetSquads().Num() == 2 && Sim.GetUnits().NumUnits == 528 && Sim.GetInitialOverlapCount() == 0;
		};
		if (!TestTrue(TEXT("扩大场地后原遭遇能重试，两军前排分开且全员入场"), Deploy()
			&& Large.Battle->GetSessionRevision() == Revision + 1
			&& Sim.GetSquads()[0].AnchorPos2D.X < -600 && Sim.GetSquads()[1].AnchorPos2D.X > 600))
		{
			return false;
		}
		Large.Press(EKeys::End);

		// 场地整体向右偏移，两军纵深合计只剩 20 厘米空隙。左侧抵边，右军仍可继续后退。
		Field.Initialize(26, 40, 100, FVector2f(-700, -2000));
		TestTrue(TEXT("偏心窄场仍可部署，阵心不必关于世界原点对称"), Deploy()
			&& Sim.GetSquads()[0].AnchorPos2D.X >= -55 && Sim.GetSquads()[1].AnchorPos2D.X <= 1255);
		Large.Press(EKeys::End);
		Field.Initialize(64, 40, 100, FVector2f(-3200, -2000));

		// 每侧只有一支显式分队，数量与默认名单相同，不能据此认成自动部署再叠加偏移。
		for (const auto& Army : Campaign.GetState().Armies)
		{
			auto& Part = Large.Entry->Settings.Detachments.AddDefaulted_GetRef();
			Part.Source = Army.TroopRow;
			Part.Troop = Army.TroopRow;
			Part.Offset = FVector2f(-600, 0);
		}
		TestTrue(TEXT("保留两侧显式阵心偏移"), Deploy()
			&& Sim.GetSquads()[0].AnchorPos2D == FVector2f(-1200, 0)
			&& Sim.GetSquads()[1].AnchorPos2D == FVector2f(1200, 0));
		Large.Press(EKeys::End);

		// 零偏移也有明确的编排语义，不能把重叠的手工阵位偷偷改成自动阵位。
		for (auto& Part : Large.Entry->Settings.Detachments)
		{
			Part.Offset = FVector2f::ZeroVector;
		}
		AddExpectedMessage(TEXT("部署位置存在重叠"), ELogVerbosity::Warning);
		TestTrue(TEXT("显式重叠仍被拒绝，不覆盖原遭遇"), Large.Press(EKeys::Enter)
			&& !Large.Battle->IsBattleActive() && Campaign.HasEncounter() && Campaign.GetState().Encounter.Serial == Serial);

		Large.Entry->Settings.Detachments.Reset();
		Large.Entry->Settings.EncounterPreset.Reset();
		TestTrue(TEXT("默认平原也须展开两军且全员无重叠"), Deploy() && Sim.GetBattleField().GridWidth == 48);
		Large.Press(EKeys::End);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterLargeArmyHeroes, "WarSim.M2.Scenario.EncounterLargeArmyHeroes", Flags)

	bool FEncounterLargeArmyHeroes::RunTest(const FString&)
	{
		// 220 人时两军前沿还剩 20 厘米，士兵没有相撞，但武将无法在前沿间落脚。
		// 264 人时两军前排已经交错。两种情形都要由实际出征名单驱动整队部署。
		for (const int32 Count : {220, 264})
		{
			FEncounterWorld Fixture;
			if (!TestTrue(TEXT("双方均有大军团和随军武将"), Fixture.Initialize(Count, true)))
			{
				return false;
			}
			Fixture.Preset->FieldAsset->Field.Initialize(64, 40, 100, FVector2f(-3200, -2000));
			// 未匹配本场出征兵种的分队配置不应禁用默认部署。
			auto& Part = Fixture.Entry->Settings.Detachments.AddDefaulted_GetRef();
			Part.Source = TEXT("Unused");
			Part.Troop = TEXT("Home");
			const auto& Sim = Fixture.Battle->GetSimulation();
			TestTrue(FString::Printf(TEXT("每军 %d 人，两名武将随军入场，无初始重叠"), Count),
				Fixture.Press(EKeys::Enter) && Fixture.Battle->IsBattleActive() && Sim.GetUnits().NumUnits == Count * 2 + 2
				&& Sim.GetHeroes().Num() == 2 && Sim.GetInitialOverlapCount() == 0);
			Fixture.Press(EKeys::End);
		}
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterUnequalFormations, "WarSim.M2.Scenario.EncounterUnequalFormations", Flags)

	bool FEncounterUnequalFormations::RunTest(const FString&)
	{
		// 两侧各 800 人，末排未满。左军使用较宽的实际兵种，紧凑战场只能容纳正确的非对称占地。
		FEncounterWorld Fixture;
		if (!TestTrue(TEXT("准备两军共 1600 人的战略遭遇"), Fixture.Initialize(800)))
		{
			return false;
		}
		FWSFTroopTableRow Wide;
		Wide.CollisionRadius = 55.0f;
		Wide.FormationSlotSpacing = 140.0f;
		Fixture.Table->AddRow(TEXT("Home"), Wide);
		Fixture.Preset->FieldAsset->Field.Initialize(55, 60, 100, FVector2f(-2800, -3000));
		const auto& Sim = Fixture.Battle->GetSimulation();
		if (!TestTrue(TEXT("实际兵种的阵型能在紧凑场地完整部署"), Fixture.Press(EKeys::Enter)
			&& Fixture.Battle->IsBattleActive() && Sim.GetSquads().Num() == 2
			&& Sim.GetUnits().NumUnits == 1600 && Sim.GetInitialOverlapCount() == 0))
		{
			return false;
		}
		const auto& Units = Sim.GetUnits();
		float LeftFront = -MAX_flt;
		float RightFront = MAX_flt;
		for (int32 Unit : Sim.GetSquads()[0].MemberUnitIndices)
		{
			LeftFront = FMath::Max(LeftFront, Units.Pos2D[Unit].X + Units.Radius[Unit]);
		}
		for (int32 Unit : Sim.GetSquads()[1].MemberUnitIndices)
		{
			RightFront = FMath::Min(RightFront, Units.Pos2D[Unit].X - Units.Radius[Unit]);
		}
		TestTrue(TEXT("两军前排圆盘没有交错"), LeftFront <= RightFront);
		Fixture.Press(EKeys::End);
		return !HasAnyErrors();
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterPlayerSide, "WarSim.M2.Scenario.EncounterPlayerSide", Flags)

	bool FEncounterPlayerSide::RunTest(const FString&)
	{
		const FWSFFactionId Player(8, 4);
		const FWSFFactionId Enemy(3, 2);
		TArray<FWSFEncounterDetachment> Layout;
		for (const float Y : {-200.0f, 200.0f})
		{
			auto& Part = Layout.AddDefaulted_GetRef();
			Part.Source = TEXT("Home");
			Part.Troop = TEXT("Line");
			Part.Offset = FVector2f(100, Y);
		}

		for (const bool bPlayerOriginallyRight : {false, true})
		{
			const FWSFArmyId PlayerArmy(bPlayerOriginallyRight ? 7 : 1, 6);
			const FWSFArmyId EnemyArmy(bPlayerOriginallyRight ? 1 : 7, 2);
			FWSFCampaignSimulation Campaign;
			FWSFBattleInitContext Context;
			if (!TestTrue(TEXT("同据点接敌时战略按军团编号排序"), Campaign.Initialize(MakeEncounter(PlayerArmy, EnemyArmy, Player, Enemy))
				&& Campaign.PrepareBattle(Context) && Context.RightSideFactionId == (bPlayerOriginallyRight ? Player : Enemy)))
			{
				return false;
			}

			// 旁观者与右军同槽不同代，不能按槽号误接管。战略阵营与出场顺序均须保留。
			auto Spectator = Context;
			FWSFEncounterRoster Roster;
			TestTrue(TEXT("非参战玩家不触发换边"), Roster.Expand(Spectator, {}, FWSFFactionId(Context.RightSideFactionId.Value, 99))
				&& Spectator.LeftSideFactionId == Context.LeftSideFactionId
				&& Spectator.ParticipatingSquads[0].SquadId == Context.ParticipatingSquads[0].SquadId
				&& Spectator.ParticipatingHeroes[0].HeroId == Context.ParticipatingHeroes[0].HeroId);

			if (!TestTrue(TEXT("参战玩家先映射左方再展开分队"), Roster.Expand(Context, Layout, Player)
				&& Context.LeftSideFactionId == Player && Context.RightSideFactionId == Enemy
				&& Context.ParticipatingSquads.Num() == 3 && Context.ParticipatingHeroes.Num() == 2))
			{
				return false;
			}
			const auto& Left = Context.ParticipatingSquads[0];
			const auto& Right = Context.ParticipatingSquads[2];
			TestTrue(TEXT("玩家主队保留世代并应用左侧偏移"), Left.SquadId == FWSFSquadId(PlayerArmy.Value, PlayerArmy.Generation)
				&& Left.FactionId == Player && Left.DeployOffset2D == FVector2f(-500, -200) && Left.InitialFacingYaw == 0);
			TestTrue(TEXT("敌军从右方朝向左侧"), Right.SquadId == FWSFSquadId(EnemyArmy.Value, EnemyArmy.Generation)
				&& Right.FactionId == Enemy && Right.DeployOffset2D == FVector2f(600, 0) && Right.InitialFacingYaw == 180);
			TestTrue(TEXT("武将保留原身份并跟随所属阵营"), Context.ParticipatingHeroes[0].HeroId == FWSFHeroId(20, 4)
				&& Context.ParticipatingHeroes[0].FactionId == Player && Context.ParticipatingHeroes[1].FactionId == Enemy);

			FWSFBattleField25D Field;
			Field.Initialize(40, 24, 100, FVector2f(-2000, -1200));
			// 主将位于己方阵心前方，默认 900 厘米夜视可以覆盖敌方锚点。
			// 固定夜间视距倍率，确保双方均能观察自己，且看不到对方的部署锚点。
			Context.Environment.GlobalVisionMultiplier = 0.45f;
			FWSFBattleSimulation Battle;
			const TMap<FName, FWSFTroopTableRow> Troops{{TEXT("Line"), FWSFTroopTableRow()}, {TEXT("Away"), FWSFTroopTableRow()}};
			if (!TestTrue(TEXT("使用战略快照开战"), Battle.InitializeBattle(Context, Field, Troops, {}) && Battle.StartCombat()))
			{
				return false;
			}
			const auto Observer = Battle.GetLeftFactionId();
			TestTrue(TEXT("战略时刻和玩家身份进入战术层"), Battle.GetEnvironment().IsNightBattle() && Observer == Player);
			TestTrue(TEXT("默认观察者看见己方"), Battle.IsPositionVisibleToFaction(Left.DeployOffset2D, Observer));
			TestFalse(TEXT("限视下看不到敌方锚点"), Battle.IsPositionVisibleToFaction(Right.DeployOffset2D, Observer));
			TestTrue(TEXT("同一位置对敌方自己可见"), Battle.IsPositionVisibleToFaction(Right.DeployOffset2D, Enemy));
			auto Director = MakeUnique<FOrderProbe>();
			const auto* Probe = Director.Get();
			Battle.SetOpponentAIDirector(MoveTemp(Director));
			Battle.StepFixedTick(1.0f / 30.0f);
			TestTrue(TEXT("自动指挥只收到敌军阵营"), Probe->Controlled == Enemy);

			FWSFBattleResult Report;
			Report.EndReason = EWSFBattleEndReason::Rout;
			Report.WinnerFactionId = Player;
			for (const auto& Squad : Context.ParticipatingSquads)
			{
				auto& Outcome = Report.SquadOutcomes.AddDefaulted_GetRef();
				Outcome.SquadId = Squad.SquadId;
				Outcome.KilledCount = Squad.FactionId == Player ? 1 : Squad.InitialSoldierCount;
				Outcome.SurvivingCount = Squad.InitialSoldierCount - Outcome.KilledCount;
			}
			FWSFBattleResult Merged;
			const int64 Serial = Campaign.GetState().Encounter.Serial;
			TestTrue(TEXT("两支分队伤亡按原军团句柄回写"), Roster.Merge(Report, Merged)
				&& Campaign.ResolveBattle(Serial, Merged) && Campaign.FindArmy(PlayerArmy) && Campaign.FindArmy(EnemyArmy)
				&& Campaign.FindArmy(PlayerArmy)->Soldiers == 6 && Campaign.FindArmy(EnemyArmy)->Soldiers == 0);
		}
		return true;
	}

	/** 45 人默认方阵恰好九列五排。首排中央位于阵心前方 220 厘米，与首位随军武将的候选点重合。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FEncounterHeroClearance, "WarSim.M2.Scenario.EncounterHeroClearance", Flags)

	bool FEncounterHeroClearance::RunTest(const FString&)
	{
		const FWSFFactionId Player(8, 4);
		auto State = MakeEncounter(FWSFArmyId(1, 6), FWSFArmyId(7, 2), Player, FWSFFactionId(3, 2));
		for (auto& Army : State.Armies)
		{
			Army.Soldiers = 45;
		}
		FWSFCampaignSimulation Campaign;
		FWSFEncounterRoster Roster;
		FWSFScenarioPlan Plan;
		auto& Context = Plan.Context;
		if (!TestTrue(TEXT("双方各一支完整方阵和一名随军武将"), Campaign.Initialize(MoveTemp(State))
			&& Campaign.PrepareBattle(Context) && Roster.Expand(Context, {}, Player)
			&& Context.ParticipatingSquads.Num() == 2 && Context.ParticipatingHeroes.Num() == 2))
		{
			return false;
		}

		// 阵心相隔 24 米，四周留足空地。隔离武将与本方首排的冲突，不涉及两军相撞或越界。
		Context.ParticipatingSquads[0].DeployOffset2D = FVector2f(-1200, 0);
		Context.ParticipatingSquads[1].DeployOffset2D = FVector2f(1200, 0);
		auto* Preset = MakeFieldPreset();
		Plan.Retain(Preset);
		Preset->FieldAsset->Field.Initialize(64, 40, 100, FVector2f(-3200, -2000));
		Preset->HeroTable = NewObject<UDataTable>(Preset);
		Preset->HeroTable->RowStruct = FWSFHeroTableRow::StaticStruct();
		Preset->HeroTable->AddRow(TEXT("Leader"), FWSFHeroTableRow());
		auto* Troops = NewObject<UDataTable>(Preset);
		Troops->RowStruct = FWSFTroopTableRow::StaticStruct();
		Troops->AddRow(TEXT("Home"), FWSFTroopTableRow());
		Troops->AddRow(TEXT("Away"), FWSFTroopTableRow());

		FString Error;
		FWSFBattleSimulation Sim;
		if (!Plan.PrepareEncounterField(Preset, Error) || !Plan.ResolveHeroes(Preset, Error)
			|| !Plan.ResolveEncounterTroops(Troops, Preset, Error)
			|| !Sim.InitializeBattle(Context, Preset->FieldAsset->Field, Plan.Troops, Plan.Heroes, Preset->ReactionMatrix)
			|| !Plan.Deploy(Sim, Error))
		{
			AddError(TEXT("平地遭遇应能为随军武将找到空位，") + Error);
			return false;
		}

		const auto& Units = Sim.GetUnits();
		if (!TestTrue(TEXT("完整保留两军兵力和武将"), Sim.GetSquads().Num() == 2
			&& Sim.GetHeroes().Num() == 2 && Units.NumUnits == 92))
		{
			return false;
		}
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const auto& Squad = Sim.GetSquads()[Side];
			const auto Anchor = Context.ParticipatingSquads[Side].DeployOffset2D;
			const auto Front = Anchor + FVector2f(Side == 0 ? 220.0f : -220.0f, 0);
			TestTrue(TEXT("阵心和首排中央士兵保持在原定位置"), Squad.AnchorPos2D == Anchor
				&& Squad.MemberUnitIndices.Num() == 45 && Squad.MemberUnitIndices.ContainsByPredicate([&](int32 Index)
				{
					return FVector2f::DistSquared(Units.Pos2D[Index], Front) < 0.01f;
				}));
		}

		// 直接复核落点，防止仅跳过重叠计数检查却仍让武将与士兵共享坐标。
		for (const auto& Hero : Sim.GetHeroes())
		{
			const int32 Index = Hero.UnitSoAIndex;
			if (!TestTrue(TEXT("武将落点位于当前场地内"), Index >= 0 && Index < Units.NumUnits
				&& !Units.Pos2D[Index].ContainsNaN()
				&& Sim.GetBattleField().IsValidCell(Sim.GetBattleField().WorldToCell(Units.Pos2D[Index]))))
			{
				return false;
			}
			for (int32 Other = 0; Other < Units.NumUnits; ++Other)
			{
				if (Other != Index && FVector2f::DistSquared(Units.Pos2D[Index], Units.Pos2D[Other])
					< FMath::Square(Units.Radius[Index] + Units.Radius[Other]))
				{
					AddError(FString::Printf(TEXT("随军武将 %d 仍与单位 %d 重叠"), Hero.HeroId.GetIndex(), Other));
					return false;
				}
			}
		}
		return !HasAnyErrors();
	}
}

#endif

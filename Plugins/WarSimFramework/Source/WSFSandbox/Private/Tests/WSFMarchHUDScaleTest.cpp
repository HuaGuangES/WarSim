// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "UI/WSFMarchSandbox.h"
#include "AssetCompilingManager.h"
#include "Misc/AutomationTest.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Tests/AutomationCommon.h"

/**
 * 在插件的真实视口采集行军 HUD 与群体同步的游戏线程 CPU 时间。排除资源编译、重开、布置和预热。
 * 固定镜头暂停观察同一快照，移动镜头同时每次单步以覆盖失效开销。两段 CPU 不能当作整帧或 GPU 耗时。
 */
namespace WSFMarchTests::HUDScale
{
	constexpr int32 Population = 1600;
	constexpr int32 Counts[] = {16, 80, 160};
	constexpr int32 Samples = 100;
	// 每种规模均跑三种观察条件。无头快照用前三个对角样本快速验证装配。
	constexpr int32 Conditions = 3;
	constexpr int32 SmokeStart = UE_ARRAY_COUNT(Counts) * Conditions;
	static int32 WeatherCase(int32 Load)
	{
		return Load >= SmokeStart ? 3 : (Load / UE_ARRAY_COUNT(Counts) + Load % UE_ARRAY_COUNT(Counts)) % Conditions;
	}

	/** 保留原图双方和表现绑定。增援复用主队表行，按固定排列寻找可入场的空地，不修改场景资产。 */
	static bool Populate(FAutomationTestBase& Test, AWSFBattleScenario& Scene, int32 Load, FWSFSquadId& Focus)
	{
		if (!Scene.RestartScenario({}))
		{
			Test.AddError(Scene.LastMessage);
			return false;
		}
		auto& Battle = *Scene.GetBattle();
		Battle.SetBattlePaused(true);
		auto& Sim = Battle.GetSimulation();
		const auto& Field = Sim.GetBattleField();
		const auto& Squads = Sim.GetSquads();
		const FName Name = Scene.GetSquadTroop(Scene.GetPrimarySquad());
		const auto* Source = Scene.GetActivePreset()->TroopTable->FindRow<FWSFTroopTableRow>(Name, TEXT("MarchHUDScale"));
		if (!Source || Squads.IsEmpty() || Squads.Num() >= Counts[Load % UE_ARRAY_COUNT(Counts)])
		{
			Test.AddError(TEXT("需要可增援的多军团场景及有效主队"));
			return false;
		}
		const auto Left = Squads[0].FactionId;
		const auto* Opponent = Squads.FindByPredicate([Left](const auto& Squad) { return Squad.FactionId != Left; });
		if (!Opponent)
		{
			Test.AddError(TEXT("场景缺少另一阵营"));
			return false;
		}
		const auto Right = Opponent->FactionId;
		auto Row = *Source;
		Row.CollisionRadius = 18;
		Row.FormationSlotSpacing = 55;
		Row.bCarriesTorchAtNight = Load >= SmokeStart;
		int32 Cursor[2] = {};
		const FVector2f Size(Field.GridWidth * Field.CellSize, Field.GridHeight * Field.CellSize);
		Focus = {};
		while (Squads.Num() < Counts[Load % UE_ARRAY_COUNT(Counts)])
		{
			const int32 Side = (Counts[Load % UE_ARRAY_COUNT(Counts)] - Squads.Num()) % 2;
			const int32 Members = (Population - Sim.GetUnits().NumUnits) / (Counts[Load % UE_ARRAY_COUNT(Counts)] - Squads.Num());
			FWSFSquadId Added;
			while (Cursor[Side] < 1024 && !Added.IsValid())
			{
				const int32 Cell = (Cursor[Side]++ * 397 + 135) % 1024;
				const float X = 0.05f + 0.4f * (Cell % 32) / 31;
				const float Y = 0.1f + 0.8f * (Cell / 32) / 31;
				const auto At = Field.Origin2D + FVector2f(Size.X * (Side ? 1 - X : X), Size.Y * Y);
				Added = Sim.SpawnSquad({{}, Side ? Right : Left, Name, Members, At, Side ? 180.f : 0.f}, Row);
			}
			if (!Added.IsValid())
			{
				Test.AddError(FString::Printf(TEXT("增援位置不足，停在 %d 队 %d 人"), Squads.Num(), Sim.GetUnits().NumUnits));
				return false;
			}
			if (!Side)
			{
				Focus = Added;
			}
		}
		// 选靠近军团数组末尾的增援，覆盖按句柄查找较慢的情况。采用正式编组接口让其具备完整读数。
		auto* Layout = NewObject<UWSFFormationProfile>();
		Layout->Layout = EWSFSlotLayout::Line;
		Layout->Columns = 14;
		Layout->Spacing = Layout->RowSpacing = Row.FormationSlotSpacing;
		auto* Group = NewObject<UWSFGroupDefinition>();
		Group->Squads.Add({Focus.Value, FVector2D::ZeroVector, Layout});
		FString Error;
		if (!Focus.IsValid() || !Sim.ConfigureGroup(*Group, Error))
		{
			Test.AddError(TEXT("配置焦点编组失败 ") + Error);
			return false;
		}
		const bool bNight = WeatherCase(Load) == 1 || Load >= SmokeStart;
		Sim.SandboxSetTimeOfDayNormalized(bNight ? 0.f : .5f);
		Sim.SandboxSetWeatherAndWind(WeatherCase(Load) == 2 ? WSFTags::Weather::DenseFog : WSFTags::Weather::Clear, {1, 0}, 0, 0, 0);
		if (Load >= SmokeStart)
		{
			// 使用同一观察场内的两处地表输入。火和烟必须同时进入真实仿真，避免只打开夜间开关就记录负载。
			Sim.GetEnvironmentSimulator().Toggles.bEnableElements = true;
			const FVector2f Mid = Field.Origin2D + Size * 0.5f;
			const uint64 Previous = Sim.GetVisibilityRevision();
			Sim.ApplySurfaceElementCircle(Mid - FVector2f(1100, 0), 800.f, EWSFBuiltinElementType::Fire, 0);
			Sim.ApplySurfaceElementCircle(Mid + FVector2f(850, 0), 650.f, EWSFBuiltinElementType::DenseSmoke, 90);
			const auto Cells = Sim.GetEnvironmentSimulator().GetElementCells();
			if (!Test.TestTrue(TEXT("暂停编辑同时形成火区和烟幕并更新视野"), Sim.GetVisibilityRevision() > Previous
				&& Cells.ContainsByPredicate([](const auto& Cell) { return Cell.ElementIndex == uint8(EWSFBuiltinElementType::Fire); })
				&& Cells.ContainsByPredicate([](const auto& Cell) { return Cell.ElementIndex == uint8(EWSFBuiltinElementType::DenseSmoke); })))
			{
				return false;
			}
		}
		int32 Alive = 0;
		for (const auto& Squad : Squads)
		{
			Alive += Squad.AliveCount;
		}
		return Test.TestTrue(TEXT("1600 人在场且天气进入指定分支"), Alive == Population
			&& Sim.GetEnvironment().IsNightBattle() == bNight
			&& (Sim.GetEnvironment().GlobalVisionMultiplier < 1.f) == (WeatherCase(Load) != 0));
	}

	/** 无头环境检查视口使用的同一份快照及增援负载，不在这里记录渲染耗时。 */
	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchHUDSnapshot, "WarSim.M3.Formation.MarchHUDSnapshot",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext | EAutomationTestFlags::ProductFilter)

	bool FMarchHUDSnapshot::RunTest(const FString&)
	{
		FTestScene Lab;
		if (!Lab.Initialize(false, TEXT("WSF.FormationComparison")))
		{
			AddError(TEXT("编组场景启动失败"));
			return false;
		}
		auto& Scene = *Lab.Scene;
		WSFMarchSandbox::FTacticalSnapshot Cache;
		for (int32 Load = 0; Load < 3; ++Load)
		{
			FWSFSquadId Focus;
			if (!Populate(*this, Scene, Load, Focus))
			{
				return false;
			}
			const int32 Count = WSFMarchSandbox::ActiveMemberCount(Scene, Focus);
			auto Check = [&](int32 Member, bool bExpanded, bool bHit)
			{
				const WSFMarchSandbox::FTacticalView View(Scene, Member, Focus, &Cache, bExpanded, true);
				const WSFMarchSandbox::FTacticalView Full(Scene, Member, Focus, nullptr, true, true);
				return TestTrue(TEXT("快照及观察对象同完整军团一致"), View.bCacheHit == bHit
					&& (!bHit || View.StatusQueries == 0) && View.Focus() && Full.Focus()
					&& View.Focus()->Member == Full.Focus()->Member && View.LeaderLabel() == Full.LeaderLabel()
					&& (bExpanded ? View.Members.Num() == Count : View.Members.Num() <= 3)
					&& View.Sample.Close == Full.Sample.Close && View.Sample.Distance == Full.Sample.Distance
					&& View.Sample.bStaggered == Full.Sample.bStaggered);
			};
			const auto Frame = Lab.Frame();
			if (!Check(INDEX_NONE, false, false) || !Check(INDEX_NONE, false, true)
				|| !TestTrue(TEXT("暂停换帅"), Scene.SetLeader(Focus, 2) && Lab.Frame() == Frame)
				|| !Check(INDEX_NONE, false, false) || !Check(Count - 1, false, false)
				|| !Check(Count - 1, true, false) || !Check(Count - 1, true, true)
				|| !TestTrue(TEXT("进入交战"), Scene.BeginCombat()))
			{
				return false;
			}
			Scene.GetBattle()->SetBattlePaused(true);
			if (!Check(Count - 1, false, false) || !Check(Count - 1, false, true)
				|| !TestTrue(TEXT("单步推进"), Scene.StepOnce()) || !Check(Count - 1, false, false))
			{
				return false;
			}
		}
		return true;
	}

	class FExercise final : public IAutomationLatentCommand
	{
	public:
		explicit FExercise(FAutomationTestBase& InTest, bool bSmoke) : Test(InTest), Load(bSmoke ? SmokeStart : 0) {}

		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !Scene->GetCrowd() || !HUD || !Player->GetViewTarget())
			{
				Test.AddError(TEXT("行军视口未就绪"));
				return true;
			}
			auto& Sample = HUD->DrawSample;
			auto* Battle = Scene->GetBattle();
			const bool bExpanded = Mode < 2;
			const bool bMove = (Mode & 1) != 0;
			if (!bStarted)
			{
				if (Mode == 0)
				{
					if (!Populate(Test, *Scene, Load, Focus))
					{
						return true;
					}
					Player->SelectSquad(Focus, false);
					Count = WSFMarchSandbox::ActiveMemberCount(*Scene, Focus);
					FAssetCompilingManager::Get().FinishAllCompilation();
				}
				if (Player->ShowInspector() != bExpanded)
				{
					Player->ExecuteAction(WSFMarchSandbox::EAction::Inspect);
				}
				Sample.bEnabled = true;
				Serial = Sample.Serial;
				Deadline = FPlatformTime::Seconds() + 90;
				Frame = -9;
				bStarted = true;
				return false;
			}
			if (FPlatformTime::Seconds() > Deadline)
			{
				Test.AddError(TEXT("真实绘制采样超时，请检查视口和渲染配置"));
				Sample.bEnabled = false;
				return true;
			}
			if (Sample.Serial == Serial)
			{
				return false;
			}
			Serial = Sample.Serial;
			// 静止阶段先观察一次暂停换帅。同一会话和帧号下也必须命中新的场景修订。
			if (!bMove && Frame == -6)
			{
				EditTick = Battle->GetStepAccumulator().CurrentTickIndex;
				Test.TestTrue(TEXT("暂停换帅"), Scene->SetLeader(Focus, bExpanded ? 1 : 2));
			}
			if (!bMove && Frame == -2)
			{
				Test.TestTrue(TEXT("同帧更新领袖与人数"), Sample.Leader == (bExpanded ? 1 : 2)
					&& EditTick == Battle->GetStepAccumulator().CurrentTickIndex && Count > 8
					&& Player->GetFocusSquad() == Focus && Sample.Badges > 1
					&& (bExpanded ? Sample.Members == Count : Sample.Members <= 3));
			}
			if (Frame == 0)
			{
				CameraStart = Player->GetViewTarget()->GetActorLocation();
				bMoved = false;
			}
			if (Frame >= 0)
			{
				bMoved |= !CameraStart.Equals(Player->GetViewTarget()->GetActorLocation(), 1.0);
				const auto* Crowd = Scene->GetCrowd();
				HUDTime.Add(Sample.Milliseconds);
				CrowdTime.Add(Crowd->GetLastSyncMs());
				Visibility += Crowd->GetLastVisibilityQueries();
				Queries += Sample.StatusQueries;
				Projections += Sample.BadgeProjections;
				Hits += Sample.bHit;
				Growths += Sample.MemberCapacity > Capacity;
			}
			Capacity = Sample.MemberCapacity;
			if (++Frame < Samples)
			{
				if (bMove)
				{
					const double Step = (Frame + 10) % 40 < 20 ? 26 : -26;
					Player->GetViewTarget()->AddActorWorldOffset(FVector(Step, 0, 0));
					if (!Battle->StepPausedBattle())
					{
						Test.AddError(TEXT("无法推进暂停战局"));
						Sample.bEnabled = false;
						return true;
					}
				}
				return false;
			}

			HUDTime.Sort();
			CrowdTime.Sort();
			Test.AddInfo(FString::Printf(TEXT("MarchHUDScale | 1600 人 %d 队 %s %s %s %d 样本 | HUD P95 %.3f P99 %.3f ms | ")
				TEXT("Crowd P95 %.3f P99 %.3f ms | 每帧可见性查询 %.1f 战术查询 %.1f 徽标投影 %.1f | 快照命中 %d 成员扩容 %d"),
				Counts[Load % UE_ARRAY_COUNT(Counts)], WeatherCase(Load) == 0 ? TEXT("白天") : WeatherCase(Load) == 1 ? TEXT("暗区") : WeatherCase(Load) == 2 ? TEXT("日雾") : TEXT("夜间火烟"),
				bExpanded ? TEXT("展开") : TEXT("折叠"), bMove ? TEXT("移动单步") : TEXT("静止暂停"), Samples,
				HUDTime[94], HUDTime[98], CrowdTime[94], CrowdTime[98],
				double(Visibility) / Samples, double(Queries) / Samples, double(Projections) / Samples, Hits, Growths));
			Test.TestTrue(TEXT("镜头与面板实际处于预期模式"), bMoved == bMove && Player->ShowInspector() == bExpanded);
			Test.TestTrue(TEXT("真实视口取得有效 CPU 样本且成员数组稳定"), HUDTime[94] > 0 && CrowdTime[94] > 0 && Growths == 0);
			Test.TestTrue(TEXT("按帧复用或刷新战术及徽标"), bMove
				? Queries > 0 && Projections > 0 && (bExpanded || Queries < Samples * Count)
				: Hits == Samples && Queries == 0);
			Test.TestTrue(TEXT("暂停复用个人和军旗视野，有限视野随单步刷新"), (Visibility > 0) == (bMove && WeatherCase(Load) != 0));
			Sample.bEnabled = false;
			HUDTime.Reset();
			CrowdTime.Reset();
			Hits = Growths = Visibility = Queries = Projections = 0;
			bStarted = false;
			if (++Mode == 4)
			{
				Mode = 0;
				if (++Load == SmokeStart || Load == SmokeStart + UE_ARRAY_COUNT(Counts))
				{
					Player->ExecuteAction(WSFMarchSandbox::EAction::Inspect);
					Test.TestTrue(TEXT("退出压力场恢复原剧本"), Scene->RestartScenario({}));
					return true;
				}
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		TArray<double> HUDTime, CrowdTime;
		FWSFSquadId Focus;
		uint64 Serial = 0;
		int64 EditTick = 0;
		double Deadline = 0;
		int32 Frame = 0, Mode = 0, Load = 0, Count = 0, Capacity = 0;
		int32 Hits = 0, Growths = 0, Visibility = 0, Queries = 0, Projections = 0;
		FVector CameraStart = FVector::ZeroVector;
		bool bMoved = false;
		bool bStarted = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchHUDScale, "WarSim.Interactive.MarchHUDScale",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarchHUDSmoke, "WarSim.Interactive.MarchHUDSmoke",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	static bool RunExercise(FAutomationTestBase& Test, bool bSmoke)
	{
		const auto* Map = FindMap(TEXT("WSF.FormationComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FExercise>(Test, bSmoke));
		return true;
	}

	bool FMarchHUDScale::RunTest(const FString&) { return RunExercise(*this, false); }
	bool FMarchHUDSmoke::RunTest(const FString&) { return RunExercise(*this, true); }
}

#endif

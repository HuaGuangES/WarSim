// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#if WITH_EDITOR
#include "AssetCompilingManager.h"
#endif
#include "Battle/WSFBattleScenario.h"
#include "Engine/GameInstance.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "EngineUtils.h"
#include "HAL/PlatformMemory.h"
#include "Misc/PackageName.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "UObject/GarbageCollection.h"
#include "Tests/AutomationCommon.h"
#include "UI/WSFExperimentDirectory.h"
#include "WSFMapScenario.h"
#include "WSFMapPackage.h"
#include "GameFramework/Pawn.h"
#include "UnrealClient.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFExperimentTest
{
	/** 只用包名和预设编号查黄金案例。动态遍历仍检查其他所有地图与其新增预设。 */
	struct FVisitCase
	{
		FString Package;
		int32 Number;
		int32 Preset;
		int32 Seed;
		bool bRetry;
	};

	static const TCHAR* GoldenMaps[] =
	{
		TEXT("/WarSimFramework/Examples/Maps/L_01_Navigation"),
		TEXT("/WarSimFramework/Examples/Maps/L_02_Formation"),
		TEXT("/WarSimFramework/Examples/Maps/L_03_Combat"),
		TEXT("/WarSimFramework/Examples/Maps/L_04_Hydrology"),
		TEXT("/WarSimFramework/Examples/Maps/L_05_Environment"),
		TEXT("/WarSimFramework/Examples/Maps/L_06_Skills"),
		TEXT("/WarSimFramework/Examples/Maps/L_09_GrandBattle")
	};

	static bool BuildVisits(const FWSFExperimentList& List, TArray<FVisitCase>& Cases, FString& Error)
	{
		Cases.Reset();
		if (!List.ValidateUniqueMaps(Error)) { return false; }
		// 固定最初的交错切换、重试和截图顺序。预期种子不从被测目录反读。
		auto AddGolden = [&](int32 Number, int32 Preset)
		{
			// 关卡编号不连续，按预期包的编号查找，避免把目录顺序写成业务约束。
			const FString Prefix = FString::Printf(TEXT("L_%02d_"), Number);
			for (const TCHAR* Map : GoldenMaps)
			{
				if (FPackageName::GetShortName(FString(Map)).StartsWith(Prefix))
				{
					Cases.Add(FVisitCase{Map, Number, Preset, Number == 1 ? 901 : 100 + Number, Preset == 1});
					return;
				}
			}
			checkNoEntry();
		};
		AddGolden(1, 0);
		AddGolden(1, 1);
		AddGolden(6, 0);
		for (int32 I = 2; I <= 5; ++I) { AddGolden(I, 0); }
		for (int32 I = 2; I <= 6; ++I) { AddGolden(I, 1); }
		AddGolden(1, 2);
		AddGolden(1, 3);
		AddGolden(9, 0);
		AddGolden(9, 1);
		for (const auto& Golden : Cases)
		{
			const int32 Index = List.FindPackage(Golden.Package);
			if (Index == INDEX_NONE || !List.Entries[Index].Presets.IsValidIndex(Golden.Preset))
			{
				Error = FString::Printf(TEXT("缺少黄金对照 %s 预设 %d"), *Golden.Package, Golden.Preset);
				return false;
			}
		}
		for (const auto& Entry : List.Entries)
		{
			const FString Package = UWorld::RemovePIEPrefix(Entry.Map.ToSoftObjectPath().GetLongPackageName());
			if (Package.IsEmpty() || Entry.Presets.IsEmpty())
			{
				Error = TEXT("缺少地图或开局条件 ") + Entry.Title;
				return false;
			}
			for (int32 Preset = 0; Preset < Entry.Presets.Num(); ++Preset)
			{
				if (Cases.ContainsByPredicate([&](const FVisitCase& Item) { return Item.Package == Package && Item.Preset == Preset; })) { continue; }
				// 第一关的种子会被交互流程改为 901，新增预设也应继承该草稿。
				Cases.Add(FVisitCase{Package, 0, Preset, Package == GoldenMaps[0] ? 901 : Entry.Seed, Entry.bMapDefaults});
			}
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMapIdentity, "WarSim.M2.Sandbox.DirectoryMaps",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::CommandletContext
		| EAutomationTestFlags::ClientContext | EAutomationTestFlags::ProductFilter)

	bool FMapIdentity::RunTest(const FString&)
	{
		// 同一组正反例必须在编辑器散装包和独立游戏的 IoStore 容器中都成立。
		TestTrue(TEXT("实际地图可进入"), WSFMapPackage::CanTravelTo(GoldenMaps[0]));
		const FString Rules(TEXT("/WarSimFramework/Battle/DA_BattleRules"));
		TestTrue(TEXT("反例资产已随包交付"), FPackageName::DoesPackageExist(Rules));
		TestFalse(TEXT("普通资产不能作为地图"), WSFMapPackage::CanTravelTo(Rules));
		TestFalse(TEXT("未挂载的目标不能进入"), WSFMapPackage::CanTravelTo(TEXT("/WarSimFramework/Examples/Maps/MissingTarget")));
		TestFalse(TEXT("拒绝短名称"), WSFMapPackage::CanTravelTo(TEXT("MissingTarget")));
		FWSFExperimentList List;
		auto Append = [&](const FString& Package, int32 Count)
		{
			auto& Entry = List.Entries.AddDefaulted_GetRef();
			Entry.Map = TSoftObjectPtr<UWorld>(FSoftObjectPath(Package + TEXT(".") + FPackageName::GetShortName(Package)));
			Entry.Presets.SetNum(Count);
		};
		const FString Extra(TEXT("/WarSimFramework/Examples/Maps/L_09_Extra"));
		Append(Extra, 1);
		for (const TCHAR* Map : GoldenMaps) { Append(Map, FString(Map) == GoldenMaps[0] ? 4 : 2); }
		List.Entries.Swap(1, 4);
		TArray<FVisitCase> Cases;
		FString Error;
		TestTrue(TEXT("乱序与新增地图不改变黄金对照"), BuildVisits(List, Cases, Error) && Cases.Num() == 17
			&& Cases[0].Package == GoldenMaps[0] && Cases.Last().Package == Extra && List.FindPackage(GoldenMaps[0]) == 4);
		List.Entries[4].Presets.AddDefaulted();
		TestTrue(TEXT("原图增加一组预设自动纳入遍历"), BuildVisits(List, Cases, Error) && Cases.Num() == 18
			&& Cases.Last().Preset == 4 && Cases.Last().Seed == 901);
		Append(Extra, 2);
		TestTrue(TEXT("同一包的第二条入口必须拒绝"), !BuildVisits(List, Cases, Error) && Error.Contains(Extra));
		return true;
	}

	/** 真实关卡切换期间不保留世界强引用。与界面共用命令，通过实际跨墙位置检查初始门状态。 */
	class FVisit final : public IAutomationLatentCommand
	{
	public:
		explicit FVisit(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			if (++Wait > 900)
			{
				Test.AddError(FString::Printf(TEXT("等待切图超时，轮次 %d，等待目录 %d"), Visit, bHome));
				return true;
			}
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* View = World ? World->GetSubsystem<UWSFExperimentWorld>() : nullptr;
			if (!View || !View->HasPanel() || View == Previous.Get()) { return false; }
			if (!Test.TestTrue(TEXT("按请求到达目录或战场"), (View->Directory() != nullptr) == bHome)) { return true; }
			if (Instance.IsValid() && Instance.Get() != World->GetGameInstance())
			{
				Test.AddError(TEXT("旅行丢失原游戏实例"));
				return true;
			}
			Instance = World->GetGameInstance();
			if (++Frame == 1)
			{
				if (Submitted > 0)
				{
					// 到新世界面板可用为止，排除额外的稳定等待、截图、手动推演与主动 GC。
					auto& Samples = bHome ? Returns : bRetry ? Retries : Entries;
					Samples.Add(1000.0 * (FPlatformTime::Seconds() - Submitted));
					Submitted = 0;
				}
				int32 Highest = MIN_int32, Winners = 0;
				for (TActorIterator<ADirectionalLight> It(World); It; ++It)
				{
					const int32 Priority = CastChecked<UDirectionalLightComponent>(It->GetLightComponent())->ForwardShadingPriority;
					if (Priority > Highest) { Highest = Priority; Winners = 0; }
					if (Priority == Highest) { ++Winners; }
				}
				Test.TestEqual(TEXT("前向着色只能选中一个最高优先级方向光"), Winners, 1);
				if (bHome && Visit == 0)
				{
#if WITH_EDITOR
					FAssetCompilingManager::Get().FinishAllCompilation();
#endif
					FString Error;
					const auto& List = View->Directory()->Settings;
					const int32 CityEntry = List.FindPackage(TEXT("/WarSimFramework/Examples/Maps/L_08_City"));
					if (!Test.TestTrue(TEXT("城建地图只有一组独立初态"), List.Entries.IsValidIndex(CityEntry)
						&& List.Entries[CityEntry].bMapDefaults && List.Entries[CityEntry].Presets.Num() == 1
						&& List.Entries[CityEntry].DisplayNumber == 8)) { return true; }
					const int32 March = List.FindPackage(TEXT("/WarSimFramework/Examples/Maps/L_07_Campaign"));
					if (!Test.TestTrue(TEXT("战略地图使用独立初态"), List.Entries.IsValidIndex(March)
						&& List.Entries[March].bMapDefaults)) { return true; }
					if (!BuildVisits(List, Cases, Error)) { Test.AddError(Error); return true; }
					if (!View->Entry()) { Test.AddError(TEXT("目录未选中有效地图")); return true; }
					Viewed.Add(UWorld::RemovePIEPrefix(View->Entry()->Map.ToSoftObjectPath().GetLongPackageName()));
				}
				if (!bHome && !View->UsesMapDefaults())
				{
					auto* Scene = AWSFBattleScenario::Find(World);
					if (!Test.TestTrue(*FString::Printf(TEXT("战场就绪 %s"), *View->Message()), Scene && Scene->IsReady()))
					{
						return true;
					}
					Scene->GetBattle()->SetBattlePaused(true);
				}
			}
			if (Frame == 6 && bHome && (Visit == 0 || Visit == Cases.Num() / 2 || Visit == Cases.Num())) { CheckRelease(*World); }
			if (Frame == 10 && FParse::Param(FCommandLine::Get(), TEXT("WSFDirectoryCapture")))
			{
				const TCHAR* Name = bHome && Visit == 0 ? TEXT("Directory.png")
					: !bHome && Visit == 1 ? TEXT("DirectoryGate.png")
					: !bHome && Visit == 2 ? TEXT("DirectorySkills.png") : nullptr;
				if (View->UsesMapDefaults())
				{
					if (Expected.EndsWith(TEXT("L_08_City"))) { Name = TEXT("DirectoryCity.png"); }
					else if (Expected.EndsWith(TEXT("L_10_Conquest"))) { Name = TEXT("DirectoryConquest.png"); }
					else { Name = TEXT("DirectoryCampaign.png"); }
				}
				if (Name) { FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / Name, true, false); }
			}
			if (Frame < 16) { return false; }
			if (bHome)
			{
				if (!Test.TestTrue(TEXT("目录没有残留战局"), !World->GetSubsystem<UWSFBattleWorldSubsystem>()->IsBattleActive()
					&& View->Entry())) { return true; }
				const auto& List = View->Directory()->Settings;
				if (Visit > 0)
				{
					const auto& Prior = Cases[Visit - 1];
					Test.TestTrue(TEXT("返回时恢复原图、种子及预设"), Expected == UWorld::RemovePIEPrefix(View->Entry()->Map.ToSoftObjectPath().GetLongPackageName())
						&& View->Draft().Seed == FString::FromInt(Prior.Seed) && View->Draft().Preset == Prior.Preset);
				}
				if (Visit == Cases.Num())
				{
					Test.TestTrue(TEXT("切换多次仍保留第一关草稿"), View->Select(List.FindPackage(GoldenMaps[0]))
						&& View->Draft().Seed == TEXT("901") && View->Draft().Preset == View->Entry()->Presets.Num() - 1);
					Report(TEXT("进场"), Entries, Cases.Num());
					int32 ExpectedRetries = 0;
					for (const auto& Item : Cases) { ExpectedRetries += Item.bRetry; }
					Report(TEXT("重试"), Retries, ExpectedRetries);
					Report(TEXT("返回"), Returns, Cases.Num());
					View->ResetDraft();
					Test.TestTrue(TEXT("还原本关默认值"), View->Draft().Seed == TEXT("101") && View->Draft().Preset == 0);
					return true;
				}
				const auto& Case = Cases[Visit];
				Expected = Case.Package;
				if (!Test.TestTrue(TEXT("按包名选择实验"), View->Select(List.FindPackage(Expected)))) { return true; }
				Viewed.Add(Expected);
				if (Visit == 0)
				{
					Test.TestFalse(TEXT("越界索引被拒绝"), View->Select(-1));
					for (const TCHAR* Invalid : {TEXT(""), TEXT("12x"), TEXT("-1"), TEXT("2147483648")})
					{
						View->EditSeed(Invalid);
						if (!Test.TestTrue(TEXT("非法种子保留在目录且给出解释"), !View->Enter() && !View->Message().IsEmpty())) { return true; }
					}
					View->EditSeed(TEXT("901"));
				}
				if (Case.Preset != View->Draft().Preset) { View->Cycle(); }
				if (!Test.TestTrue(TEXT("切换实验恢复独立配置"), View->Draft().Preset == Case.Preset
					&& View->Draft().Seed == FString::FromInt(Case.Seed))) { return true; }
				Watch(*World, *View);
				if (!View->Enter()) { Test.AddError(TEXT("无法进入实验 ") + View->Message()); return true; }
				Test.TestFalse(TEXT("拒绝双击重复跳转"), View->Enter());
			}
			else if (View->UsesMapDefaults())
			{
				auto* PC = World->GetFirstPlayerController();
				APawn* Pawn = PC ? PC->GetPawn() : nullptr;
				const auto* Map = Cast<IWSFMapScenario>(Pawn);
				if (!Test.TestTrue(TEXT("地图自主装配并持有交互镜头，无残留战术会话"),
					Map && Map->IsMapReady() && PC->GetViewTarget() == Pawn && Map->DescribeMap() == View->Message()
					&& UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) == Expected
					&& !World->GetSubsystem<UWSFBattleWorldSubsystem>()->IsBattleActive())) { return true; }
				Test.AddInfo(FString::Printf(TEXT("目录往返 | %s | %s | 重试 %d"), *Expected, *View->Message(), bRetry));
				Objects.Add(Pawn);
			}
			else
			{
				auto* Scene = AWSFBattleScenario::Find(World);
				const int32 Seed = Scene->GetActivePreset()->RandomSeed;
				const auto& Case = Cases[Visit];
				const int32 Number = Case.Number;
				const int32 ExpectedSeed = Case.Seed;
				Test.TestTrue(TEXT("实际载入所选地图与种子"), UWorld::RemovePIEPrefix(World->GetOutermost()->GetName()) == Expected
					&& Seed == ExpectedSeed && View->Message().Contains(FString::FromInt(Seed)));
				Test.AddInfo(FString::Printf(TEXT("目录往返 | %s | %s | 重试 %d"), *Expected, *View->Message(), bRetry));
				const auto& Sim = Scene->GetBattle()->GetSimulation();
				const bool bSecond = Number == 1 ? Case.Preset >= 2 : Case.Preset == 1;
				switch (Number)
				{
				case 1:
					Test.TestTrue(TEXT("门和兵种组合准确"), Scene->GetTroopName() == (bSecond ? TEXT("Cavalry") : TEXT("Infantry"))
						&& Scene->GetGates().Num() == 2 && Scene->GetGates()[0].bClosed == (Case.Preset % 2 == 1));
					break;
				case 2:
					Test.TestTrue(TEXT("只改变第一队人数"), Sim.GetSquads().Num() == 4
						&& Sim.GetSquads()[0].InitialCount == (bSecond ? 9 : 18) && Sim.GetSquads()[1].InitialCount == 15);
					break;
				case 3:
					Test.TestTrue(TEXT("实际射手弹道与预设一致"), Sim.GetSquads()[0].TrajectoryType ==
						(bSecond ? EWSFProjectileTrajectory::ParabolicArc : EWSFProjectileTrajectory::DirectFlat));
					break;
				case 4:
					Test.TestTrue(TEXT("渡口兵种切换保留蓄水条件"), Scene->GetTroopName() == (bSecond ? TEXT("Cavalry") : TEXT("Infantry"))
						&& !Scene->GetGates().IsEmpty() && Scene->GetGates()[0].bClosed);
					break;
				case 5:
					Test.TestEqual(TEXT("昼夜判定随时辰切换"), Sim.GetEnvironment().IsNightBattle(), bSecond);
					break;
				case 9:
					Test.TestTrue(TEXT("昼夜会战均保留双方完整编制与两位主将"), Sim.GetEnvironment().IsNightBattle() == bSecond
						&& Sim.GetSquads().Num() == 16 && Sim.GetHeroes().Num() == 2 && Sim.GetUnits().NumUnits == 1602);
					// 从实际目录选择的初态开战，验证烘焙版也能按逻辑步运行。只在自动化中推进一秒，
					// 重试仍检查初态，借此排除上次会战的时间和昼夜状态残留。
					{
						auto& Battle = *Scene->GetBattle();
						// 世界可在视口就绪前推进布阵逻辑，正战计时才是重试后必须归零的值。
						const int64 StartTick = Battle.GetStepAccumulator().CurrentTickIndex;
						if (!Test.TestTrue(TEXT("会战从布阵开始"), Sim.GetElapsedCombatSeconds() == 0.f
							&& Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Battle.BeginCombatPhase())) { return true; }
						for (int32 Step = 0; Step < 30; ++Step)
						{
							if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("会战开战后无法推进")); return true; }
						}
						Test.TestTrue(TEXT("会战推进一秒且时辰不变"), Battle.GetStepAccumulator().CurrentTickIndex - StartTick == 30
							&& FMath::IsNearlyEqual(Sim.GetElapsedCombatSeconds(), 1.f, 1.e-4f)
							&& Sim.GetPhase() == EWSFBattlePhase::CombatActive && Sim.GetEnvironment().IsNightBattle() == bSecond);
						Test.AddInfo(FString::Printf(TEXT("目录开战 | 夜间 %d 人数 %d 步数 30 重试 %d"),
							int32(Sim.GetEnvironment().IsNightBattle()), Sim.GetUnits().NumUnits, int32(bRetry)));
					}
					break;
				case 6:
					Test.TestTrue(TEXT("武将模板及装备随预设切换"), Sim.GetHeroes().Num() == 1
						&& Sim.GetHeroes()[0].HeroRowName == (bSecond ? TEXT("Engineer") : TEXT("Commander"))
						&& Sim.GetHeroes()[0].Skills.Num() == (bSecond ? 5 : 4));
					break;
				}
				if (Number && Number != 1 && Number != 4) { Test.TestTrue(TEXT("不继承兵种覆盖"), Scene->Options.TroopRow.IsNone()); }
				if (Visit < 2)
				{
					if (!Test.TestTrue(TEXT("主队与中门按选择装配"), Scene->GetTroopName() == TEXT("Infantry")
						&& Scene->GetGates().Num() == 2 && Scene->GetGates()[0].bClosed == (Visit == 1))) { return true; }
					auto* Battle = Scene->GetBattle();
					const auto& Units = Battle->GetSimulation().GetUnits();
					// 新世界首帧可能早于自动化接管。以世界逻辑步为准，另列自动和手动部分，
					// 避免把切图时长或视口帧率差异当成行军路径改变。
					const int64 BeforePause = Battle->GetStepAccumulator().CurrentTickIndex;
					int32 Steps = 0;
					while (Steps < 900 && Units.Pos2D[0].X < 0 && Battle->StepPausedBattle()) { ++Steps; }
					const int64 Arrival = Battle->GetStepAccumulator().CurrentTickIndex;
					Test.TestEqual(TEXT("接管前后步数合计"), Arrival, BeforePause + Steps);
					Test.AddInfo(FString::Printf(TEXT("目录选路 | 种子 %d 中门关闭 %d 步数 %lld 首员 X %.1f Y %.1f"),
						Seed, Visit, Arrival, Units.Pos2D[0].X, Units.Pos2D[0].Y));
					Test.AddInfo(FString::Printf(TEXT("目录计步 | 重试 %d 接管前 %lld 手动 %d 合计 %lld"),
						int32(bRetry), BeforePause, Steps, Arrival));
					if (bRetry)
					{
						Test.TestTrue(TEXT("相同预设重试在同一步到达同一落点"),
							Arrival == PreviousArrival && Units.Pos2D[0] == PreviousPosition);
					}
					PreviousArrival = Arrival;
					PreviousPosition = Units.Pos2D[0];
					Test.TestTrue(TEXT("开门直行，闭门绕北"), Units.Pos2D[0].X >= 0
						&& FMath::Abs(Units.Pos2D[0].Y - (Visit ? -1700.f : 0.f)) <= 250.f);
				}
			}
			if (!bHome)
			{
				Watch(*World, *View);
				if (!bRetry && Cases[Visit].bRetry)
				{
					if (!Test.TestTrue(TEXT("原条件重试只允许提交一次"), View->Retry() && !View->Retry())) { return true; }
					Previous = View;
					Wait = Frame = 0;
					bRetry = true;
					return false;
				}
				bRetry = false;
				if (!Test.TestTrue(TEXT("可返回原目录"), View->Return() && !View->Return())) { return true; }
				++Visit;
			}
			Previous = View;
			bHome = !bHome;
			Wait = Frame = 0;
			return false;
		}
	private:
		/** 只登记弱引用。即使本次是同地图重试，也要求旧的输入和显示对象彻底释放。 */
		void Watch(UWorld& World, UWSFExperimentWorld& View)
		{
			Objects.Add(&World);
			Objects.Add(&View);
			Objects.Add(World.GetFirstPlayerController());
			Objects.Add(World.GetSubsystem<UWSFBattleWorldSubsystem>());
			if (auto* Scene = AWSFBattleScenario::Find(&World))
			{
				Objects.Add(Scene);
				Objects.Add(Scene->Preset.Get());
				if (auto* Crowd = Scene->GetCrowd()) { Objects.Add(Crowd); }
			}
			Panels.Add(View.GetPanel());
			Submitted = FPlatformTime::Seconds();
		}

		void CheckRelease(UWorld& World)
		{
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			int32 Alive = 0;
			for (const auto& Item : Objects)
			{
				if (Item.IsValid(true)) { ++Alive; }
			}
			int32 Widgets = 0;
			for (const auto& Panel : Panels) { Widgets += Panel.IsValid() ? 1 : 0; }
			int32 Drafts = 0;
			const auto Bytes = World.GetGameInstance()->GetSubsystem<UWSFExperimentSession>()->MeasureStorage(Drafts);
			Test.AddInfo(FString::Printf(TEXT("目录负载 | 返回 %d 次 GC 后 | 旧对象 %d/%d 旧面板 %d/%d 草稿 %d 会话 %llu B 进程驻留 %.1f MiB"),
				Visit, Alive, Objects.Num(), Widgets, Panels.Num(), Drafts, uint64(Bytes),
				FPlatformMemory::GetStats().UsedPhysical / 1048576.0));
			Test.TestEqual(TEXT("旧世界及战场对象回收"), Alive, 0);
			Test.TestEqual(TEXT("旧视口面板释放"), Widgets, 0);
			Test.TestEqual(TEXT("每图只存一份草稿"), Drafts, Viewed.Num());
		}

		void Report(const TCHAR* Action, TArray<double>& Times, int32 Count)
		{
			if (!Test.TestEqual(TEXT("切图样本数"), Times.Num(), Count)) { return; }
			Times.Sort();
			double Sum = 0;
			for (double Time : Times) { Sum += Time; }
			Test.AddInfo(FString::Printf(TEXT("目录负载 | %s %d 次 均值 %.1f 峰值 %.1f ms"), Action, Count, Sum / Count, Times.Last()));
		}

		TArray<FVisitCase> Cases;
		TSet<FString> Viewed;
		TArray<TWeakObjectPtr<UObject>> Objects;
		TArray<TWeakPtr<SWidget>> Panels;
		TArray<double> Entries, Retries, Returns;
		double Submitted = 0;
		FAutomationTestBase& Test;
		TWeakObjectPtr<UWSFExperimentWorld> Previous;
		TWeakObjectPtr<UGameInstance> Instance;
		FString Expected;
		int64 PreviousArrival = 0;
		FVector2f PreviousPosition = FVector2f::ZeroVector;
		int32 Visit = 0, Wait = 0, Frame = 0;
		bool bHome = true;
		bool bRetry = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryTest, "WarSim.Interactive.ExperimentDirectory",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FDirectoryTest::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_00_Showcase"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FVisit>(*this));
		return true;
	}
}

#endif

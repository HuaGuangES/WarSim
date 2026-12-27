// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "AssetCompilingManager.h"
#include "Engine/DataTable.h"
#include "Data/WSFTroopTypes.h"
#include "Engine/GameViewportClient.h"
#include "Tests/AutomationCommon.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "UI/WSFBattleSandboxMode.h"
#include "UnrealClient.h"
#include "Organization/WSFGroupDefinition.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"

namespace WSFGrandBattleTests
{
	/** 只观察正式场景。相同种子重开，两局只改变首道军令，第 240 步前记录阵线并统一推进。 */
	class FPlay final : public IAutomationLatentCommand
	{
	public:
		explicit FPlay(FAutomationTestBase& InTest) : Test(InTest) {}
		~FPlay()
		{
			if (StatsOwner.IsValid() && StatsOwner->GetWorld() && StatsOwner->GetWorld()->GetGameViewport()
				&& StatsOwner->GetWorld()->GetGameViewport()->IsStatEnabled(TEXT("Unit")))
			{
				StatsOwner->ConsoleCommand(TEXT("stat unit"));
			}
		}

		virtual bool Update() override
		{
			// 每个引擎帧至多推进一次，防止同一渲染帧执行多个潜伏命令造成统计偏差。
			if (LastFrame == GFrameCounter) { return false; }
			LastFrame = GFrameCounter;
			if (CaptureDelay > 0)
			{
				if (--CaptureDelay == 2)
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("GrandReport.png"), true, false);
				}
				return false;
			}
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			if (!Scene || !Scene->IsReady() || !Scene->GetCrowd() || !PC || !Cast<AWSFBattleSandboxHUD>(PC->GetHUD()))
			{
				Test.AddError(TEXT("会战场景、控制器或表现未装配"));
				return true;
			}
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			if (Run == 2) { return CheckBoundary(*Scene); }
			auto* View = World->GetGameViewport();
			if (Warmup == 0)
			{
				// 不同宿主完成首帧加载前可能已跑过几个布阵步。两局统一从场景重开的第零步开始。
				if (!Test.TestTrue(TEXT("按原条件重开"), Scene->RestartScenario({}))) { return true; }
				Battle.SetBattlePaused(true);
				Cooldowns = Sim.GetUnits().AttackCooldown;
				FAssetCompilingManager::Get().FinishAllCompilation();
				if (!Run && View && FParse::Param(FCommandLine::Get(), TEXT("WSFMeasureUnit"))
					&& !FParse::Param(FCommandLine::Get(), TEXT("WSFGrandCapture"))
					&& !View->IsStatEnabled(TEXT("Unit")))
				{
					StatsOwner = PC;
					PC->ConsoleCommand(TEXT("stat unit"));
				}
				int32 Left = 0, Right = 0;
				TSet<FName> Troops;
				for (const auto& Squad : Sim.GetSquads())
				{
					(Squad.FactionId == Sim.GetLeftFactionId() ? Left : Right) += Squad.AliveCount;
					Troops.Add(Squad.TroopRowName);
				}
				if (!Test.TestTrue(TEXT("会战重置为白昼布阵，双方各八百士兵并有两名武将"),
					Battle.GetStepAccumulator().CurrentTickIndex == 0 && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment
					&& !Sim.GetEnvironment().IsNightBattle()
					&& Sim.GetSquads().Num() == 16 && Troops.Num() == 4 && Left == 800 && Right == 800
					&& Sim.GetHeroes().Num() == 2 && Sim.GetInitialOverlapCount() == 0
					&& Scene->GetActivePreset()->RandomSeed == 109 && Battle.GetSessionRevision() != Session))
				{
					return true;
				}
				Session = Battle.GetSessionRevision();
			}
			if (++Warmup <= 12) { return false; }
			if (!Run && (Steps == 0 || Steps == 240) && FParse::Param(FCommandLine::Get(), TEXT("WSFGrandCapture")))
			{
				FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() /
					(Steps ? TEXT("GrandContact.png") : TEXT("GrandOpening.png")), true, false);
			}
			if (Steps == 0)
			{
				if (!Test.TestTrue(TEXT("擂鼓开战并受理首道军令"), Battle.BeginCombatPhase()
					&& Sim.IssueMacroCommand(Sim.GetLeftFactionId(), Run ? EWSFMacroCommandType::HoldAndBrace
						: EWSFMacroCommandType::AdvanceAndEngage))) { return true; }
			}
			else
			{
				// 采样来自视口上一帧，GPU 计时可延迟返回。只比较分布，不作逐步归因。
				Frames.Add((FPlatformTime::Seconds() - Previous) * 1000);
				if (const auto* Unit = View ? View->GetStatUnitData() : nullptr)
				{
					if (Unit->RawGameThreadTime > 0) { Game.Add(Unit->RawGameThreadTime); }
					if (Unit->RawGPUFrameTime[0] > 0) { GPU.Add(Unit->RawGPUFrameTime[0]); }
				}
			}
			if (Steps == 240)
			{
				float Front = 0;
				for (const auto& Squad : Sim.GetSquads())
				{
					if (Squad.FactionId == Sim.GetLeftFactionId()) { Front += Squad.AnchorPos2D.X / 8; }
				}
				if (!Run) { FirstFront = Front; }
				else { Test.TestTrue(TEXT("驻守与推进改变阵心位置"), Front < FirstFront - 100.f); }
				Test.AddInfo(FString::Printf(TEXT("会战阵线 | %d | 240 步左侧平均阵心 X %.1f cm"), Run, Front));
				if (!Test.TestTrue(TEXT("第八秒受理统一推进"), Sim.IssueMacroCommand(Sim.GetLeftFactionId(),
					EWSFMacroCommandType::AdvanceAndEngage))) { return true; }
			}
			Previous = FPlatformTime::Seconds();
			if (!Battle.StepPausedBattle() || ++Steps > 3600)
			{
				Test.AddError(TEXT("会战未能在 120 秒内正常结束"));
				return true;
			}
			Logic.Add((FPlatformTime::Seconds() - Previous) * 1000);
			// 在计时区外统计普攻冷却启动。每十五秒记录各团在场、士气、溃退及仍然参战的主将。
			const auto& Units = Sim.GetUnits();
			for (int32 Index = 0; Index < Units.NumUnits; ++Index)
			{
				Attacks += Units.AttackCooldown[Index] > Cooldowns[Index];
				Cooldowns[Index] = Units.AttackCooldown[Index];
			}
			if (Steps % 450 == 0 || Sim.GetPhase() == EWSFBattlePhase::Settlement)
			{
				FString Details;
				for (const auto& Squad : Sim.GetSquads())
				{
					Details += FString::Printf(TEXT(" %d/%.0f%s"), Squad.AliveCount, Squad.CurrentMorale,
						Squad.bIsRouting ? TEXT("*") : TEXT(""));
				}
				for (const auto& Hero : Sim.GetHeroes())
				{
					Details += FString::Printf(TEXT(" 将%d"), int(Units.bAlive[Hero.UnitSoAIndex]));
				}
				Test.AddInfo(FString::Printf(TEXT("会战分段 | %d | 步 %d 普攻 %d 在场/士气(*溃) %s"), Run, Steps, Attacks, *Details));
				Attacks = 0;
			}
			if (Sim.GetPhase() != EWSFBattlePhase::Settlement) { return false; }
			const auto& Result = Sim.GetSettlementResult();
			TSet<FWSFSquadId> Seen;
			int32 LeftAlive = 0, RightAlive = 0, Killed = 0, Captured = 0;
			for (const auto& Row : Result.SquadOutcomes)
			{
				const auto* Squad = Sim.GetSquads().FindByPredicate([&](const auto& S) { return S.SquadId == Row.SquadId; });
				if (!Test.TestTrue(TEXT("逐团核对身份和幸存、阵亡、被俘人数"), Squad && !Seen.Contains(Row.SquadId)
					&& Row.SurvivingCount + Row.KilledCount + Row.CapturedCount == Squad->InitialCount)) { return true; }
				Seen.Add(Row.SquadId);
				(Squad->FactionId == Sim.GetLeftFactionId() ? LeftAlive : RightAlive) += Row.SurvivingCount;
				Killed += Row.KilledCount;
				Captured += Row.CapturedCount;
			}
			Test.TestTrue(TEXT("双方交战且战报完整"), Steps > 240 && Seen.Num() == 16 && Killed > 0
				&& Result.EndReason != EWSFBattleEndReason::None && LeftAlive + RightAlive + Killed + Captured == 1600);
			Test.AddInfo(FString::Printf(TEXT("会战结果 | %d | %d 步 正战 %.2f 秒 %s 胜方 %d 左右幸存 %d/%d 阵亡 %d 被俘 %d"),
				Run, Steps, Result.ElapsedBattleSeconds, *UEnum::GetValueAsString(Result.EndReason),
				Result.WinnerFactionId.GetIndex(), LeftAlive, RightAlive, Killed, Captured));
			Report(TEXT("逻辑步"), Logic);
			Report(TEXT("帧间隔"), Frames);
			Report(TEXT("游戏线程"), Game);
			Report(TEXT("GPU"), GPU);
			// 两种经过验证的开场都应在默认限时内自然分胜负。允许战术演进改变胜方和耗时。
			Test.TestTrue(TEXT("会战正战结束时已有胜方"), Result.WinnerFactionId.IsValid() && !Result.bIsDrawTimeout);
			if (++Run == 2)
			{
				ExpectedEnd = Result.EndReason;
				ExpectedWinner = Result.WinnerFactionId;
				return false;
			}
			if (FParse::Param(FCommandLine::Get(), TEXT("WSFGrandCapture"))) { CaptureDelay = 6; }
			Steps = Warmup = 0;
			return false;
		}

	private:
		void Report(const TCHAR* Label, TArray<double>& Samples)
		{
			if (Samples.IsEmpty()) { return; }
			Samples.Sort();
			const int32 N = Samples.Num();
			int32 Slow = 0;
			for (const double Value : Samples) { Slow += Value > 1000.0 / 30; }
			Test.AddInfo(FString::Printf(TEXT("会战计时 | %d | %s %d 样本 P95 %.3f P99 %.3f 峰值 %.3f ms 超时 %d"),
				Run, Label, N, Samples[(95 * N - 1) / 100], Samples[(99 * N - 1) / 100], Samples.Last(), Slow));
			Samples.Reset();
		}
		FAutomationTestBase& Test;
		TWeakObjectPtr<APlayerController> StatsOwner;
		uint64 Session = 0, LastFrame = MAX_uint64;
		int32 Steps = 0, Run = 0, Warmup = 0, CaptureDelay = 0;
		double Previous = 0;
		float FirstFront = 0;
		int32 Attacks = 0;
		bool CheckBoundary(AWSFBattleScenario& Scene);
		int32 Replay = 0;
		EWSFBattleEndReason ExpectedEnd = EWSFBattleEndReason::None;
		FWSFFactionId ExpectedWinner;
		TArray<float> Cooldowns;
		TArray<double> Logic, Frames, Game, GPU;
	};


	/** 按前一局实测终步复演，到结算前两步才操作场外侧空地，不在正常两局计时中插入扰动。 */
	bool FPlay::CheckBoundary(AWSFBattleScenario& Scene)
	{
		auto& Battle = *Scene.GetBattle();
		auto& Sim = Battle.GetSimulation();
		const FVector2f Site(-4700, -4600);
		if (!Replay)
		{
			if (!Test.TestTrue(TEXT("结算后重开"), Scene.RestartScenario({}))) { return true; }
			Battle.SetBattlePaused(true);
			if (!Test.TestTrue(TEXT("复演先守后进"), Battle.BeginCombatPhase()
				&& Sim.IssueMacroCommand(Sim.GetLeftFactionId(), EWSFMacroCommandType::HoldAndBrace))) { return true; }
		}
		for (int32 I = 0; I < 16 && Replay < Steps - 2; ++I)
		{
			if (Replay == 240 && !Sim.IssueMacroCommand(Sim.GetLeftFactionId(), EWSFMacroCommandType::AdvanceAndEngage))
			{
				Test.AddError(TEXT("复演改令失败"));
				return true;
			}
			if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("终局复演提前中断")); return true; }
			++Replay;
		}
		if (Replay < Steps - 2) { return false; }
		const uint64 Before = Battle.GetSessionRevision();
		TWeakObjectPtr<AWSFBattleCrowdRendererActor> Old = Scene.GetCrowd();
		FWSFScenarioOptions Bad;
		Bad.SquadSizes.Add(999, 1);
		if (!Test.TestTrue(TEXT("无效部署拒绝且保留原局、暂停和表现"),
			!Scene.RestartScenario(Bad) && Scene.IsReady() && Battle.GetSessionRevision() == Before
			&& Battle.IsBattlePaused() && Old.IsValid() && Scene.GetCrowd() == Old.Get()
			&& Battle.GetStepAccumulator().CurrentTickIndex == Replay)) { return true; }
		const float Base = Sim.GetBattleField().SampleGroundHeight(Site);
		Sim.SandboxDeformTerrainCircle(Site, 250, 120);
		Test.TestTrue(TEXT("临近结算抬高地表"), Sim.GetBattleField().SampleGroundHeight(Site) > Base);
		if (!Test.TestTrue(TEXT("末两步结算正常"), Battle.StepPausedBattle() && Battle.StepPausedBattle()
			&& Sim.GetPhase() == EWSFBattlePhase::Settlement && Sim.GetSettlementResult().SquadOutcomes.Num() == 16
			&& Sim.GetSettlementResult().EndReason == ExpectedEnd && Sim.GetSettlementResult().WinnerFactionId == ExpectedWinner))
		{ return true; }
		for (int32 Pass = 0; Pass < 3; ++Pass)
		{
			if (!Test.TestTrue(TEXT("重复重开释放旧表现并复位地形、人数和时钟"), Scene.RestartScenario({})
				&& !Old.IsValid() && Scene.GetCrowd() && Sim.GetUnits().NumUnits == 1602
				&& Sim.GetBattleField().SampleGroundHeight(Site) == Base
				&& Battle.GetStepAccumulator().CurrentTickIndex == 0)) { return true; }
			Old = Scene.GetCrowd();
		}
		Test.AddInfo(FString::Printf(TEXT("会战边界 | 第 %d 步拒绝非法重开并改地形，第 %d 步正常结算，连续重开 3 次"), Replay, Steps));
		return true;
	}

	/** 利用正式编组入口复现初版远距离相持。只在测试中构造变体，不修改共享预设或兵种表。 */
	class FVariants final : public IAutomationLatentCommand
	{
	public:
		explicit FVariants(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			auto* Scene = AWSFBattleScenario::Find(AutomationCommon::GetAnyGameWorld());
			if (!Scene || !Scene->IsReady()) { Test.AddError(TEXT("会战未就绪")); return true; }
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			if (!Step)
			{
				auto* Preset = DuplicateObject(Scene->Preset.Get(), Scene);
				Scene->Preset = Preset;
				Preset->Groups.Reset();
				Preset->RandomSeed = Mode < 2 ? 109 : 239;
				FWSFScenarioOptions Options;
				for (int32 Id = 1; Id <= 16; ++Id)
				{
					if (Mode == 2)
					{
						if (Id == 1) { Options.PrimarySquadSize = 16; }
						else { Options.SquadSizes.Add(Id, 16); }
						continue;
					}
					auto* Group = NewObject<UWSFGroupDefinition>(Preset);
					Preset->Groups.Add(Group);
					Group->LeaderSquadNumber = Mode == 0 ? Id : 0;
					auto& Item = Group->Squads.AddDefaulted_GetRef();
					Item.SquadNumber = Id;
					Item.Formation = NewObject<UWSFFormationProfile>(Group);
					Item.Formation->Layout = EWSFSlotLayout::Line;
					Item.Formation->Columns = 10;
					Item.Formation->Spacing = Item.Formation->RowSpacing = 110;
					Item.Formation->bFitUnitRadius = true;
				}
				if (!Test.TestTrue(TEXT("变体装配"), Scene->RestartScenario(Options))) { return true; }
				Battle.SetBattlePaused(true);
				Sim.SetOpponentAIDirector(nullptr);
				if (!Test.TestTrue(TEXT("变体开战并向两方下达推进令"), Battle.BeginCombatPhase()
					&& Sim.IssueMacroCommand(Sim.GetLeftFactionId(), EWSFMacroCommandType::AdvanceAndEngage)
					&& Sim.IssueMacroCommand(Sim.GetRightFactionId(), EWSFMacroCommandType::AdvanceAndEngage))) { return true; }
			}
			for (int32 I = 0; I < 12 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I)
			{
				if (!Battle.StepPausedBattle()) { Test.AddError(TEXT("变体步进失败")); return true; }
				++Step;
			}
			if (Step < (Mode == 2 ? 3600 : 900) && Sim.GetPhase() != EWSFBattlePhase::Settlement) { return false; }
			int32 Loss[2] = {}, Count = 0;
			for (const auto& Squad : Sim.GetSquads())
			{
				Count += Squad.InitialCount;
				Loss[Squad.FactionId == Sim.GetLeftFactionId() ? 0 : 1] += Squad.InitialCount - Squad.AliveCount;
			}
			Test.AddInfo(FString::Printf(TEXT("会战变体 | %d | 种子 %d 编制 %d 步 %d 减员 %d/%d"), Mode,
				Scene->GetActivePreset()->RandomSeed, Count, Step, Loss[0], Loss[1]));
			Test.TestTrue(TEXT("远距离开场后双方均接敌造成减员"), Count == (Mode == 2 ? 256 : 1600) && Loss[0] && Loss[1]);
			if (Mode == 2)
			{
				const auto& Result = Sim.GetSettlementResult();
				int32 Total = 0;
				for (const auto& Row : Result.SquadOutcomes)
				{
					Total += Row.SurvivingCount + Row.KilledCount + Row.CapturedCount;
				}
				Test.TestTrue(TEXT("缩编结算人数守恒"), Sim.GetPhase() == EWSFBattlePhase::Settlement
					&& Result.SquadOutcomes.Num() == 16 && Total == Count);
			}
			Step = 0;
			return ++Mode == 3;
		}
	private:
		FAutomationTestBase& Test;
		int32 Mode = 0, Step = 0;
	};

	/** 可选长测。两军先固守再同时推进，每个种子将整套编制交换左右，避免把出生侧当成兵种优势。
	 * 响应以军团阵心平均前移半米为准。首击按普通攻击冷却启动记录，追击另计。 */
	class FTempo final : public IAutomationLatentCommand
	{
	public:
		explicit FTempo(FAutomationTestBase& InTest) : Test(InTest) {}
		bool Update() override
		{
			auto* Scene = AWSFBattleScenario::Find(AutomationCommon::GetAnyGameWorld());
			if (!Scene || !Scene->IsReady()) { Test.AddError(TEXT("节奏样本未就绪")); return true; }
			auto& Battle = *Scene->GetBattle();
			auto& Sim = Battle.GetSimulation();
			const int32 Seeds[] = {109, 239, 613};
			const int32 Seed = Seeds[(Run / 2) % UE_ARRAY_COUNT(Seeds)];
			const bool bDurable = Run >= 2 * UE_ARRAY_COUNT(Seeds);
			const bool bSwap = Run % 2 != 0;
			if (!Step)
			{
				Scene->Preset = DuplicateObject(Scene->Preset.Get(), Scene);
				Scene->Preset->RandomSeed = Seed;
				// 后半组只改变士兵耐久。复制临时表一次，不修改共享兵种资产或战斗规则。
				if (bDurable && Run == 2 * UE_ARRAY_COUNT(Seeds))
				{
					auto* Table = DuplicateObject(Scene->Preset->TroopTable.Get(), Scene->Preset.Get());
					Scene->Preset->TroopTable = Table;
					for (const FName Name : Table->GetRowNames())
					{
						auto* Row = Table->FindRow<FWSFTroopTableRow>(Name, TEXT("Tempo"));
						if (!Row) { Test.AddError(TEXT("节奏样本缺少兵种")); return true; }
						Row->MaxHealth *= 1.5f;
					}
				}
				FWSFScenarioOptions Options;
				// 只替换同占地后排。前排和两翼保留原部署，主将与地形保持一致。
				for (int32 Id : {5, 6, 13, 14})
				{
					Options.SquadTroops.Add(Id, (Id <= 8) != bSwap ? FName(TEXT("Infantry")) : FName(TEXT("Archer")));
				}
				if (!Test.TestTrue(TEXT("换边重开"), Scene->RestartScenario(Options))) { return true; }
				Battle.SetBattlePaused(true);
				Sim.SetOpponentAIDirector(nullptr);
				if (!Battle.BeginCombatPhase() || !Order(Sim, EWSFMacroCommandType::HoldAndBrace))
				{
					Test.AddError(TEXT("未接受开场固守"));
					return true;
				}
				const auto& Units = Sim.GetUnits();
				Cooldowns.Reset();
				for (int32 U = 0; U < Units.NumUnits; ++U) { Cooldowns.Add(Units.AttackCooldown[U]); }
				First = Pursuit = Reply[0] = Reply[1] = 0;
			}
			for (int32 I = 0; I < 15 && Sim.GetPhase() != EWSFBattlePhase::Settlement; ++I)
			{
				if (Step == Release)
				{
					if (!Order(Sim, EWSFMacroCommandType::AdvanceAndEngage)) { Test.AddError(TEXT("改令未受理")); return true; }
					for (int32 Side = 0; Side < 2; ++Side) { Base[Side] = Front(Sim, Side); }
				}
				Pursuit += Sim.GetPhase() == EWSFBattlePhase::Pursuit;
				if (!Battle.StepPausedBattle() || ++Step > 3600) { Test.AddError(TEXT("节奏样本未正常结算")); return true; }
				if (!First)
				{
					const auto& Units = Sim.GetUnits();
					for (int32 U = 0; U < Cooldowns.Num(); ++U)
					{
						if (Units.AttackCooldown[U] > Cooldowns[U]) { First = Step; break; }
						Cooldowns[U] = Units.AttackCooldown[U];
					}
				}
				if (Step > Release)
				{
					for (int32 Side = 0; Side < 2; ++Side)
					{
						if (!Reply[Side] && Front(Sim, Side) >= Base[Side] + 50.f) { Reply[Side] = Step - Release; }
					}
				}
			}
			if (Sim.GetPhase() != EWSFBattlePhase::Settlement) { return false; }
			const auto& Result = Sim.GetSettlementResult();
			int32 Total = 0;
			for (const auto& Row : Result.SquadOutcomes) { Total += Row.SurvivingCount + Row.KilledCount + Row.CapturedCount; }
			Test.TestTrue(TEXT("双方响应推进、发生普攻、战报守恒"), Reply[0] && Reply[1] && First && Total == 1600 && Result.SquadOutcomes.Num() == 16);
			Test.AddInfo(FString::Printf(TEXT("节奏换边 | 耐久 %.1f 种子 %d 步兵后排%s | 改令响应 %d/%d 步 首击 %.2f 正战 %.2f 追击 %.2f 总计 %.2f 秒 胜方 %d"),
				bDurable ? 1.5 : 1., Seed, bSwap ? TEXT("右") : TEXT("左"), Reply[0], Reply[1], First / 30., Result.ElapsedBattleSeconds,
				Pursuit / 30., Step / 30., Result.WinnerFactionId.GetIndex()));
			Step = 0;
			return ++Run == 4 * UE_ARRAY_COUNT(Seeds);
		}
	private:
		static bool Order(FWSFBattleSimulation& Sim, EWSFMacroCommandType Command)
		{
			return Sim.IssueMacroCommand(Sim.GetLeftFactionId(), Command) && Sim.IssueMacroCommand(Sim.GetRightFactionId(), Command);
		}
		static float Front(const FWSFBattleSimulation& Sim, int32 Side)
		{
			float Sum = 0;
			int32 Count = 0;
			for (const auto& Squad : Sim.GetSquads())
			{
				if ((Squad.FactionId == Sim.GetLeftFactionId()) == (Side == 0))
				{
					Sum += Side ? -Squad.AnchorPos2D.X : Squad.AnchorPos2D.X;
					++Count;
				}
			}
			return Sum / FMath::Max(1, Count);
		}
		static constexpr int32 Release = 120;
		FAutomationTestBase& Test;
		TArray<float> Cooldowns;
		int32 Run = 0, Step = 0, First = 0, Pursuit = 0, Reply[2] = {};
		float Base[2] = {};
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGrandVariants, "WarSim.Interactive.GrandBattleVariants",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FGrandVariants::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.GrandBattle"), AWSFBattleSandboxMode::StaticClass());
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FVariants>(*this));
		if (FParse::Param(FCommandLine::Get(), TEXT("WSFTempo")))
		{
			FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FTempo>(*this));
		}
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FGrandBattle, "WarSim.Interactive.GrandBattle",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FGrandBattle::RunTest(const FString&)
	{
		const auto* Map = WSFMarchTests::FindMap(TEXT("WSF.GrandBattle"), AWSFBattleSandboxMode::StaticClass());
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlay>(*this));
		return true;
	}
}

#endif

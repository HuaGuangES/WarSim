// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "UI/WSFMarchSandbox.h"
#include "Debug/WSFSandboxNavigation.h"
#include "AssetCompilingManager.h"
#include "GameFramework/HUDHitBox.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

namespace WSFMarchTests
{
	/** 在同一地图分别检验渡河、封坝静置、战中放水和重开。
	 *  不改高程或仿真缓存，只走场景和控制器入口。计时完全使用固定逻辑步。
	 */
	class FPlayWaterCrossing final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayWaterCrossing(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetGates().Num() != 1)
			{
				Test.AddError(TEXT("渡口场景未完成装配"));
				return true;
			}
			auto& Battle = *Scene->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Env = Sim.GetEnvironmentSimulator();
			const auto& Field = Sim.GetBattleField();
			const auto Ford = Field.WorldToCell(FVector2f(0, 100));
			const auto Dam = Field.WorldToCell(FVector2f(0, -500));
			const auto Pool = Field.WorldToCell(FVector2f(0, -900));
			const auto Total = [&]()
			{
				double Sum = 0;
				for (const float Depth : Env.GetWaterDepthCells()) { Sum += Depth; }
				return Sum;
			};
			const auto DepthAt = [&](FIntPoint Cell) { return Env.GetWaterDepth(Field.GetCellIndex(Cell)); };
			const auto Free = [&]()
			{
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetSquadMovementBody(Scene->GetPrimarySquad(), Costs);
				return Sim.GetObstacleField().IsFree(Field, Field.CellToWorldCenter(Ford), Body);
			};
			const auto Ready = [&]()
			{
				return Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Battle.IsBattlePaused()
					&& Scene->GetGates()[0].bClosed && Sim.GetCellElement(Dam).bWaterDamBarrier
					&& DepthAt(Pool) == 520 && DepthAt(Ford) == 30 && Free() && Total() == 48460;
			};
			const auto Step = [&]()
			{
				if (Scene->StepOnce()) { return true; }
				Test.AddError(Scene->LastMessage);
				return false;
			};
			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				if (!Test.TestTrue(TEXT("初始蓄水量、坝格和渡口净空正确"), Ready())) { return true; }
				break;
			case 8:
				Capture(TEXT("Closed"));
				break;
			case 11:
			{
				FVector2D Screen;
				if (!Test.TestTrue(TEXT("投影东岸"), Player->ProjectWorldLocationToScreen(FVector(1100, 100, 220), Screen, false))) { return true; }
				Player->PickDestination(Screen);
				const auto Primary = Scene->GetPrimarySquad();
				if (!Test.TestTrue(TEXT("接到渡河军令"), Scene->GetMarchProgress(Primary).Goal.Equals(FVector2D(1100, 100), .1))) { return true; }
				int32 Steps = 0;
				while (Steps < 750 && Scene->GetMarchProgress(Primary).Status != EWSFMarchStatus::Arrived)
				{
					if (!Step()) { return true; }
					++Steps;
				}
				Test.AddInfo(FString::Printf(TEXT("渡口 | 布阵行军 %d 步 | 水深 %.2f | 总水柱 %.3f"), Steps, DepthAt(Ford), Total()));
				Test.TestTrue(TEXT("开战前全队渡河，布阵不消耗蓄水"), Steps < 750 && DepthAt(Ford) == 30 && Total() == 48460);
				Player->ExecuteAction(EAction::Reset);
				break;
			}
			case 15:
				if (!Test.TestTrue(TEXT("重开恢复初始状态"), Ready())) { return true; }
				Player->ExecuteAction(EAction::Combat);
				for (int32 I = 0; I < 180; ++I) { if (!Step()) { return true; } }
				if (!Test.TestTrue(TEXT("战中封坝保水，渡口可站立"), Sim.GetPhase() == EWSFBattlePhase::CombatActive
					&& DepthAt(Pool) == 520 && DepthAt(Dam) == 0 && Free() && FMath::Abs(Total() - 48460) < .1)) { return true; }
				break;
			case 18:
			{
				const auto* Box = HUD->GetHitBoxWithName(TEXT("Quick0"));
				if (!Test.TestTrue(TEXT("战中仍有放水按钮"), Box != nullptr)) { return true; }
				const auto Version = Sim.GetTerrainRenderRevision();
				const double Before = Total();
				const auto Tick = Battle.GetStepAccumulator().CurrentTickIndex;
				HUD->NotifyHitBoxClick(Box->GetName());
				if (!Test.TestTrue(TEXT("只移除坝体，水量和时间不变"), Battle.IsBattlePaused()
					&& !Scene->GetGates()[0].bClosed && !Sim.GetCellElement(Dam).bWaterDamBarrier
					&& Sim.GetTerrainRenderRevision() != Version && Total() == Before && Battle.GetStepAccumulator().CurrentTickIndex == Tick)) { return true; }
				Test.TestFalse(TEXT("决口后不能原地复建"), Scene->SetGateClosed(Scene->GetGates()[0].Key, true));
				int32 First = 0;
				for (int32 I = 1; I <= 900; ++I)
				{
					if (!Step()) { return true; }
					if (!First && DepthAt(Ford) >= Env.DefaultDeepWaterThreshold) { First = I; }
					if (I % 300 == 0)
					{
						Test.AddInfo(FString::Printf(TEXT("渡口 | 放水 %d 步 | 上游 %.2f 渡口 %.2f 首次深水 %d 净空 %d 总水柱 %.3f"),
							I, DepthAt(Pool), DepthAt(Ford), First, int32(Free()), Total()));
					}
				}
				Test.TestTrue(TEXT("水从上游流向渡口，深水禁止站立，水量守恒"), First > 0 && DepthAt(Pool) < 520
					&& Env.IsCellDeepLiquidWater(Field.GetCellIndex(Ford)) && !Free() && FMath::Abs(Total() - Before) < .1);
				break;
			}
			case 24:
				Capture(TEXT("Flood"));
				break;
			case 26:
			{
				// 在战中从同一控制器下令。探测深水格必须给出红叉，不能沿用布阵期的可达缓存。
				FVector2D Screen;
				if (!Test.TestTrue(TEXT("投影已被淹没的渡口"), Player->ProjectWorldLocationToScreen(FVector(0, 100, 0), Screen, false))) { return true; }
				Player->PickDestination(Screen);
				FVector2f Feedback;
				bool bAccepted = true;
				Test.TestTrue(TEXT("深水目标明确拒令，保持暂停"), Player->GetClickFeedback(Feedback, bAccepted)
					&& !bAccepted && Feedback.Equals(FVector2f(0, 100), 0.1f) && Battle.IsBattlePaused());
				break;
			}
			case 28:
				Player->ExecuteAction(EAction::Reset);
				Test.TestTrue(TEXT("重开恢复水量、坝格和通行能力"), Ready());
				Test.TestTrue(TEXT("退回浅水初始状态后同一渡口可以接令"), Scene->RequestMarch(Scene->GetPrimarySquad(), FVector2D(0, 100)));
				return true;
			}
			return false;
		}

		static void Capture(const TCHAR* Name)
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
			{
				const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation");
				IFileManager::Get().MakeDirectory(*Directory, true);
				FScreenshotRequest::RequestScreenshot(Directory / FString::Printf(TEXT("L04_%s.png"), Name), false, false);
			}
		}

	private:
		FAutomationTestBase& Test;
		int32 Frame = 0;
	};

	/** 每组开战后再下达同一东岸军令，改变泄水时机。另设停在渡口的对照以覆盖脚下涨水。
	 *  玩家主动移动、目标落点和 F3 使用同一组公开入口；不直接写入位置、速度或水深。
	 */
	class FPlayWaterTiming final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayWaterTiming(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			if (!Scene || !Scene->IsReady() || Scene->GetGates().IsEmpty()) { Test.AddError(TEXT("渡河场景装配失败")); return true; }
			const auto Choices = Scene->GetTroopNames();
			if (!Test.TestTrue(TEXT("载入多种通行体型"), Choices.Num() >= 3)) { return true; }
			const int32 Case = Trial % 4;
			const FName Troop = Choices[Trial / 4];
			Player->ExecuteAction(WSFMarchSandbox::EAction::Reset);
			if (!Test.TestTrue(TEXT("按选择重开兵种"), Scene->SetSquadTroop(Scene->GetPrimarySquad(), Troop))) { return true; }
			auto& Battle = *Scene->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Field = Sim.GetBattleField();
			const auto& Water = Sim.GetEnvironmentSimulator();
			const auto Squad = Scene->GetPrimarySquad();
			const auto& Units = Sim.GetUnits();
			const auto& Members = Sim.GetSquads()[0].MemberUnitIndices;
			const auto Ford = Field.WorldToCell(FVector2f(0, 100));
			if (!Test.TestTrue(TEXT("按选定编制开战"), Members.Num() == 3 && Scene->BeginCombat())) { return true; }
			float Lateral = 0;
			int32 Breach = -1, Depart = -1, Deep = -1, WaterSteps = 0, UnsafeTail = 0, MaxEast = 0;
			const int32 Last = 1050;
			for (int32 Step = 0; Step < Last; ++Step)
			{
				int32 East = 0, InWater = 0, Invalid = 0;
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetSquadMovementBody(Squad, Costs);
				for (int32 I : Members)
				{
					const auto Pos = Units.Pos2D[I];
					East += Pos.X > 700;
					Lateral = FMath::Max(Lateral, FMath::Abs(Pos.Y - 100.0f));
					InWater += FMath::Abs(Pos.X) < 200;
					Invalid += !Sim.GetObstacleField().IsFree(Field, Pos, Body);
				}
				MaxEast = FMath::Max(MaxEast, East);
				WaterSteps += Invalid > 0;
				UnsafeTail = Invalid ? UnsafeTail + 1 : 0;
				if (Breach < 0 && (Case == 0 || (Case == 1 && InWater) || (Case == 2 && East == Members.Num())
					|| (Case == 3 && InWater == Members.Num())))
				{
					if (!Test.TestTrue(TEXT("选择时机决口"), Scene->SetGateClosed(Scene->GetGates()[0].Key, false))) { return true; }
					Breach = Step;
				}
				if (Depart < 0 && (Case || Step == 300))
				{
					if (!Test.TestTrue(TEXT("接受原始行军目标"), Scene->RequestMarch(Squad, FVector2D(Case == 3 ? 0 : 1100, 100))))
					{
						Test.AddError(Scene->LastMessage);
						return true;
					}
					Depart = Step;
				}
				if (!Scene->StepOnce()) { Test.AddError(Scene->LastMessage); return true; }
				if (Step % 6 == 5)
				{
					const WSFSandboxNavigation::FFlowView View(Sim, Squad);
					const bool bBlocked = View.Sample(Ford.X, Ford.Y) == WSFSandboxNavigation::ECellState::Blocked;
					const bool bDeep = Water.IsCellDeepLiquidWater(Field.GetCellIndex(Ford));
					if (bDeep && Deep < 0) { Deep = Step + 1; }
					if (!Test.TestTrue(TEXT("F3 和正式圆盘净空一致，深水一律禁行"),
						bBlocked == !Sim.GetObstacleField().IsFree(Field, Field.CellToWorldCenter(Ford), View.Body)
						&& (!bDeep || bBlocked))) { return true; }
				}
			}
			Test.AddInfo(FString::Printf(TEXT("渡河 | %s 组 %d 出发 %d 开坝 %d 深水 %d 东岸峰值 %d 横移 %.1f 受困步 %d 末段受困 %d 末位 %.1f %.1f"),
				*Troop.ToString(), Case, Depart, Breach, Deep, MaxEast, Lateral, WaterSteps, UnsafeTail, Units.Pos2D[Members[0]].X, Units.Pos2D[Members[0]].Y));
			Test.TestTrue(TEXT("不同开坝时机到达深水且无遗留受困"), Breach >= 0 && Deep > Breach && !UnsafeTail
				&& (Case != 0 || (Deep < Depart && Lateral > 150))
				&& (Case == 0 || Case == 3 || MaxEast == Members.Num()) && (Case != 3 || WaterSteps > 0));
			return ++Trial == Choices.Num() * 4;
		}
	private:
		FAutomationTestBase& Test;
		int32 Trial = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterTimingTest, "WarSim.Interactive.WaterTiming",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWaterTimingTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.WaterCrossing"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			AddError(TEXT("无法打开渡河对照场景"));
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayWaterTiming>(*this));
		return true;
	}


	class FPlayWaterTerrain final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayWaterTerrain(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetGates().IsEmpty())
			{
				Test.AddError(TEXT("渡口场景未完成装配"));
				return true;
			}
			auto& Battle = *Scene->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Env = Sim.GetEnvironmentSimulator();
			const auto& Field = Sim.GetBattleField();
			const auto Button = [&](EAction Action)
			{
				HUD->NotifyHitBoxClick(FName(*FString::FromInt(1 + static_cast<int32>(Action))));
			};
			const auto Click = [&](FVector2f Point)
			{
				FVector2D Screen;
				FIntPoint Cell;
				if (!Player->ProjectWorldLocationToScreen(FVector(Point.X, Point.Y, Field.SampleGroundHeight(Point)), Screen)
					|| !Player->ResolveCell(Screen, Cell) || Cell != Field.WorldToCell(Point))
				{
					Test.AddError(TEXT("地表投影与拾取不符"));
					return false;
				}
				Player->PickDestination(Screen);
				return true;
			};
			const auto Center = FVector2f(0, 100);
			const auto Ford = Field.WorldToCell(Center);
			const int32 Trial = Frame / 20, Phase = Frame++ % 20;
			if (Phase == 2)
			{
				Button(EAction::Reset);
				return false;
			}
			if (Phase == 6)
			{
				if (!Test.TestTrue(TEXT("初始高程已恢复"), Field.GetCell(Ford).BaseHeight == 0)) { return true; }
				Button(EAction::Combat);
				for (int32 I = 0; I < 180; ++I) { if (!Scene->StepOnce()) { Test.AddError(Scene->LastMessage); return true; } }
				const auto Rev = Sim.GetTerrainRenderRevision();
				if (Trial == 1)
				{
					Button(EAction::RaiseBed);
					if (!Click(Center)) { return true; }
				}
				if (Trial == 2)
				{
					Button(EAction::Levee);
					if (!Click(Center)) { return true; }
					Button(EAction::Levee);
					Test.TestTrue(TEXT("筑堤取消不落笔"), !Player->GetLeveeStart().IsSet() && Rev == Sim.GetTerrainRenderRevision());
					Button(EAction::Levee);
					if (!Click(Center) || !Click(FVector2f(-600, 100))) { return true; }
				}
				Test.TestTrue(TEXT("整笔只提交一次地形更新"), Sim.GetTerrainRenderRevision() == Rev + (Trial != 0));
			}
			if (Phase == 11)
			{
				const float Height = Trial * 150.f;
				FHitResult Hit;
				FVector2D Screen;
				FIntPoint Pick;
				// 软笔刷的峰顶和直堤的棱线都没有宽度。用垂直射线严格验证中心高度，
				// 另在同格朝镜头的坡面验证像素拾取，避免像素取整把测试点移到背坡。
				Test.TestTrue(TEXT("格心高程与动态地面碰撞一致"),
					Field.GetCell(Ford).BaseHeight == Height
					&& World->LineTraceSingleByChannel(Hit, FVector(0,100,1600), FVector(0,100,-300), ECC_Visibility)
					&& FMath::Abs(Hit.ImpactPoint.Z - Height) < 2);
				if (Trial == 1)
				{
					FIntPoint PeakCell = FIntPoint::NoneValue;
					FVector2D PeakScreen = FVector2D::ZeroVector;
					if (!Test.TestTrue(TEXT("峰顶在投影范围内"),
						Player->ProjectWorldLocationToScreen(FVector(0,100,Height), PeakScreen))) { return true; }
					const bool bPicked = Player->ResolveCell(PeakScreen, PeakCell);
					// UE 反投影截断到整数像素。峰顶在两条扫描线之间时，至少一条必须命中原格。
					FIntPoint Neighbor;
					Test.TestTrue(TEXT("包围峰顶的两行像素中至少一行拾取到隆起"),
						(bPicked && PeakCell == Ford) || (Player->ResolveCell(PeakScreen + FVector2D(0, 1), Neighbor) && Neighbor == Ford));
					Test.AddInfo(FString::Printf(TEXT("河床 | 峰顶投影 %.3f %.3f 命中 %d 落格 %d/%d 格心 %d/%d"),
						PeakScreen.X, PeakScreen.Y, bPicked, PeakCell.X, PeakCell.Y, Ford.X, Ford.Y));
				}
				const FVector2f Visible = Trial ? FVector2f(0, 120) : Center;
				Test.TestTrue(TEXT("同格可见地表投影拾取回原格"),
					Player->ProjectWorldLocationToScreen(FVector(Visible.X,Visible.Y,Field.SampleGroundHeight(Visible)), Screen)
					&& Player->ResolveCell(Screen, Pick) && Pick == Ford);
				FWSFNavTerrainCostProfile Costs;
				const auto Body = Sim.GetSquadMovementBody(Scene->GetPrimarySquad(), Costs);
				// 150 cm 软笔刷最大相邻高差 81.6 cm，默认步兵在 100 cm 格上可爬 40 度；
				// 300 cm 直堤则必须拦下同一条扫掠。同步核对两类结果。
				Test.TestTrue(TEXT("缓坡可走，整堤截断原通道"), Sim.GetObstacleField().IsCorridorClear(Field,
					FVector2f(0,-100), FVector2f(0,300), Body) == (Trial != 2));
				if (!Scene->SetGateClosed(Scene->GetGates()[0].Key, false)) { Test.AddError(Scene->LastMessage); return true; }
				for (int32 I = 0; I < 600; ++I) { if (!Scene->StepOnce()) { Test.AddError(Scene->LastMessage); return true; } }
				double Total = 0, Split = 0;
				int32 Deep = 0, Changed = 0;
				const WSFSandboxNavigation::FFlowView View(Sim, Scene->GetPrimarySquad());
				for (int32 Y = 0; Y < Field.GridHeight; ++Y)
				{
					for (int32 X = 0; X < Field.GridWidth; ++X)
					{
						const int32 Idx = Field.GetCellIndex(X, Y);
						const float D = Env.GetWaterDepth(Idx);
						Total += D;
						if (Y > Ford.Y) { Split += D * FMath::Sign(X - Ford.X); }
						const bool bDeep = Env.IsCellDeepLiquidWater(Idx);
						Deep += bDeep;
						if (!Trial) { Baseline.Add(bDeep); }
						else { Changed += bDeep != Baseline[Idx]; }
						if (bDeep && View.Sample(X,Y) != WSFSandboxNavigation::ECellState::Blocked)
						{
							Test.AddError(TEXT("深水格未标记禁行"));
							return true;
						}
					}
				}
				Test.AddInfo(FString::Printf(TEXT("河床 | 组 %d 高程 %.0f 碰撞 %.1f 水柱 %.3f 渡口 %.2f 深水格 %d 变化 %d 下游东减西 %.2f"),
					Trial, Height, Hit.ImpactPoint.Z, Total, Env.GetWaterDepth(Field.GetCellIndex(Ford)), Deep, Changed, Split));
				Test.TestTrue(TEXT("同水量改变淹没区，西侧堤使水向东绕行"), FMath::Abs(Total - 48460) < .1
					&& (Trial == 0 ? FMath::Abs(Split) < .1 : Changed > 0) && (Trial != 2 || Split > 1));
			}
			if (Trial && Phase == 16) { FPlayWaterCrossing::Capture(Trial == 1 ? TEXT("Mound") : TEXT("Levee")); }
			return Frame == 60;
		}
	private:
		FAutomationTestBase& Test;
		TArray<bool> Baseline;
		int32 Frame = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterTerrainTest, "WarSim.Interactive.WaterTerrain",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWaterTerrainTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.WaterCrossing"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayWaterTerrain>(*this));
		return true;
	}


	class FPlayWaterIce final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayWaterIce(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetGates().IsEmpty())
			{
				Test.AddError(TEXT("渡口场景未完成装配"));
				return true;
			}
			auto& Battle = *Scene->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Env = Sim.GetEnvironmentSimulator();
			const auto& Field = Sim.GetBattleField();
			const auto Button = [&](EAction Action)
			{
				HUD->NotifyHitBoxClick(FName(*FString::FromInt(1 + static_cast<int32>(Action))));
			};
			const auto Click = [&](FVector2f Point)
			{
				FVector2D Screen;
				FIntPoint Cell;
				if (!Player->ProjectWorldLocationToScreen(FVector(Point.X, Point.Y, Field.SampleGroundHeight(Point)), Screen)
					|| !Player->ResolveCell(Screen, Cell) || Cell != Field.WorldToCell(Point))
				{
					Test.AddError(TEXT("地表投影与拾取不符"));
					return false;
				}
				Player->PickDestination(Screen);
				return true;
			};
			if (!Frame) { Ford = Field.WorldToCell(FVector2f(0,100)); }
			const auto Pool = Field.WorldToCell(FVector2f(0,-900));
			const auto Step = [&](int32 Count)
			{
				for (int32 I = 0; I < Count; ++I)
				{
					if (!Scene->StepOnce()) { Test.AddError(Scene->LastMessage); return false; }
				}
				return true;
			};
			auto CountIce = [&]()
			{
				int32 Count = 0;
				for (int32 I = 0; I < Field.GetNumCells(); ++I) { Count += Env.GetCellElement(I).bFrozenSurface; }
				return Count;
			};
			const auto Depth = [&]() { return Env.GetWaterDepth(Field.GetCellIndex(Ford)); };
			const auto Blocked = [&]()
			{
				const WSFSandboxNavigation::FFlowView View(Sim, Scene->GetPrimarySquad());
				return View.Sample(Ford.X, Ford.Y) == WSFSandboxNavigation::ECellState::Blocked;
			};
			switch (++Frame)
			{
			case 5:
			{
				Button(EAction::Combat);
				HUD->NotifyHitBoxClick(FName(TEXT("Quick0")));
				if (!Step(192)) { return true; }
				Test.TestTrue(TEXT("渡口液态深水挡路"), Blocked() && Depth() >= Env.DefaultDeepWaterThreshold);
				Button(EAction::Freeze);
				if (!Step(6)) { return true; }
				Frozen = CountIce();
				Test.AddInfo(FString::Printf(TEXT("冰面 | 渡口 %.2f 上游 %.2f 冻结 %d 格"), Depth(),
					Env.GetWaterDepth(Field.GetCellIndex(Pool)), Frozen));
				if (!Test.TestTrue(TEXT("深水线与结冰上限之间可踏冰，上游不结冰"),
					Frozen > 1 && !Blocked() && Sim.GetCellElement(Ford).bFrozenSurface && !Sim.GetCellElement(Pool).bFrozenSurface
					&& Depth() >= Env.DefaultDeepWaterThreshold && Depth() < Env.HydrologyConfig.MaxFreezableDepth)) { return true; }
				// 横阵默认面向对岸时，上游侧翼会碰到未冻深水，普通右键会就近集结。
				// 用右键拖出下游朝向，让三个槽位沿结冰的横向河段排列。
				FVector2D From, To;
				if (!Test.TestTrue(TEXT("投影渡口与下游"), Player->ProjectWorldLocationToScreen(FVector(0,100,0), From)
					&& Player->ProjectWorldLocationToScreen(FVector(0,500,0), To))) { return true; }
				Player->PickDestination(From, To);
				if (!Test.TestTrue(TEXT("接受冰面军令"), Sim.GetSquadMarch(Scene->GetPrimarySquad()) != nullptr)) { return true; }
				for (int32 I = 0; I < 600 && Victim == INDEX_NONE; ++I)
				{
					if (!Step(1)) { return true; }
					for (int32 Unit : Sim.GetSquads()[0].MemberUnitIndices)
					{
						const auto At = Field.WorldToCell(Sim.GetUnits().Pos2D[Unit]);
						if (Sim.GetCellElement(At).bFrozenSurface && Env.GetWaterDepth(Field.GetCellIndex(At)) >= Env.DefaultDeepWaterThreshold)
						{
							Ford = At;
							Victim = Unit;
							break;
						}
					}
				}
				for (int32 Unit : Sim.GetSquads()[0].MemberUnitIndices)
				{
					const auto At = Field.WorldToCell(Sim.GetUnits().Pos2D[Unit]);
					Test.AddInfo(FString::Printf(TEXT("冰面 | 成员 %d 位置 (%d,%d) 水深 %.2f"), Unit, At.X, At.Y, Env.GetWaterDepth(Field.GetCellIndex(At))));
				}
				if (!Test.TestTrue(TEXT("成员实际走上深水冰面"), Victim != INDEX_NONE && !Blocked())) { return true; }
				break;
			}
			case 10:
				FPlayWaterCrossing::Capture(TEXT("Ice"));
				break;
			case 14:
			{
				const int32 Before = CountIce();
				const int32 Alive = Sim.GetSquads()[0].AliveCount;
				const float Prior = Depth();
				Button(EAction::Impact);
				if (!Click(Field.CellToWorldCenter(Ford))) { return true; }
				Test.AddInfo(FString::Printf(TEXT("冰面 | 重击水深 %.2f 冰格 %d → %d 存活 %d → %d"),
					Depth(), Before, CountIce(), Alive, Sim.GetSquads()[0].AliveCount));
				Test.TestTrue(TEXT("仅破一格，恢复深水，落水者阵亡且自动暂停"), Battle.IsBattlePaused()
					&& !Sim.GetCellElement(Ford).bFrozenSurface && CountIce() == Before - 1 && Depth() == Prior && Blocked()
					&& !Sim.GetUnits().bAlive[Victim] && Sim.GetSquads()[0].AliveCount < Alive);
				Button(EAction::Impact);
				if (!Click(Field.CellToWorldCenter(Ford))) { return true; }
				Test.TestTrue(TEXT("同一破口不重复破冰"), CountIce() == Before - 1);
				break;
			}
			case 18:
				FPlayWaterCrossing::Capture(TEXT("Impact"));
				break;
			case 22:
				Button(EAction::Thaw);
				if (!Step(6)) { return true; }
				Test.TestTrue(TEXT("回暖融化全部冰格，深水恢复禁行"), !CountIce() && Blocked());
				Test.AddInfo(FString::Printf(TEXT("冰面 | 回暖后 %d 格 渡口 %.2f"), CountIce(), Depth()));
				Button(EAction::Reset);
				Test.TestTrue(TEXT("重开清除天气与伤亡"), !CountIce() && Env.GetWaterDepth(Field.GetCellIndex(Field.WorldToCell(FVector2f(0,100)))) == 30 && Sim.GetSquads()[0].AliveCount == 3
					&& Sim.GetEnvironment().AmbientColdness < Env.HydrologyConfig.FreezingColdThreshold);
				return true;
			}
			return false;
		}
	private:
		FAutomationTestBase& Test;
		FIntPoint Ford = FIntPoint::ZeroValue;
		int32 Frame = 0, Frozen = 0, Victim = INDEX_NONE;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterIceTest, "WarSim.Interactive.WaterIce",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWaterIceTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.WaterCrossing"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayWaterIce>(*this));
		return true;
	}

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWaterCrossingTest, "WarSim.Interactive.WaterCrossing",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWaterCrossingTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.WaterCrossing"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			AddError(TEXT("无法打开渡河对照场景"));
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayWaterCrossing>(*this));
		return true;
	}
}

#endif

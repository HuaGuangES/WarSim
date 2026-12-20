// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "UI/WSFMarchSandbox.h"

#include "AssetCompilingManager.h"
#include "GameFramework/HUDHitBox.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

/**
 * @file WSFMarchTacticsPlayTest.cpp
 * @brief 经真实 HUD 热区和按键验证同一场景中的调试面板、跟拍、换帅、变阵、能力授权与自动接敌。
 *        逻辑验证按固定步数推进，检查界面前另外留出渲染帧，使离屏截图也可复现同一时刻。
 */
namespace WSFMarchTests
{
	/** 在真实视口切换观察对象，分别检查单队操作、联合军令和新战局的选择范围。 */
	class FPlaySelection final : public IAutomationLatentCommand
	{
	public:
		explicit FPlaySelection(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD)
			{
				Test.AddError(TEXT("多军团交互场景未就绪"));
				return true;
			}
			const auto A = Scene->GetSquadByNumber(1);
			const auto B = Scene->GetSquadByNumber(2);
			const auto C = Scene->GetSquadByNumber(3);
			const auto& Sim = Scene->GetBattle()->GetSimulation();
			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				break;
			case 15:
				Test.TestTrue(TEXT("从地图直接进入，只有主队选中"), Player->GetFocusSquad() == A
					&& Player->GetSelection().Num() == 1 && HUD->GetHitBoxWithName(TEXT("Squad2")));
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("FormationInitial.png"), false, false);
				}
				break;
			case 18:
			{
				FVector2D First, Last;
				if (Player->ProjectWorldLocationToScreen(FVector(-3900, -2050, 80), First, true)
					&& Player->ProjectWorldLocationToScreen(FVector(-3900, 2050, 80), Last, true))
				{
					Player->SelectArea(Last + FVector2D(45, 45), First - FVector2D(45, 45), false);
				}
				Test.TestTrue(TEXT("逆向框选覆盖三个友军军团"), Player->GetSelection().Num() == 3);
				break;
			}
			case 19:
				HUD->NotifyHitBoxClick(TEXT("Squad2"));
				Player->ExecuteAction(EAction::MoreMembers);
				Test.TestTrue(TEXT("人数调整只作用于面板选中的弓兵"), Player->GetFocusSquad() == B
					&& WSFMarchSandbox::ActiveMemberCount(*Scene, B) == 16 && WSFMarchSandbox::ActiveMemberCount(*Scene, A) == 18);
				Player->SelectSquad(C, true);
				Player->SelectSquad(Scene->GetSquadByNumber(4), true);
				Test.TestTrue(TEXT("追加骑兵时不能同时选中敌军"), Player->GetSelection().Num() == 2);
				break;
			case 22:
			{
				FVector2D Screen;
				if (Player->ProjectWorldLocationToScreen(FVector(-1300, 0, 0), Screen, true))
				{
					Player->PickDestination(Screen);
				}
				Test.TestTrue(TEXT("点地后两队获得独立集结位，未选队仍待命"), !Sim.GetSquadMarch(A)
					&& Sim.GetSquadMarch(B) && Sim.GetSquadMarch(C)
					&& Sim.GetSquadMarch(B)->GetGoal() != Sim.GetSquadMarch(C)->GetGoal());
				break;
			}
			case 24:
			{
				Player->SwitchSide();
				const auto Enemy = Scene->GetSquadByNumber(4);
				Player->SelectSquad(A, true);
				Test.TestTrue(TEXT("换边清除原选区，不能混编且原军令继续"), Player->GetFocusSquad() == Enemy
					&& Player->GetSelection().Num() == 1 && Sim.GetSquadMarch(B) && Sim.GetSquadMarch(C));
				Player->ExecuteAction(EAction::ChooseTroop, Scene->GetTroopNames().IndexOfByKey(FName(TEXT("Cavalry"))));
				Test.TestTrue(TEXT("对手重配为骑兵，仍可继续部署"), Player->IsOpponent()
					&& Scene->GetSquadTroop(Player->GetFocusSquad()) == TEXT("Cavalry"));
				break;
			}
			case 25:
			{
				FVector2D Start, End;
				if (Player->ProjectWorldLocationToScreen(FVector(2600, 0, 0), Start, true)
					&& Player->ProjectWorldLocationToScreen(FVector(2000, 0, 0), End, true))
				{
					Player->PickDestination(Start, End);
				}
				const auto* Order = Sim.GetSquadMarch(Player->GetFocusSquad());
				Test.TestTrue(TEXT("对手按拖拽方向朝左集结"), Order && FMath::Abs(Order->GetArrivalHeading()) > 3.0f);
				Player->SwitchSide();
				Test.TestTrue(TEXT("可交回我方指挥"), Player->GetFocusSquad() == A);
				break;
			}
			case 27:
				Player->ExecuteAction(EAction::Reset);
				break;
			case 32:
				Test.TestTrue(TEXT("重开后清除旧多选和军令"), Player->GetSelection().Num() == 1
					&& Player->GetFocusSquad() == A && !Sim.GetSquadMarch(B) && !Sim.GetSquadMarch(C));
				Player->ExecuteAction(EAction::Combat);
				Test.TestTrue(TEXT("可主动结束布阵进入交战"), Sim.GetPhase() == EWSFBattlePhase::CombatActive);
				break;
			case 36:
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("FormationStrategy.png"), false, false);
				}
				const WSFMarchSandbox::FTacticalView Guard(*Scene, INDEX_NONE, A);
				const WSFMarchSandbox::FTacticalView Archer(*Scene, INDEX_NONE, B);
				Test.TestTrue(TEXT("实机切换观察军团时按各自策略显示"), Guard.Tactic.Strategy == TEXT("阵线防御")
					&& Archer.Tactic.Strategy == TEXT("协同齐射") && Guard.Focus() && Archer.Focus()
					&& !Guard.TacticReason().IsEmpty() && !Archer.TacticReason().IsEmpty());
				break;
			}
			case 39:
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		int32 Frame = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFSelectionPlayTest, "WarSim.Interactive.SquadSelection",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFSelectionPlayTest::RunTest(const FString& Parameters)
	{
		const auto* Map = FindMap(TEXT("WSF.FormationComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlaySelection>(*this));
		return true;
	}

	/** 由实际战斗面板发令，固定逻辑步切到接战现场后再等待视口绘制。
	 * 缩放、观察成员和截图均在暂停时进行，防止不同帧率下错过只有一帧的发射结果。
	 */
	class FPlayFormationCommand final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayFormationCommand(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			using WSFMarchSandbox::FTacticalView;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || !Player->HasMultipleSquads())
			{
				Test.AddError(TEXT("未进入多军团交互场景"));
				return true;
			}
			auto* Battle = Scene->GetBattle();
			const auto Tick = [&]() { return Battle->GetStepAccumulator().CurrentTickIndex; };
			const auto Click = [&](EAction Action)
			{
				const FName Name(*FString::FromInt(1 + static_cast<int32>(Action)));
				if (!HUD->GetHitBoxWithName(Name))
				{
					Test.AddError(FString::Printf(TEXT("战斗面板缺少按钮 %s"), *Name.ToString()));
					return false;
				}
				HUD->NotifyHitBoxClick(Name);
				return true;
			};
			const auto Capture = [&](const TCHAR* Name)
			{
				const FTacticalView View(*Scene, Player->GetObservedMember(), Player->GetFocusSquad());
				Test.TestTrue(TEXT("停帧观察有条件与执行结果"), Battle->IsBattlePaused() && View.Focus()
					&& Player->ShowInspector() && !View.ExecutionLabel().IsEmpty());
				int32 Close = 0;
				float Peak = 0.0f;
				for (const auto& Unit : View.Members)
				{
					Close += Unit.SlotDistance <= 100.0f;
					Peak = FMath::Max(Peak, Unit.SlotDistance);
				}
				Test.AddInfo(FString::Printf(TEXT("战场观察 | %s | 种子 %d | 帧 %lld | 军团 %d 成员 %d | 就位 %d/%d，最大离槽 %.1f cm | %s | %s"), Name,
					Scene->GetActivePreset()->RandomSeed, Tick(), Player->GetFocusSquad().GetIndex(), Player->GetObservedMember(),
					Close, View.Members.Num(), Peak, *View.Tactic.Stage.ToString(), *View.ExecutionLabel()));
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
				{
					const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation");
					IFileManager::Get().MakeDirectory(*Directory, true);
					FScreenshotRequest::RequestScreenshot(Directory / Name, false, false);
				}
			};
			const auto Press = [&](FKey Key)
			{
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Key, IE_Pressed, FPlatformTime::Cycles64()));
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Key, IE_Released, FPlatformTime::Cycles64()));
			};
			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				break;
			case 12:
			{
				Player->ExecuteAction(EAction::ChooseTroop, Scene->GetTroopNames().IndexOfByKey(FName(TEXT("Infantry"))));
				Press(EKeys::Y);
				Player->ExecuteAction(EAction::ChooseTroop, Scene->GetTroopNames().IndexOfByKey(FName(TEXT("Cavalry"))));
				Press(EKeys::Y);
				const auto Front = Scene->GetSquadByNumber(1);
				if (!Test.TestTrue(TEXT("换边部署步兵对骑兵"), Player->GetFocusSquad() == Front
					&& Scene->GetSquadTroop(Front) == TEXT("Infantry")
					&& Scene->GetSquadTroop(Scene->GetSquadByNumber(4)) == TEXT("Cavalry")
					&& Scene->RequestFacingMarch({ Front }, FVector2D(3200, 0), FVector2D(1, 0))))
				{
					return true;
				}
				for (int32 Step = 0; Step < 1800 && Scene->GetMarchProgress(Front).Status != EWSFMarchStatus::Arrived; ++Step)
				{
					if (!Scene->StepOnce())
					{
						Test.AddError(Scene->LastMessage);
						return true;
					}
				}
				if (!Test.TestTrue(TEXT("到位后跟拍"), Scene->GetMarchProgress(Front).Status == EWSFMarchStatus::Arrived))
				{
					return true;
				}
				Player->ExecuteAction(EAction::Focus);
				break;
			}
			case 17:
			{
				if (!Click(EAction::Combat))
				{
					return true;
				}
				Press(EKeys::P);
				if (!Test.TestTrue(TEXT("前出操作已生效"), !Battle->GetSimulation().AreOpponentOrdersEnabled()))
				{
					return true;
				}
				for (int32 Step = 0; Step < 300 && Scene->StepOnce(); ++Step)
				{
					const FTacticalView View(*Scene);
					const auto* Pressed = View.Members.FindByPredicate([](const auto& Unit) { return Unit.bUnderMeleePressure; });
					if (Pressed && View.Tactic.SupportCount > 0)
					{
						Player->ExecuteAction(EAction::Observe, Pressed->Member);
						Paused = Tick();
						return false;
					}
				}
				Test.AddError(TEXT("骑兵前出未产生可观察的受压与互援"));
				return true;
			}
			case 21:
				Capture(TEXT("L02_Impact.png"));
				break;
			case 25:
			{
				if (!Test.TestTrue(TEXT("停帧读数未推进战斗"), Paused == Tick()) || !Click(EAction::Step)
					|| !Test.TestTrue(TEXT("单步只推进一帧"), Paused + 1 == Tick())
					|| !Click(EAction::ToggleLeader))
				{
					return true;
				}
				Test.TestTrue(TEXT("临敌卸任后立即更新面板"), FTacticalView(*Scene).Leader == INDEX_NONE);
				if (!Click(EAction::NextLeader) || !Click(EAction::NextLeader))
				{
					return true;
				}
				const FTacticalView View(*Scene);
				if (!Test.TestTrue(TEXT("轮换主将不推进暂停中的逻辑帧"), View.Leader == 1 && Tick() == Paused + 1))
				{
					return true;
				}
				const auto& Leader = View.Members[View.Leader];
				int32 Close = 0;
				for (const auto& Unit : View.Members)
				{
					Close += Unit.SlotDistance <= 100.0f;
				}
				Test.TestTrue(TEXT("新帅锁定阵心，临敌换帅后仍有八成成员就位"),
					Leader.Discipline.Limit > 0 && Leader.Slot.Equals(Leader.CombatAnchor, 0.01)
					&& Close * 5 >= View.Members.Num() * 4);
				Player->ExecuteAction(EAction::Observe, View.Members[View.Leader].Member);
				break;
			}
			case 29:
				Capture(TEXT("L02_Command.png"));
				break;
			case 32:
			{
				if (!Scene->RequestFacingMarch({ Scene->GetPrimarySquad() }, FVector2D(1600, -1400), FVector2D(1, 0)))
				{
					Test.AddError(Scene->LastMessage);
					return true;
				}
				for (int32 Step = 0; Step < 40 && Scene->StepOnce(); ++Step)
				{
					const FTacticalView View(*Scene);
					const auto* Returning = View.Members.FindByPredicate([](const auto& Unit)
					{
						return Unit.bMarchOrdered && Unit.bMoving && Unit.ExecutedMove == EWSFBehaviorMove::Slot;
					});
					if (Returning && !View.Tactic.SupportCount)
					{
						Player->ExecuteAction(EAction::Observe, Returning->Member);
						return false;
					}
				}
				Test.AddError(TEXT("改令后未能观察到解散支援和跟随归槽"));
				return true;
			}
			case 36:
				Capture(TEXT("L02_Withdrawal.png"));
				break;
			case 40:
			{
				// 用已收录的七道弓手军令复演到退避中首次真实掩护射击。输入在战局内逐步提交，
				// 保留原始军令间隔，不把录制时的目标、阵心和移动结果写回本局。
				if (!Scene->RestartScenario({}))
				{
					Test.AddError(Scene->LastMessage);
					return true;
				}
				Battle->SetBattlePaused(true);
				// 暂停重开后立即点击。不能依赖重开与点击之间碰巧执行了一次 PlayerTick。
				HUD->NotifyHitBoxClick(TEXT("Squad2"));
				Test.TestTrue(TEXT("同帧重开并选队后焦点与唯一选区立即一致"),
					Player->GetFocusSquad() == Scene->GetSquadByNumber(2) && Player->GetSelection().Num() == 1
					&& Player->GetSelection()[0] == Player->GetFocusSquad());
				break;
			}
			case 44:
			{
				Test.TestTrue(TEXT("重开后的首次控制器刷新仍保留选队"), Player->GetFocusSquad() == Scene->GetSquadByNumber(2));
				if (!Player->IsTracking())
				{
					Player->ExecuteAction(EAction::Focus);
				}
				const auto Archers = Scene->GetSquadByNumber(2);
				struct FOrder { int32 Step; FVector2D Point; };
				const FOrder Orders[] = {
					{ 66, {-2400, -400} }, { 165, {3300, -100} }, { 185, {3600, -100} }, { 798, {3900, -100} },
					{ 826, {4100, -100} }, { 896, {4300, 0} }, { 972, {4700, -100} }
				};
				int32 Next = 0;
				for (int32 Step = 0; Step < 2501; ++Step)
				{
					if ((Next < UE_ARRAY_COUNT(Orders) && Step == Orders[Next].Step
						&& !Scene->RequestNearbyMarch(Archers, Orders[Next++].Point))
						|| (Step == 1208 && !Scene->BeginCombat()) || !Scene->StepOnce())
					{
						Test.AddError(Scene->LastMessage);
						return true;
					}
					if (Step >= 1208)
					{
						const FTacticalView View(*Scene, INDEX_NONE, Archers);
						const auto* Shot = View.Members.FindByPredicate([](const auto& Unit)
						{
							return Unit.Rule == TEXT("原地掩护") && Unit.ExecutedAttack == EWSFBehaviorAttack::Ranged;
						});
						if (Shot && View.Tactic.Strategy == TEXT("近敌退避"))
						{
							Test.TestTrue(TEXT("切回原剧本后可独立观察掩护成员"), Player->GetFocusSquad() == Archers
								&& Shot->ExecutedTarget != INDEX_NONE && !Shot->bUnderMeleePressure);
							Player->ExecuteAction(EAction::Observe, Shot->Member);
							return false;
						}
					}
				}
				Test.AddError(TEXT("未出现真实掩护射击"));
				return true;
			}
			case 49:
				Capture(TEXT("L02_Cover.png"));
				break;
			case 53:
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		int32 Frame = 0;
		int64 Paused = INDEX_NONE;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FFormationCommandPlayTest, "WarSim.Interactive.FormationCommand",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FFormationCommandPlayTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.FormationComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayFormationCommand>(*this));
		return true;
	}

	class FPlayTactics final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayTactics(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			using WSFMarchSandbox::FTacticalView;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetActivePreset()->Groups.IsEmpty()
				|| Scene->GetTroopNames().Num() < 4
				|| Scene->GetActivePreset()->FormationChoices.Num() < 3)
			{
				Test.AddError(TEXT("场景没有准备好编组、兵种和候选阵型"));
				return true;
			}

			auto* Battle = Scene->GetBattle();
			const auto Squad = Scene->GetPrimarySquad();
			const auto& Sim = Battle->GetSimulation();
			const auto* Preset = Scene->GetActivePreset();
			int32 W = 0, H = 0;
			Player->GetViewportSize(W, H);
			const float Scale = FMath::Min(W / 1280.0f, H / 720.0f);
			auto Click = [&](FName Name, float Y)
			{
				// 依照本帧注册的实际热区查找可点击位置，按钮宽度可以随视口和活动门数量改变。
				const auto* Box = HUD->GetHitBoxWithName(Name);
				for (int32 X = 1; Box && X < W; ++X)
				{
					const FVector2D At(X, Y);
					if (Box->Contains(At))
					{
						HUD->UpdateHitBoxCandidates({ At });
						HUD->UpdateAndDispatchHitBoxClickEvents(At, IE_Pressed);
						HUD->UpdateAndDispatchHitBoxClickEvents(At, IE_Released);
						return;
					}
				}
				Test.AddError(FString::Printf(TEXT("本帧找不到按钮 %s"), *Name.ToString()));
			};
			auto Command = [&](EAction Action)
			{
				const FName Id(*FString::FromInt(1 + static_cast<int32>(Action)));
				Click(Id, H - 35 * Scale);
			};
			auto FocusKey = [&](EInputEvent Event)
			{
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::H, Event, FPlatformTime::Cycles64()));
			};
			auto Capture = [](const FString& Name)
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / Name, false, false);
				}
			};
			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				break;
			case 14:
				Test.TestFalse(TEXT("进入场景即带队行进"), Battle->IsBattlePaused());
				Battle->SetBattlePaused(true);
				break;
			case 19:
			{
				const FTacticalView View(*Scene);
				if (!Test.TestTrue(TEXT("行军时已有领袖、敌军与调试面板"), Player->ShowInspector() && HUD->GetHitBoxWithName(TEXT("Inspector"))
					&& View.Focus() && View.Leader == 0 && Sim.GetSquads().Num() > 1))
				{
					return true;
				}
				// 全景展开时，出生点、敌军和可点击的集结格都必须留在面板左侧。
				const auto& Field = Sim.GetBattleField();
				auto Visible = [&](FVector2f Point)
				{
					FVector2D Screen;
					return Player->ProjectWorldLocationToScreen(FVector(Point.X, Point.Y, Field.SampleGroundHeight(Point)), Screen)
						&& Screen.X > 0 && Screen.X < W - WSFMarchSandbox::InspectorWidth * Scale && Screen.Y > 82 * Scale && Screen.Y < H - 142 * Scale;
				};
				Test.TestTrue(TEXT("调试栏不遮挡行军起终点和敌军"), Visible(FVector2f(View.Focus()->LeaderPosition))
					&& Visible(FVector2f(Scene->GetMarchProgress(Squad).Goal)) && Visible(Sim.GetSquads()[1].AnchorPos2D));
				Click(TEXT("Member2"), 217 * Scale);
				Test.TestTrue(TEXT("点击成员可查看真实条件和执行动作"), Player->GetObservedMember() == 2
					&& !View.ConditionLabel().IsEmpty() && !View.ExecutionLabel().IsEmpty());
				Test.TestNotNull(TEXT("战术操作与地形操作共存"), HUD->GetHitBoxWithName(TEXT("Quick0")));
				Start = View.Focus()->LeaderPosition;
				InitialSlot = View.Focus()->Slot;
				Capture(TEXT("Tactics.png"));
				break;
			}
			case 24:
				FocusKey(IE_Pressed);
				break;
			case 25:
				FocusKey(IE_Released);
				break;
			case 30:
				Test.TestTrue(TEXT("H 开启编队跟拍"), Player->IsTracking());
				for (int32 I = 0; I < 45; ++I)
				{
					if (!Scene->StepOnce())
					{
						Test.AddError(TEXT("布阵行军单步失败"));
						return true;
					}
				}
				break;
			case 36:
			{
				const FTacticalView View(*Scene);
				Test.TestTrue(TEXT("领袖移动时下属槽位跟随更新"), View.Focus()
					&& !View.Focus()->LeaderPosition.Equals(Start, 10.0) && !View.Focus()->Slot.Equals(InitialSlot, 10.0));
				Capture(TEXT("TacticsEscort.png"));
				break;
			}
			case 40:
				Command(EAction::Formation);
				Test.TestTrue(TEXT("阵型切换至第二项"), Scene->GetFormationProfile(Squad) == Preset->FormationChoices[1].Get());
				break;
			case 44:
				InspectSession = Battle->GetSessionRevision();
				InspectFrame = Battle->GetStepAccumulator().CurrentTickIndex;
				Click(FName(*FString::FromInt(1 + static_cast<int32>(EAction::Inspect))), H - 82 * Scale);
				break;
			case 46:
				Test.TestTrue(TEXT("调试面板可收起，行军和阵型保留"), !Player->ShowInspector()
					&& !HUD->GetHitBoxWithName(TEXT("Inspector")) && Scene->GetFormationProfile(Squad) == Preset->FormationChoices[1].Get());
				Player->ExecuteAction(EAction::Inspect);
				Test.TestTrue(TEXT("查看状态不会重开或推进战局"), Player->ShowInspector()
					&& Battle->GetSessionRevision() == InspectSession && Battle->GetStepAccumulator().CurrentTickIndex == InspectFrame);
				break;
			case 48:
				Command(EAction::NextLeader);
				Test.TestEqual(TEXT("行军途中换帅"), FTacticalView(*Scene).Leader, 1);
				break;
			case 52:
				Command(EAction::ToggleLeader);
				Test.TestEqual(TEXT("卸任后没有领袖"), FTacticalView(*Scene).Leader, INDEX_NONE);
				break;
			case 56:
				Capture(TEXT("TacticsIndependent.png"));
				break;
			case 60:
				Command(EAction::ToggleLeader);
				Test.TestEqual(TEXT("重新任命在场成员"), FTacticalView(*Scene).Leader, 0);
				break;
			case 64:
				Click(TEXT("Troop3"), 59 * Scale);
				Test.TestFalse(TEXT("战术换兵后自动行进"), Battle->IsBattlePaused());
				Battle->SetBattlePaused(true);
				break;
			case 68:
				Test.TestTrue(TEXT("换弓手后直接绑定远程型和射击授权"),
					Scene->GetBehaviorProfile(Squad) && Scene->GetBehaviorProfile(Squad)->RequiredCapabilities.HasTagExact(WSFTags::Capability::Ranged)
					&& Scene->GetTroopName() == Scene->GetTroopNames()[3]
					&& Scene->IsCapabilityEnabled(Squad, 0, WSFTags::Capability::Ranged));
				Command(EAction::Capability);
				Test.TestTrue(TEXT("全队禁用首项战斗能力"), Player->IsSuppressed(WSFTags::Capability::Ranged)
					&& !Scene->IsCapabilityEnabled(Squad, 0, WSFTags::Capability::Ranged));
				break;
			case 72:
			{
				const int32 Index = WSFMarchSandbox::CombatCapabilities().IndexOfByPredicate([](const auto& Entry)
				{
					return Entry.Tag == WSFTags::Capability::Ranged;
				});
				Click(FName(*FString::Printf(TEXT("Ability%d"), Index)), 59 * Scale);
				Test.TestTrue(TEXT("右上角独立按钮恢复射击"), !Player->IsSuppressed(WSFTags::Capability::Ranged)
					&& Scene->IsCapabilityEnabled(Squad, 0, WSFTags::Capability::Ranged));
				break;
			}
			case 80:
			{
				Test.TestNull(TEXT("自动接敌不再显示开战按钮"),
					HUD->GetHitBoxWithName(FName(*FString::FromInt(1 + static_cast<int32>(EAction::Combat)))));
				Battle->SetBattlePaused(false);
				for (int32 I = 0; I < 2400 && Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment; ++I)
				{
					Battle->Tick(Battle->GetStepAccumulator().FixedDeltaSeconds);
				}
				if (!Test.TestTrue(TEXT("接敌自动进入交战"), !Battle->IsBattlePaused() && Sim.GetPhase() == EWSFBattlePhase::CombatActive))
				{
					return true;
				}
				// 索敌所需帧数依兵种表和地形变化。确认出现真实意图后再截取放大的交战状态。
				bool bShot = false;
				for (int32 I = 0; I < 300 && Scene->StepOnce(); ++I)
				{
					const FTacticalView View(*Scene);
					const auto* Member = View.Focus();
					if (Member && Member->TargetUnit != INDEX_NONE && Member->Attack == EWSFBehaviorAttack::Ranged)
					{
						bShot = true;
						break;
					}
				}
				Test.TestTrue(TEXT("观察成员已按规则选择射击目标"), bShot);
				break;
			}
			case 86:
				Test.TestNotNull(TEXT("交战时仍允许整队改令"), HUD->GetHitBoxWithName(TEXT("Field")));
				Capture(TEXT("TacticsCombat.png"));
				break;
			case 87:
				Player->ExecuteAction(EAction::Inspect);
				break;
			case 90:
			{
				const auto& Field = Sim.GetBattleField();
				const auto& Position = Sim.GetUnits().Pos2D[0];
				const auto Cell = Field.WorldToCell(Position - FVector2f(950, 0));
				const auto Goal = Field.CellToWorldCenter(Cell.X, Cell.Y);
				FVector2D Screen;
				if (!Test.TestTrue(TEXT("交战中的后撤目标投影"), Player->ProjectWorldLocationToScreen(
					FVector(Goal.X, Goal.Y, Field.SampleGroundHeight(Goal)), Screen)))
				{
					return true;
				}
				Start = FVector2D(Position);
				Retreat = FVector2D(Goal);
				Player->SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::RightMouseButton, IE_Pressed, FPlatformTime::Cycles64()));
				break;
			}
			case 91:
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::RightMouseButton, IE_Released, FPlatformTime::Cycles64()));
				break;
			case 92:
				Test.TestTrue(TEXT("交战右键后撤不需再次解除暂停"), !Battle->IsBattlePaused()
					&& Scene->GetMarchProgress(Squad).Goal.Equals(Retreat));
				for (int32 I = 0; I < 24; ++I)
				{
					Scene->StepOnce();
				}
				Test.TestTrue(TEXT("领袖真实后撤且战斗仍在继续"), Sim.GetPhase() == EWSFBattlePhase::CombatActive
					&& Sim.GetUnits().Pos2D[0].X < Start.X - 50);
				Command(EAction::Capability);
				break;
			case 94:
				Player->ExecuteAction(EAction::Reset);
				Test.TestTrue(TEXT("重置仍保留编组、恢复全景并清理禁用层"), Scene->GetBehaviorProfile(Scene->GetPrimarySquad())
					&& !Scene->GetBehaviorProfile(Squad)
					&& !Player->IsTracking() && !Player->IsSuppressed(WSFTags::Capability::Ranged));
				break;
			case 97:
				// 上一段右键后撤前已收起调试栏。重开和调整人数均应保留这个显示偏好。
				Test.TestFalse(TEXT("重置不强制展开面板"), Player->ShowInspector());
				InspectSession = Battle->GetSessionRevision();
				InspectFrame = Battle->GetStepAccumulator().CurrentTickIndex;
				Click(FName(*FString::FromInt(1 + static_cast<int32>(EAction::MoreMembers))), 24 * Scale);
				break;
			case 98:
				Player->ExecuteAction(EAction::Inspect);
				break;
			case 100:
				Test.TestTrue(TEXT("增加一人后仍为弓手，出现第二页"), WSFMarchSandbox::ActiveMemberCount(*Scene) == 7
					&& Scene->GetTroopName() == Scene->GetTroopNames()[3] && HUD->GetHitBoxWithName(TEXT("NextMembers")));
				Click(TEXT("NextMembers"), 111 * Scale);
				break;
			case 103:
				Click(TEXT("Member6"), 163 * Scale);
				Test.TestEqual(TEXT("第二页能观察新增成员"), Player->GetObservedMember(), 6);
				Click(FName(*FString::FromInt(1 + static_cast<int32>(EAction::FewerMembers))), 24 * Scale);
				break;
			case 106:
				Test.TestTrue(TEXT("减员后清理观察对象，保留原成员编号和阵亡记录"), Player->GetObservedMember() == INDEX_NONE
					&& WSFMarchSandbox::ActiveMemberCount(*Scene) == 6 && !HUD->GetHitBoxWithName(TEXT("Member6"))
					&& Sim.GetSquads()[0].MemberUnitIndices.Num() == 7 && !Sim.GetUnits().bAlive[Sim.GetSquads()[0].MemberUnitIndices.Last()]);
				Click(FName(*FString::FromInt(1 + static_cast<int32>(EAction::DefaultMembers))), 24 * Scale);
				Test.TestEqual(TEXT("点击人数恢复摆放设置"), Scene->Options.PrimarySquadSize, -1);
				Test.TestTrue(TEXT("加减人数和恢复默认都沿用当前会话"), Battle->GetSessionRevision() == InspectSession
					&& Battle->GetStepAccumulator().CurrentTickIndex >= InspectFrame);
				Test.TestTrue(TEXT("恢复原剧本"), Scene->RestartScenario({}));
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		FVector2D Start = FVector2D::ZeroVector;
		FVector2D Retreat = FVector2D::ZeroVector;
		FVector2D InitialSlot = FVector2D::ZeroVector;
		uint64 InspectSession = 0;
		int64 InspectFrame = 0;
		int32 Frame = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTacticalPlayTest, "WarSim.Interactive.Tactics",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFTacticalPlayTest::RunTest(const FString& Parameters)
	{
		const auto* Map = FindMap();
		// 上一个正式镜头用例可能在同一地图替换了 GameMode。重建 PIE 世界以验证地图真正的沙盒入口。
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayTactics>(*this));
		return true;
	}
}

#endif

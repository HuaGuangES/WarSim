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
 * @file WSFCombatLivePlayTest.cpp
 * @brief 以首发离弦为基准改变交战中的障碍，分别验证截停弹丸、停止新攻击和已发弹丸继续飞行。
 *        再从同一面板重开自由交战，换边点地、跨出射程，最后改用近战兵种检查诊断切换。
 */
namespace WSFMarchTests
{
	class FPlayCombatLive final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayCombatLive(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || !Scene->GetActivePreset()->bCombatInspection)
			{
				Test.AddError(TEXT("动态射击场景或交互面板未就绪"));
				return true;
			}
			auto& Battle = *Scene->GetBattle();
			const auto& Sim = Battle.GetSimulation();
			const auto& Trace = Sim.GetCombatTrace();
			const auto& Units = Sim.GetUnits();
			const auto Tick = [&]() { return Battle.GetStepAccumulator().CurrentTickIndex; };
			const auto Key = [&](FKey Button, EInputEvent Event)
			{
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Button, Event, FPlatformTime::Cycles64()));
			};
			const auto Click = [&](FName Name)
			{
				const auto* Box = HUD->GetHitBoxWithName(Name);
				if (!Box)
				{
					Test.AddError(FString::Printf(TEXT("本帧面板未注册操作 %s"), *Name.ToString()));
					return false;
				}
				HUD->NotifyHitBoxClick(Box->GetName());
				return true;
			};
			const auto Command = [&](EAction Action)
			{
				return Click(FName(*FString::FromInt(1 + static_cast<int32>(Action))));
			};
			const auto Gate = [&](int32 Index, bool bClosed)
			{
				// 暂停时只切换物理通道，保持战局和时钟不变。按玩家实际所见的快捷按钮派发。
				const int64 Before = Tick();
				return Click(FName(*FString::Printf(TEXT("Quick%d"), Index)))
					&& Test.TestTrue(TEXT("战中切换屏障即时生效且不重开"), Battle.GetSessionRevision() == Session
						&& Battle.IsBattlePaused() && Tick() == Before && Scene->GetGates().IsValidIndex(Index)
						&& Scene->GetGates()[Index].bClosed == bClosed);
			};
			const auto Until = [&](int32 Limit, auto Done)
			{
				for (int32 Step = 0; Step < Limit && !Done(); ++Step)
				{
					if (!Scene->StepOnce())
					{
						Test.AddError(Scene->LastMessage);
						return false;
					}
				}
				return Done();
			};
			const auto InFlight = [&]() { return Trace.Launch >= 0 && Trace.End < 0 && Sim.GetProjectiles().Num() == 1; };
			const auto Pick = [&](int32 X)
			{
				// 从视口投影选场地格，实际命令由控制器提交。受理时自动继续，立即单步以隔离渲染耗时。
				FVector2D Screen;
				if (!Player->ProjectWorldLocationToScreen(FVector(X, 0, 0), Screen, false))
				{
					return false;
				}
				Player->PickDestination(Screen);
				return Scene->GetMarchProgress(Player->GetFocusSquad()).Goal.Equals(FVector2D(X, 0), .1)
					&& !Battle.IsBattlePaused() && Scene->StepOnce();
			};
			const auto Reloaded = [&]()
			{
				return Battle.GetSessionRevision() != Session && Battle.IsBattlePaused()
					&& Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment && !Player->IsOpponent()
					&& Trace.Path.IsEmpty() && Trace.Launch < 0 && Sim.GetProjectiles().IsEmpty()
					&& !Scene->GetGates().ContainsByPredicate([](const auto& Item) { return Item.bClosed; });
			};

			// 按真实 HUD 命中区和右键事件派发。跨帧检查 PlayerTick 消费，不直接调拾取函数。
			const auto Right = [&](EInputEvent Event, int32 Delta = 0)
			{
				Player->SetMouseLocation(Origin.X, Origin.Y + Delta);
				Key(EKeys::RightMouseButton, Event);
			};
			const auto PressGround = [&]()
			{
				FVector2D At;
				if (!Player->ProjectWorldLocationToScreen(FVector(0, 0, 0), At)) { return false; }
				Origin = FIntPoint(FMath::RoundToInt(At.X), FMath::RoundToInt(At.Y));
				RouteBefore = Scene->Revision;
				Right(IE_Pressed);
				return true;
			};
			const auto CheckMarch = [&](bool bFacing)
			{
				const auto* March = Sim.GetSquadMarch(Scene->GetPrimarySquad());
				FVector2f Mark;
				bool bAccepted = false;
				const float Heading = March ? March->GetArrivalHeading() : 0;
				Test.AddInfo(FString::Printf(TEXT("操作边界 | 拖动 %d | 路线增量 %d 朝向 %.3f"),
					bFacing ? 12 : 11, int32(Scene->Revision - RouteBefore), Heading));
				return Test.TestTrue(TEXT("只发一次、起点格心正确、十二像素起按拖向布阵"),
					March && March->GetGoal().IsNearlyZero() && Scene->Revision == RouteBefore + 1
					&& Player->GetClickFeedback(Mark, bAccepted) && bAccepted && Mark.IsNearlyZero()
					// 普通点击的朝向取进场末段，可能受队形和地形影响；拖动时才指定世界朝向。
					&& (!bFacing || FMath::Abs(FMath::Abs(Heading) - 1.5707963f) < 0.1f));
			};

			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				break;
			case 10:
				Key(EKeys::LeftShift, IE_Pressed);
				break;
			case 12:
				if (!Test.TestTrue(TEXT("默认自由交战并观察弹道，挡箭屏和视野屏均收起"), Player->ShowBallistics()
					&& !Player->FixedDeployment() && Battle.IsBattlePaused() && Scene->Options.bDisableScatter
					&& Scene->GetGates().Num() >= 5 && Scene->GetGates()[3].Key == TEXT("ShotScreen")
					&& Scene->GetGates()[4].Key == TEXT("SightScreen") && !Scene->GetGates()[3].bClosed
					&& !Scene->GetGates()[4].bClosed && Units.NumUnits == 10)
					|| !Command(EAction::Motion) || !Test.TestTrue(TEXT("显式选择定位，布阵仍可移动"),
						Player->FixedDeployment() && !Player->IsFixedCombat() && Units.NumUnits == 2))
				{
					return true;
				}
				Session = Battle.GetSessionRevision();
				Key(EKeys::LeftShift, IE_Released);
				Health = Units.Health[1];
				Key(EKeys::Enter, IE_Pressed);
				break;
			case 14:
			case 60:
				// Enter 在 PlayerTick 处理，跨渲染帧检查战斗阶段和指挥权。
				Key(EKeys::Enter, IE_Released);
				if (!Test.TestTrue(TEXT("Enter 开战后仍暂停并由玩家布置对手"), Battle.IsBattlePaused()
					&& Sim.GetPhase() == EWSFBattlePhase::CombatActive && !Sim.AreOpponentOrdersEnabled()))
				{
					return true;
				}
				break;
			case 15:
			{
				// 覆盖暂停靶场误接收军令的三处入口。拒绝时必须直接反馈，不能发布路线后仅靠禁用移动挡住执行。
				const int64 Before = Tick();
				const auto Revision = Scene->Revision;
				const auto Rejected = [&]()
				{
					return Player->IsFixedCombat() && Player->GetFeedback().Contains(TEXT("禁止移动"))
						&& Battle.IsBattlePaused() && Tick() == Before && Scene->Revision == Revision
						&& !Sim.GetSquadMarch(Scene->GetPrimarySquad()) && !Sim.GetSquadMarch(Scene->GetSquadByNumber(2));
				};
				FVector2D At = FVector2D::ZeroVector, End = FVector2D::ZeroVector;
				if (!Test.TestTrue(TEXT("定位测试目标格可投影"),
					Player->ProjectWorldLocationToScreen(FVector(0, 300, 0), At, false)
					&& Player->ProjectWorldLocationToScreen(FVector(500, 300, 0), End, false)))
				{
					return true;
				}
				FVector2f Mark;
				bool bAccepted = true;
				Player->PickDestination(At);
				Test.TestTrue(TEXT("定位开战拒绝点地，显示拒绝标记并保留暂停"),
					Rejected() && Player->GetClickFeedback(Mark, bAccepted) && !bAccepted && Mark == FVector2f(0, 300));
				Player->SwitchSide();
				Player->PickDestination(End, At);
				Test.TestTrue(TEXT("对手同样拒绝拖动指定朝向，标记在拖动起点"),
					Player->IsOpponent() && Rejected() && Player->GetClickFeedback(Mark, bAccepted) && !bAccepted && Mark == FVector2f(500, 300));
				Player->SwitchSide();
				Key(EKeys::P, IE_Pressed);
				Key(EKeys::P, IE_Released);
				Test.TestTrue(TEXT("对手前出也受定位约束"), Rejected());
				break;
			}
			case 17:
				if (!Test.TestTrue(TEXT("首发离弦且尚未飞到靶道中线"), Until(120, InFlight)
					&& !Trace.Path.IsEmpty() && Trace.Path.Last().X < -35 && Trace.Target == 1))
				{
					return true;
				}
				First = Trace.Launch;
				if (!Gate(3, true) || !Test.TestTrue(TEXT("升起挡箭屏，目标仍然可见"), InFlight() && Sim.HasUnitSight(0, 1)))
				{
					return true;
				}
				break;
			case 20:
				Capture(TEXT("L03_InFlight.png"));
				break;
			case 23:
				if (!Test.TestTrue(TEXT("先发射后升屏，同一枚弹丸被截停且不伤靶"), Until(60, [&]() { return Trace.End >= 0; })
					&& Trace.Launch == First && Trace.Obstacle.IsValid() && Trace.HitUnit == INDEX_NONE
					&& Sim.GetProjectiles().IsEmpty() && Units.Health[1] == Health && Trace.Damage == 0))
				{
					return true;
				}
				Blocked = Trace.End;
				break;
			case 26:
				if (!Gate(3, false))
				{
					return true;
				}
				break;
			case 29:
				if (!Gate(4, true))
				{
					return true;
				}
				break;
			case 32:
			{
				// 等待超过一次完整攻击间隔。不能仅凭暂时处于冷却期就判断视野挡住了新攻击。
				const int64 Deadline = Tick() + 90;
				FWSFTacticalStatus Status;
				if (!Test.TestTrue(TEXT("视野中断持续三秒，解除锁定且没有第二发"), Until(90, [&]() { return Tick() >= Deadline; })
					&& !Sim.HasUnitSight(0, 1) && Units.LastTargetUnitIndex[0] == INDEX_NONE && Trace.Launch == First
					&& Scene->GetTacticalStatus(Scene->GetPrimarySquad(), 0, Status) && Status.AttacksExecuted == 1
					&& Sim.GetProjectiles().IsEmpty() && Units.Health[1] == Health))
				{
					return true;
				}
				break;
			}
			case 35:
				Capture(TEXT("L03_SightLost.png"));
				break;
			case 38:
				if (!Gate(4, false) || !Test.TestTrue(TEXT("撤下视野屏重新取得射击机会"),
					Sim.HasUnitSight(0, 1) && Until(120, InFlight) && Trace.Launch > Blocked))
				{
					return true;
				}
				Second = Trace.Launch;
				break;
			case 41:
				if (!Gate(4, true) || !Test.TestTrue(TEXT("第二发离弦后丢失视野，已发弹丸继续命中"),
					!Sim.HasUnitSight(0, 1) && Until(60, [&]() { return Trace.End >= 0; }) && Trace.Launch == Second
					&& !Trace.Obstacle.IsValid() && Trace.HitUnit == 1 && Trace.Victim == 1 && Units.Health[1] < Health))
				{
					return true;
				}
				Test.AddInfo(FString::Printf(TEXT("在途切屏 | 种子 %d | 首发 %lld 截停 %lld | 再发 %lld 命中 %lld | 扣血 %.2f"),
					Scene->GetActivePreset()->RandomSeed, First, Blocked, Second, Trace.End, Health - Units.Health[1]));
				break;
			case 44:
				Capture(TEXT("L03_BlindHit.png"));
				break;
			case 47:
				if (!Gate(4, false))
				{
					return true;
				}
				break;
			case 49:
			case 76:
				Session = Battle.GetSessionRevision();
				if (!Command(EAction::Reset))
				{
					return true;
				}
				break;
			case 52:
				if (!Test.TestTrue(TEXT("重试清除旧命中和伤害并保留定位"), Reloaded() && Units.Health[1] == Health && Player->FixedDeployment())
					|| !Command(EAction::Motion) || !Test.TestFalse(TEXT("布阵切换自由交战"), Player->FixedDeployment()))
				{
					return true;
				}
				break;
			case 55:
				Session = Battle.GetSessionRevision();
				if (!Command(EAction::Scatter))
				{
					return true;
				}
				break;
			case 58:
				if (!Test.TestTrue(TEXT("正常散布重开并保留自由交战"), Reloaded() && !Player->FixedDeployment() && !Scene->Options.bDisableScatter))
				{
					return true;
				}
				Key(EKeys::Enter, IE_Pressed);
				break;
			case 62:
				Key(EKeys::Y, IE_Pressed);
				break;
			case 64:
				Key(EKeys::Y, IE_Released);
				if (!Test.TestTrue(TEXT("换边后点地右移，目标军团实际接令"), Player->IsOpponent()
					&& Player->GetFocusSquad() == Scene->GetSquadByNumber(2) && Pick(2000)))
				{
					return true;
				}
				break;
			case 66:
				Key(EKeys::Y, IE_Pressed);
				break;
			case 68:
			{
				Key(EKeys::Y, IE_Released);
				const auto Outside = [&]() { return (Units.Pos2D[1] - Units.Pos2D[0]).Size() > Sim.GetAttackRangeAgainst(0, 1) + 10; };
				if (!Test.TestTrue(TEXT("切回射手后原令继续，目标移出当前有效射程"),
					!Player->IsOpponent() && Trace.Source == 0 && Until(240, Outside) && Units.Pos2D[1].X > 1000
					&& Sim.GetPhase() == EWSFBattlePhase::CombatActive))
				{
					return true;
				}
				Test.AddInfo(FString::Printf(TEXT("自由交战 | 帧 %lld | 目标 X %.1f | 距离 %.1f 射程 %.1f cm"),
					Tick(), Units.Pos2D[1].X, (Units.Pos2D[1] - Units.Pos2D[0]).Size(), Sim.GetAttackRangeAgainst(0, 1)));
				break;
			}
			case 72:
				Capture(TEXT("L03_OutOfRange.png"));
				break;
			case 79:
			{
				const int32 Choice = Scene->GetTroopNames().IndexOfByKey(FName(TEXT("Infantry")));
				if (!Test.TestTrue(TEXT("重试保留散布和位移，清除在途军令"), Reloaded() && !Scene->Options.bDisableScatter
					&& !Player->FixedDeployment() && !Sim.GetSquadMarch(Scene->GetSquadByNumber(2)) && Choice != INDEX_NONE))
				{
					return true;
				}
				Session = Battle.GetSessionRevision();
				if (!Gate(3, true) || !Click(FName(*FString::Printf(TEXT("Troop%d"), Choice))))
				{
					return true;
				}
				break;
			}
			case 82:
				if (!Test.TestTrue(TEXT("切换近战兵种后保留挡箭屏，仍可从原侧接近"), Scene->GetTroopName() == TEXT("Infantry")
					&& Scene->GetGates().IsValidIndex(3) && Scene->GetGates()[3].bClosed
					&& Sim.GetSquads()[0].TrajectoryType == EWSFProjectileTrajectory::None && Pick(600)
					&& Until(360, [&]() { return Scene->GetMarchProgress(Scene->GetPrimarySquad()).Status == EWSFMarchStatus::Arrived; })))
				{
					return true;
				}
				break;
			case 85:
				if (!Command(EAction::Combat) || !Test.TestTrue(TEXT("近战触发当步结算，旧弹道设置不会产生远程弹丸"),
					Until(180, [&]() { return Trace.End >= 0; }) && Trace.Launch == Trace.End && Trace.HitUnit == 1
					&& Trace.Damage > 0 && Trace.Path.IsEmpty() && Sim.GetProjectiles().IsEmpty()))
				{
					return true;
				}
				break;
			case 89:
				Capture(TEXT("L03_Melee.png"));
				break;
			case 90:
			{
				// 在同一靶道复用玩家的定位重开，双方距离不变，只改变受击者到达时的朝向。
				// 逐个对照 F4 取用的记录与生命、士气变化，不向仿真直接写入位置或受击数据。
				using ESide = FWSFCombatTrace::ESide;
				const FVector2D Facing[] = {{-1, 0}, {0, 1}, {0, -1}, {1, 0}};
				const ESide Expected[] = {ESide::Front, ESide::Flank, ESide::Flank, ESide::Rear};
				for (int32 I = 0; I < UE_ARRAY_COUNT(Facing); ++I)
				{
					Player->ExecuteAction(EAction::Reset);
					if (!Player->FixedDeployment()) { Player->ExecuteAction(EAction::Motion); }
					const auto Opponent = Scene->GetSquadByNumber(2);
					if (!Test.TestTrue(TEXT("定位重试，布阵指定对手朝向并将攻击方移到近战距离"),
						Player->FixedDeployment() && Units.NumUnits == 2 && Trace.End < 0
						&& Scene->RequestFacingMarch({Opponent}, {900, 0}, Facing[I])
						&& Until(240, [&]() { return Scene->GetMarchProgress(Opponent).Status == EWSFMarchStatus::Arrived; })
						&& Pick(800) && Until(360, [&]() { return Scene->GetMarchProgress(Scene->GetPrimarySquad()).Status == EWSFMarchStatus::Arrived; })))
					{
						return true;
					}
					const float Before = Units.Health[1], Morale = Sim.GetSquads()[1].CurrentMorale;
					Player->ExecuteAction(EAction::Combat);
					if (!Test.TestTrue(TEXT("定位近战首次接触产生实伤"), Player->IsFixedCombat()
						&& Until(180, [&]() { return Trace.End >= 0; }) && Trace.HitUnit == 1 && Trace.Damage > 0))
					{
						return true;
					}
					const float Loss = Before - Units.Health[1], Shock = Morale - Sim.GetSquads()[1].CurrentMorale;
					Test.AddInfo(FString::Printf(TEXT("定位近战 | 面向 %.0f %.0f | 分区 %d 倍率 %.2f 扣血 %.2f 士气 %.3f"),
						Facing[I].X, Facing[I].Y, int32(Trace.Direction), Trace.Multiplier, Loss, Shock));
					Test.TestTrue(TEXT("受击分区、生命和士气与观察记录一致"), Trace.Direction == Expected[I]
						&& Trace.Launch == Trace.End && FMath::IsNearlyEqual(Trace.Damage, Loss, 0.001f)
						&& FMath::IsNearlyEqual(Trace.MoraleLoss, Shock, 0.001f));
				}
				break;
			}
			case 92:
				// 保持 Shift 跨过一个真实输入帧，使按键状态与普通玩家操作一致。
				Key(EKeys::LeftShift, IE_Pressed);
				break;
			case 93:
				Player->ExecuteAction(EAction::Reset);
				Key(EKeys::LeftShift, IE_Released);
				break;
			case 97:
			{
				// 从右侧面板内沿点击。该位置不能将点地发给被覆盖的战场。
				int32 W = 0, H = 0;
				Player->GetViewportSize(W, H);
				const int32 Y = H / 2;
				int32 X = W / 2;
				for (; X < W; ++X)
				{
					const auto* Box = HUD->GetHitBoxAtCoordinates(FVector2D(X, Y), true);
					if (Box && Box->GetName() == TEXT("Inspector")) { break; }
				}
				if (!Test.TestTrue(TEXT("视口右侧存在面板边界"), X > W / 2 && X + 2 < W)) { return true; }
				Origin = FIntPoint(X + 1, Y);
				RouteBefore = Scene->Revision;
				Right(IE_Pressed);
				Right(IE_Released);
				break;
			}
			case 99:
				if (!Test.TestTrue(TEXT("右击面板边缘不穿透"), Scene->Revision == RouteBefore && Battle.IsBattlePaused())
					|| !Test.TestTrue(TEXT("右键按下"), PressGround())) { return true; }
				break;
			case 100:
				{
					FVector2D Start, End;
					Player->SetMouseLocation(Origin.X, Origin.Y + 11);
					Test.TestFalse(TEXT("十一像素保持普通进场朝向"), Player->GetOrderDrag(Start, End));
				}
				Right(IE_Released, 11);
				break;
			case 102:
				if (!CheckMarch(false)) { return true; }
				Player->ExecuteAction(EAction::Reset);
				break;
			case 105:
				if (!Test.TestTrue(TEXT("右键开始拖向"), PressGround())) { return true; }
				break;
			case 106:
				{
					FVector2D Start, End;
					Player->SetMouseLocation(Origin.X, Origin.Y + 12);
					Test.TestTrue(TEXT("十二像素显示指定朝向"), Player->GetOrderDrag(Start, End));
				}
				Right(IE_Released, 12);
				break;
			case 108:
				if (!CheckMarch(true)) { return true; }
				if (!Test.TestTrue(TEXT("重开前按下右键"), PressGround())) { return true; }
				Player->ExecuteAction(EAction::Reset);
				RouteBefore = Scene->Revision;
				break;
			case 109:
				Right(IE_Released, 15);
				break;
			case 111:
				if (!Test.TestTrue(TEXT("松开旧局拖动不改新局"), Scene->Revision == RouteBefore && Battle.IsBattlePaused())
					|| !Test.TestTrue(TEXT("换边前按下右键"), PressGround())) { return true; }
				Player->SwitchSide();
				Right(IE_Released, 15);
				break;
			case 113:
				Test.TestTrue(TEXT("换边取消旧队拖动"), Player->IsOpponent() && Battle.IsBattlePaused()
					&& Scene->Revision == RouteBefore && !Sim.GetSquadMarch(Scene->GetSquadByNumber(2)));
				return true;
			}
			return false;
		}

	private:
		static void Capture(const TCHAR* Name)
		{
			if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
			{
				const FString Directory = FPaths::ProjectSavedDir() / TEXT("Automation");
				IFileManager::Get().MakeDirectory(*Directory, true);
				FScreenshotRequest::RequestScreenshot(Directory / Name, false, false);
			}
		}

		FAutomationTestBase& Test;
		int32 Frame = 0;
		uint64 Session = 0;
		float Health = 0;
		int64 First = -1, Blocked = -1, Second = -1;
		int32 RouteBefore = 0;
		FIntPoint Origin = FIntPoint::ZeroValue;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatLivePlayTest, "WarSim.Interactive.CombatLive",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFCombatLivePlayTest::RunTest(const FString&)
	{
		const auto* Map = FindMap(TEXT("WSF.CombatComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			AddError(TEXT("无法进入战斗弹道交互场景"));
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayCombatLive>(*this));
		return true;
	}
}

#endif

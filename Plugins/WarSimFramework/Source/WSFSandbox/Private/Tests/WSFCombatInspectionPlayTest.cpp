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
 * @file WSFCombatInspectionPlayTest.cpp
 * @brief 在真实视口操作战斗面板。两次射击只切换弹道，分别用场景障碍、在途弹丸和目标生命核对观察结果。
 *        逻辑推进由按键与单步驱动，等待绘制的帧数不参与命中时刻的判断。
 */
namespace WSFMarchTests
{
	class FPlayCombatInspection final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayCombatInspection(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			using WSFMarchSandbox::EAction;
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || !Scene->GetActivePreset()->bCombatInspection)
			{
				Test.AddError(TEXT("战斗观察场景或交互面板未就绪"));
				return true;
			}
			auto* Battle = Scene->GetBattle();
			const auto& Sim = Battle->GetSimulation();
			const auto Tick = [&]() { return Battle->GetStepAccumulator().CurrentTickIndex; };
			const auto Click = [&](FName Name)
			{
				// 以本帧实际注册的按钮为准，按屏幕坐标派发按下和抬起，覆盖按钮被其他热区挡住的情况。
				const auto* Box = HUD->GetHitBoxWithName(Name);
				int32 W = 0, H = 0;
				Player->GetViewportSize(W, H);
				const int32 Stride = FMath::Max(1, FMath::Min(W, H) / 120);
				for (int32 Y = H - 1; Box && Y > 0; Y -= Stride)
				{
					for (int32 X = 1; X < W; X += Stride)
					{
						const FVector2D At(X, Y);
						if (Box->Contains(At) && HUD->GetHitBoxAtCoordinates(At, true) == Box)
						{
							HUD->UpdateHitBoxCandidates({ At });
							HUD->UpdateAndDispatchHitBoxClickEvents(At, IE_Pressed);
							HUD->UpdateAndDispatchHitBoxClickEvents(At, IE_Released);
							return true;
						}
					}
				}
				Test.AddError(FString::Printf(TEXT("战斗面板没有可点击的热区 %s"), *Name.ToString()));
				return false;
			};
			const auto Command = [&](EAction Action)
			{
				return Click(FName(*FString::FromInt(1 + static_cast<int32>(Action))));
			};
			const auto Clean = [&]()
			{
				const auto& Trace = Sim.GetCombatTrace();
				return Sim.GetPhase() == EWSFBattlePhase::PreBattleDeployment && Battle->IsBattlePaused()
					&& Sim.GetProjectiles().IsEmpty() && Trace.Path.IsEmpty() && Trace.Launch < 0 && Trace.End < 0
					&& !Trace.Obstacle.IsValid() && Trace.HitUnit == INDEX_NONE && Trace.Victim == INDEX_NONE && Trace.Damage == 0;
			};
			const auto LowWallOnly = [&]()
			{
				const auto& Gates = Scene->GetGates();
				return !Gates.IsEmpty() && Gates[0].Key == TEXT("LowWall") && Gates[0].bClosed
					&& !Gates.ContainsByPredicate([](const auto& Gate) { return Gate.Key != TEXT("LowWall") && Gate.bClosed; });
			};

			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				break;
			case 12:
				if (!Test.TestTrue(TEXT("直接进入暂停的自由交战场景，靶道无遮挡"), Clean() && !Player->FixedDeployment()
					&& Scene->Options.TrajectoryOverride == EWSFProjectileTrajectory::DirectFlat && Scene->Options.bDisableScatter
					&& !Scene->GetGates().ContainsByPredicate([](const auto& Gate) { return Gate.bClosed; })))
				{
					return true;
				}
				Test.TestEqual(TEXT("默认自由交战采用完整横排"), Sim.GetSquads()[0].AliveCount, 9);
				Capture(TEXT("L03_Initial.png"));
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::LeftShift, IE_Pressed, FPlatformTime::Cycles64()));
				break;
			case 14:
				if (!Command(EAction::Motion)) { return true; }
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::LeftShift, IE_Released, FPlatformTime::Cycles64()));
				Test.TestEqual(TEXT("Shift+M 直接进入单人对照"), Sim.GetSquads()[0].AliveCount, 1);
				break;
			case 16:
				if (!Click(TEXT("Quick0"))
					|| !Test.TestTrue(TEXT("选择定位交战，只升起矮墙，布阵继续暂停"), Player->FixedDeployment() && LowWallOnly() && Clean()))
				{
					return true;
				}
				break;
			case 20:
			case 40:
				if (!Command(EAction::Combat) || !Test.TestTrue(TEXT("开战保持暂停，单步前无弹丸"),
					Sim.GetPhase() == EWSFBattlePhase::CombatActive && Battle->IsBattlePaused() && Sim.GetProjectiles().IsEmpty()))
				{
					return true;
				}
				Paused = Tick();
				break;
			case 23:
			case 43:
				if (!Test.TestTrue(TEXT("等待界面刷新期间逻辑时钟静止"), Paused == Tick()))
				{
					return true;
				}
				// 玩家控制器在下一次 PlayerTick 分发单步键，必须等引擎处理后才检查时钟。
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::N, IE_Pressed, FPlatformTime::Cycles64()));
				break;
			case 25:
			case 45:
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::N, IE_Released, FPlatformTime::Cycles64()));
				if (!CheckFirstShot(*Scene, Frame == 45))
				{
					return true;
				}
				Paused = Tick();
				break;
			case 27:
			case 47:
				Test.TestTrue(TEXT("停帧复核保留第一次碰撞"), Paused == Tick() && Sim.GetCombatTrace().End >= 0);
				Capture(Frame == 27 ? TEXT("L03_FlatWall.png") : TEXT("L03_ArcHit.png"));
				break;
			case 32:
				Session = Battle->GetSessionRevision();
				if (!Command(EAction::Trajectory))
				{
					return true;
				}
				break;
			case 36:
				if (!Test.TestTrue(TEXT("切换抛射重开，保留矮墙和无散布设置，清除旧轨迹"),
					Session != Battle->GetSessionRevision() && Clean() && Player->FixedDeployment() && LowWallOnly() && Scene->Options.bDisableScatter
					&& Scene->Options.TrajectoryOverride == EWSFProjectileTrajectory::ParabolicArc))
				{
					return true;
				}
				break;
			case 52:
				Session = Battle->GetSessionRevision();
				if (!Command(EAction::Reset))
				{
					return true;
				}
				break;
			case 56:
				Test.TestTrue(TEXT("重置后没有上一局的轨迹、弹丸或受伤记录"),
					Session != Battle->GetSessionRevision() && Clean() && Sim.GetUnits().Health == Sim.GetUnits().MaxHealth);
				if (!Command(EAction::Combat))
				{
					return true;
				}
				break;
			case 60:
			{
				const auto& Trace = Sim.GetCombatTrace();
				if (!Command(EAction::Smoke) || !Test.TestTrue(TEXT("烟幕由真实环境单元阻断视线"),
					Sim.GetCellElement(Sim.GetBattleField().WorldToCell(FVector2f::ZeroVector)).IsSmokeObscured()
					&& !Sim.HasUnitSight(0, 1)))
				{
					return true;
				}
				for (int32 Step = 0; Step < 30; ++Step)
				{
					Scene->StepOnce();
				}
				FWSFTacticStatus State;
				Test.TestTrue(TEXT("烟中军团失去目击、派靶和覆盖"),
					Sim.GetSquadTactic(Scene->GetPrimarySquad(), State) && State.Facts.Alive == 1
					&& !State.Facts.Targets && !State.Facts.Situation.Observers && !State.Facts.Situation.Coverage);
				Test.TestTrue(TEXT("烟中不开火，不伪造锁定或命中"), Trace.Launch < 0 && Sim.GetProjectiles().IsEmpty()
					&& Sim.GetUnits().LastTargetUnitIndex[0] == INDEX_NONE);
				break;
			}
			case 64:
				Capture(TEXT("L03_Smoke.png"));
				break;
			case 68:
			{
				FWSFTacticStatus State;
				for (int32 Step = 0; Step < 180 && Sim.GetCombatTrace().End < 0; ++Step)
				{
					Scene->StepOnce();
				}
				Test.TestTrue(TEXT("烟消后恢复目击、派靶和射程覆盖"),
					Sim.GetSquadTactic(Scene->GetPrimarySquad(), State) && State.Facts.Targets == 1
					&& State.Facts.Situation.Observers == 1 && State.Facts.Situation.Coverage == 1);
				Test.TestTrue(TEXT("浓烟消散后重获目标并越过矮墙"), Sim.HasUnitSight(0, 1)
					&& Sim.GetCombatTrace().Launch > 30 && Sim.GetCombatTrace().Damage > 0);
				Session = Battle->GetSessionRevision();
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::LeftShift, IE_Pressed, FPlatformTime::Cycles64()));
				break;
			}
			case 71:
				Command(EAction::Reset);
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					EKeys::LeftShift, IE_Released, FPlatformTime::Cycles64()));
				Test.TestTrue(TEXT("Shift+R 恢复最初的自由交战、平射和空靶道"),
					Session != Battle->GetSessionRevision() && Clean() && !Player->FixedDeployment() && Sim.GetSquads()[0].AliveCount == 9
					&& Scene->Options.TrajectoryOverride == EWSFProjectileTrajectory::DirectFlat
					&& !Scene->GetGates().ContainsByPredicate([](const auto& Gate) { return Gate.bClosed; }));
				return true;
			}
			return false;
		}

	private:
		bool CheckFirstShot(AWSFBattleScenario& Scene, bool bArc)
		{
			auto* Battle = Scene.GetBattle();
			const auto& Sim = Battle->GetSimulation();
			const auto& Units = Sim.GetUnits();
			const auto& Squads = Sim.GetSquads();
			if (!Test.TestTrue(TEXT("单人靶道两端各一名成员"), Squads.Num() == 2 && Squads[0].MemberUnitIndices.Num() == 1
				&& Squads[1].MemberUnitIndices.Num() == 1))
			{
				return false;
			}
			const int32 Source = Squads[0].MemberUnitIndices[0], Target = Squads[1].MemberUnitIndices[0];
			const FVector2f Start = Units.Pos2D[Source], Finish = Units.Pos2D[Target];
			const float Health = Units.Health[Target];
			if (!Test.TestTrue(TEXT("N 仅推进一帧"), Battle->IsBattlePaused()
				&& Battle->GetStepAccumulator().CurrentTickIndex == Paused + 1))
			{
				return false;
			}

			// 首次出手时机由战斗系统决定。最多等五秒，发现第一发完成即停，防止用下一发覆盖本次结果。
			const auto& Trace = Sim.GetCombatTrace();
			bool bInFlight = false;
			for (int32 Step = 0; Step < 150 && Trace.End < 0; ++Step)
			{
				bInFlight |= Trace.Launch >= 0 && !Sim.GetProjectiles().IsEmpty();
				if (!Scene.StepOnce())
				{
					Test.AddError(Scene.LastMessage);
					return false;
				}
			}
			Test.AddInfo(FString::Printf(TEXT("单步记录 %lld 到 %lld 目标 %d 末帧 %lld 位移 %.2f / %.2f"),
				Trace.Launch, Trace.End, Trace.Target, Battle->GetStepAccumulator().CurrentTickIndex,
				FVector2f::Distance(Units.Pos2D[Source], Start), FVector2f::Distance(Units.Pos2D[Target], Finish)));
			if (!Test.TestTrue(TEXT("实弹发射、飞行和碰撞全程可回看"), bInFlight && Trace.End > Trace.Launch
				&& Trace.Path.Num() > 2 && Trace.Source == Source && Trace.Target == Target && Sim.GetProjectiles().IsEmpty()
				&& Units.Pos2D[Source].Equals(Start, .1f) && Units.Pos2D[Target].Equals(Finish, .1f)))
			{
				return false;
			}
			const FVector3f End = Trace.Path.Last();
			const float Lost = Health - Units.Health[Target];
			Test.AddInfo(FString::Printf(TEXT("靶道首发 | 种子 %d | %s | 发射 %lld 结算 %lld | 末点 (%.2f, %.2f, %.2f) cm | 生命损失 %.2f"),
				Scene.GetActivePreset()->RandomSeed, bArc ? TEXT("抛射") : TEXT("平射"), Trace.Launch, Trace.End, End.X, End.Y, End.Z, Lost));
			if (bArc)
			{
				return Test.TestTrue(TEXT("抛射越过矮墙后直击目标，观察伤害等于实际扣血"),
					Trace.Trajectory == EWSFProjectileTrajectory::ParabolicArc && !Trace.Obstacle.IsValid()
					&& Trace.Path.ContainsByPredicate([](const FVector3f& P) { return FMath::Abs(P.X) <= 35 && P.Z > 109; })
					&& Trace.HitUnit == Target && Trace.Victim == Target && Lost > 0 && FMath::IsNearlyEqual(Trace.Damage, Lost, .01f));
			}
			const auto* Wall = Sim.GetObstacleField().FindObstacle(Trace.Obstacle);
			return Test.TestTrue(TEXT("平射止于矮墙近侧且目标无伤"),
				Trace.Trajectory == EWSFProjectileTrajectory::DirectFlat && Wall && Wall->bEnabled && Wall->TopZ == 109
				&& FMath::IsNearlyEqual(End.X, Wall->Center2D.X - Wall->HalfExtents2D.X, .1f) && End.Z <= Wall->TopZ
				&& Trace.HitUnit == INDEX_NONE && Trace.Victim == INDEX_NONE && Trace.Damage == 0 && Lost == 0);
		}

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
		uint64 Session = 0;
		int64 Paused = 0;
		int32 Frame = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFCombatInspectionPlayTest, "WarSim.Interactive.CombatInspection",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFCombatInspectionPlayTest::RunTest(const FString& Parameters)
	{
		const auto* Map = FindMap(TEXT("WSF.CombatComparison"));
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName(), true))
		{
			AddError(TEXT("未找到或未能打开带战斗对照标签的交互地图"));
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayCombatInspection>(*this));
		return true;
	}
}

#endif

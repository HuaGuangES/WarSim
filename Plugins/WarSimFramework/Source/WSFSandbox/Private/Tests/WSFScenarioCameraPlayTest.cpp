// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"

#include "Camera/CameraActor.h"
#include "Camera/WSFBattlePawn.h"
#include "Camera/WSFBattlePlayerController.h"
#include "Components/BoxComponent.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerStart.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"

/**
 * @file WSFScenarioCameraPlayTest.cpp
 * @brief 在行军对照场的 PIE 副本中切换到正式模式，验证玩家实际看到的镜头和拾取位置。
 */
namespace WSFMarchTests
{
	class FScenarioCameraInput final : public IAutomationLatentCommand
	{
	public:
		FScenarioCameraInput(FAutomationTestBase& InTest, const FString& MapPath) : Test(InTest)
		{
			// 世界副本初始化后、创建模式前覆盖一次。编辑器地图及其原始模式始终不变。
			OverrideMode = FWorldDelegates::OnPostWorldInitialization.AddLambda(
				[MapPath](UWorld* World, const UWorld::InitializationValues)
			{
				if (World->WorldType == EWorldType::PIE && UWorld::RemovePIEPrefix(World->GetPackage()->GetName()) == MapPath)
				{
					World->GetWorldSettings()->DefaultGameMode = AWSFBattleScenarioMode::StaticClass();
				}
			});
		}

		virtual ~FScenarioCameraInput() override
		{
			FWorldDelegates::OnPostWorldInitialization.Remove(OverrideMode);
		}

		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? Cast<AWSFBattlePlayerController>(World->GetFirstPlayerController()) : nullptr;
			auto* Pawn = PC ? Cast<AWSFBattlePawn>(PC->GetPawn()) : nullptr;
			auto* Scene = World ? AWSFBattleScenario::Find(World) : nullptr;
			if (!Pawn || !Scene || !Scene->IsReady() || !World->GetAuthGameMode<AWSFBattleScenarioMode>())
			{
				Test.AddError(TEXT("正式场景、控制器或战场镜头未就绪"));
				return true;
			}

			auto Input = [&](EInputEvent Event, FKey Key = EKeys::D)
			{
				PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Key, Event, FPlatformTime::Cycles64()));
			};
			FRotator Rotation;
			switch (++Frame)
			{
			case 12:
			{
				bool bHasOverview = false;
				for (TActorIterator<ACameraActor> Camera(World); Camera; ++Camera)
				{
					if (Camera->GetAutoActivatePlayerIndex() == 0)
					{
						for (TActorIterator<APlayerStart> Start(World); Start; ++Start)
						{
							bHasOverview |= Start->GetActorLocation().Equals(Camera->GetActorLocation(), 0.1);
						}
					}
				}
				Test.TestTrue(TEXT("范例自动相机与出生点同址"), bHasOverview);
				Test.TestTrue(TEXT("正式视角已交回战场镜头"), PC->GetViewTarget() == Pawn);
				PC->GetPlayerViewPoint(BeforePan, Rotation);
				Test.TestTrue(TEXT("出生点的旋转不改变战场世界偏航"),
					FMath::Abs(FMath::FindDeltaAngleDegrees(Rotation.Yaw, double(Pawn->BroadsideYawDegrees))) < .1);
				Input(IE_Pressed);
				break;
			}
			case 22:
			{
				Input(IE_Released);
				FVector AfterPan;
				PC->GetPlayerViewPoint(AfterPan, Rotation);
				Test.TestTrue(TEXT("D 键确实改变玩家看到的视角"), AfterPan.X > BeforePan.X + 0.01);

				// 在镜头焦点上方放置能阻挡可见性射线的装饰，保留地表本身的真实高程。
				const auto& Field = Scene->GetBattle()->GetSimulation().GetBattleField();
				const FVector2f XY(Pawn->GetActorLocation().X, Pawn->GetActorLocation().Y);
				Probe = FVector(XY.X, XY.Y, Field.SampleGroundHeight(XY));
				Cover = World->SpawnActor<AActor>();
				auto* Box = NewObject<UBoxComponent>(Cover.Get());
				Cover->SetRootComponent(Box);
				Box->SetBoxExtent(FVector(300, 300, 20));
				Box->SetCollisionEnabled(ECollisionEnabled::QueryOnly);
				Box->SetCollisionResponseToAllChannels(ECR_Ignore);
				Box->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
				Box->RegisterComponent();
				Cover->SetActorLocation(Probe + FVector(0, 0, 80));
				break;
			}
			case 25:
			{
				FVector2D Screen, Pick;
				FVector2f XY;
				FVector Hit;
				FHitResult Obstruction;
				if (Test.TestTrue(TEXT("观察点可投影"), PC->ProjectWorldLocationToScreen(Probe, Screen)))
				{
					Test.TestTrue(TEXT("普通可见性射线先命中装饰"), PC->GetHitResultAtScreenPosition(
						Screen, ECC_Visibility, true, Obstruction) && Obstruction.GetActor() == Cover.Get());
					// UE 反投影使用像素整数坐标。将命中点投回同一像素，避免拿亚像素位置与厘米误差直接比较。
					const FVector2D Pixel(FMath::TruncToDouble(Screen.X), FMath::TruncToDouble(Screen.Y));
					Test.TestTrue(TEXT("正式控制器已接入当前场景"), PC->OnSubmitScenarioMarch.IsBoundToObject(Scene));
					const bool bPlayerHit = PC->TraceScreenToBattleGround(Screen, XY, Hit);
					const bool bSceneHit = Scene->PickGround(PC, Screen, Pick);
					Test.TestTrue(TEXT("正式输入与场景均穿过装饰命中地面"), bPlayerHit && bSceneHit);
					if (bPlayerHit && bSceneHit)
					{
						FVector2D Projected;
						const auto& Field = Scene->GetBattle()->GetSimulation().GetBattleField();
						Test.TestTrue(TEXT("两个入口返回同一世界坐标"), Pick.Equals(FVector2D(XY), 0.01));
						Test.TestTrue(TEXT("命中高程与格心插值面一致"), FMath::IsNearlyEqual(Hit.Z, double(Field.SampleGroundHeight(XY)), 0.05));
						Test.TestTrue(TEXT("地表交点投回原始拾取像素"), PC->ProjectWorldLocationToScreen(Hit, Projected)
							&& Projected.Equals(Pixel, 0.01));
					}
					const auto Goal = Scene->GetMarchProgress(Scene->GetPrimarySquad()).Goal;
					const int32 Before = Scene->Revision;
					Test.TestTrue(TEXT("正式输入经场景受理后增加一次修订"), PC->SubmitDeploymentTarget(FVector2f(Goal))
						&& Scene->Revision == Before + 1);
					Test.TestTrue(TEXT("场外输入被拒绝且原目标不变"), !PC->SubmitDeploymentTarget(FVector2f(1.e7f, 0))
						&& Scene->Revision == Before + 1 && Scene->GetMarchProgress(Scene->GetPrimarySquad()).Goal == Goal);
					auto Binding = PC->OnSubmitScenarioMarch;
					PC->OnSubmitScenarioMarch.Unbind();
					Test.TestFalse(TEXT("旧宿主仍保留遮挡语义"), PC->TraceScreenToBattleGround(Screen, XY, Hit));
					PC->OnSubmitScenarioMarch = MoveTemp(Binding);
				}
				if (Cover.IsValid())
				{
					Cover->Destroy();
				}
				auto* Custom = World->SpawnActor<ACameraActor>();
				PC->SetViewTarget(Custom);
				Test.TestTrue(TEXT("重开不接管主动指定的镜头"), Scene->RestartScenario(Scene->Options) && PC->GetViewTarget() == Custom);
				PC->SetViewTarget(Pawn);
				// 上一段平移和重开后的居中可能仍在插值。先将同一块平地移入视口，再投影并发令。
				// ProjectWorldLocationToScreen 返回成功只表示目标在镜头前方，并不保证像素在窗口内。
				Pawn->FocusWorldPosition2D(FVector2f(-1900, 0), true);
				Scene->GetBattle()->SetBattlePaused(true);
				Custom->Destroy();
				break;
			}
			case 33:
			{
				// 用屏幕中心附近的平地发令。正式镜头右键还承担拖动，必须先区分按下和松开。
				const auto& Field = Scene->GetBattle()->GetSimulation().GetBattleField();
				const FVector2f Point(-1900, 0);
				FVector2D Screen;
				if (!Test.TestTrue(TEXT("正式镜头可以投影军团落点"), PC->ProjectWorldLocationToScreen(
					FVector(Point.X, Point.Y, Field.SampleGroundHeight(Point)), Screen)))
				{
					return true;
				}
				int32 W = 0, H = 0;
				PC->GetViewportSize(W, H);
				if (!Test.TestTrue(TEXT("点击落点与右拖行程均在视口内"), Screen.X >= 1 && Screen.X + 81 < W
					&& Screen.Y >= 1 && Screen.Y + 1 < H))
				{
					return true;
				}
				DragStart = FIntPoint(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
				PC->SetMouseLocation(DragStart.X, DragStart.Y);
				break;
			}
			case 35:
				// 等视口处理完鼠标定位事件，再按下右键，避免合并的移动事件被识别为拖动。
				Input(IE_Pressed, EKeys::RightMouseButton);
				break;
			case 36:
				// 回到平地时镜头高度仍在平滑调整。同一像素跨帧对应的世界坐标会变化，
				// 用松开时场景入口的独立拾取结果核对控制器实际提交的目标。
				if (!Test.TestTrue(TEXT("松开时点击位置仍在地表"), Scene->PickGround(PC, FVector2D(DragStart), ExpectedGoal)))
				{
					return true;
				}
				Input(IE_Released, EKeys::RightMouseButton);
				break;
			case 39:
			{
				const auto Progress = Scene->GetMarchProgress(Scene->GetPrimarySquad());
				Test.TestTrue(TEXT("正式右键提交一次并开始移动"), Scene->Revision == 2
					&& Progress.Goal.Equals(ExpectedGoal, 0.1) && !Scene->GetBattle()->IsBattlePaused());
				PC->SetMouseLocation(DragStart.X, DragStart.Y);
				Input(IE_Pressed, EKeys::RightMouseButton);
				break;
			}
			case 41:
				PC->SetMouseLocation(DragStart.X + 80, DragStart.Y);
				break;
			case 44:
				// 拖回起点再松开，专门覆盖只比较按下与松开位置所导致的误发令。
				PC->SetMouseLocation(DragStart.X, DragStart.Y);
				break;
			case 46:
				Input(IE_Released, EKeys::RightMouseButton);
				break;
			case 49:
				Test.TestTrue(TEXT("右键拖动镜头不补发军令"), Scene->Revision == 2);
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		FDelegateHandle OverrideMode;
		TWeakObjectPtr<AActor> Cover;
		FVector BeforePan = FVector::ZeroVector;
		FVector Probe = FVector::ZeroVector;
		FIntPoint DragStart = FIntPoint::ZeroValue;
		FVector2D ExpectedGoal = FVector2D::ZeroVector;
		int32 Frame = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFScenarioCameraPlayTest, "WarSim.Interactive.ScenarioCamera",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFScenarioCameraPlayTest::RunTest(const FString& Parameters)
	{
		const auto* Map = FindMap();
		if (!TestNotNull(TEXT("找到正式镜头对照场"), Map))
		{
			return false;
		}
		const FString Path = Map->GetOutermost()->GetName();
		auto Command = MakeShared<FScenarioCameraInput>(*this, Path);
		// 与沙盒测试同轮运行时也必须创建全新的 PIE 世界，避免复用上一个控制器。
		if (!AutomationOpenMap(Path, true))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(Command);
		return true;
	}
}

#endif

// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Tests/WSFMarchTestScene.h"
#include "Rendering/WSFBattleCrowdRendererActor.h"
#include "UI/WSFMarchSandbox.h"

#include "AssetCompilingManager.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "InputCoreTypes.h"
#include "InputKeyEventArgs.h"
#include "Misc/AutomationTest.h"
#include "Tests/AutomationCommon.h"
#include "UObject/StrongObjectPtr.h"
#include "UnrealClient.h"

/**
 * @file WSFMarchSandboxPlayTest.cpp
 * @brief 单独启动有渲染的 PIE 验证默认模式、键盘输入、HUD 点击与逻辑时钟。
 *        本用例需要真实视口，单独列在交互测试组，避免在无头回归中尝试切换编辑器地图。
 */
namespace WSFMarchTests
{
	class FPlayInput final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayInput(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* Player = World ? Cast<AWSFMarchSandboxController>(World->GetFirstPlayerController()) : nullptr;
			auto* HUD = Player ? Cast<AWSFMarchSandboxHUD>(Player->GetHUD()) : nullptr;
			auto* Scene = Player ? Player->GetScenario() : nullptr;
			if (!Scene || !Scene->IsReady() || !HUD || Scene->GetGates().Num() < 2 || Scene->GetTroopNames().Num() < 4
				|| Scene->Preset->SlopeSamples.IsEmpty() || Scene->Preset->TerrainSamples.IsEmpty())
			{
				Test.AddError(TEXT("导航实验未进入可交互状态"));
				return true;
			}
			auto* Battle = Scene->GetBattle();
			const auto Names = Scene->GetTroopNames();
			const auto& Gates = Scene->GetGates();
			const auto& Field = Battle->GetSimulation().GetBattleField();
			const auto Progress = Scene->GetMarchProgress(Scene->GetPrimarySquad());
			const FVector2f Slope(Scene->Preset->SlopeSamples[0]);
			auto Key = [Player](FKey Button, EInputEvent Event)
			{
				Player->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Button, Event, FPlatformTime::Cycles64()));
			};
			auto Click = [&](FVector2D At)
			{
				HUD->UpdateHitBoxCandidates({ At });
				HUD->UpdateAndDispatchHitBoxClickEvents(At, IE_Pressed);
				HUD->UpdateAndDispatchHitBoxClickEvents(At, IE_Released);
			};
			int32 W = 0, H = 0;
			Player->GetViewportSize(W, H);
			const float Scale = FMath::Min(W / 1280.0f, H / 720.0f);
			auto CheckTroop = [&](FName Row)
			{
				Test.TestEqual(TEXT("兵种选择实际生效"), Scene->GetTroopName(), Row);
				// 必须在正式群体渲染器上找到配置引用的网格与实际部署的实例。
				const auto* Data = Scene->Preset->TroopTable->FindRow<FWSFTroopTableRow>(Row, TEXT("MarchPIE"));
				const auto* Visual = Data ? Data->VisualAsset.LoadSynchronous() : nullptr;
				if (!Test.TestTrue(TEXT("已加载兵种表现"), Scene->GetCrowd() && Visual && Visual->VATStaticMesh.Get()))
				{
					return;
				}
				TInlineComponentArray<UInstancedStaticMeshComponent*> Groups(Scene->GetCrowd());
				Test.TestTrue(TEXT("模型与兵种一致"), Groups.ContainsByPredicate([&](const auto* Group)
				{
					return Group->GetStaticMesh() == Visual->VATStaticMesh.Get()
						&& Group->GetInstanceCount() >= Progress.Total && Progress.Total > 0;
				}));
			};
			auto Capture = [](const FString& Name)
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFNavCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / Name, false, false);
				}
			};
			// 截图和着色器准备期间编辑器仍可能推进自动化命令，PIE 世界却尚未消费按键。
			// 只发送一次空格，等实际逻辑时钟启动后再点击门。超时仍按原始条件判定失败。
			if (Frame == 29 && (Battle->IsBattlePaused() || Battle->GetStepAccumulator().CurrentTickIndex == 0)
				&& ++WaitForMarch <= 120)
			{
				return false;
			}

			switch (++Frame)
			{
			case 1:
				FAssetCompilingManager::Get().FinishAllCompilation();
				break;
			case 12:
				Test.TestFalse(TEXT("场地与战术同局自动行进"), Battle->IsBattlePaused());
				Battle->SetBattlePaused(true);
				break;
			case 16:
				Test.TestTrue(TEXT("手动暂停可查看地表与编队"), Battle->IsBattlePaused() && Player->ShowInspector());
				Capture(TEXT("Navigation.png"));
				break;
			case 18:
				// 临时收起侧栏，以便点选被面板覆盖的地表并检查整张流场。
				Player->ExecuteAction(WSFMarchSandbox::EAction::Inspect);
				break;
			case 21:
				Key(EKeys::SpaceBar, IE_Pressed);
				break;
			case 22:
				Key(EKeys::SpaceBar, IE_Released);
				break;
			case 30:
			{
				Test.TestTrue(TEXT("空格启动并推进战局"), !Battle->IsBattlePaused() && Battle->GetStepAccumulator().CurrentTickIndex > 0);
				Click(FVector2D(0.22f * W, H - 82 * Scale));
				Test.TestTrue(TEXT("点击按钮关闭中门"), Gates[0].bClosed);
				break;
			}
			case 33:
				Key(EKeys::F3, IE_Pressed);
				break;
			case 34:
				Key(EKeys::F3, IE_Released);
				break;
			case 42:
				Test.TestTrue(TEXT("F3 展示通行组"), Player->ShowFlow());
				Capture(TEXT("NavigationFlow.png"));
				break;
			case 49:
				Key(EKeys::Two, IE_Pressed);
				break;
			case 50:
				Key(EKeys::Two, IE_Released);
				break;
			case 54:
				Test.TestEqual(TEXT("封闭两门时原地等待"), Progress.Stranded, Progress.Total);
				Capture(TEXT("NavigationBlocked.png"));
				break;
			case 60:
				Key(EKeys::R, IE_Pressed);
				break;
			case 61:
				Key(EKeys::R, IE_Released);
				break;
			case 62:
				Battle->SetBattlePaused(true);
				break;
			case 63:
				// 兵种按钮正下方也是有效地面，右键不能穿透面板发令或选兵。
				Player->SetMouseLocation(FMath::RoundToInt(130 * Scale), FMath::RoundToInt(59 * Scale));
				Key(EKeys::RightMouseButton, IE_Pressed);
				break;
			case 64:
				Key(EKeys::RightMouseButton, IE_Released);
				break;
			case 65:
			{
				Test.TestTrue(TEXT("右键点面板不切兵也不改令"), Scene->Revision == 1 && Scene->GetTroopName() == Names[0]);
				const auto Point = FMath::Lerp(Progress.Goal, Scene->Preset->TerrainSamples[0], 0.2);
				const auto Cell = Field.WorldToCell(FVector2f(Point));
				const auto Center = Field.CellToWorldCenter(Cell.X, Cell.Y);
				FVector2D Screen;
				if (Test.TestTrue(TEXT("世界坐标投影到视口"), Player->ProjectWorldLocationToScreen(
					FVector(Center.X, Center.Y, Field.SampleGroundHeight(Center)), Screen)))
				{
					Click(Screen);
					Test.TestTrue(TEXT("左键点地不改目标，重置后仍等待下令"), Battle->IsBattlePaused()
						&& !Gates[0].bClosed && !Gates[1].bClosed
						&& Scene->GetMarchProgress(Scene->GetPrimarySquad()).Goal == Progress.Goal);
					ExpectedGoal = FVector2D(Center);
					// 同一帧先点击旧目标再点击新目标，只允许最后一次场地输入改变路线。
					FVector2D Earlier;
					if (Player->ProjectWorldLocationToScreen(FVector(Progress.Goal.X, Progress.Goal.Y,
						Field.SampleGroundHeight(FVector2f(Progress.Goal))), Earlier))
					{
						Player->SetMouseLocation(FMath::RoundToInt(Earlier.X), FMath::RoundToInt(Earlier.Y));
						Key(EKeys::RightMouseButton, IE_Pressed);
						Key(EKeys::RightMouseButton, IE_Released);
					}
					Player->SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
					Key(EKeys::RightMouseButton, IE_Pressed);
				}
				break;
			}
			case 66:
				Key(EKeys::RightMouseButton, IE_Released);
				break;
			case 68:
				Test.TestTrue(TEXT("右键按实际格心发令，自动开始行军"),
					Scene->Revision == 2 && Progress.Goal.Equals(ExpectedGoal) && !Battle->IsBattlePaused() && Progress.Stranded == 0);
				Test.TestTrue(TEXT("同帧连点只反馈最后一个点击位置"), [&]()
				{
					FVector2f Point;
					bool bAccepted;
					return Player->GetClickFeedback(Point, bAccepted) && bAccepted && Point == FVector2f(ExpectedGoal);
				}());
				Test.TestTrue(TEXT("坡顶投影"), [&]()
				{
					FVector2D Screen;
					FIntPoint Cell;
					const FVector2f Point(Gates[0].Center);
					return Player->ProjectWorldLocationToScreen(FVector(Point.X, Point.Y, Field.SampleGroundHeight(Point)), Screen)
						&& Player->ResolveCell(Screen, Cell)
						&& Cell == Field.WorldToCell(Point);
				}());
				Key(EKeys::T, IE_Pressed);
				break;
			case 69:
				Key(EKeys::T, IE_Released);
				break;
			case 71:
				CheckTroop(Names[1]);
				Test.TestFalse(TEXT("骑兵不能走中路陡坡"), WSFMarchSandbox::FReadout(*Scene).CanClimb(Slope));
				break;
			case 76:
				CheckTroop(Names[2]);
				break;
			case 80:
				CheckTroop(Names[3]);
				break;
			case 74:
			case 78:
			case 82:
			{
				const int32 Choice = Frame == 74 ? 2 : Frame == 78 ? 3 : 0;
				Click(FVector2D(58 + 74 * Choice, 59) * Scale);
				break;
			}
			case 85:
				CheckTroop(Names[0]);
				Test.TestTrue(TEXT("切回步兵恢复默认坡度"), WSFMarchSandbox::FReadout(*Scene).CanClimb(Slope));
				break;
			case 86:
			{
				// 仅派生 PIE 世界中的运行时副本，临时加入第五个可选兵种，验证翻页和点击使用全表下标。
				OriginalPreset.Reset(Scene->Preset.Get());
				auto* Variant = DuplicateObject(Scene->Preset.Get(), Scene);
				// 在同一编队上隔离自动开战，检查全员入槽后时钟是否仍继续推进。
				Variant->TacticalContactDistance = 0.0f;
				Variant->TroopTable = DuplicateObject(Scene->Preset->TroopTable.Get(), Variant);
				const auto* Row = Scene->Preset->TroopTable->FindRow<FWSFTroopTableRow>(Names[0], TEXT("MarchPIE"));
				if (!Row)
				{
					Test.AddError(TEXT("无法派生兵种"));
					return true;
				}
				Variant->TroopTable->AddRow(ExtraTroop, *Row);
				Variant->TroopChoices.Insert(ExtraTroop, 4);
				Scene->Preset = Variant;
				Test.TestTrue(TEXT("额外兵种装配成功"), Scene->RestartScenario({}));
				break;
			}
			case 89:
				Click(FVector2D(315, 59) * Scale);
				break;
			case 92:
				Test.TestEqual(TEXT("翻页不改变兵种"), Scene->GetTroopName(), Names[0]);
				Click(FVector2D(83, 59) * Scale);
				break;
			case 96:
			{
				CheckTroop(ExtraTroop);
				// 单步会主动暂停。这里让世界时钟连续运行，检查到达前后的真实暂停状态与下一道军令。
				const auto Squad = Scene->GetPrimarySquad();
				const float Dt = Battle->GetStepAccumulator().FixedDeltaSeconds;
				Battle->SetBattlePaused(false);
				for (int32 I = 0; I < 1800 && Scene->GetMarchProgress(Squad).Status != EWSFMarchStatus::Arrived; ++I)
				{
					Battle->Tick(Dt);
				}
				const int64 ArrivedFrame = Battle->GetStepAccumulator().CurrentTickIndex;
				Battle->Tick(Dt);
				Test.TestTrue(TEXT("到达后时钟继续，没有自动暂停"), Scene->GetMarchProgress(Squad).Status == EWSFMarchStatus::Arrived
					&& !Battle->IsBattlePaused() && Battle->GetStepAccumulator().CurrentTickIndex > ArrivedFrame);
				Test.TestTrue(TEXT("直接指定第二个目标"), Scene->RequestMarch(Squad, ExpectedGoal));
				Battle->Tick(Dt);
				Test.TestTrue(TEXT("不按空格继续行军"), !Battle->IsBattlePaused()
					&& Scene->GetMarchProgress(Squad).Status == EWSFMarchStatus::Marching);

				// 使用本用例派生的剧本，抬升场地及墙体绝对高程。仅重开战局，不调整视口尺寸。
				OriginalEyeZ = Player->GetViewTarget()->GetActorLocation().Z;
				auto* Elevated = DuplicateObject(Scene->Preset->FieldAsset.Get(), Scene->Preset.Get());
				for (auto& Cell : Elevated->Field.Cells)
				{
					Cell.BaseHeight += Lift;
				}
				Scene->Preset->FieldAsset = Elevated;
				for (TActorIterator<AWSFScenarioBarrier> Wall(World); Wall; ++Wall)
				{
					Wall->BottomZ += Lift;
					Wall->TopZ += Lift;
				}
				Test.TestTrue(TEXT("抬升场地后可以重开"), Scene->RestartScenario({}));
				break;
			}
			case 100:
			{
				const double EyeZ = Player->GetViewTarget()->GetActorLocation().Z;
				Test.TestTrue(TEXT("视口不变时全景镜头仍跟随场地高程"), FMath::IsNearlyEqual(EyeZ - OriginalEyeZ, double(Lift), 0.1));
				for (TActorIterator<AWSFScenarioBarrier> Wall(World); Wall; ++Wall)
				{
					Wall->BottomZ -= Lift;
					Wall->TopZ -= Lift;
				}
				Scene->Preset = OriginalPreset.Get();
				Test.TestTrue(TEXT("恢复对照场原始剧本与地表"), Scene->RestartScenario({}));
				Battle->SetBattlePaused(true);
				PanSession = Battle->GetSessionRevision();
				Key(EKeys::H, IE_Pressed);
				break;
			}
			case 101:
				Key(EKeys::H, IE_Released);
				break;
			case 105:
				Test.TestTrue(TEXT("在暂停的战局中跟拍领袖"), Player->IsTracking());
				PreviousEye = Player->GetViewTarget()->GetActorLocation();
				Key(EKeys::W, IE_Pressed);
				Key(EKeys::D, IE_Pressed);
				break;
			case 110:
			{
				Key(EKeys::W, IE_Released);
				Key(EKeys::D, IE_Released);
				const FVector Eye = Player->GetViewTarget()->GetActorLocation();
				Test.TestTrue(TEXT("手动接管跟拍，向右上平移且保留倍率"), !Player->IsTracking()
					&& Eye.X > PreviousEye.X && Eye.Y < PreviousEye.Y && FMath::IsNearlyEqual(Eye.Z, PreviousEye.Z, 0.01));
				PreviousEye = Eye;
				Key(EKeys::S, IE_Pressed);
				Key(EKeys::A, IE_Pressed);
				break;
			}
			case 115:
			{
				Key(EKeys::S, IE_Released);
				Key(EKeys::A, IE_Released);
				const FVector Eye = Player->GetViewTarget()->GetActorLocation();
				Test.TestTrue(TEXT("镜头按屏幕方向反向平移"), Eye.X < PreviousEye.X && Eye.Y > PreviousEye.Y);
				Test.TestTrue(TEXT("WASD 不改动军令、坡度、门宽和战局时钟"), Battle->GetSessionRevision() == PanSession
					&& Battle->IsBattlePaused() && Battle->GetStepAccumulator().CurrentTickIndex == 0
					&& Scene->Revision == 1 && Scene->Options.GateWidth < 0 && Scene->Options.MaxSlopeDegrees < 0);
				PreviousEye = Eye;
				break;
			}
			case 119:
				Test.TestTrue(TEXT("松开方向按键后镜头静止"), Player->GetViewTarget()->GetActorLocation().Equals(PreviousEye, 0.01));
				Key(EKeys::E, IE_Pressed);
				break;
			case 120:
				Key(EKeys::E, IE_Released);
				break;
			case 123:
				Test.TestTrue(TEXT("E 切换门宽"), Scene->Options.GateWidth > 0 && Scene->Options.MaxSlopeDegrees < 0);
				Key(EKeys::X, IE_Pressed);
				break;
			case 124:
				Key(EKeys::X, IE_Released);
				break;
			case 127:
				Test.TestTrue(TEXT("X 切换坡度上限，不撤销门宽设置"), Scene->Options.MaxSlopeDegrees > 0 && Scene->Options.GateWidth > 0);
				Test.TestTrue(TEXT("恢复默认参数"), Scene->RestartScenario({}));
				return true;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		const FName ExtraTroop = TEXT("AdditionalPIETroop");
		static constexpr float Lift = 4500.0f;
		TStrongObjectPtr<UWSFBattleScenarioAsset> OriginalPreset;
		double OriginalEyeZ = 0.0;
		FVector PreviousEye = FVector::ZeroVector;
		uint64 PanSession = 0;
		int32 WaitForMarch = 0;
		FVector2D ExpectedGoal = FVector2D::ZeroVector;
		int32 Frame = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFNavigationPlayTest, "WarSim.Interactive.Navigation",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::ClientContext
		| EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FWSFNavigationPlayTest::RunTest(const FString& Parameters)
	{
		const auto* Map = FindMap();
		if (!Map || !AutomationOpenMap(Map->GetOutermost()->GetName()))
		{
			return false;
		}
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayInput>(*this));
		return true;
	}
}

#endif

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
			const auto* Battle = Scene->GetBattle();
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
						&& Group->GetInstanceCount() == Progress.Total && Progress.Total > 0;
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
			case 16:
				Test.TestTrue(TEXT("启动后等待自主下令"), Battle->IsBattlePaused() && Battle->GetStepAccumulator().CurrentTickIndex == 0);
				Capture(TEXT("Navigation.png"));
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
			case 65:
			{
				const auto Point = FMath::Lerp(Progress.Goal, Scene->Preset->TerrainSamples[0], 0.2);
				const auto Cell = Field.WorldToCell(FVector2f(Point));
				const auto Center = Field.CellToWorldCenter(Cell.X, Cell.Y);
				FVector2D Screen;
				if (Test.TestTrue(TEXT("世界坐标投影到视口"), Player->ProjectWorldLocationToScreen(
					FVector(Center.X, Center.Y, Field.SampleGroundHeight(Center)), Screen)))
				{
					Player->PickDestination(Screen);
					Test.TestTrue(TEXT("场地点击与格心一致"),
						Scene->GetMarchProgress(Scene->GetPrimarySquad()).Goal.Equals(FVector2D(Center)));
				}
				break;
			}
			case 66:
				Test.TestTrue(TEXT("重置后回到起始状态"), Battle->GetStepAccumulator().CurrentTickIndex == 0 && Battle->IsBattlePaused()
					&& !Gates[0].bClosed && !Gates[1].bClosed && Progress.Stranded == 0);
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
			case 67:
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
				for (int32 I = 0; I < 1800 && !Player->AwaitingDestination(); ++I)
				{
					if (!Scene->StepOnce())
					{
						break;
					}
				}
				Test.TestTrue(TEXT("全员到达后等待新目标"), Player->AwaitingDestination());
				const int64 ArrivedFrame = Battle->GetStepAccumulator().CurrentTickIndex;
				Player->ExecuteAction(WSFMarchSandbox::EAction::March);
				Player->ExecuteAction(WSFMarchSandbox::EAction::Step);
				Test.TestTrue(TEXT("到达后行军与单步均提示改目标且不推进"),
					Player->GetFeedback().Contains(TEXT("新目标")) && Battle->IsBattlePaused()
					&& Battle->GetStepAccumulator().CurrentTickIndex == ArrivedFrame);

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
				return true;
			}
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		const FName ExtraTroop = TEXT("AdditionalPIETroop");
		static constexpr float Lift = 4500.0f;
		TStrongObjectPtr<UWSFBattleScenarioAsset> OriginalPreset;
		double OriginalEyeZ = 0.0;
		int32 WaitForMarch = 0;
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

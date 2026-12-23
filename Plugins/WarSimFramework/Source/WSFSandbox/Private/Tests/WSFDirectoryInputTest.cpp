// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Battle/WSFBattleScenario.h"
#include "EngineUtils.h"
#include "Engine/DataTable.h"
#include "Widgets/Layout/SScrollBox.h"
#include "UI/WSFBattleSandboxHUD.h"
#include "Framework/Application/SlateApplication.h"
#include "Layout/WidgetPath.h"
#include "Tests/AutomationCommon.h"
#include "UI/WSFExperimentDirectory.h"
#include "UnrealClient.h"
#include "WSFBattleWorldSubsystem.h"

namespace WSFDirectoryInput
{
	/** 标签只用于定位屏幕坐标。真正点击先查当前窗口的命中网格，避免穿过遮挡或直接调用回调。 */
	static TSharedPtr<SWidget> Find(const TSharedPtr<SWidget>& Parent, FName Tag)
	{
		if (!Parent || Parent->GetTag() == Tag) { return Parent; }
		FChildren* Children = Parent->GetChildren();
		for (int32 I = 0; Children && I < Children->Num(); ++I)
		{
			if (auto Result = Find(Children->GetChildAt(I), Tag)) { return Result; }
		}
		return nullptr;
	}

	static bool ScrollTo(FAutomationTestBase& Test, const TSharedPtr<SWidget>& Root, FName ListTag, FName ItemTag)
	{
		auto List = StaticCastSharedPtr<SScrollBox>(Find(Root, ListTag));
		auto Target = Find(List, ItemTag);
		if (!Test.TestTrue(*FString::Printf(TEXT("滚动至 %s"), *ItemTag.ToString()), List && Target)) { return false; }
		List->ScrollDescendantIntoView(Target, false, EDescendantScrollDestination::Center);
		return true;
	}

	static bool Click(FAutomationTestBase& Test, UWSFExperimentWorld& View, FName Tag, const TSharedPtr<SWidget>& Root = nullptr)
	{
		auto Target = Find(Root ? Root : View.GetPanel().Pin(), Tag);
		auto& App = FSlateApplication::Get();
		FWidgetPath Path;
		if (!Test.TestTrue(*FString::Printf(TEXT("定位控件 %s"), *Tag.ToString()),
			Target && App.GeneratePathToWidgetUnchecked(Target.ToSharedRef(), Path))) { return false; }
		const auto& Geo = Target->GetCachedGeometry();
		const FVector2D Pos = Geo.LocalToAbsolute(Geo.GetLocalSize() * .5f);
		const FWidgetPath Hit = App.LocateWindowUnderMouse(Pos, {Path.GetWindow()}, false, 0);
		if (!Test.TestTrue(*FString::Printf(TEXT("实际命中 %s"), *Tag.ToString()), Hit.ContainsWidget(Target.Get()))) { return false; }
		const TSet<FKey> Up, Down{EKeys::LeftMouseButton};
		App.RoutePointerMoveEvent(Hit, FPointerEvent(0, Pos, Pos, Up, EKeys::Invalid, 0.f, {}), false);
		const bool bDown = App.RoutePointerDownEvent(Hit, FPointerEvent(0, Pos, Pos, Down, EKeys::LeftMouseButton, 0.f, {})).IsEventHandled();
		App.RoutePointerUpEvent(Hit, FPointerEvent(0, Pos, Pos, Up, EKeys::LeftMouseButton, 0.f, {}));
		return Test.TestTrue(TEXT("控件受理左键"), bDown);
	}

	/** 只修改 PIE 中的目录实例，异常输入不进入资产。分别验证异常装配、战中、结算返回。 */
	class FExercise final : public IAutomationLatentCommand
	{
	public:
		explicit FExercise(FAutomationTestBase& InTest) : Test(InTest) {}
		virtual bool Update() override
		{
			if (++Wait > 600) { Test.AddError(FString::Printf(TEXT("目录输入超时 %d / %d"), Visit, bHome)); return true; }
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* View = World ? World->GetSubsystem<UWSFExperimentWorld>() : nullptr;
			if (!View || !View->HasPanel() || View == Old.Get()) { return false; }
			if (++Frame < 12) { return false; }
			if (!Test.TestTrue(TEXT("面板与关卡一致"), bHome == (View->Directory() != nullptr))) { return true; }
			if (bHome)
			{
				if (Visit >= 3) { Test.TestFalse(TEXT("战术层随旧世界释放"), Overlay.IsValid()); }
				if (Visit == 5) { Test.TestFalse(TEXT("结算返回已释放战局"), World->GetSubsystem<UWSFBattleWorldSubsystem>()->IsBattleActive()); return true; }
				TActorIterator<AWSFExperimentDirectory> It(World);
				if (!It) { Test.AddError(TEXT("缺少实验配置")); return true; }
				const int32 Gate = It->Settings.FindPackage(TEXT("/WarSimFramework/Examples/Maps/L_01_Navigation"));
				const int32 Skills = It->Settings.FindPackage(TEXT("/WarSimFramework/Examples/Maps/L_06_Skills"));
				if (!Test.TestTrue(TEXT("定位导航与技能实验"), Gate != INDEX_NONE && Skills != INDEX_NONE && View->Entry()
					&& It->Settings.Entries[Gate].Presets.Num() > 1 && !It->Settings.Entries[Skills].Presets.IsEmpty())) { return true; }
				if (Visit == 0 && Frame == 12)
				{
					auto& Invalid = It->Settings.Entries[Skills];
					const auto Original = Invalid;
					if (!View->Select(Gate)) { Test.AddError(TEXT("无法选择导航实验")); return true; }
					Invalid.Map = It->Settings.Entries[Gate].Map;
					if (!Test.TestTrue(TEXT("重复地图不写入草稿、不允许进入"), !View->Select(Skills) && !View->Enter()
						&& View->Message().Contains(TEXT("重复")) && View->Entry() == &It->Settings.Entries[Gate])) { return true; }
					Invalid.Map.Reset();
					View->Select(Skills);
					Test.TestTrue(TEXT("缺图拒绝"), !View->Enter() && !View->Message().IsEmpty());
					Invalid.Presets.Reset();
					Test.TestTrue(TEXT("空预设拒绝"), !View->Enter() && View->Message().Contains(TEXT("预设")));
					Invalid = Original;
					View->Select(Gate);
					return false;
				}
				if (Visit == 0)
				{
					if (Frame == 13)
					{
						if (!Click(Test, *View, TEXT("WSF.Seed"))) { return true; }
						return false;
					}
					if (Frame == 14)
					{
						FSlateApplication::Get().ProcessKeyCharEvent(FCharacterEvent(TEXT('7'), FModifierKeysState(), 0, false));
						return false;
					}
					Test.TestTrue(TEXT("种子文本框收到键盘输入"), View->Draft().Seed.Contains(TEXT("7")));
					if (!Click(Test, *View, TEXT("WSF.Defaults")) || !Click(Test, *View, TEXT("WSF.Preset"))) { return true; }
					Test.TestTrue(TEXT("复位后切换预设"), View->Draft().Seed == TEXT("101") && View->Draft().Preset == 1);
				}
				if (Visit < 2)
				{
					auto& Bad = It->Settings.Entries[Gate].Presets[View->Draft().Preset];
					if (Visit == 0) { Bad.Troop = TEXT("MissingRow"); }
					else { Bad.Gate = TEXT("MissingGate"); }
				}
				else
				{
					const FName Button(*FString::Printf(TEXT("WSF.Entry%d"), Skills));
					if (Frame == 12 && !ScrollTo(Test, View->GetPanel().Pin(), TEXT("WSF.Entries"), Button)) { return true; }
					if (Frame == 15 && !Click(Test, *View, Button)) { return true; }
					if (Frame < 18) { return false; }
					if (!Test.TestTrue(TEXT("实际选择技能实验"), View->Entry() == &It->Settings.Entries[Skills])) { return true; }
					if (Visit == 2) { It->Settings.Entries[Skills].Presets[View->Draft().Preset].HeroRow = TEXT("MissingHero"); }
				}
				if (!Click(Test, *View, TEXT("WSF.Enter"))) { return true; }
			}
			else
			{
				auto* Scene = AWSFBattleScenario::Find(World);
				if (!Scene) { Test.AddError(TEXT("未找到场景")); return true; }
				if (Visit >= 2)
				{
					const auto* Tactical = Cast<AWSFBattleSandboxHUD>(World->GetFirstPlayerController()->GetHUD());
					if (!Tactical) { Test.AddError(TEXT("战术 HUD 缺失")); return true; }
					Overlay = Tactical->GetOverlayForTest();
					if (Frame == 12)
					{
						Test.TestTrue(TEXT("战术层仅在装配成功时可见并接收输入"),
							Overlay.IsValid() && Overlay.Pin()->GetVisibility().IsVisible() == (Visit != 2));
					}
				}
				if (Visit < 3)
				{
					const auto* HUD = World->GetFirstPlayerController()->GetHUD();
					if (!Test.TestTrue(TEXT("装配错误明确，拒绝默认开局与重试"), !Scene->IsReady() && (!HUD || !HUD->bShowHUD)
						&& View->Message().Contains(Visit == 0 ? TEXT("兵种") : Visit == 1 ? TEXT("关口") : TEXT("武将")) && !View->Retry())) { return true; }
					if (Frame == 12 && FParse::Param(FCommandLine::Get(), TEXT("WSFDirectoryCapture")))
					{
						FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("DirectoryError.png"), true, false);
						return false;
					}
				}
				else
				{
					if (!Test.TestTrue(TEXT("正式战局已经就绪"), Scene->IsReady())) { return true; }
					if (Visit == 3 && !bRetried)
					{
						if (!Click(Test, *View, TEXT("WSF.Retry"))) { return true; }
						bRetried = true;
						Old = View;
						Wait = Frame = 0;
						return false;
					}
					auto& Battle = *Scene->GetBattle();
					if (Frame == 12)
					{
						Battle.SetBattlePaused(true);
						if (!Test.TestTrue(TEXT("进入正式交战"), Scene->IsReady() && Battle.BeginCombatPhase())) { return true; }
						if (Visit == 4)
						{
							for (int32 I = 0; I < 3600 && Battle.StepPausedBattle(); ++I) {}
						}
					}
					if (Visit == 3)
					{
						const auto& Squads = Battle.GetSimulation().GetSquads();
						if (Frame == 12)
						{
							// 选一个尚未部署的剧本候选，覆盖首次绑定表现和实际点击。测试不依赖具体行名。
							for (const FName Name : Scene->GetTroopNames())
							{
								if (!Squads.ContainsByPredicate([Name](const auto& Squad) { return Squad.TroopRowName == Name; }))
								{
									ReserveName = Name;
									break;
								}
							}
							if (!Test.TestTrue(TEXT("存在未部署的候选兵种"), !ReserveName.IsNone())) { return true; }
							ReserveButton = FName(*FString::Printf(TEXT("WSF.Reserve.%s"), *ReserveName.ToString()));
							if (!ScrollTo(Test, Overlay.Pin(), TEXT("WSF.DrawerScroll"), ReserveButton)) { return true; }
						}
						if (Frame == 16)
						{
							const int32 Before = Squads.Num();
							const auto* Row = Scene->GetActivePreset()->TroopTable->FindRow<FWSFTroopTableRow>(ReserveName, TEXT("ReserveTest"));
							if (!Click(Test, *View, ReserveButton, Overlay.Pin())) { return true; }
							if (!Test.TestTrue(TEXT("增援沿用当前剧本行、主队编制与阵营"), Row && Squads.Num() == Before + 1
								&& Squads.Last().TroopRowName == ReserveName && Squads.Last().InitialCount == Squads[0].InitialCount
								&& Squads.Last().FactionId == Squads[0].FactionId && Squads.Last().DisplayName.EqualTo(
									Row->DisplayName.IsEmpty() ? FText::FromName(ReserveName) : Row->DisplayName))) { return true; }
						}
					}
					if (Frame < 19) { return false; }
					if (!Test.TestTrue(TEXT("确认当前阶段后点击返回"), Battle.GetSimulation().GetPhase() ==
						(Visit == 3 ? EWSFBattlePhase::CombatActive : EWSFBattlePhase::Settlement))) { return true; }
				}
				Test.AddInfo(FString::Printf(TEXT("目录输入 | %s | %s"), Visit < 3 ? TEXT("拒绝") :
					Visit == 3 ? TEXT("交战") : TEXT("结算"), *View->Message()));
				if (!Click(Test, *View, TEXT("WSF.Return"))) { return true; }
				++Visit;
			}
			Old = View;
			bHome = !bHome;
			Wait = Frame = 0;
			return false;
		}
	private:
		FAutomationTestBase& Test;
		TWeakObjectPtr<UWSFExperimentWorld> Old;
		TWeakPtr<SWidget> Overlay;
		FName ReserveName, ReserveButton;
		int32 Visit = 0, Frame = 0, Wait = 0;
		bool bHome = true, bRetried = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FInput, "WarSim.Interactive.ExperimentDirectoryInput",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FInput::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_00_Showcase"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FExercise>(*this));
		return true;
	}
}

#endif

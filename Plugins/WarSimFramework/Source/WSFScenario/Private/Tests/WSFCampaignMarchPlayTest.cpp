// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Campaign/WSFCampaignScenario.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

namespace WSFCampaignMarchTests
{
	/** 从真实视口投影下令，防止地图可加载却被宿主相机或默认 Pawn 接管。 */
	class FPlayMarch final : public IAutomationLatentCommand
	{
	public:
		explicit FPlayMarch(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			auto* Pawn = PC ? Cast<AWSFCampaignScenario>(PC->GetPawn()) : nullptr;
			if (FPlatformTime::Seconds() - Start > 45)
			{
				Test.AddError(FString::Printf(TEXT("战略行军超时，步骤 %d，玩家角色 %s"), Step, *GetNameSafe(PC ? PC->GetPawn() : nullptr)));
				return true;
			}
			if (!Pawn || PC->GetViewTarget() != Pawn || !PC->GetHUD()) { return false; }
			const auto& Sim = Pawn->GetSimulation();
			const auto& State = Sim.GetState();
			const auto* A = Sim.FindArmy(FWSFArmyId(1));
			const auto* B = Sim.FindArmy(FWSFArmyId(2));
			const auto* Depot = Sim.FindCity(FWSFSettlementId(1));
			if (!A || !B || !Depot || State.Cities.Num() != 6 || State.Graph.GetEdges().Num() != 7)
			{
				Test.AddError(TEXT("地图初态缺少据点、道路或军团"));
				return true;
			}
			auto Input = [PC](FKey Key, EInputEvent Event)
			{
				PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0),
					Key, Event, FPlatformTime::Cycles64()));
			};
			auto Point = [&](int32 Id, float Height)
			{
				const auto* Node = State.Graph.FindNode(FWSFGraphNodeId(Id));
				FVector2D Screen;
				if (!Node || !PC->ProjectWorldLocationToScreen(Pawn->GetActorTransform().TransformPosition(
					FVector(Node->MapPos2D.X, Node->MapPos2D.Y, Height)), Screen)) { return false; }
				PC->SetMouseLocation(FMath::RoundToInt(Screen.X), FMath::RoundToInt(Screen.Y));
				return true;
			};
			switch (Step)
			{
			case 0:
				if (World->GetTimeSeconds() < .8f || !Point(1, 96)) { return false; }
				Test.TestTrue(TEXT("开局暂停且不能选敌军"), State.Clock.IsPaused() && !Pawn->SelectArmy(B->Id));
				Input(EKeys::LeftMouseButton, IE_Pressed);
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFCampaignCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("CampaignStart.png"), true, false);
				}
				break;
			case 1:
				Input(EKeys::LeftMouseButton, IE_Released);
				break;
			case 2:
				if (!Test.TestTrue(TEXT("左键选中西仓驻军"), Pawn->GetSelectedArmy() == A->Id)) { return true; }
				if (!Point(3, 0)) { return false; }
				Input(EKeys::RightMouseButton, IE_Pressed);
				break;
			case 3:
				Input(EKeys::RightMouseButton, IE_Released);
				break;
			case 4:
				if (!Test.TestTrue(TEXT("右键命令进攻东关"), A->Destination == FWSFSettlementId(3))) { return true; }
				Input(EKeys::SpaceBar, IE_Pressed);
				break;
			case 5:
				Input(EKeys::SpaceBar, IE_Released);
				break;
			case 6:
				// 等当前段的视图插值走完再留图，避免将上一时段的标记位置误作结算位置。
				if (State.Clock.TotalElapsedPhases < 5 ||
					(State.Clock.TotalElapsedPhases == 5 && State.Clock.PhaseProgressSeconds < .8f)) { return false; }
				Test.TestTrue(TEXT("双方进入同一条主路且途中禁止改令"),
					A->EdgeId == 2 && B->EdgeId == 2 && !Pawn->OrderMarch(FWSFSettlementId(6)));
				Test.TestTrue(TEXT("经西关补粮后扣除本期口粮"), A->bSupplied && A->Grain == 9 &&
					Depot->Grain + A->Grain == 128 - 3 * State.Clock.TotalElapsedPhases);
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFCampaignCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("CampaignMarch.png"), true, false);
				}
				break;
			case 7:
				if (!Sim.HasEncounter()) { return false; }
				Test.TestTrue(TEXT("第七时段中央相遇，双向曲线投影重合"), State.Clock.TotalElapsedPhases == 7 &&
					A->EdgeId == 2 && B->EdgeId == 2 && FMath::IsNearlyEqual(A->Progress, .5f) &&
					FMath::IsNearlyEqual(B->Progress, .5f) && Pawn->GetArmyPosition(*A).Equals(Pawn->GetArmyPosition(*B), .01f));
				Test.TestTrue(TEXT("接敌后拒绝改令"), !Pawn->OrderMarch(FWSFSettlementId(1)));
				FrozenAt = World->GetTimeSeconds();
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFCampaignCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / TEXT("CampaignContact.png"), true, false);
				}
				break;
			case 8:
				if (World->GetTimeSeconds() - FrozenAt < State.Clock.SecondsPerPhase + .1f) { return false; }
				Test.TestTrue(TEXT("保持冻结，未重复结算"), State.Encounter.Serial == 1 &&
					State.Clock.TotalElapsedPhases == 7 && Depot->Grain == 98 && A->Grain == 9);
				Input(EKeys::Home, IE_Pressed);
				break;
			default:
				Input(EKeys::Home, IE_Released);
				Test.TestTrue(TEXT("重开清除遭遇、命令、选择和消耗"), !Sim.HasEncounter() && !A->Destination.IsValid()
					&& State.Clock.IsPaused() && State.Clock.TotalElapsedPhases == 0 && Depot->Grain == 120
					&& !Pawn->GetSelectedArmy().IsValid());
				return true;
			}
			++Step;
			return false;
		}

	private:
		FAutomationTestBase& Test;
		double Start = FPlatformTime::Seconds();
		double FrozenAt = 0;
		int32 Step = 0;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMarch, "WarSim.Interactive.CampaignMarch",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FMarch::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_07_Campaign"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlayMarch>(*this));
		return true;
	}
}

#endif

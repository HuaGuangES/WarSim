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
			if (bMeasuring)
			{
				if (Pawn->DrawPasses < 60) { return false; }
				Test.AddInfo(FString::Printf(TEXT("战略标注 | 128 城 64 团 | %d 帧 重排 %d 标签 %d 平均 %.3f ms"),
					Pawn->DrawPasses, Pawn->LayoutPasses, Pawn->GetPinCount(), Pawn->DrawSeconds * 1000 / Pawn->DrawPasses));
				Test.TestTrue(TEXT("静止镜头复用标注且密集图有显示上限"), Pawn->LayoutPasses > 0 &&
					Pawn->LayoutPasses <= 3 && Pawn->GetPinCount() > 0 && Pawn->GetPinCount() <= 64);
				return true;
			}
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
			case 9:
				Input(EKeys::Home, IE_Released);
				Test.TestTrue(TEXT("重开清除遭遇、命令、选择和消耗"), !Sim.HasEncounter() && !A->Destination.IsValid()
					&& State.Clock.IsPaused() && State.Clock.TotalElapsedPhases == 0 && Depot->Grain == 120
					&& !Pawn->GetSelectedArmy().IsValid());
				if (!Pawn->SelectArmy(A->Id) || !Pawn->OrderMarch(FWSFSettlementId(3)))
				{
					Test.AddError(TEXT("新局行军下令失败"));
					return true;
				}
				Input(EKeys::Period, IE_Pressed);
				break;
			case 10:
			{
				Input(EKeys::Period, IE_Released);
				Test.TestTrue(TEXT("暂停跨一段"), State.Clock.TotalElapsedPhases == 1 && State.Clock.IsPaused());
				const auto* Road = State.Graph.FindEdge(2);
				if (!Road) { Test.AddError(TEXT("缺少主路")); return true; }
				const auto Mid = Pawn->RoadPoint(State.Graph, *Road, .5f);
				FVector2D P;
				if (!PC->ProjectWorldLocationToScreen(FVector(Mid.X, Mid.Y, 0), P)) { return false; }
				PC->SetMouseLocation(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
				Input(EKeys::B, IE_Pressed);
				break;
			}
			case 11:
			{
				Input(EKeys::B, IE_Released);
				TArray<FWSFGraphNodeId> Route;
				Test.TestTrue(TEXT("指向主路封闭，下一站预览绕南渡"), Sim.PreviewRoute(A->Id, Route)
					&& Route.Num() == 3 && Route[1].Value == 6 && A->EdgeId == 1);
				if (!Point(1, 0)) { return false; }
				Input(EKeys::O, IE_Pressed);
				break;
			}
			case 12:
				Input(EKeys::O, IE_Released);
				Test.TestTrue(TEXT("切换西仓控制后无法再补粮"), Pawn->StepCampaign() && !Sim.GetSupply(A->Id));
				Test.TestTrue(TEXT("到站改走南渡"), Pawn->StepCampaign() && Pawn->StepCampaign()
					&& A->Next.Value == 6 && B->Next.Value == 6);
				Input(EKeys::F6, IE_Pressed);
				break;
			case 13:
				Input(EKeys::F6, IE_Released);
				if (!ReachContact(*Pawn, Reference)) { return true; }
				Input(EKeys::F7, IE_Pressed);
				break;
			default:
			{
				Input(EKeys::F7, IE_Released);
				if (!Test.TestTrue(TEXT("恢复军令、暂停、道路、控制权及选军"), State.Clock.IsPaused()
					&& State.Clock.TotalElapsedPhases == 4 && !Sim.HasEncounter() && A->Next.Value == 6
					&& State.Graph.FindEdge(2) && State.Graph.FindEdge(2)->BaseCostMultiplier == 0
					&& State.Graph.FindNode(FWSFGraphNodeId(1))->OwnerGroupId == 2
					&& Pawn->GetSelectedArmy() == A->Id && !Sim.GetSupply(A->Id))) { return true; }
				TArray<uint8> Replay;
				if (ReachContact(*Pawn, Replay))
				{
					Test.TestTrue(TEXT("途中读档后复演至同一遭遇，整份存档逐字节一致"), Replay == Reference);
				}
				// 在同一玩家视图装配另一张图，实测静止时的标注开销。地图和兵种不依赖范例配置。
				FWSFCampaignState Large;
				Large.Clock.SetPaused(true);
				for (int32 I = 0; I < 128; ++I)
				{
					FWSFGraphNode Node;
					Node.NodeId = FWSFGraphNodeId(500 + I);
					Node.OwnerGroupId = 31;
					Node.MapPos2D = FVector2f((I % 16) * 200.f, (I / 16) * 200.f);
					Large.Graph.AddOrUpdateNode(Node);
					auto& City = Large.Cities.AddDefaulted_GetRef();
					City.Id = FWSFSettlementId::FromGraphNodeId(Node.NodeId);
					City.Grid.Initialize(4, 4);
					if (I % 2 == 0)
					{
						auto& Unit = Large.Armies.AddDefaulted_GetRef();
						Unit.Id = FWSFArmyId(I);
						Unit.Faction = FWSFFactionId(31);
						Unit.TroopRow = TEXT("Escort");
						Unit.Soldiers = 500;
						Unit.Station = City.Id;
					}
				}
				if (!Test.TestTrue(TEXT("替换地图与军团"), Pawn->InitializeCampaign(MoveTemp(Large), FWSFFactionId(31)))) { return true; }
				Pawn->LayoutPasses = Pawn->DrawPasses = 0;
				Pawn->DrawSeconds = 0;
				bMeasuring = true;
				return false;
			}
			}
			++Step;
			return false;
		}

	private:
		bool ReachContact(AWSFCampaignScenario& Pawn, TArray<uint8>& Bytes)
		{
			for (int32 I = 0; I < 20 && !Pawn.GetSimulation().HasEncounter(); ++I)
			{
				if (!Pawn.StepCampaign()) { break; }
			}
			return Test.TestTrue(TEXT("南渡方向遭遇冻结并能写入快照"),
				Pawn.GetSimulation().HasEncounter() && Pawn.GetSimulation().Save(Bytes) && !Bytes.IsEmpty());
		}

		TArray<uint8> Reference;
		bool bMeasuring = false;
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

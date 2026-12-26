// Copyright WarSim Team. All Rights Reserved.

#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Campaign/WSFCampaignScenario.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Tests/AutomationCommon.h"
#include "UnrealClient.h"

namespace WSFCityBuildTests
{
	/** 用真实鼠标、换模板、旋转和单步输入，在相同初态下只改变第二栋的落点。 */
	class FPlay final : public IAutomationLatentCommand
	{
	public:
		explicit FPlay(FAutomationTestBase& InTest) : Test(InTest) {}

		virtual bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			auto* Pawn = PC ? Cast<AWSFCampaignScenario>(PC->GetPawn()) : nullptr;
			if (FPlatformTime::Seconds() - Start > 40)
			{
				Test.AddError(FString::Printf(TEXT("等待城建视口超时，步骤 %d"), Step));
				return true;
			}
			if (!Pawn || PC->GetViewTarget() != Pawn || !PC->GetHUD() || World->GetTimeSeconds() < .8f) { return false; }
			const auto& Sim = Pawn->GetSimulation();
			const auto* City = Sim.FindCity(Pawn->GetOpenCity());
			if (!City || Pawn->Blueprints.Num() != 2)
			{
				Test.AddError(TEXT("未打开预定城池或建筑模板未正确装配"));
				return true;
			}
			auto Key = [&](FKey K, EInputEvent Event)
			{
				PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), K, Event, FPlatformTime::Cycles64()));
			};
			if (Held.IsValid())
			{
				Key(Held, IE_Released);
				Held = FKey();
				return false;
			}
			const auto Press = [&](FKey K) { Key(K, IE_Pressed); Held = K; };
			const auto Click = [&](int32 X, int32 Y, bool bRemove = false)
			{
				// 从实际格中心投影，独立于视图的鼠标反投影算法。
				FVector2D P;
				if (!PC->ProjectWorldLocationToScreen(Pawn->GetActorTransform().TransformPosition(
					FVector((X + .5 - City->Grid.GridWidth * .5) * 100, (Y + .5 - City->Grid.GridHeight * .5) * 100, 0)), P))
				{
					Test.AddError(TEXT("无法定位格子"));
					return;
				}
				PC->SetMouseLocation(FMath::RoundToInt(P.X), FMath::RoundToInt(P.Y));
				Press(bRemove ? EKeys::RightMouseButton : EKeys::LeftMouseButton);
			};
			const auto Capture = [](const TCHAR* File)
			{
				if (FParse::Param(FCommandLine::Get(), TEXT("WSFCityCapture")))
				{
					FScreenshotRequest::RequestScreenshot(FPaths::ProjectSavedDir() / File, true, false);
				}
			};
			const auto& Items = City->Buildings;
			switch (Step++)
			{
			case 0:
				Test.TestTrue(TEXT("地形由同一预检拒绝"), Sim.CheckBuild(City->Id, Pawn->Blueprints[0], {0,0}, 0) == EWSFBuildCheck::Terrain);
				Test.TestTrue(TEXT("横放合法，原地转向后越界，拒绝开工"),
					Sim.CanBuild(City->Id, Pawn->Blueprints[1], {3,5}, 0) &&
					Sim.CheckBuild(City->Id, Pawn->Blueprints[1], {3,5}, 1) == EWSFBuildCheck::Bounds);

				if (!Test.TestTrue(TEXT("暂停开局，资源和队列重置"), Sim.GetState().Clock.IsPaused() &&
					Sim.GetState().Clock.TotalElapsedPhases == 0 && City->Materials == 48 && City->Grain == 0 && Items.IsEmpty()))
				{
					return true;
				}
				Click(0, 0);
				break;
			case 1:
				Test.TestTrue(TEXT("禁建地形拒绝且无扣费"), Items.IsEmpty() && City->Materials == 48);
				Click(3, 2);
				break;
			case 2:
				if (!Test.TestTrue(TEXT("多格农田一次扣费"), Items.Num() == 1 && City->Materials == 36 &&
					City->Grid.GetBuildingAtCell(4, 3) == Items[0].Id)) { return true; }
				Click(4, 3);
				break;
			case 3:
				Test.TestTrue(TEXT("部分重叠拒绝且无扣费"), Items.Num() == 1 && City->Materials == 36);
				Press(EKeys::Tab);
				break;
			case 4:
				Test.TestTrue(TEXT("旋转后越界无法提交"), Pawn->PreviewBuilding({3,5}, 0) &&
					!Pawn->PreviewBuilding({3,5}, 1) && !Pawn->PlaceBuilding() && City->Materials == 36);
				Test.TestTrue(TEXT("旋转后与农田重叠"), Pawn->PreviewBuilding({3,1}, 0) &&
					Sim.CheckBuild(City->Id, Pawn->Blueprints[1], {3,1}, 1) == EWSFBuildCheck::Occupied &&
					!Pawn->PreviewBuilding({3,1}, 1) && !Pawn->PlaceBuilding() && City->Materials == 36);
				Pawn->PreviewBuilding({3,1}, 0);
				Press(EKeys::R);
				break;
			case 5:
				Click(bSeparate ? 8 : 5, 2);
				break;
			case 6:
				if (!Test.TestTrue(TEXT("旋转后的工坊纵占两格"), Items.Num() == 2 && City->Materials == 18 &&
					City->Grid.GetBuildingAtCell(bSeparate ? 8 : 5, 3) == Items[1].Id)) { return true; }
				Press(EKeys::Period);
				break;
			case 7:
				Test.TestTrue(TEXT("只推进队首，施工不产粮"), Items[0].Remaining == 1 && Items[1].Remaining == 2 && City->Grain == 0);
				if (!bSeparate) { Capture(TEXT("CityQueue.png")); }
				Press(EKeys::F6);
				break;
			case 8:
				Press(EKeys::Period);
				break;
			case 9:
				Test.TestTrue(TEXT("农田完工当期产粮，未完工的邻居不计入加成"),
					Items[0].Remaining == 0 && Items[1].Remaining == 2 && City->Grain == 4);
				for (int32 I = 0; I < 3; ++I) { Test.TestTrue(TEXT("逐段推进"), Pawn->StepCampaign()); }
				break;
			case 10:
				Test.TestTrue(TEXT("同资源同工期，仅按建筑计邻接"), Sim.GetState().Clock.TotalElapsedPhases == 5 &&
					City->Grain == (bSeparate ? 16 : 20) && City->Materials == 24 && Items[1].Remaining == 0);
				Test.AddInfo(FString::Printf(TEXT("城建对照 | %s | 第 5 段 粮 %d 建材 %d"),
					bSeparate ? TEXT("分散") : TEXT("相邻"), City->Grain, City->Materials));
				Capture(bSeparate ? TEXT("CitySeparate.png") : TEXT("CityAdjacent.png"));
				break;
			case 11:
			{
				const auto& Bill = Sim.GetCityReceipt();
				Test.TestTrue(TEXT("回执逐栋去重，记载实际到账和来源"), Bill.Phase == 5 && Bill.BaseGrain == 4 &&
					Bill.Materials == 3 && Bill.BonusGrain == (bSeparate ? 0 : 2) &&
					(bSeparate ? Bill.Bonuses.IsEmpty() : (Bill.Bonuses.Num() == 1 &&
					Bill.Bonuses[0].Source == Items[1].Id && Bill.Bonuses[0].Recipient == Items[0].Id)));
				Press(EKeys::F7);
				break;
			}
			case 12:
				if (!Test.TestTrue(TEXT("恢复施工进度、资源与占地，清除未来回执"), Items.Num() == 2 &&
					Items[0].Remaining == 1 && Items[1].Remaining == 2 && City->Grain == 0 && City->Materials == 18 &&
					City->Grid.GetBuildingAtCell(bSeparate ? 8 : 5, 3) == Items[1].Id &&
					Sim.GetState().Clock.TotalElapsedPhases == 1 && Sim.GetCityReceipt().Phase == INDEX_NONE)) { return true; }
				for (int32 I = 0; I < 4; ++I) { Test.TestTrue(TEXT("读档逐段复演"), Pawn->StepCampaign()); }
				Test.TestTrue(TEXT("施工存档复演无重复产出"), City->Grain == (bSeparate ? 16 : 20) &&
					City->Materials == 24 && Sim.GetCityReceipt().Phase == 5);
				if (bSeparate)
				{
					// 以相同场景入口切换到不同尺寸和配方，验证未绑定特定名称、工期或地形。
					auto& Site = Pawn->Settings.Settlements[0];
					Site.GridSize = {9, 5};
					Site.Materials = 7;
					Site.BlockedCells = { FIntPoint(2, 2) };
					auto& Plan = Pawn->Settings.Plans[0];
					Plan.Type = TEXT("Depot");
					Plan.Size = {3, 1};
					Plan.Cost = 7;
					Plan.Phases = 3;
					Plan.Grain = 9;
					Plan.Materials = 5;
					Step = 20;
					Press(EKeys::Home);
					break;
				}
				// 读档重新选择第一张模板，再切换工坊并旋转。
				Press(EKeys::Tab);
				break;
			case 13:
				Press(EKeys::R);
				break;
			case 14:
				Click(5, 3, true);
				break;
			case 20:
				Test.TestTrue(TEXT("更换地图网格，禁建格覆盖足迹末端"), City->Grid.GridWidth == 9 &&
					City->Grid.GridHeight == 5 && City->Materials == 7 && Items.IsEmpty() &&
					!Pawn->PreviewBuilding({0,2}, 0) && !Pawn->PlaceBuilding());
				Click(4, 2);
				break;
			case 21:
				if (!Test.TestTrue(TEXT("新配方占地及扣费"), Items.Num() == 1 && City->Materials == 0 &&
					City->Grid.GetBuildingAtCell(6,2) == Items[0].Id && Items[0].Remaining == 3)) { return true; }
				Test.TestTrue(TEXT("独立工期、完工即产出"), Pawn->StepCampaign() && Pawn->StepCampaign() &&
					City->Grain == 0 && Pawn->StepCampaign() && City->Grain == 9 && City->Materials == 5);
				return true;
			case 15:
				Test.TestTrue(TEXT("拆除非锚点释放整栋"), Items.Num() == 1 && City->Grid.GetBuildingAtCell(5, 2) == INDEX_NONE
					&& City->Grid.GetBuildingAtCell(5, 3) == INDEX_NONE && City->Materials == 24);
				Click(5, 2);
				break;
			default:
				Test.TestTrue(TEXT("原址重建使用新编号"), Items.Num() == 2 && Items[1].Id == 3 && City->Materials == 6);
				Test.TestTrue(TEXT("空地建材不足不扣费也不占格"),
					Sim.CheckBuild(City->Id, Pawn->Blueprints[1], {8,2}, 1) == EWSFBuildCheck::Materials &&
					!Pawn->PreviewBuilding({8,2}, 1) && !Pawn->PlaceBuilding() && City->Materials == 6 &&
					City->Grid.GetBuildingAtCell(8,2) == INDEX_NONE && City->NextBuildingId == 4);
				Test.TestTrue(TEXT("重建未完成时不沿用旧加成"), Pawn->StepCampaign() && City->Grain == 24 &&
					Sim.GetCityReceipt().Bonuses.IsEmpty());
				Test.TestTrue(TEXT("重建完工只结算新编号一次"), Pawn->StepCampaign() && City->Grain == 30 &&
					City->Materials == 9 && Sim.GetCityReceipt().Bonuses.Num() == 1 && Sim.GetCityReceipt().Bonuses[0].Source == 3);
				bSeparate = true;
				Step = 0;
				Press(EKeys::Home);
				break;
			}
			return false;
		}

	private:
		FAutomationTestBase& Test;
		double Start = FPlatformTime::Seconds();
		FKey Held;
		int32 Step = 0;
		bool bSeparate = false;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FBuild, "WarSim.Interactive.CityBuild",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)

	bool FBuild::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_08_City"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FPlay>(*this));
		return true;
	}
}

#endif

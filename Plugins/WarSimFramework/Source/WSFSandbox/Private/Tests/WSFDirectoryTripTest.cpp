// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "Engine/World.h"
#include "GameFramework/Pawn.h"
#include "Misc/AutomationTest.h"
#include "UObject/GarbageCollection.h"
#include "GameFramework/PlayerController.h"
#include "InputKeyEventArgs.h"
#include "Tests/AutomationCommon.h"
#include "UI/WSFExperimentDirectory.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFMapScenario.h"

namespace WSFDirectoryTrip
{
	/** 从实际目录进入，以同一玩家输入先在战场重试，再取消返回，最后检查旧世界及控件释放。 */
	class FVisit final : public IAutomationLatentCommand
	{
	public:
		explicit FVisit(FAutomationTestBase& InTest) : Test(InTest) {}

		bool Update() override
		{
			auto* World = AutomationCommon::GetAnyGameWorld();
			auto* PC = World ? World->GetFirstPlayerController() : nullptr;
			auto* View = World ? World->GetSubsystem<UWSFExperimentWorld>() : nullptr;
			if (++Wait > 800 || FPlatformTime::Seconds() - Started > 80)
			{
				Test.AddError(FString::Printf(TEXT("目录跨图超时，阶段 %d，输入 %d"), Stage, Action));
				return true;
			}
			if (!PC || !View || Previous.Get() == View || !View->HasPanel() || World->GetTimeSeconds() < .7f) { return false; }
			auto* Battle = World->GetSubsystem<UWSFBattleWorldSubsystem>();
			APawn* Pawn = PC->GetPawn();
			const auto Key = [&](FKey K)
			{
				for (EInputEvent Event : { IE_Pressed, IE_Released })
				{
					PC->InputKey(FInputKeyEventArgs(nullptr, FInputDeviceId::CreateFromInternalId(0), K, Event, FPlatformTime::Cycles64()));
				}
			};
			const auto Click = [&](FVector Position, FKey K)
			{
				FVector2D Point;
				if (!PC->ProjectWorldLocationToScreen(Pawn->GetActorTransform().TransformPosition(Position), Point))
				{
					Test.AddError(TEXT("无法投影战略节点"));
					return;
				}
				PC->SetMouseLocation(FMath::RoundToInt(Point.X), FMath::RoundToInt(Point.Y));
				Key(K);
			};
			if (Stage == 0)
			{
				if (!View->Directory()) { Test.AddError(TEXT("缺少菜单")); return true; }
				const auto& List = View->Directory()->Settings;
				const int32 Index = List.FindPackage(TEXT("/WarSimFramework/Examples/Maps/L_10_Conquest"));
				if (!Test.TestTrue(TEXT("第十关使用地图初态"), List.Entries.IsValidIndex(Index) &&
					List.Entries[Index].DisplayNumber == 10 && List.Entries[Index].bMapDefaults && View->Select(Index) && View->Enter())) { return true; }
			}
			else if (Stage == 1 || Stage == 3)
			{
				if (!Test.TestTrue(TEXT("重试回到战略入口"), Pawn && View->UsesMapDefaults() && !Battle->IsBattleActive() &&
					World->GetMapName().EndsWith(TEXT("L_10_Conquest")))) { return true; }
				switch (Action++)
				{
				case 0: Key(EKeys::BackSpace); return false;
				case 1: return false;
				case 2: Click(FVector(-1400,0,96), EKeys::LeftMouseButton); return false;
				case 3: Click(FVector(700,0,0), EKeys::RightMouseButton); return false;
				default:
					if (Action <= 20) { Key(EKeys::Period); return false; }
					Key(EKeys::Enter);
				}
			}
			else if (Stage == 2 || Stage == 4)
			{
				if (!Test.TestTrue(TEXT("子战场同样保留目录并冻结布阵"), View->UsesMapDefaults() &&
					Battle->IsBattleActive() && Battle->IsBattlePaused() && PC->GetViewTarget() != Pawn)) { return true; }
				if (Stage == 2)
				{
					if (!Test.TestTrue(TEXT("战场重试不能重复发起"), View->Retry() && !View->Retry())) { return true; }
				}
				else { Key(EKeys::End); }
			}
			else if (Stage == 5)
			{
				if (!Test.TestTrue(TEXT("取消后回到战略地图，目录可用"), !Battle->IsBattleActive() && View->UsesMapDefaults() &&
					World->GetMapName().EndsWith(TEXT("L_10_Conquest")) && View->Return())) { return true; }
			}
			else
			{
				Test.TestTrue(TEXT("返回目录没有残余战斗"), View->Directory() && !Battle->IsBattleActive());
				CollectGarbage(RF_NoFlags, true);
				for (const auto& Item : Worlds) { Test.TestFalse(TEXT("旧世界已释放"), Item.IsValid()); }
				for (const auto& Panel : Panels) { Test.TestFalse(TEXT("旧目录控件已释放"), Panel.IsValid()); }
				return true;
			}
			Previous = View;
			Worlds.Add(World);
			Panels.Add(View->GetPanel());
			++Stage;
			Wait = Action = 0;
			return false;
		}
	private:
		FAutomationTestBase& Test;
		int32 Wait = 0, Action = 0, Stage = 0;
		double Started = FPlatformTime::Seconds();
		TWeakObjectPtr<UWSFExperimentWorld> Previous;
		TArray<TWeakObjectPtr<UWorld>> Worlds;
		TArray<TWeakPtr<SWidget>> Panels;
	};

	IMPLEMENT_SIMPLE_AUTOMATION_TEST(FDirectoryTrip, "WarSim.Interactive.DirectoryTrip",
		EAutomationTestFlags::EditorContext | EAutomationTestFlags::NonNullRHI | EAutomationTestFlags::ProductFilter)
	bool FDirectoryTrip::RunTest(const FString&)
	{
		if (!AutomationOpenMap(TEXT("/WarSimFramework/Examples/Maps/L_00_Showcase"), true)) { return false; }
		FAutomationTestFramework::Get().EnqueueLatentCommand(MakeShared<FVisit>(*this));
		return true;
	}
}

#endif

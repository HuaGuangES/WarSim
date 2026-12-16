// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS && WITH_EDITOR

#include "AssetCompilingManager.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Misc/Paths.h"
#include "TimerManager.h"
#include "UnrealClient.h"

/**
 * @file WSFExampleCapture.cpp
 * @brief 在独立游戏进程中等待材质与网格就绪后审片。截图不包含编辑器界面，不修改关卡资产。
 */
namespace WSFExampleCapture
{
	static void Capture(UWorld* World)
	{
		if (!World || World->WorldType != EWorldType::Game)
		{
			return;
		}
		FAssetCompilingManager::Get().FinishAllCompilation();
		for (const int32 Frame : { 18, 30, 48, 96 })
		{
			FTimerHandle Handle;
			const FString File = FPaths::ProjectSavedDir() / FString::Printf(TEXT("%s_%03d.png"), *World->GetMapName(), Frame);
			World->GetTimerManager().SetTimer(Handle, FTimerDelegate::CreateWeakLambda(World, [File]
			{
				FScreenshotRequest::RequestScreenshot(File, false, false);
			}), Frame / 30.0f, false);
		}
	}

	static FAutoConsoleCommandWithWorld Command(
		TEXT("WSF.CaptureExamples"),
		TEXT("在范例关卡开始后保存四张定时审片图。"),
		FConsoleCommandWithWorldDelegate::CreateStatic(&Capture));
}

#endif

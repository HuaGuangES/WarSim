// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Framework/Application/SlateApplication.h"
#include "ImageUtils.h"
#include "InputRouter.h"
#include "LevelEditorViewport.h"
#include "Misc/AutomationTest.h"
#include "Misc/FileHelper.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Toolkits/BaseToolkit.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "Toolkits/IToolkitHost.h"
#include "UnrealClient.h"
#include "Widgets/SWindow.h"

/**
 * @file WSFTerrainModeTest.cpp
 * @brief 离屏关卡编辑器验证模式注册、真实输入路由、逐笔事务和预览销毁。
 *        在交互式工程中保留用户的活动模式和撤销栈，只在独立无人值守进程执行。
 */

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainModeTest, "WarSim.M2.Editor.TerrainMode",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FWSFTerrainModeTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("模式切换与全局撤销仅在无人值守关卡编辑器运行"));
		return true;
	}

	auto& Manager = GLevelEditorModeTools();
	if (!TestTrue(TEXT("关卡编辑器已启动"), Manager.GetToolkitHost().IsValid() && GCurrentLevelEditingViewportClient))
	{
		return false;
	}
	auto* World = Manager.GetWorld();
	const bool bDirty = World->GetOutermost()->IsDirty();
	auto Count = []()
	{
		int32 Num = 0;
		for (TActorIterator<AWSFDynamicBattleTerrainActor> It(GLevelEditorModeTools().GetWorld()); It; ++It)
		{
			Num += It->HasAnyFlags(RF_Transient) ? 1 : 0;
		}
		return Num;
	};
	const int32 Original = Count();
	// 离屏宿主默认可能只有约 400 像素宽。审片时为独立编辑器进程指定正常工作区宽度。
	if (FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainCapture")) && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
	{
		if (auto Window = FSlateApplication::Get().FindWidgetWindow(Manager.GetToolkitHost()->GetParentWidget()))
		{
			Window->Resize(FVector2D(1680, 960));
		}
	}
	Manager.ActivateMode(UWSFTerrainEdMode::ModeId);
	auto* Mode = Cast<UWSFTerrainEdMode>(Manager.GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
	if (!TestNotNull(TEXT("引擎能发现并激活模式"), Mode))
	{
		return false;
	}
	TestTrue(TEXT("模式面板已装配"), Mode->GetToolkit().IsValid() && Mode->GetToolkit().Pin()->GetInlineContent().IsValid());

	auto* Asset = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transactional);
	WSFTerrainEditor::InitializeFlatField(*Asset);
	Mode->SetField(Asset);
	Mode->FocusField();
	TestTrue(TEXT("预览只生成一个临时地面"), Mode->IsReady() && Count() == Original + 1);
	auto* Router = Mode->GetInteractiveToolsContext()->InputRouter.Get();
	auto Mouse = [Router](double X, double Y, bool bPress, bool bRelease, bool bShift = false)
	{
		FInputDeviceState State;
		State.InputDevice = EInputDevices::Mouse;
		State.bShiftKeyDown = bShift;
		State.Mouse.WorldRay = FRay(FVector(X, Y, 5000), FVector(0, 0, -1));
		State.Mouse.UnboundedWorldRay = State.Mouse.WorldRay;
		State.Mouse.Left.SetStates(bPress, !bRelease, bRelease);
		return Router->PostInputEvent(State);
	};
	const auto& Field = Asset->Field;
	const bool bCaptured = Mouse(-550, 50, true, false);
	Mouse(550, 50, false, false);
	Mouse(550, 50, false, true);
	const float Peak = Field.GetCell(32, 16).BaseHeight;
	if (TestTrue(TEXT("路由收到拖动并补齐路径中间的格心"), bCaptured && Peak > 0 && !Router->HasActiveMouseCapture()))
	{
		TestTrue(TEXT("一次撤销还原整笔"), GEditor->UndoTransaction() && Field.GetCell(32, 16).BaseHeight == 0
			&& Field.GetCell(26, 16).BaseHeight == 0);
		TestTrue(TEXT("一次重做恢复整笔"), GEditor->RedoTransaction() && Field.GetCell(32, 16).BaseHeight == Peak);
		Mode->ModeTick(0);
	}

	TestTrue(TEXT("重做后可立即落笔"), Mode->IsReady());
	TestTrue(TEXT("Shift 左键捕获"), Mouse(1450, 750, true, false, true));
	TestFalse(TEXT("下沉笔画已经开启事务"), Mode->CanAutoSave());
	Mouse(1450, 750, false, true);
	TestEqual(TEXT("按下时的 Shift 使画笔下沉"), Field.GetCell(46, 23).BaseHeight, -25.f);
	Mode->Brush.Tool = WSFTerrainBrush::ETool::Flatten;
	Mode->Brush.Strength = 1.f;
	Mouse(50, 50, true, false);
	Mouse(850, 50, false, false);
	Mouse(850, 50, false, true);
	TestEqual(TEXT("平整拖动始终沿用首点高度"), Field.GetCell(40, 16).BaseHeight, Peak);

	Mode->Brush.Tool = WSFTerrainBrush::ETool::Paint;
	Mode->Brush.PaletteIndex = 1;
	Mouse(-1250, -550, true, false);
	Mouse(150, -550, false, false);
	Mouse(150, -550, false, true);
	TestEqual(TEXT("切换工具后涂绘"), Field.GetCell(25, 10).TerrainPaletteIndex, uint8(1));

	// 留出实际 Slate 帧，让停靠面板和渲染代理完成安装。显式要求时才输出本地审片截图。
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Count, Original, bDirty]()
	{
		auto& Modes = GLevelEditorModeTools();
		if (FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainCapture")))
		{
			TArray<FColor> Pixels;
			FIntVector Size;
			bool bRead = FSlateApplication::Get().TakeScreenshot(Modes.GetToolkitHost()->GetParentWidget(), Pixels, Size);
			if (!bRead && GCurrentLevelEditingViewportClient && GCurrentLevelEditingViewportClient->Viewport)
			{
				auto* View = GCurrentLevelEditingViewportClient->Viewport;
				Size.X = View->GetSizeXY().X;
				Size.Y = View->GetSizeXY().Y;
				Pixels.Reset();
				bRead = GetViewportScreenShot(View, Pixels);
			}
			if (TestTrue(TEXT("读取地形视口"), bRead && !Pixels.IsEmpty()))
			{
				TArray64<uint8> Bytes;
				for (auto& Pixel : Pixels)
				{
					Pixel.A = 255;
				}
				FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
				TestTrue(TEXT("保存模式画面"), FFileHelper::SaveArrayToFile(Bytes,
					*(FPaths::ProjectSavedDir() / TEXT("TerrainT4/Mode.png"))));
			}
		}
		if (auto* Active = Cast<UWSFTerrainEdMode>(Modes.GetActiveScriptableMode(UWSFTerrainEdMode::ModeId)))
		{
			Active->SetField(nullptr);
			TestEqual(TEXT("取消选中即清理"), Count(), Original);
			auto* Second = NewObject<UWSFBattleFieldAsset>();
			WSFTerrainEditor::InitializeFlatField(*Second);
			Active->SetField(Second);
			TestTrue(TEXT("可再次切换场地"), Active->IsReady() && Count() == Original + 1);
		}
		Modes.DeactivateMode(UWSFTerrainEdMode::ModeId);
		ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Count, Original, bDirty]()
		{
			TestEqual(TEXT("退出模式不遗留预览"), Count(), Original);
			TestEqual(TEXT("不改变关卡脏状态"), GLevelEditorModeTools().GetWorld()->GetOutermost()->IsDirty(), bDirty);
		}, .2f));
	}, .5f));
	return true;
}

#endif

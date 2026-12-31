// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "DummyViewport.h"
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
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainActorFactory.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"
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
	using WSFTerrainEditor::EPanelTab;
	using WSFTerrainBrush::ETool;
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("模式切换与全局撤销仅在无人值守关卡编辑器运行"));
		return true;
	}

	auto& Manager = GLevelEditorModeTools();
	if (!TestTrue(TEXT("关卡编辑器已启动"), Manager.GetToolkitHost().IsValid() && GCurrentLevelEditingViewportClient
		&& GCurrentLevelEditingViewportClient->Viewport))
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
	const bool bCapture = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainCapture"));
	if (bCapture && FParse::Param(FCommandLine::Get(), TEXT("RenderOffscreen")))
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

	const FName TrialName = bCapture ? MakeUniqueObjectName(GetTransientPackage(), UWSFBattleFieldAsset::StaticClass(), TEXT("丘陵")) : NAME_None;
	auto* Asset = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), TrialName, RF_Transactional);
	WSFTerrainEditor::InitializeFlatField(*Asset);
	Mode->SetField(Asset);
	// 离屏布局可能还没有给关卡视口分配首帧尺寸。零尺寸下视口中心变成左上角，生成的射线会偏离地面。
	// 使用引擎的初始尺寸入口，仅初始化从未绘制的视口，不锁定大小，也不替换真实视口和输入路由。
	auto* Client = GCurrentLevelEditingViewportClient;
	if (Client->Viewport->GetSizeXY() == FIntPoint::ZeroValue)
	{
		Client->Viewport->SetInitialSize(FIntPoint(1280, 720));
	}
	Mode->FocusField();
	TestTrue(TEXT("预览只生成一个临时地面"), Mode->IsReady() && Count() == Original + 1);
	auto* Router = Mode->GetInteractiveToolsContext()->InputRouter.Get();
	auto MouseState = [](double X, double Y, bool bPress, bool bRelease, bool bShift = false, bool bAlt = false)
	{
		FInputDeviceState State;
		State.InputDevice = EInputDevices::Mouse;
		State.bShiftKeyDown = bShift;
		State.bAltKeyDown = bAlt;
		State.Mouse.WorldRay = FRay(FVector(X, Y, 5000), FVector(0, 0, -1));
		State.Mouse.UnboundedWorldRay = State.Mouse.WorldRay;
		State.Mouse.Left.SetStates(bPress, !bRelease, bRelease);
		return State;
	};
	auto Mouse = [Router, MouseState](double X, double Y, bool bPress, bool bRelease, bool bShift = false, bool bAlt = false)
	{
		return Router->PostInputEvent(MouseState(X, Y, bPress, bRelease, bShift, bAlt));
	};
	const auto& Field = Asset->Field;
	// 传统视口会在 ITF 处理前跳过 Alt。用聚焦后的真实视口生成射线，只替换按键状态，
	// 确认被跳过的按下事件能进入同一份输入路由，释放和撤销仍完整配对。
	struct FKeyViewport final : FDummyViewport
	{
		FKey Modifier;
		virtual bool KeyState(FKey Key) const override { return Key == Modifier; }
	};
	FKeyViewport AltViewport;
	AltViewport.Modifier = EKeys::LeftAlt;
	FKeyViewport Shortcut;
	const FIntPoint ViewSize = Client->Viewport->GetSizeXY();
	Manager.MouseMove(Client, Client->Viewport, ViewSize.X / 2, ViewSize.Y / 2);
	// 配置时允许观察当前预览，但普通左键和传统视口额外转入的 Alt 左键都不能开始笔画。
	TestTrue(TEXT("默认打开配置页"), Mode->GetPanelTab() == EPanelTab::Config);
	TestFalse(TEXT("配置页不接管半径快捷键"), Mode->InputKey(Client, &Shortcut, EKeys::RightBracket, IE_Pressed));
	// 共享路由也包含视口选择等行为。单独查询地形模式的捕获意图，再实发点击核对事务。
	auto* TerrainInput = NewObject<UInputBehaviorSet>();
	TerrainInput->Add(Mode->GetInputBehaviors());
	TArray<FInputCaptureRequest> Requests;
	TerrainInput->CollectWantsCapture(MouseState(50, 50, true, false), Requests);
	TestTrue(TEXT("配置页笔刷不请求捕获左键"), Requests.IsEmpty());
	Mouse(50, 50, true, false);
	TestTrue(TEXT("配置页按下左键不会开启笔画"), Mode->CanAutoSave());
	Mouse(50, 50, false, true);
	TestFalse(TEXT("配置页 Alt 左键留给视口"), Mode->InputKey(Client, &AltViewport, EKeys::LeftMouseButton, IE_Pressed));
	Mouse(50, 50, false, true);
	TestTrue(TEXT("配置页不修改地形"), Mode->CanAutoSave() && !Field.Cells.ContainsByPredicate(
		[](const auto& Cell) { return Cell.BaseHeight != 0.f; }));

	Mode->SetPanelTab(EPanelTab::Sculpt);
	Requests.Reset();
	TerrainInput->CollectWantsCapture(MouseState(50, 50, true, false), Requests);
	TestTrue(TEXT("切到雕刻页后同一点可落笔"), !Requests.IsEmpty());
	TestTrue(TEXT("首次进入雕刻页使用雕刻工具"), Mode->GetPanelTab() == EPanelTab::Sculpt && Mode->Brush.Tool == ETool::Sculpt);
	const float DefaultRadius = Mode->Brush.Radius;
	const float DefaultStrength = Mode->Brush.Strength;
	TestTrue(TEXT("右方括号扩大半径，左方括号可连续缩小"), Mode->InputKey(Client, &Shortcut, EKeys::RightBracket, IE_Pressed)
		&& Mode->Brush.Radius > DefaultRadius && Mode->InputKey(Client, &Shortcut, EKeys::LeftBracket, IE_Repeat)
		&& FMath::IsNearlyEqual(Mode->Brush.Radius, DefaultRadius, .001f));
	Shortcut.Modifier = EKeys::LeftShift;
	TestTrue(TEXT("Shift 与方括号调整强度"), Mode->InputKey(Client, &Shortcut, EKeys::RightBracket, IE_Pressed)
		&& Mode->Brush.Strength > DefaultStrength && Mode->InputKey(Client, &Shortcut, EKeys::LeftBracket, IE_Pressed)
		&& FMath::IsNearlyEqual(Mode->Brush.Strength, DefaultStrength, .001f));
	Shortcut.Modifier = EKeys::LeftControl;
	TestFalse(TEXT("保留 Ctrl 组合键"), Mode->InputKey(Client, &Shortcut, EKeys::RightBracket, IE_Pressed));
	Shortcut.Modifier = EKeys::Invalid;
	Mode->Brush.Radius = DefaultRadius;
	Mode->Brush.Strength = DefaultStrength;
	// 切页会清空悬停并请求重绘，配置页的点击也可能更新视口。按真实输入顺序在雕刻页重新移动鼠标，
	// 用当前尺寸生成射线，单独检查聚焦与捕获，避免把视口问题误判为修饰键错误。
	const FIntPoint SculptSize = Client->Viewport->GetSizeXY();
	Manager.MouseMove(Client, Client->Viewport, SculptSize.X / 2, SculptSize.Y / 2);
	const FRay SculptRay = Mode->GetInteractiveToolsContext()->GetLastWorldRay();
	double SculptDepth = 0.;
	if (!TestTrue(TEXT("雕刻页视口中心命中聚焦后的场地"), WSFTerrainEditor::Trace(Field, SculptRay, SculptDepth)))
	{
		AddInfo(FString::Printf(TEXT("视口 %d × %d，射线起点 %s，方向 %s"), SculptSize.X, SculptSize.Y,
			*SculptRay.Origin.ToString(), *SculptRay.Direction.ToString()));
	}
	const bool bAltCaptured = Mode->InputKey(Client, &AltViewport, EKeys::LeftMouseButton, IE_Pressed);
	TestTrue(TEXT("传统视口 Alt 左键转入雕刻捕获"), bAltCaptured && !Mode->CanAutoSave());
	Mouse(0, 0, false, true);
	if (bAltCaptured)
	{
		TestTrue(TEXT("传统视口按下后反向雕刻"), Field.Cells.ContainsByPredicate(
			[](const auto& Cell) { return Cell.BaseHeight < 0.f; }));
		TestTrue(TEXT("传统视口撤销整笔"), GEditor->UndoTransaction());
		Mode->ModeTick(0);
	}

	const bool bCaptured = Mouse(-550, 50, true, false);
	TestFalse(TEXT("持笔时不改当前半径"), Mode->InputKey(Client, &Shortcut, EKeys::RightBracket, IE_Pressed));
	Mode->SetPanelTab(EPanelTab::Paint);
	TestTrue(TEXT("落笔到收笔之间不能换页"), Mode->GetPanelTab() == EPanelTab::Sculpt
		&& Mode->Brush.Tool == ETool::Sculpt && !Mode->CanAutoSave());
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
	const float OriginalRadius = Mode->Brush.Radius;
	Mode->Brush.Radius = 75.f;
	TestTrue(TEXT("Alt 左键捕获"), Mouse(1450, 750, true, false, false, true));
	TestFalse(TEXT("下沉笔画已经开启事务"), Mode->CanAutoSave());
	Mouse(1450, 750, false, true);
	TestEqual(TEXT("按下时的 Alt 使画笔下沉"), Field.GetCell(46, 23).BaseHeight, -25.f);
	TestTrue(TEXT("Shift 左键捕获"), Mouse(1450, 750, true, false, true));
	Mouse(1450, 750, false, true);
	TestEqual(TEXT("Shift 在半强度下平滑孤立凹点"), Field.GetCell(46, 23).BaseHeight, -15.625f);
	Mouse(1450, 750, true, false);
	Mouse(1450, 750, false, true);
	TestEqual(TEXT("释放组合键后自动回到正向雕刻"), Field.GetCell(46, 23).BaseHeight, 9.375f);
	Mode->Brush.Radius = OriginalRadius;
	Mode->Brush.Tool = ETool::Flatten;
	TestFalse(TEXT("平整时 Alt 留给视口导航"), Mode->InputKey(Client, &AltViewport, EKeys::LeftMouseButton, IE_Pressed));
	Mode->Brush.Strength = 1.f;
	Mouse(50, 50, true, false);
	Mouse(850, 50, false, false);
	Mouse(850, 50, false, true);
	TestEqual(TEXT("平整拖动始终沿用首点高度"), Field.GetCell(40, 16).BaseHeight, Peak);

	Mode->SetPanelTab(EPanelTab::Paint);
	TestTrue(TEXT("绘制页自动使用涂绘工具"), Mode->GetPanelTab() == EPanelTab::Paint && Mode->Brush.Tool == ETool::Paint);
	Mode->Brush.PaletteIndex = 1;
	Mode->Brush.Strength = .25f;
	Mode->SetPanelTab(EPanelTab::Config);
	Mode->SetPanelTab(EPanelTab::Sculpt);
	TestTrue(TEXT("经配置页返回雕刻仍使用上次的平整工具"), Mode->GetPanelTab() == EPanelTab::Sculpt
		&& Mode->Brush.Tool == ETool::Flatten);
	Mode->SetPanelTab(EPanelTab::Paint);
	TestTrue(TEXT("返回绘制页保留当前地表和笔刷参数"), Mode->Brush.Tool == ETool::Paint
		&& Mode->Brush.PaletteIndex == 1 && Mode->Brush.Strength == .25f && Mode->Brush.Radius == OriginalRadius);
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	const int32 Painted = Field.GetCellIndex(19, 10);
	TestTrue(TEXT("默认只混入四分之一视觉权重"), Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 64 && Field.Cells[Painted].TerrainPaletteIndex == 0);
	Mode->Brush.PaletteIndex = 2;
	Mode->bPickSurface = true;
	Mouse(-1250, -550, true, false);
	TestTrue(TEXT("视觉吸管选取最强非零通道，不创建笔画"), !Mode->bPickSurface && Mode->Brush.PaletteIndex == 1
		&& Mode->CanAutoSave() && Mode->GetHoverText().ToString().Contains(TEXT("权重")));
	Mouse(-1250, -550, false, true);
	Mode->LockedSurfaces.Add(1);
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("锁定时提示且原权重不变"), !Mode->GetWarning().IsEmpty() && Asset->Layers.Weights0[Painted].G == 64);
	Mode->LockedSurfaces.Reset();
	TestTrue(TEXT("首次涂绘撤销释放权重图"), GEditor->UndoTransaction() && !Asset->Layers.HasImages());
	TestTrue(TEXT("重做恢复权重图和像素"), GEditor->RedoTransaction() && Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 64);
	Mode->ModeTick(0);
	Mode->Brush.Strength = .5f;
	Mouse(-1250, -550, true, false, false, true);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("视觉权重 Alt 只擦除当前通道"), Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 32 && Field.Cells[Painted].TerrainPaletteIndex == 0);
	TestTrue(TEXT("撤销局部擦除"), GEditor->UndoTransaction() && Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 64);
	Mode->ModeTick(0.f);
	Mode->Brush.Radius = 75.f;
	Mode->Brush.Strength = 1.f;
	Mouse(1250, -550, true, false);
	Mouse(1250, -550, false, true);
	Mouse(1250, -550, true, false, true);
	Mouse(1250, -550, false, true);
	const int32 SmoothPixel = Field.GetCellIndex(44, 10);
	TestTrue(TEXT("视觉权重 Shift 平滑孤立像素"), Asset->Layers.Weights0.IsValidIndex(SmoothPixel)
		&& Asset->Layers.Weights0[SmoothPixel].G == 64);
	Mode->Brush.Radius = OriginalRadius;
	Mode->Brush.Strength = 1.f;
	Mode->Brush.bPaintWeights = false;
	TestFalse(TEXT("逻辑地表 Alt 留给视口导航"), Mode->InputKey(Client, &AltViewport, EKeys::LeftMouseButton, IE_Pressed));
	Mouse(-1250, -550, true, false);
	Mouse(150, -550, false, false);
	Mouse(150, -550, false, true);
	TestEqual(TEXT("切换工具后涂绘"), Field.GetCell(25, 10).TerrainPaletteIndex, uint8(1));

	// 通过同一服务开启分块，再往返逻辑预览。普通回归不需要工程资产或外部图片。
	auto Settings = MakeShared<FJsonObject>();
	Settings->SetBoolField(TEXT("bChunked"), true);
	Settings->SetNumberField(TEXT("renderScale"), 2);
	FString Error;
	TestTrue(TEXT("编辑服务切换预览模式"), WSFTerrainEditor::ExecuteTerrainCommand(*Asset, TEXT("render"), Settings, Error));
	Mode->ModeTick(0.f);
	Mode->ShowLogicOnly(true);
	Mode->ModeTick(0.f);
	Mode->Brush.bPaintWeights = true;
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("逻辑预览期间不盲画隐藏的权重图"), Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 64 && Mode->CanAutoSave());
	Mode->ShowLogicOnly(false);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("切换显示保留同一临时地面和逻辑数据"), Mode->IsReady() && Count() == Original + 1
		&& Asset->Layers.bChunked && Field.GetCell(25, 10).TerrainPaletteIndex == 1);

	// 默认库与手工选择共用同一场地。验证按下时确定植被类型、整笔撤销、重做和临时平滑。
	Mode->SetPanelTab(EPanelTab::Vegetation);
	TestTrue(TEXT("进入植被页不改变其他工具的选择"), Mode->Brush.Tool == ETool::Vegetation
		&& Mode->GetVegetationId().IsNone() && Mode->Brush.PaletteIndex == 1);
	auto Plants = MakeShared<FJsonObject>();
	Plants->SetBoolField(TEXT("defaults"), true);
	TestTrue(TEXT("在场地中启用默认植被"), WSFTerrainEditor::ExecuteTerrainCommand(*Asset, TEXT("vegetation_setup"), Plants, Error));
	Mode->ModeTick(0.f);
	TestTrue(TEXT("同一场地绑定库后自动选中可用类型"), !Mode->GetVegetationId().IsNone());
	Mode->Brush.VegetationId = TEXT("Tree");
	Mode->Brush.Radius = 75.f;
	Mode->Brush.Strength = 1.f;
	auto TreeDensity = [Asset, Painted]()
	{
		const auto* Layer = Asset->Vegetation.FindLayer(TEXT("Tree"));
		return Layer && Layer->Density.IsValidIndex(Painted) ? int32(Layer->Density[Painted]) : INDEX_NONE;
	};
	TestTrue(TEXT("植被捕获左键"), Mouse(-1250, -550, true, false));
	Mode->SetPanelTab(EPanelTab::Paint);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("收笔前不切页且只写入植被密度"), Mode->GetPanelTab() == EPanelTab::Vegetation
		&& TreeDensity() == 255 && Field.Cells[Painted].TerrainPaletteIndex == 1);
	TestTrue(TEXT("植被首笔撤销释放新增密度图"), GEditor->UndoTransaction() && TreeDensity() == INDEX_NONE);
	TestTrue(TEXT("植被重做恢复原层"), GEditor->RedoTransaction() && TreeDensity() == 255);
	Mode->ModeTick(0.f);
	Mouse(-1250, -550, true, false, true, true);
	Mouse(-1250, -550, false, true);
	TestEqual(TEXT("植被 Shift 与 Alt 同按优先平滑"), TreeDensity(), 64);
	Mouse(-1250, -550, true, false, false, true);
	Mouse(-1250, -550, false, true);
	TestEqual(TEXT("植被 Alt 擦净"), TreeDensity(), 0);
	Mode->Brush.Radius = OriginalRadius;
	Mouse(-1550, 750, true, false);
	Mouse(250, 750, false, false);
	Mouse(250, 750, false, true);
	Mode->SetPanelTab(EPanelTab::Sculpt);
	TestTrue(TEXT("植被切回雕刻保留原工具"), Mode->Brush.Tool == ETool::Flatten);
	Mode->SetPanelTab(EPanelTab::Vegetation);
	TestTrue(TEXT("返回植被页保留所选类型与半径"), Mode->GetVegetationId() == TEXT("Tree")
		&& Mode->Brush.Radius == OriginalRadius && Mode->IsReady() && Count() == Original + 1);

	// 离屏审片可读入已保存的场地，或使用本地交换清单。只操作临时副本，不写入内容目录。
	FString ReviewPath;
	FString Manifest;
	if (bCapture && FParse::Value(FCommandLine::Get(), TEXT("WSFTerrainCaptureAsset="), ReviewPath))
	{
		auto* Source = LoadObject<UWSFBattleFieldAsset>(nullptr, *ReviewPath);
		if (TestNotNull(TEXT("加载审片场地"), Source))
		{
			const FName CopyName = MakeUniqueObjectName(GetTransientPackage(), UWSFBattleFieldAsset::StaticClass(), Source->GetFName());
			auto* Copy = DuplicateObject<UWSFBattleFieldAsset>(Source, GetTransientPackage(), CopyName);
			Mode->SetField(Copy);
			Mode->FocusField();
			TestTrue(TEXT("重开的场地可在关卡中显示"), Mode->IsReady());
		}
	}
	else if (bCapture && FParse::Value(FCommandLine::Get(), TEXT("WSFTerrainManifest="), Manifest))
	{
		auto* Review = NewObject<UWSFBattleFieldAsset>(GetTransientPackage(), NAME_None, RF_Transactional);
		WSFTerrainEditor::InitializeFlatField(*Review, {192, 128, 100.f});
		auto Args = MakeShared<FJsonObject>();
		Args->SetStringField(TEXT("manifest"), Manifest);
		if (!WSFTerrainEditor::ExecuteTerrainCommand(*Review, TEXT("import"), Args, Error)) { AddError(Error); }
		Mode->SetField(Review);
		Mode->FocusField();
		TestTrue(TEXT("导入清单并实际预览"), Mode->IsReady() && Review->Layers.HasImages());
	}

	// 仅审片时逐页切换。换页与截图分开排队，让 Slate 完成布局和绘制。
	// 截图必须包含停靠面板，单独读取三维视口无法确认当前标签及其控件。
	if (bCapture)
	{
		// 审片时复用正在预览的场地，大纲、面板与三维地面同帧可见。只放置内存资产，不保存地图。
		const TWeakObjectPtr<AWSFTerrainActor> Placed = WSFTerrainEditor::PlaceTerrainActor(*World, *Mode->GetField());
		Mode->ModeTick(0.f);
		TestTrue(TEXT("审片场地已选中且仅有一个网格"), Placed.IsValid() && Placed->IsSelected()
			&& Mode->IsReady() && Mode->GetField() == Placed->FieldAsset && Count() == Original + 1);
		auto CaptureTab = [this](EPanelTab Tab, const TCHAR* FileName)
		{
			ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Tab]()
			{
				auto* Active = Cast<UWSFTerrainEdMode>(GLevelEditorModeTools().GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
				if (TestNotNull(TEXT("截图时地形模式仍然有效"), Active))
				{
					Active->SetPanelTab(Tab);
					if (Tab == EPanelTab::Sculpt) { Active->Brush.Tool = ETool::Sculpt; }
				}
				return true;
			}));
			ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Tab, FileName]()
			{
				auto& Modes = GLevelEditorModeTools();
				auto* Active = Cast<UWSFTerrainEdMode>(Modes.GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
				TArray<FColor> Pixels;
				FIntVector Size = FIntVector::ZeroValue;
				if (TestTrue(TEXT("读取地形面板和视口"), Active && Active->GetPanelTab() == Tab && Modes.GetToolkitHost().IsValid()
					&& FSlateApplication::Get().TakeScreenshot(Modes.GetToolkitHost()->GetParentWidget(), Pixels, Size) && !Pixels.IsEmpty()))
				{
					TArray64<uint8> Bytes;
					for (auto& Pixel : Pixels) { Pixel.A = 255; }
					FImageUtils::PNGCompressImageArray(Size.X, Size.Y, Pixels, Bytes);
					TestTrue(TEXT("保存模式画面"), FFileHelper::SaveArrayToFile(Bytes,
						*(FPaths::ProjectSavedDir() / TEXT("TerrainT8") / FileName)));
				}
			}, .5f));
		};
		CaptureTab(EPanelTab::Config, TEXT("Mode.png"));
		CaptureTab(EPanelTab::Sculpt, TEXT("Sculpt.png"));
		CaptureTab(EPanelTab::Paint, TEXT("Paint.png"));
		CaptureTab(EPanelTab::Vegetation, TEXT("Vegetation.png"));
		ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Placed, Count, Original, bDirty]()
		{
			auto& Modes = GLevelEditorModeTools();
			auto* Active = Cast<UWSFTerrainEdMode>(Modes.GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
			if (Placed.IsValid())
			{
				GEditor->SelectNone(false, true, false);
				Modes.GetWorld()->EditorDestroyActor(Placed.Get(), false);
				Modes.GetWorld()->GetPackage()->SetDirtyFlag(bDirty);
			}
			if (Active) { Active->ModeTick(0.f); }
			TestTrue(TEXT("删除实例不遗留同名预览"), Active && !Active->GetField() && Count() == Original);
			return true;
		}));
	}

	auto Standalone = MakeShared<TWeakObjectPtr<AWSFTerrainActor>>();
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Count, Original, bDirty, Standalone]()
	{
		auto& Modes = GLevelEditorModeTools();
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
		// UE 将 Exit 排入模式管理器下一次更新。离屏慢帧可能跨过固定延时，必须实际推进
		// 模式生命周期，不能在预览仍然等待释放时检查，也不能手工销毁预览来代替 Exit。
		Modes.Tick(GCurrentLevelEditingViewportClient, 0.f);
		TestFalse(TEXT("地形模式已关闭"), Modes.IsModeActive(UWSFTerrainEdMode::ModeId));
		TestEqual(TEXT("退出模式不遗留预览"), Count(), Original);
		TestEqual(TEXT("不改变关卡脏状态"), Modes.GetWorld()->GetOutermost()->IsDirty(), bDirty);
		// 常规选择模式下，拖入或重开地图没有地形面板协助。等待真正的编辑器帧，不能手调刷新。
		auto* StandaloneField = NewObject<UWSFBattleFieldAsset>();
		WSFTerrainEditor::InitializeFlatField(*StandaloneField);
		*Standalone = WSFTerrainEditor::PlaceTerrainActor(*Modes.GetWorld(), *StandaloneField);
		TestTrue(TEXT("放置事务中只绑定资产"), Standalone->IsValid() && Count() == Original);
	}, .5f));
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Count, Original, bDirty, Standalone]()
	{
		auto* LevelWorld = GLevelEditorModeTools().GetWorld();
		auto* Instance = Standalone->Get();
		TestTrue(TEXT("选择模式下自动生成地形"), Instance && IsValid(Instance->GetTerrainRenderer()) && Count() == Original + 1);
		if (Instance)
		{
			GEditor->SelectNone(false, true, false);
			LevelWorld->EditorDestroyActor(Instance, false);
			LevelWorld->GetPackage()->SetDirtyFlag(bDirty);
		}
		TestEqual(TEXT("删除放置实例同步释放地面"), Count(), Original);
	}, .25f));
	return true;
}

#endif

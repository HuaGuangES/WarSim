// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Dom/JsonObject.h"
#include "DummyViewport.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/Level.h"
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
#include "Terrain/WSFTerrainLevel.h"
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
	using WSFTerrainBrush::ESurfacePaint;
	using WSFTerrainEditor::ESurfacePreview;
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

	if (!TestTrue(TEXT("空关卡只提供新建与模板导入"), Mode->CanInitializeTerrain()
		&& !Mode->GetLevelTerrain() && !Mode->GetField() && !Mode->IsReady()))
	{
		Manager.DeactivateMode(UWSFTerrainEdMode::ModeId);
		Manager.Tick(GCurrentLevelEditingViewportClient, 0.f);
		return false;
	}
	FString Error;
	// 加载旧版外部引用只展示迁移入口，不让面板或笔刷写入源模板。
	if (auto* Legacy = World->SpawnActor<AWSFTerrainActor>())
	{
		auto* Template = NewObject<UWSFBattleFieldAsset>();
		WSFTerrainEditor::InitializeFlatField(*Template);
		Legacy->SetFieldAsset(Template);
		Mode->ModeTick(0.f);
		TestTrue(TEXT("外部引用仅允许显式迁移"), Mode->GetLevelTerrain() == Legacy && Mode->CanMigrateTerrain()
			&& !Mode->CanInitializeTerrain() && !Mode->GetField() && !Mode->CanCommitField(Template));
		if (TestTrue(TEXT("迁移到关卡"), WSFTerrainEditor::MigrateLevelTerrain(*Legacy, Error)))
		{
			Mode->ModeTick(0.f);
			TestTrue(TEXT("迁移后只编辑副本"), Mode->IsReady() && Mode->GetField() != Template
				&& Mode->GetField() == Legacy->FieldAsset && !Mode->CanMigrateTerrain());
			TestTrue(TEXT("撤销迁移"), GEditor->UndoTransaction());
			Mode->ModeTick(0.f);
			TestTrue(TEXT("撤销后恢复只读引用"), Legacy->FieldAsset == Template && Mode->CanMigrateTerrain()
				&& !Mode->GetField() && !Mode->IsReady());
		}
		World->EditorDestroyActor(Legacy, false);
		Mode->ModeTick(0.f);
	}
	else { AddError(TEXT("未能构造旧版地形")); }
	const TWeakObjectPtr<AWSFTerrainActor> Placed = WSFTerrainEditor::CreateLevelTerrain({}, Error);
	Mode->ModeTick(0.f);
	auto* Asset = Mode->GetField();
	if (!TestTrue(TEXT("新建后自动绑定到唯一关卡地形"), Placed.IsValid() && Placed->OwnsField()
		&& Mode->GetLevelTerrain() == Placed.Get() && Asset && Asset == Placed->FieldAsset
		&& !Mode->CanInitializeTerrain() && !Mode->CanMigrateTerrain() && Mode->IsReady()))
	{
		AddError(Error.IsEmpty() ? TEXT("新建地形后未就绪") : Error);
		Manager.DeactivateMode(UWSFTerrainEdMode::ModeId);
		Manager.Tick(GCurrentLevelEditingViewportClient, 0.f);
		if (Placed.IsValid()) { World->EditorDestroyActor(Placed.Get(), false); }
		World->GetPackage()->SetDirtyFlag(bDirty);
		return false;
	}
	TestTrue(TEXT("地形随关卡标脏，内置地表没有独立保存项"),
		Mode->GetStatus().ToString().Contains(TEXT("关卡未保存")) && Mode->DirtyDependencies().IsEmpty());
	GEditor->SelectNone(false, true, false);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("清空大纲选择不改变编辑目标"), Mode->IsReady() && Mode->GetField() == Asset);
	// 切换当前子关卡与切换地图共用同一绑定逻辑。下一帧之前也不能沿用上一层的写目标。
	auto* Home = World->GetCurrentLevel();
	auto* Other = NewObject<ULevel>(World, NAME_None, RF_Transient);
	Other->OwningWorld = World;
	World->SetCurrentLevel(Other);
	TestTrue(TEXT("切换当前层后立即停止向原地形写入"), !Mode->GetField() && !Mode->IsReady());
	Mode->ModeTick(0.f);
	TestTrue(TEXT("其他关卡不借用原层地形"), !Mode->GetLevelTerrain() && !Mode->GetField());
	World->SetCurrentLevel(Home);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("返回原层后自动绑定，无需选择 Actor"), Mode->IsReady() && Mode->GetField() == Asset);
	// 模拟复制粘贴绕过模板工厂。即使选中第一块，也不能在冲突关卡中任意落笔。
	FActorSpawnParameters Params;
	Params.OverrideLevel = World->GetCurrentLevel();
	if (auto* Extra = World->SpawnActor<AWSFTerrainActor>(Params))
	{
		GEditor->SelectActor(Placed.Get(), true, true);
		Mode->ModeTick(0.f);
		TestTrue(TEXT("同层出现多个地形时停止编辑并提示冲突"), !Mode->IsReady() && !Mode->GetField()
			&& !Mode->CanInitializeTerrain() && Mode->GetWarning().ToString().Contains(TEXT("多个")));
		World->EditorDestroyActor(Extra, false);
		Mode->ModeTick(0.f);
		TestTrue(TEXT("删除多余地形后自动恢复原目标"), Mode->IsReady() && Mode->GetField() == Asset);
	}
	else { AddError(TEXT("未能构造多个地形的测试关卡")); }
	// 离屏布局可能还没有给关卡视口分配首帧尺寸。零尺寸下视口中心变成左上角，生成的射线会偏离地面。
	// 使用引擎的初始尺寸入口，仅初始化从未绘制的视口，不锁定大小，也不替换真实视口和输入路由。
	auto* Client = GCurrentLevelEditingViewportClient;
	if (Client->Viewport->GetSizeXY() == FIntPoint::ZeroValue)
	{
		Client->Viewport->SetInitialSize(FIntPoint(1280, 720));
	}
	Mode->FocusField();
	TestTrue(TEXT("唯一关卡地形只生成一个渲染器"), Mode->IsReady() && Count() == Original + 1);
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
	TestTrue(TEXT("默认笔画同步烘焙四分之一权重，底层仍占主导"), Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 64 && Field.Cells[Painted].TerrainPaletteIndex == 0
		&& Field.Cells[Painted].SurfaceMode == 1 && Field.Cells[Painted].VisualBase() == 0);
	Mode->Brush.PaletteIndex = 2;
	Mode->bPickSurface = true;
	Mouse(-1250, -550, true, false);
	TestTrue(TEXT("外观吸管计入隐式底色，不创建笔画"), !Mode->bPickSurface && Mode->Brush.PaletteIndex == 0
		&& Mode->CanAutoSave() && Mode->GetHoverText().ToString().Contains(TEXT("权重")));
	Mouse(-1250, -550, false, true);
	Mode->Brush.PaletteIndex = 1;
	Mode->LockedSurfaces.Add(1);
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("锁定时提示且原权重不变"), !Mode->GetWarning().IsEmpty() && Asset->Layers.Weights0[Painted].G == 64);
	Mode->LockedSurfaces.Reset();
	TestTrue(TEXT("首次涂绘撤销释放权重图并恢复原始格"), GEditor->UndoTransaction() && !Asset->Layers.HasImages()
		&& Field.Cells[Painted].SurfaceMode == 0);
	TestTrue(TEXT("重做恢复权重图及其逻辑格"), GEditor->RedoTransaction() && Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Field.Cells[Painted].SurfaceMode == 1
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
	TestEqual(TEXT("满强度画笔同步改变主地表"), Field.GetCell(44, 10).TerrainPaletteIndex, uint8(1));
	Mouse(1250, -550, true, false, true);
	Mouse(1250, -550, false, true);
	const int32 SmoothPixel = Field.GetCellIndex(44, 10);
	TestTrue(TEXT("视觉权重 Shift 平滑孤立像素"), Asset->Layers.Weights0.IsValidIndex(SmoothPixel)
		&& Asset->Layers.Weights0[SmoothPixel].G == 64 && Field.Cells[SmoothPixel].TerrainPaletteIndex == 0);
	Mode->Brush.Radius = OriginalRadius;
	Mode->Brush.Strength = 1.f;
	Mode->SetSurfacePaint(ESurfacePaint::Override);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("高级工具默认显示主地表"), Mode->ShowsLogicOnly() && Mode->IsReady());
	const auto* SurfaceRenderer = Placed.IsValid() ? Placed->GetTerrainRenderer() : nullptr;
	const FWSFTerrainRenderStats BeforeOverride = SurfaceRenderer ? SurfaceRenderer->GetTerrainRenderStats() : FWSFTerrainRenderStats{};
	TestFalse(TEXT("手动覆盖 Alt 留给视口导航"), Mode->InputKey(Client, &AltViewport, EKeys::LeftMouseButton, IE_Pressed));
	Mouse(-1250, -550, true, false);
	Mouse(150, -550, false, false);
	Mouse(150, -550, false, true);
	TestTrue(TEXT("拖动覆盖固定玩法地表，不改变原始底色"), Field.GetCell(25, 10).TerrainPaletteIndex == 1
		&& Field.GetCell(25, 10).SurfaceMode == 2 && Field.GetCell(25, 10).VisualBase() == 0);
	Mode->SetSurfacePaint(ESurfacePaint::ClearOverride);
	Mode->Brush.Radius = 75.f;
	// 解除覆盖时不写当前选择的图层，只应检查目标格的锁。
	Mode->Brush.PaletteIndex = 2;
	Mode->LockedSurfaces.Add(2);
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	Mode->LockedSurfaces.Remove(2);
	Mode->Brush.PaletteIndex = 1;
	TestTrue(TEXT("解除中心覆盖后只在原位重新推导主地表"), Field.Cells[Painted].SurfaceMode == 1
		&& Field.Cells[Painted].TerrainPaletteIndex == 0 && Field.GetCell(25, 10).SurfaceMode == 2);

	TestTrue(TEXT("手动覆盖与解除只刷新颜色，无高度和光追几何提交"), IsValid(SurfaceRenderer)
		&& SurfaceRenderer->GetTerrainRenderStats().HeightBytes == BeforeOverride.HeightBytes
		&& SurfaceRenderer->GetTerrainRenderStats().RayUpdates == BeforeOverride.RayUpdates);

	// 分块由渲染器自动管理。旧服务调用必须失败，状态和已有权重均不能发生变化。
	auto Settings = MakeShared<FJsonObject>();
	Settings->SetNumberField(TEXT("renderScale"), 4);
	TestFalse(TEXT("拒绝旧版手动渲染设置"), WSFTerrainEditor::ExecuteTerrainCommand(*Asset, TEXT("render"), Settings, Error));
	Mode->SetSurfacePaint(ESurfacePaint::Auto);
	Mode->ShowLogicOnly(true);
	Mode->ModeTick(0.f);
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("主地表预览下自动笔画仍更新权重和主地表"), Asset->Layers.Weights0.IsValidIndex(Painted)
		&& Asset->Layers.Weights0[Painted].G == 255 && Field.Cells[Painted].TerrainPaletteIndex == 1 && Mode->CanAutoSave());
	TestTrue(TEXT("撤销一次恢复两个结果"), GEditor->UndoTransaction() && Field.Cells[Painted].TerrainPaletteIndex == 0
		&& Asset->Layers.Weights0[Painted].G == 64);
	Mode->SetSurfacePreview(ESurfacePreview::Cost);
	Mode->ModeTick(0.f);
	Mode->bPickSurface = true;
	Mouse(-1250, -550, true, false);
	Mouse(-1250, -550, false, true);
	TestTrue(TEXT("通行代价可读并按实际玩法地表取样"), Mode->Brush.PaletteIndex == 0
		&& Mode->GetHoverText().ToString().Contains(TEXT("通行代价")));
	Mode->Brush.PaletteIndex = 1;
	Mode->Brush.Radius = OriginalRadius;
	Mode->SetSurfacePreview(ESurfacePreview::Appearance);
	Mode->ModeTick(0.f);
	TestTrue(TEXT("切换显示复用关卡地面且保留逻辑数据"), Mode->IsReady() && Count() == Original + 1
		&& Asset->Layers.Weights0.IsValidIndex(Painted) && Asset->Layers.Weights0[Painted].G == 64
		&& Field.GetCell(25, 10).TerrainPaletteIndex == 1);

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
		&& TreeDensity() == 255 && Field.Cells[Painted].TerrainPaletteIndex == 0
		&& Field.Cells[Painted].SurfaceMode == 1 && Asset->Layers.Weights0[Painted].G == 64);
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
			TestNotNull(TEXT("审片模板复制到测试关卡"), Placed->AdoptFieldTemplate(*Source));
			Mode->RefreshLevelTerrain();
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
		TestNotNull(TEXT("清单地形复制到测试关卡"), Placed->AdoptFieldTemplate(*Review));
		Mode->RefreshLevelTerrain();
		Mode->FocusField();
		TestTrue(TEXT("导入清单并实际预览"), Mode->IsReady() && Review->Layers.HasImages());
	}

	// 仅审片时逐页切换。换页与截图分开排队，让 Slate 完成布局和绘制。
	// 截图必须包含停靠面板，单独读取三维视口无法确认当前标签及其控件。
	if (bCapture)
	{
		// 审片复用原有的关卡地形，不另建临时目标。
		if (Placed.IsValid()) { GEditor->SelectActor(Placed.Get(), true, true); }
		Mode->ModeTick(0.f);
		TestTrue(TEXT("审片场地已选中且仅有一个网格"), Placed.IsValid() && Placed->IsSelected()
			&& Mode->IsReady() && Mode->GetField() == Placed->FieldAsset && Count() == Original + 1);
		auto CaptureTab = [this, MouseState](EPanelTab Tab, const TCHAR* FileName,
			ESurfacePreview Preview = ESurfacePreview::Appearance)
		{
			ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Tab, Preview, MouseState]()
			{
				auto* Active = Cast<UWSFTerrainEdMode>(GLevelEditorModeTools().GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
				if (TestNotNull(TEXT("截图时地形模式仍然有效"), Active))
				{
					Active->SetPanelTab(Tab);
					if (Tab == EPanelTab::Sculpt) { Active->Brush.Tool = ETool::Sculpt; }
					if (Tab == EPanelTab::Paint)
					{
						Active->SetSurfacePreview(Preview);
						Active->ModeTick(0.f);
						if (Preview == ESurfacePreview::Cost && Active->GetField())
						{
							// 通过真实悬停路由在格心生成通行标记，不产生笔画，不修改美术场地。
							const auto& Map = Active->GetField()->Field;
							const auto P = Map.CellToWorldCenter(Map.GridWidth / 2, Map.GridHeight / 2);
							auto Hover = MouseState(P.X, P.Y, false, false);
							Hover.Mouse.Left.SetStates(false, false, false);
							Active->GetInteractiveToolsContext()->InputRouter->PostHoverInputEvent(Hover);
							GEditor->RedrawLevelEditingViewports();
						}
					}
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
		CaptureTab(EPanelTab::Paint, TEXT("MainSurface.png"), ESurfacePreview::Dominant);
		CaptureTab(EPanelTab::Paint, TEXT("TravelCost.png"), ESurfacePreview::Cost);
		CaptureTab(EPanelTab::Vegetation, TEXT("Vegetation.png"));
	}

	auto Standalone = MakeShared<TWeakObjectPtr<AWSFTerrainActor>>();
	ADD_LATENT_AUTOMATION_COMMAND(FDelayedFunctionLatentCommand([this, Count, Original, bDirty, Placed, Standalone]()
	{
		auto& Modes = GLevelEditorModeTools();
		auto* Active = Cast<UWSFTerrainEdMode>(Modes.GetActiveScriptableMode(UWSFTerrainEdMode::ModeId));
		if (Placed.IsValid())
		{
			GEditor->SelectNone(false, true, false);
			Modes.GetWorld()->EditorDestroyActor(Placed.Get(), false);
		}
		if (Active) { Active->ModeTick(0.f); }
		TestTrue(TEXT("删除实例不遗留同名预览"), Active && !Active->GetField() && Active->CanInitializeTerrain() && Count() == Original);
		auto* Second = NewObject<UWSFBattleFieldAsset>();
		WSFTerrainEditor::InitializeFlatField(*Second);
		auto* SecondActor = WSFTerrainEditor::PlaceTerrainActor(*Modes.GetWorld(), *Second);
		if (Active) { Active->ModeTick(0.f); }
		TestTrue(TEXT("再次放置只编辑新建的关卡副本"), Active && SecondActor && Active->IsReady() && Active->GetField() != Second
			&& Active->GetField() == SecondActor->FieldAsset && Count() == Original + 1);
		Modes.DeactivateMode(UWSFTerrainEdMode::ModeId);
		// UE 将 Exit 排入模式管理器下一次更新，必须推进生命周期后再验证关卡接管。
		Modes.Tick(GCurrentLevelEditingViewportClient, 0.f);
		TestFalse(TEXT("地形模式已关闭"), Modes.IsModeActive(UWSFTerrainEdMode::ModeId));
		TestEqual(TEXT("退出模式保留关卡地形"), Count(), Original + 1);
		if (SecondActor)
		{
			GEditor->SelectNone(false, true, false);
			Modes.GetWorld()->EditorDestroyActor(SecondActor, false);
		}
		Modes.GetWorld()->GetPackage()->SetDirtyFlag(bDirty);
		TestEqual(TEXT("删除后不遗留额外预览"), Count(), Original);
		// 常规选择模式下，拖入或重开地图没有地形面板协助。等待真正的编辑器帧，不能手调刷新。
		auto* StandaloneField = NewObject<UWSFBattleFieldAsset>();
		WSFTerrainEditor::InitializeFlatField(*StandaloneField);
		*Standalone = WSFTerrainEditor::PlaceTerrainActor(*Modes.GetWorld(), *StandaloneField);
		TestTrue(TEXT("放置事务完成后网格仍延后构建"), Standalone->IsValid() && Count() == Original);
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

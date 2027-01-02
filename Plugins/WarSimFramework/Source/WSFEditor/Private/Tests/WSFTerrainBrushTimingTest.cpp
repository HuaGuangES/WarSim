// Copyright WarSim Team. All Rights Reserved.

#if WITH_DEV_AUTOMATION_TESTS

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "Editor/TransBuffer.h"
#include "EditorModeManager.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "HAL/PlatformMemory.h"
#include "InputRouter.h"
#include "LevelEditorViewport.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Misc/ScopeExit.h"
#include "RenderingThread.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainEdMode.h"
#include "Terrain/WSFTerrainLevel.h"
#include "Terrain/WSFVegetation.h"
#include "Tools/EdModeInteractiveToolsContext.h"
#include "UObject/GarbageCollection.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FWSFTerrainBrushTimingTest, "WarSim.M2.Editor.TerrainBrush.InputTiming",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

static bool MeasureTerrainInput(FAutomationTestBase& Test, int32 Width, int32 Stage)
{
	using WSFTerrainEditor::EPanelTab;
	using WSFTerrainBrush::ETool;
	auto& Manager = GLevelEditorModeTools();
	const FEditorModeID Id = UWSFTerrainEdMode::ModeId;
	auto* Client = GCurrentLevelEditingViewportClient;
	if (!Test.TestTrue(TEXT("关卡视口和事务可用"), GEditor && Client && Manager.GetToolkitHost().IsValid()
		&& !Manager.IsModeActive(Id) && !GEditor->IsTransactionActive() && !GEditor->PlayWorld)) { return false; }

	// 测试只使用内存场地和独立撤销栈，切换工具、移动相机和重建初始预览均不计入采样。
	TStrongObjectPtr<UTransactor> Original(GEditor->Trans.Get());
	auto* History = NewObject<UTransBuffer>();
	History->Initialize(8 * 1024 * 1024);
	TGuardValue<TObjectPtr<UTransactor>> Guard(GEditor->Trans, TObjectPtr<UTransactor>(History));
	const FVector Eye = Client->GetViewLocation();
	const FRotator Rotation = Client->GetViewRotation();
	auto* Level = WSFTerrainEditor::CurrentTerrainLevel();
	FString Error;
	if (!Test.TestTrue(TEXT("计时仅使用空关卡"), Level && !WSFTerrainEditor::FindLevelTerrain(Level, Error)
		&& Error.IsEmpty())) { return false; }
	const bool bDirty = Level->GetPackage()->IsDirty();
	TWeakObjectPtr<AWSFTerrainActor> Placed;
	auto ReleaseTerrain = [&]()
	{
		if (!Placed.IsValid()) { return; }
		// 放置工厂已通知各视口选中地形。销毁前同步通知取消选择，让视口先释放持有的元素句柄。
		GEditor->SelectNone(true, true, false);
		Manager.GetWorld()->EditorDestroyActor(Placed.Get(), false);
		Level->GetPackage()->SetDirtyFlag(bDirty);
		Placed.Reset();
	};
	Manager.ActivateMode(Id);
	ON_SCOPE_EXIT
	{
		Manager.DeactivateMode(Id);
		Manager.Tick(Client, 0.f);
		ReleaseTerrain();
		Client->SetViewLocation(Eye);
		Client->SetViewRotation(Rotation);
	};
	auto* Mode = Cast<UWSFTerrainEdMode>(Manager.GetActiveScriptableMode(Id));
	if (!Test.TestNotNull(TEXT("地形模式已激活"), Mode)) { return false; }
	auto* Router = Mode->GetInteractiveToolsContext()->InputRouter.Get();
	auto Mouse = [Router](FVector2f Position, bool bPress, bool bRelease)
	{
		FInputDeviceState Input;
		Input.InputDevice = EInputDevices::Mouse;
		Input.Mouse.WorldRay = FRay(FVector(Position.X, Position.Y, 5000), FVector(0, 0, -1));
		Input.Mouse.UnboundedWorldRay = Input.Mouse.WorldRay;
		Input.Mouse.Left.SetStates(bPress, !bRelease, bRelease);
		return Router->PostInputEvent(Input);
	};

	// 常规回归保留山谷试用场地和 4× 既有图。专项固定三档近景的相机和图层倍率，
	// 每张既有图最大 2048²。新建权重仍从空白场地触发工具自身的首次分配。
	const bool bFull = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleFull"));
	auto Measure = [&](const WSFTerrainEditor::FFieldSize& Size, EPanelTab Tab, const TCHAR* Name, bool bExistingMaps)
	{
		const bool bValley = Size.Width == 192;
		const int32 Scale = bValley ? 4 : 2;
		if (!bValley)
		{
			// 大图还要容纳预览网格、撤销和渲染侧副本，按 T10 的物理内存和系统提交余量双重检查。
			const auto Memory = FPlatformMemory::GetStats();
			Test.AddInfo(FString::Printf(TEXT("笔刷分配前 %d² %s 进程 %llu MiB 系统可提交 %llu MiB"), Size.Width, Name,
				uint64(Memory.UsedPhysical) >> 20, uint64(Memory.AvailableVirtual) >> 20));
			const uint64 Minimum = uint64(Size.Width == 1024 ? 4096 : Size.Width == 512 ? 2560 : 1536) * 1024 * 1024;
			if ((Memory.AvailablePhysical && Memory.AvailablePhysical < Minimum)
				|| (Memory.AvailableVirtual && Memory.AvailableVirtual < Minimum))
			{
				Test.AddError(FString::Printf(TEXT("%d² %s 可用内存不足，停止后续分配"), Size.Width, Name));
				return false;
			}
			// 相机距中心 5000 cm。各档保持相同视距，分块由自动 LOD 管理。
			Client->SetViewLocation(FVector(0, 3000, 4000));
			Client->SetViewRotation(FRotator(-53.13, -90, 0));
		}
		Placed = WSFTerrainEditor::CreateLevelTerrain(Size, Error);
		if (!Placed.IsValid() || !Placed->OwnsField()) { return false; }
		auto* Asset = Placed->FieldAsset.Get();
		auto& L = Asset->Layers;
		if (bExistingMaps)
		{
			L.DetailWidth = L.MaskWidth = Size.Width * Scale;
			L.DetailHeight = L.MaskHeight = Size.Height * Scale;
			L.DetailCm.Init(2.f, L.DetailWidth * L.DetailHeight);
			L.Weights0.Init(FColor(180, 0, 0, 0), L.MaskWidth * L.MaskHeight);
		}
		if (Tab == EPanelTab::Vegetation) { Asset->Vegetation.Library = WSFVegetation::CreateDefaultLibrary(Asset); }
		Mode->RefreshLevelTerrain();
		if (bValley) { Mode->FocusField(); }
		Mode->SetPanelTab(Tab);
		if (Tab == EPanelTab::Sculpt) { Mode->Brush.Tool = ETool::Sculpt; }
		Mode->Brush.PaletteIndex = 1;
		Mode->Brush.VegetationId = TEXT("Tree");
		Mode->Brush.Radius = 400.f;
		Mode->Brush.Strength = .5f;
		Mode->ModeTick(0.f);
		if (!Mode->IsReady() || Mode->GetField() != Asset || Router->HasActiveMouseCapture()) { return false; }
		if (!bExistingMaps && L.HasImages()) { return false; }

		// 直接核对实际格心。按下之后、拖动之前就要有值，避免后续补点掩盖没有落笔的情形。
		auto Changed = [&](int32 X, int32 Y)
		{
			const int32 Cell = Asset->Field.GetCellIndex(X, Y);
			if (Tab == EPanelTab::Sculpt) { return Asset->Field.Cells[Cell].BaseHeight > 0; }
			if (Tab == EPanelTab::Paint)
			{
				const int32 U = (2 * X + 1) * L.MaskWidth / (2 * Size.Width);
				const int32 V = (2 * Y + 1) * L.MaskHeight / (2 * Size.Height);
				const int32 Pixel = V * L.MaskWidth + U;
				return L.Weights0.IsValidIndex(Pixel) && L.Weights0[Pixel].G > 0
					&& Asset->Field.Cells[Cell].TerrainPaletteIndex == L.SurfaceAt(Asset->Field, Cell).Slots[0];
			}
			const auto* Layer = Asset->Vegetation.FindLayer(TEXT("Tree"));
			return Layer && Layer->Density.IsValidIndex(Cell) && Layer->Density[Cell] > 0;
		};
		const int32 InitialTransactions = History->GetQueueLength();
		if (!bValley) { FlushRenderingCommands(); }
		double First = 0.;
		TArray<double> Press, Drag, Release;
		Press.Reserve(7);
		Drag.Reserve(32);
		Release.Reserve(8);
		for (int32 N = 0; N < 8; ++N)
		{
			const int32 X = Size.Width / 2 - 12;
			const int32 Y = Size.Height / 2 - 34 + N * 10;
			if (Changed(X, Y) || Changed(X + 8, Y)) { return false; }
			FVector2f P = Asset->Field.CellToWorldCenter(X, Y);
			const double Start = FPlatformTime::Seconds();
			const bool bPressed = Mouse(P, true, false);
			const double BeginMs = (FPlatformTime::Seconds() - Start) * 1000.;
			const bool bStamped = bPressed && Router->HasActiveMouseCapture() && Changed(X, Y);
			if (!N) { First = BeginMs; }
			else { Press.Add(BeginMs); }
			for (int32 Move = 0; Move < 4; ++Move)
			{
				P.X += 200.f;
				const double BeforeDrag = FPlatformTime::Seconds();
				Mouse(P, false, false);
				Drag.Add((FPlatformTime::Seconds() - BeforeDrag) * 1000.);
			}
			const double BeforeEnd = FPlatformTime::Seconds();
			Mouse(P, false, true);
			Release.Add((FPlatformTime::Seconds() - BeforeEnd) * 1000.);
			// 失败也先向路由发送抬起事件，避免给之后的自动化用例留下一次未结束的捕获。
			if (!bStamped || Router->HasActiveMouseCapture() || !Mode->CanAutoSave()
				|| !Changed(X, Y) || !Changed(X + 8, Y) || History->GetQueueLength() != InitialTransactions + N + 1)
			{
				Test.AddError(FString::Printf(TEXT("%d×%d %s 第 %d 笔捕获、落点、拖动终点或撤销记录异常"),
					Size.Width, Size.Height, Name, N + 1));
				return false;
			}
		}
		Press.Sort();
		Drag.Sort();
		Release.Sort();
		Test.AddInfo(FString::Printf(TEXT("地形视口 CPU %s %d×%d 半径 400 cm | 首笔 %.3f ms | 后续落笔中位 %.3f ms")
			TEXT(" | 拖动中位 %.3f ms P95 %.3f ms | 收笔中位 %.3f ms")
			TEXT(" | 相机距中心 %.0f cm 自动 LOD 旧版残差 %d× 权重 %d×")
			TEXT("（8 笔 32 次移动，含拾取、撤销记录和预览更新提交，不含 GPU 等待）"),
			Name, Size.Width, Size.Height, First, Press[3], (Drag[15] + Drag[16]) * .5, Drag[30],
			(Release[3] + Release[4]) * .5, Client->GetViewLocation().Size(),
			L.DetailWidth / Size.Width, L.MaskWidth / Size.Width));
		// 全档逐项卸下编辑目标和测试事务，再释放临时网格与渲染资源。回收从不进入输入计时。
		if (bFull)
		{
			ReleaseTerrain();
			Mode->ModeTick(0.f);
			History->Reset(FText::FromString(TEXT("地形笔刷计时完成")));
			FlushRenderingCommands();
			CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS, true);
			FlushRenderingCommands();
		}
		return true;
	};
	const WSFTerrainEditor::FFieldSize Size{Width, Width == 192 ? 128 : Width, 100.f};
	switch (Stage)
	{
	case 0: return Test.TestTrue(TEXT("雕刻输入计时"), Measure(Size, EPanelTab::Sculpt, TEXT("雕刻"), true));
	case 1: return Test.TestTrue(TEXT("首次权重输入计时"), Measure(Size, EPanelTab::Paint, TEXT("新建权重"), false));
	case 2: return Test.TestTrue(TEXT("已有权重输入计时"), Measure(Size, EPanelTab::Paint, TEXT("既有权重"), true));
	default: return Test.TestTrue(TEXT("植被输入计时"), Measure(Size, EPanelTab::Vegetation, TEXT("植被"), true));
	}
}

bool FWSFTerrainBrushTimingTest::RunTest(const FString& Parameters)
{
	if (!FApp::IsUnattended() || IsRunningCommandlet())
	{
		AddInfo(TEXT("真实输入计时只在独立无人值守编辑器中执行"));
		return true;
	}
	// GPU 资源从队列移除后仍可能被前几帧引用。按真实帧分开执行，
	// 避免单个编辑器帧内累积 16 张不同场地的缓冲区。每次计量独立保留/恢复相机和撤销栈。
	const bool bFull = FParse::Param(FCommandLine::Get(), TEXT("WSFTerrainScaleFull"));
	for (const int32 Width : { 192, 256, 512, 1024 })
	{
		if (!bFull && Width != 192) { continue; }
		for (int32 Stage = 0; Stage < 4; ++Stage)
		{
			ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Width, Stage, Frames = 0]() mutable
			{
				if (HasAnyErrors()) { return true; }
				if (++Frames < 5) { return false; }
				MeasureTerrainInput(*this, Width, Stage);
				return true;
			}));
		}
	}
	return true;
}

#endif

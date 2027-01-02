// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "Battle/WSFScenarioAssets.h"
#include "EditorViewportClient.h"
#include "InputRouter.h"
#include "Misc/ITransaction.h"
#include "SceneManagement.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "ToolContextInterfaces.h"
#include "Tools/EdModeInteractiveToolsContext.h"

/**
 * @file WSFTerrainInput.cpp
 * @brief 关卡视口的悬停、拖动和绘制。各笔刷共享模式级输入源，
 *        只捕获命中当前场地的左键，保留视口导航及编辑器原有快捷键。
 */

namespace WSFTerrainEditor
{
	/** 与普通视口事件和传统视口补发事件共用，避免焦点切换后 Alt 键行为不一致。 */
	static bool UsesBrushModifiers(const WSFTerrainBrush::FSettings& Brush)
	{
		using WSFTerrainBrush::ETool;
		return Brush.Tool == ETool::Sculpt || Brush.Tool == ETool::Vegetation
			|| Brush.Tool == ETool::Paint;
	}
}

void UWSFTerrainEdMode::RegisterInput()
{
	Behaviors = NewObject<UInputBehaviorSet>(this);
	auto* Drag = NewObject<ULocalClickDragInputBehavior>(this);
	Drag->Initialize();
	// 显式登记两种组合键。支持反向操作的笔刷命中地形时，优先于视口选择和环绕相机。
	Drag->Modifiers.RegisterModifier(1, FInputDeviceState::IsShiftKeyDown);
	Drag->Modifiers.RegisterModifier(2, FInputDeviceState::IsAltKeyDown);
	Drag->SetDefaultPriority(FInputCapturePriority(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY).MakeHigher());
	Drag->ModifierCheckFunc = [this](const FInputDeviceState& State)
	{
		const bool bSupportsModifiers = WSFTerrainEditor::UsesBrushModifiers(Brush);
		bShiftPressed = bSupportsModifiers && State.bShiftKeyDown;
		bAltPressed = bSupportsModifiers && State.bAltKeyDown && !bShiftPressed;
		return !State.bCtrlKeyDown && !State.bCmdKeyDown && (bSupportsModifiers || !State.bAltKeyDown);
	};
	Drag->CanBeginClickDragFunc = [this](const FInputDeviceRay& Ray) { return HitTest(Ray); };
	Drag->OnClickPressFunc = [this](const FInputDeviceRay& Ray) { BeginStroke(Ray); };
	Drag->OnClickDragFunc = [this](const FInputDeviceRay& Ray) { DragStroke(Ray); };
	Drag->OnClickReleaseFunc = [this](const FInputDeviceRay&) { EndStroke(); };
	Drag->OnTerminateFunc = [this]() { EndStroke(); };
	Behaviors->Add(Drag);

	auto* Hover = NewObject<ULocalMouseHoverBehavior>(this);
	Hover->Initialize();
	Hover->BeginHitTestFunc = [this](const FInputDeviceRay& Ray) { return HitTest(Ray); };
	Hover->OnBeginHoverFunc = [this](const FInputDeviceRay& Ray) { MoveCursor(Ray); };
	Hover->OnUpdateHoverFunc = [this](const FInputDeviceRay& Ray) { return MoveCursor(Ray); };
	Hover->OnEndHoverFunc = [this]() { bOverField = false; };
	Behaviors->Add(Hover);

	UEditorInteractiveToolsContext* Context = GetInteractiveToolsContext();
	Context->InputRouter->RegisterSource(this);
	Context->OnRender.AddUObject(this, &UWSFTerrainEdMode::RenderBrush);
#if !UE_BUILD_SHIPPING
	// 编辑器的调试画布可能由独立图层合成。模式使用和笔刷相同的视口，离屏审片也能捕捉分块图。
	Context->OnDrawHUD.AddWeakLambda(this, [this](FCanvas* Canvas, IToolsContextRenderAPI* API)
	{
		if (Canvas && API && API->GetSceneView() && Preview.IsValid() && !bSuspended)
		{
			float Top = 52.f;
			Preview->DrawTerrainStats(*Canvas, *API->GetSceneView(), Top);
		}
	});
#endif
}

bool UWSFTerrainEdMode::InputKey(FEditorViewportClient* ViewportClient, FViewport* Viewport, FKey Key, EInputEvent Event)
{
	// 释放时可能恰好在视口捕获、追踪或重建预览期间。先复位，避免下一次笔画变成取样。
	if (bHoldPicker && Key == EKeys::I && Event == IE_Released)
	{
		bHoldPicker = false;
		GetInteractiveToolsContext()->PostInvalidation();
		return true;
	}
	if (PanelTab == WSFTerrainEditor::EPanelTab::Config || !Viewport || !ViewportClient || Transaction
		|| ViewportClient->IsTracking() || !IsReady())
	{
		return false;
	}
	const FInputEventState Keys(Viewport, Key, Event);
	if ((bPickSurface || bHoldPicker) && Key == EKeys::Escape && Event == IE_Pressed)
	{
		bPickSurface = bHoldPicker = false;
		GetInteractiveToolsContext()->PostInvalidation();
		return true;
	}
	if (Keys.IsCtrlButtonPressed() || Keys.IsCommandButtonPressed()) { return false; }
	if (PanelTab == WSFTerrainEditor::EPanelTab::Paint && Key == EKeys::I
		&& !Keys.IsAltButtonPressed() && !Keys.IsShiftButtonPressed())
	{
		if (Event == IE_Pressed)
		{
			bHoldPicker = true;
			GetInteractiveToolsContext()->PostInvalidation();
		}
		return bHoldPicker;
	}
	if ((Key == EKeys::LeftBracket || Key == EKeys::RightBracket)
		&& (Event == IE_Pressed || Event == IE_Repeat) && !Keys.IsAltButtonPressed())
	{
		// 半径以比例变化，远景的大笔刷和近处小笔刷都能快速调整。强度每次增减 5 个百分点。
		// 与面板共用设置及上下限，已经开始的笔画不响应快捷键。
		const bool bIncrease = Key == EKeys::RightBracket;
		if (Keys.IsShiftButtonPressed())
		{
			Brush.Strength = FMath::Clamp(Brush.Strength + (bIncrease ? .05f : -.05f), 0.f, 1.f);
		}
		else
		{
			const float Cell = Target->Field.CellSize;
			Brush.Radius = FMath::Clamp(bIncrease ? Brush.Radius * 1.2f : Brush.Radius / 1.2f,
				Cell, Cell * WSFTerrainBrush::MaxRadiusCells);
		}
		GetInteractiveToolsContext()->PostInvalidation();
		return true;
	}
	// UE 传统视口在更新射线后跳过 Alt 起笔。只在未捕获且命中场地时补发这一个事件，
	// 让拖动、释放及失焦仍走同一份 ITF 捕获与事务。新版视口已经捕获时不能重复落笔。
	if (Key != EKeys::LeftMouseButton || (Event != IE_Pressed && Event != IE_DoubleClick)
		|| !Keys.IsAltButtonPressed() || !WSFTerrainEditor::UsesBrushModifiers(Brush))
	{
		return false;
	}
	UEditorInteractiveToolsContext* Context = GetInteractiveToolsContext();
	if (Context->InputRouter->HasActiveMouseCapture())
	{
		return false;
	}
	FInputDeviceState State;
	State.InputDevice = EInputDevices::Mouse;
	State.SetModifierKeyStates(Keys.IsShiftButtonPressed(), true, false, false);
	State.Mouse.WorldRay = Context->GetLastWorldRay();
	State.Mouse.UnboundedWorldRay = State.Mouse.WorldRay;
	State.Mouse.Position2D = FVector2D(Viewport->GetMouseX(), Viewport->GetMouseY());
	State.Mouse.Left.SetStates(true, true, false, Event == IE_DoubleClick);
	return HitTest(FInputDeviceRay(State)).bHit && Context->InputRouter->PostInputEvent(State);
}

FInputRayHit UWSFTerrainEdMode::HitTest(const FInputDeviceRay& Ray) const
{
	double Depth;
	// 配置页仍显示场地并接收 MCP 更新，但不拦截悬停、左键或相机导航。
	if (PanelTab != WSFTerrainEditor::EPanelTab::Config && IsReady()
		&& WSFTerrainEditor::Trace(Target->Field, Ray.WorldRay, Depth))
	{
		return FInputRayHit(Depth);
	}
	return FInputRayHit();
}

bool UWSFTerrainEdMode::MoveCursor(const FInputDeviceRay& Ray)
{
	const auto Hit = HitTest(Ray);
	bOverField = Hit.bHit;
	if (bOverField)
	{
		const FVector Point = Ray.WorldRay.PointAt(Hit.HitDepth);
		Cursor = FVector2f(Point.X, Point.Y);
	}
	GetInteractiveToolsContext()->PostInvalidation();
	return bOverField;
}

void UWSFTerrainEdMode::BeginStroke(const FInputDeviceRay& Ray)
{
	using WSFTerrainBrush::ETool;
	if (Transaction || !MoveCursor(Ray))
	{
		return;
	}
	// 起笔时核实当前关卡的唯一实例。高频悬停与拖动只检查缓存绑定及失效标志。
	if (!CanCommitField(Target.Get())) { return; }
	if ((bPickSurface || bHoldPicker) && Brush.Tool == ETool::Paint)
	{
		SelectSurfaceAtCursor();
		return;
	}
	if (IsBrushLayerLocked())
	{
		Status = TEXT("当前图层已锁定。请解锁后再落笔，或选择其他图层。");
		return;
	}
	if (Brush.Strength <= 0.f)
	{
		Status = TEXT("笔刷强度为 0，可按 Shift + ] 提高强度。");
		return;
	}
	Stroke = Brush;
	if (Stroke.Tool == ETool::Paint) { Stroke.LockedSurfaces = LockedSurfaces; }
	bLower = Stroke.Tool == ETool::Sculpt && bAltPressed;
	if (Stroke.Tool == ETool::Sculpt && bShiftPressed)
	{
		Stroke.Tool = ETool::Smooth;
	}
	else if (Stroke.Tool == ETool::Vegetation || Stroke.Tool == ETool::Paint)
	{
		Stroke.bSmooth = bShiftPressed;
		Stroke.bErase = bAltPressed;
		if (Stroke.Tool == ETool::Vegetation)
		{
			Stroke.VegetationId = GetVegetationId();
			if (Stroke.VegetationId.IsNone())
			{
				Status = TEXT("请选择植被类型，或先使用默认植被库。");
				return;
			}
			if (!Stroke.bSmooth && !Stroke.bErase && !Target->Vegetation.FindLayer(Stroke.VegetationId)
				&& !Target->Vegetation.CanAddLayer(Target->Field.GridWidth, Target->Field.GridHeight))
			{
				Status = TEXT("植被密度图已达容量上限，请先清除不需要的类型。");
				return;
			}
		}
	}
	FlattenHeight = Target->Field.SampleGroundHeight(Cursor);
	bChanged = false;
	bHasLastStamp = false;
	Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("WSFEditor", "BrushStroke", "编辑战术地形"));
	Target->SetFlags(RF_Transactional);
	// Modify 会序列化整个场地及图层。只在首触时备份小块，收笔时再将整笔交给事务栈。
	if (Transaction->IsOutstanding() && GUndo)
	{
		StrokeChange = MakeUnique<WSFTerrainEditor::FStrokeChange>(*Target);
	}
	if (Stroke.Tool == ETool::Paint && !Stroke.bErase && !Stroke.bSmooth
		&& !WSFTerrainBrush::CanPaintSurface(*Target, Stroke.PaletteIndex, StrokeChange.Get()))
	{
		EndStroke();
		Status = TEXT("这张地图已使用全部 8 个绘制层。请先擦空一个不再使用的层。");
		return;
	}
	// 首点已在本次按下时拾取，复用同一交点，避免对崎岖场地重复求交。
	StampToCursor();
}

void UWSFTerrainEdMode::DragStroke(const FInputDeviceRay& Ray)
{
	if (!Transaction || !MoveCursor(Ray))
	{
		// 离开地形后再进入时，从新的落点开始，避免横跨整张场地的连线。
		bHasLastStamp = false;
		return;
	}
	StampToCursor();
}

void UWSFTerrainEdMode::StampToCursor()
{
	FIntRect Dirty;
	FIntRect DirtyPixels;
	const bool bNewLayer = Stroke.Tool == WSFTerrainBrush::ETool::Paint
		&& WSFTerrainBrush::PaintChannel(*Target, Stroke.PaletteIndex) == INDEX_NONE;
	bool bStamped = false;
	bool bRefreshPlants = Stroke.Tool != WSFTerrainBrush::ETool::Paint;
	auto Stamp = [&](FVector2f Center)
	{
		FIntRect Area;
		FIntRect Pixels;
		bool bDominantChanged = false;
		if (WSFTerrainBrush::Apply(*Target, Stroke, Center, bLower, FlattenHeight, Area, &Pixels, StrokeChange.Get(), &bDominantChanged))
		{
			bRefreshPlants |= bDominantChanged;
			if (bStamped)
			{
				Dirty.Union(Area);
			}
			else
			{
				Dirty = Area;
			}
			if (!Pixels.IsEmpty())
			{
				if (DirtyPixels.IsEmpty()) { DirtyPixels = Pixels; }
				else { DirtyPixels.Union(Pixels); }
			}
			bStamped = true;
		}
		LastStamp = Center;
		bHasLastStamp = true;
	};

	if (!bHasLastStamp)
	{
		Stamp(Cursor);
	}
	else
	{
		// 根据世界距离补点。慢速拖动保留不足一个间距的余量，停笔时不会逐帧堆高。
		const float Spacing = FMath::Max(Stroke.Radius * .2f, Target->Field.CellSize * .25f);
		const FVector2f Start = LastStamp;
		const FVector2f Delta = Cursor - Start;
		const float Distance = Delta.Size();
		if (Distance >= Spacing)
		{
			const int32 Count = FMath::FloorToInt(Distance / Spacing);
			for (int32 Index = 1; Index <= Count; ++Index)
			{
				Stamp(Start + Delta * ((Index * Spacing) / Distance));
			}
		}
	}

	if (bStamped)
	{
		Status.Reset();
		bChanged = true;
		// 主地表变化可能让植被通过或失去筛选。仅连续属性或权重变化时无需重新撒点。
		if (Stroke.Tool != WSFTerrainBrush::ETool::Vegetation)
		{
			if (!DirtyPixels.IsEmpty())
			{
				// 首笔可能复用原来闲置的通道。先换齐该通道的贴图和平铺尺寸，再发布新权重。
				if (bNewLayer) { Preview->SetGroundLayerMaterials(Target->ResolveGroundLayerMaterials()); }
				Preview->PreviewWeights(Target->Layers, DirtyPixels);
			}
			Preview->PreviewField(Target->Field, Profiles, &Dirty);
		}
		if (bRefreshPlants && !Target->Vegetation.Layers.IsEmpty()) { RefreshVegetation(&Dirty); }
	}
}

void UWSFTerrainEdMode::EndStroke()
{
	if (!Transaction)
	{
		return;
	}
	if (!bChanged || !IsValid(Target))
	{
		Transaction->Cancel();
		if (IsValid(Target) && Stroke.Tool == WSFTerrainBrush::ETool::Paint && !Stroke.LockedSurfaces.IsEmpty())
		{
			Status = TEXT("本笔未改变地表。已跳过影响锁定图层的区域。");
		}
		else if (IsValid(Target) && Stroke.Tool == WSFTerrainBrush::ETool::Vegetation)
		{
			Status = TEXT("本笔未改变密度，请检查当前格密度和喷刷上限。");
		}
	}
	else
	{
		// StoreUndo 会同时记录包原有的脏状态，必须先于 MarkPackageDirty。
		if (StrokeChange && GUndo)
		{
			GUndo->StoreUndo(Target.Get(), MoveTemp(StrokeChange));
		}
		Target->MarkPackageDirty();
		// 通知详情面板与外部观察者。当前预览已经按脏区同步，无需再执行一次全量重建。
		const bool bPending = bNeedsRefresh;
		Target->PostEditChange();
		bNeedsRefresh = bPending;
	}
	StrokeChange.Reset();
	Transaction.Reset();
	bHasLastStamp = false;
}

void UWSFTerrainEdMode::RenderBrush(IToolsContextRenderAPI* API)
{
	if (!IsReady()) { return; }
	DrawBrushOverlay(API);
	if (!bOverField)
	{
		return;
	}
	const auto& Field = Target->Field;
	const auto& Settings = Transaction ? Stroke : Brush;
	if (bPickSurface || bHoldPicker)
	{
		API->GetPrimitiveDrawInterface()->DrawPoint(FVector(Cursor.X, Cursor.Y, Field.SampleGroundHeight(Cursor) + 1.f),
			FLinearColor::White, 8.f, SDPG_Foreground);
		return;
	}
	auto Ring = [&](float Radius, FLinearColor Color, float Width)
	{
		constexpr int32 Segments = 96;
		FVector Previous = FVector::ZeroVector;
		for (int32 Index = 0; Index <= Segments; ++Index)
		{
			const float Angle = Index * (2.f * PI / Segments);
			const FVector2f XY = Cursor + FVector2f(FMath::Cos(Angle), FMath::Sin(Angle)) * Radius;
			const FVector Current(XY.X, XY.Y, Field.SampleGroundHeight(XY) + 1.0);
			if (Index > 0)
			{
				API->GetPrimitiveDrawInterface()->DrawLine(Previous, Current, Color, SDPG_Foreground, Width, 0.f, true);
			}
			Previous = Current;
		}
	};
	// 仅在落笔后按这笔实际采用的操作着色，拖动中切换修饰键不会改变已锁定的操作。
	FLinearColor RingColor(1.f, .64f, .08f);
	if (Settings.Tool == WSFTerrainBrush::ETool::Smooth || Settings.bSmooth) { RingColor = FLinearColor(.12f, .8f, 1.f); }
	else if (Settings.bErase || (Transaction && bLower)) { RingColor = FLinearColor(1.f, .2f, .1f); }
	else if (Settings.Tool == WSFTerrainBrush::ETool::Vegetation) { RingColor = FLinearColor(.38f, 1.f, .18f); }
	Ring(Settings.Radius, RingColor, 2.f);
	if (Settings.Falloff > .01f && Settings.Falloff < .99f)
	{
		Ring(Settings.Radius * (1.f - Settings.Falloff), FLinearColor::White, 1.f);
	}
}

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "BaseBehaviors/ClickDragBehavior.h"
#include "BaseBehaviors/MouseHoverBehavior.h"
#include "Battle/WSFScenarioAssets.h"
#include "InputRouter.h"
#include "SceneManagement.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "ToolContextInterfaces.h"
#include "Tools/EdModeInteractiveToolsContext.h"

/**
 * @file WSFTerrainInput.cpp
 * @brief 关卡视口的悬停、拖动和绘制。四种操作共享模式级输入源，
 *        只捕获命中当前场地的左键，保留视口导航及编辑器原有快捷键。
 */

void UWSFTerrainEdMode::RegisterInput()
{
	Behaviors = NewObject<UInputBehaviorSet>(this);
	auto* Drag = NewObject<ULocalClickDragInputBehavior>(this);
	Drag->Initialize();
	// 将 Shift 明确登记为笔刷修饰键。命中地形时，组合键与普通雕刻同样应优先于视口选择。
	Drag->Modifiers.RegisterModifier(1, FInputDeviceState::IsShiftKeyDown);
	Drag->SetDefaultPriority(FInputCapturePriority(FInputCapturePriority::DEFAULT_GIZMO_PRIORITY).MakeHigher());
	Drag->ModifierCheckFunc = [this](const FInputDeviceState& State)
	{
		// 使用同一个按键事件中的 Shift 状态，避免捕获后再读取全局键盘导致方向变化。
		bLower = State.bShiftKeyDown;
		return !State.bAltKeyDown && !State.bCtrlKeyDown && !State.bCmdKeyDown;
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
}

FInputRayHit UWSFTerrainEdMode::HitTest(const FInputDeviceRay& Ray) const
{
	double Depth;
	if (IsReady() && WSFTerrainEditor::Trace(Target->Field, Ray.WorldRay, Depth))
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
	if (Transaction || !MoveCursor(Ray))
	{
		return;
	}
	Stroke = Brush;
	FlattenHeight = Target->Field.SampleGroundHeight(Cursor);
	bChanged = false;
	bHasLastStamp = false;
	Transaction = MakeUnique<FScopedTransaction>(NSLOCTEXT("WSFEditor", "BrushStroke", "编辑战术地形"));
	Target->SetFlags(RF_Transactional);
	Target->Modify(false);
	DragStroke(Ray);
}

void UWSFTerrainEdMode::DragStroke(const FInputDeviceRay& Ray)
{
	if (!Transaction || !MoveCursor(Ray))
	{
		// 离开地形后再进入时，从新的落点开始，避免横跨整张场地的连线。
		bHasLastStamp = false;
		return;
	}

	FIntRect Dirty;
	bool bStamped = false;
	auto Stamp = [&](FVector2f Center)
	{
		FIntRect Area;
		if (WSFTerrainBrush::Apply(*Target, Stroke, Center, bLower, FlattenHeight, Area))
		{
			if (bStamped)
			{
				Dirty.Union(Area);
			}
			else
			{
				Dirty = Area;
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
		Preview->PreviewField(Target->Field, Target->Palette, &Dirty);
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
	}
	else
	{
		Target->MarkPackageDirty();
		// 通知详情面板与外部观察者。当前预览已经按脏区同步，无需再执行一次全量重建。
		const bool bPending = bNeedsRefresh;
		Target->PostEditChange();
		bNeedsRefresh = bPending;
	}
	Transaction.Reset();
	bHasLastStamp = false;
}

void UWSFTerrainEdMode::RenderBrush(IToolsContextRenderAPI* API)
{
	if (!bOverField || !IsReady())
	{
		return;
	}
	const auto& Field = Target->Field;
	const auto& Settings = Transaction ? Stroke : Brush;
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
	Ring(Settings.Radius, FLinearColor(1.f, .64f, .08f), 2.f);
	if (Settings.Falloff > .01f && Settings.Falloff < .99f)
	{
		Ring(Settings.Radius * (1.f - Settings.Falloff), FLinearColor::White, 1.f);
	}
}

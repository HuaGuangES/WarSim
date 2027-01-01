// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/Level.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "InputRouter.h"
#include "LevelEditorViewport.h"
#include "LevelUtils.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainLevel.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationView.h"
#include "Tools/EdModeInteractiveToolsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainEdMode)

/**
 * @file WSFTerrainEdMode.cpp
 * @brief 仅编辑当前关卡唯一地形 Actor 持有的数据，笔画和撤销都落在关卡内。
 */

const FEditorModeID UWSFTerrainEdMode::ModeId(TEXT("EM_WSFTerrain"));

UWSFTerrainEdMode::UWSFTerrainEdMode()
{
	Info = FEditorModeInfo(ModeId, NSLOCTEXT("WSFEditor", "TerrainMode", "WSF 地形编辑"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("LevelEditor.LandscapeMode")), true, 6500);
}

namespace WSFTerrainEditor
{
	/** 保持像素密度并取最近整数。先检查单边再相乘，防止中间值溢出。 */
	static bool ScaledImage(const TCHAR* Name, int32 W, int32 H, FIntPoint Before, FIntPoint After,
		FIntPoint& Out, FString& Error)
	{
		auto Extent = [](int32 Pixels, int32 OldCount, int32 NewCount)
		{
			return Pixels ? FMath::Max<int64>(1, (int64(Pixels) * NewCount + OldCount / 2) / OldCount) : int64(0);
		};
		if (Before.X <= 0 || Before.Y <= 0) { Error = TEXT("原场地尺寸无效。"); return false; }
		const int64 X = Extent(W, Before.X, After.X);
		const int64 Y = Extent(H, Before.Y, After.Y);
		if (X > 16384 || Y > 16384 || X * Y > 16777216)
		{
			Error = FString::Printf(TEXT("%s将放大至 %lld × %lld 像素，超过单边 16384 或总计 16777216 像素的上限。请减小格数或降低源图分辨率。"),
				Name, X, Y);
			return false;
		}
		Out = FIntPoint(int32(X), int32(Y));
		return true;
	}

	static bool ImageSizes(const FWSFTerrainLayers& Layers, FIntPoint Before, FIntPoint After,
		FIntPoint& Detail, FIntPoint& Mask, FString& Error)
	{
		return ScaledImage(TEXT("旧版高度细节"), Layers.DetailWidth, Layers.DetailHeight, Before, After, Detail, Error)
			&& ScaledImage(TEXT("权重图"), Layers.MaskWidth, Layers.MaskHeight, Before, After, Mask, Error);
	}
}

bool WSFTerrainEditor::CheckResize(const UWSFBattleFieldAsset& Asset, const FFieldSize& Size, FString& Error, FString* Summary)
{
	if (Summary) { Summary->Reset(); }
	if (!Size.Validate(Error)) { return false; }
	FIntPoint Detail, Mask;
	if (!ImageSizes(Asset.Layers, FIntPoint(Asset.Field.GridWidth, Asset.Field.GridHeight),
		FIntPoint(Size.Width, Size.Height), Detail, Mask, Error)) { return false; }
	const int32 Count = Asset.Vegetation.Layers.Num();
	const int64 Bytes = int64(Size.Width) * Size.Height * Count;
	if (Bytes > WSFVegetation::MaxDensityBytes)
	{
		Error = FString::Printf(TEXT("%d 层植被将占 %.2f MiB，超过 64 MiB 上限。请减小格数或移除不用的层。"),
			Count, Bytes / 1048576.);
		return false;
	}
	if (Summary)
	{
		if (Detail.X) { *Summary += FString::Printf(TEXT("\n旧版高度细节 %d × %d 像素"), Detail.X, Detail.Y); }
		if (Mask.X) { *Summary += FString::Printf(TEXT("\n权重图 %d × %d 像素"), Mask.X, Mask.Y); }
		if (Count) { *Summary += FString::Printf(TEXT("\n植被 %d 层，%.2f / 64 MiB"), Count, Bytes / 1048576.); }
	}
	return true;
}

bool WSFTerrainEditor::ResizeLayerImages(FWSFTerrainLayers& Layers, int32 OldWidth, int32 OldHeight,
	int32 Width, int32 Height, FString& Error)
{
	if (OldWidth <= 0 || OldHeight <= 0 || Width <= 0 || Height <= 0) { return false; }
	if (!Layers.HasImages() || (Width == OldWidth && Height == OldHeight)) { return true; }
	FIntPoint Detail, Mask;
	if (!ImageSizes(Layers, FIntPoint(OldWidth, OldHeight), FIntPoint(Width, Height), Detail, Mask, Error)) { return false; }
	const int32 DW = Detail.X, DH = Detail.Y, MW = Mask.X, MH = Mask.Y;
	auto Copy = [](auto& Data, int32 W, int32 H, int32 NewW, int32 NewH)
	{
		if (Data.IsEmpty() || (W == NewW && H == NewH)) { return; }
		auto Before = MoveTemp(Data);
		Data.SetNumZeroed(NewW * NewH);
		for (int32 Y = 0; Y < FMath::Min(H, NewH); ++Y)
		{
			FMemory::Memcpy(Data.GetData() + Y * NewW, Before.GetData() + Y * W,
				sizeof(Data[0]) * FMath::Min(W, NewW));
		}
	};
	Copy(Layers.DetailCm, Layers.DetailWidth, Layers.DetailHeight, int32(DW), int32(DH));
	Copy(Layers.Weights0, Layers.MaskWidth, Layers.MaskHeight, int32(MW), int32(MH));
	Copy(Layers.Weights1, Layers.MaskWidth, Layers.MaskHeight, int32(MW), int32(MH));
	Layers.DetailWidth = int32(DW);
	Layers.DetailHeight = int32(DH);
	Layers.MaskWidth = int32(MW);
	Layers.MaskHeight = int32(MH);
	return true;
}

bool WSFTerrainEditor::ResizeField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size, bool bTransaction)
{
	auto& Field = Asset.Field;
	FString Error;
	if (!CheckResize(Asset, Size, Error) || !Asset.ValidateField(Error)
		|| (Size.Width == Field.GridWidth && Size.Height == Field.GridHeight && Size.CellSize == Field.CellSize)
		|| (Field.Origin2D + FVector2f(Size.Width, Size.Height) * Size.CellSize).ContainsNaN())
	{
		return false;
	}

	// 格号是剧本水区等配置的引用依据。始终从 (0,0) 复制重叠矩形，
	// 宽度改变后每行的跨度不同，不能一次性拷贝整个数组的前缀。
	FWSFBattleField25D Updated;
	Updated.Initialize(Size.Width, Size.Height, Size.CellSize, Field.Origin2D);
	const int32 CopyRows = FMath::Min(Size.Height, Field.GridHeight);
	const int32 CopyColumns = FMath::Min(Size.Width, Field.GridWidth);
	for (int32 Y = 0; Y < CopyRows; ++Y)
	{
		for (int32 X = 0; X < CopyColumns; ++X)
		{
			Updated.GetCellMutable(X, Y) = Field.GetCell(X, Y);
		}
	}

	FWSFTerrainLayers Resized = Asset.Layers;
	if (!ResizeLayerImages(Resized, Field.GridWidth, Field.GridHeight, Size.Width, Size.Height, Error)) { return false; }
	// 权重图按原密度取整。像素和格心不一定仍对齐，边缘插值也会受裁剪影响。
	// 保留手动覆盖与旧地图未激活的格子，扩展出的空白区域沿用新格默认值。
	if (Resized.MaskWidth && (Size.Width != Field.GridWidth || Size.Height != Field.GridHeight))
	{
		Resized.BakeSurfaces(Updated, FIntRect(0, 0, CopyColumns, CopyRows), false, true);
	}
	// 与逻辑高程使用同一左下角。校验完所有层的预算才允许写入场地。
	auto Vegetation = Asset.Vegetation;
	if (!Vegetation.Resize(Field.GridWidth, Field.GridHeight, Size.Width, Size.Height)) { return false; }
	const FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "ResizeField", "调整战术场地尺寸"), bTransaction);
	if (bTransaction)
	{
		Asset.SetFlags(RF_Transactional);
		Asset.Modify();
	}
	Field = MoveTemp(Updated);
	Asset.Layers = MoveTemp(Resized);
	Asset.Vegetation = MoveTemp(Vegetation);
	if (bTransaction) { Asset.PostEditChange(); }
	return true;
}

void UWSFTerrainEdMode::Enter()
{
	Super::Enter();
	SetPanelTab(WSFTerrainEditor::EPanelTab::Config);
	bSuspended = GEditor->PlayWorld != nullptr;
	bResumeMCP = false;
	// UE 会把 Exit 延迟到下一帧，同帧切回还可能跳过 Enter。用管理器的即时事件界定会话，
	// 保证切走立刻失效、切回拿到新版本。基类 Exit 会移除本模式的全部激活回调。
	bManagesMCP = !IsRunningCommandlet() && GetModeManager() == &GLevelEditorModeTools();
	if (bManagesMCP)
	{
		GetModeManager()->OnEditorModeIDChanged().AddWeakLambda(this, [this](const FEditorModeID& Id, bool bActive)
		{
			if (Id != ModeId) { return; }
			if (!bActive) { WSFTerrainEditor::StopTerrainMCP(); }
			else if (!bSuspended && !bResumeMCP) { WSFTerrainEditor::StartTerrainMCP(); }
		});
	}
	RegisterInput();
	// BeginPIE 与 EndPIE 成对。更早的预检查可能被宿主取消，不能在此之前撤掉预览。
	FEditorDelegates::BeginPIE.AddUObject(this, &UWSFTerrainEdMode::BeforePlay);
	FEditorDelegates::EndPIE.AddUObject(this, &UWSFTerrainEdMode::AfterPlay);
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UWSFTerrainEdMode::OnPropertyChanged);
	UPackage::PackageDirtyStateChangedEvent.AddWeakLambda(this, [this](UPackage*) { CachedLevelDirty.Reset(); });
	WSFTerrainEditor::OnMCPFieldEdited().AddUObject(this, &UWSFTerrainEdMode::OnMCPFieldEdited);
	GEngine->OnLevelActorAdded().AddUObject(this, &UWSFTerrainEdMode::OnTerrainActorChanged);
	GEngine->OnLevelActorDeleted().AddUObject(this, &UWSFTerrainEdMode::OnTerrainActorChanged);

	// 不依赖内容浏览器和大纲的历史选择，切换模式也保留用户当前镜头。
	FWorldDelegates::PreLevelRemovedFromWorld.AddUObject(this, &UWSFTerrainEdMode::BeforeLevelRemoved);
	FWorldDelegates::OnWorldCleanup.AddUObject(this, &UWSFTerrainEdMode::OnWorldCleanup);
	RefreshLevelTerrain();
}

void UWSFTerrainEdMode::Exit()
{
	if (bManagesMCP) { WSFTerrainEditor::StopTerrainMCP(); }
	bManagesMCP = false;
	bResumeMCP = false;
	FWorldDelegates::PreLevelRemovedFromWorld.RemoveAll(this);
	FWorldDelegates::OnWorldCleanup.RemoveAll(this);
	GEngine->OnLevelActorAdded().RemoveAll(this);
	GEngine->OnLevelActorDeleted().RemoveAll(this);
	WSFTerrainEditor::OnMCPFieldEdited().RemoveAll(this);
	if (UEditorInteractiveToolsContext* Context = GetInteractiveToolsContext())
	{
		Context->OnRender.RemoveAll(this);
		Context->OnDrawHUD.RemoveAll(this);
		if (Context->InputRouter)
		{
			Context->InputRouter->DeregisterSource(this);
		}
	}
	FEditorDelegates::BeginPIE.RemoveAll(this);
	FEditorDelegates::EndPIE.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	UPackage::PackageDirtyStateChangedEvent.RemoveAll(this);
	EndStroke();
	SetLevelTerrain(nullptr, nullptr);
	Behaviors = nullptr;
	bNeedsRefresh = false;
	bBindingChanged = false;
	FocusAfterRefresh.Reset();
	Status.Reset();
	Super::Exit();
}

void UWSFTerrainEdMode::BeforePlay(bool)
{
	bSuspended = true;
	bResumeMCP = false;
	if (bManagesMCP) { WSFTerrainEditor::StopTerrainMCP(); }
	GetInteractiveToolsContext()->InputRouter->ForceTerminateSource(this);
	EndStroke();
	DropPreview();
}

bool UWSFTerrainEdMode::IsSelectionDisallowed(AActor* Actor, bool bSelect) const
{
	return bSelect && IsEditingDisallowed(Actor);
}

bool UWSFTerrainEdMode::IsEditingDisallowed(AActor* Actor) const
{
	return Actor && Actor == Preview.Get();
}

void UWSFTerrainEdMode::AfterPlay(bool)
{
	bSuspended = false;
	bResumeMCP = bManagesMCP;
	bNeedsRefresh = true;
}

void UWSFTerrainEdMode::PostUndo()
{
	bBindingChanged = true;
}

void UWSFTerrainEdMode::BeforeLevelRemoved(ULevel* Level, UWorld* World)
{
	// 关卡卸载时主动释放内嵌数据和地表引用，避免持有上一张地图直至下一帧。
	if (BoundLevel.IsValid() && (Level == BoundLevel.Get() || (!Level && BoundLevel->OwningWorld == World)))
	{
		if (Transaction) { GetInteractiveToolsContext()->InputRouter->ForceTerminateSource(this); }
		EndStroke();
		SetLevelTerrain(nullptr, nullptr);
		bBindingChanged = true;
	}
}

void UWSFTerrainEdMode::OnWorldCleanup(UWorld* World, bool, bool)
{
	BeforeLevelRemoved(nullptr, World);
}

void UWSFTerrainEdMode::OnTerrainActorChanged(AActor* Actor)
{
	if (Actor && Actor->IsA<AWSFTerrainActor>() && !Actor->HasAnyFlags(RF_Transient)
		&& Actor->GetLevel() == BoundLevel.Get())
	{
		bBindingChanged = true;
	}
}

void UWSFTerrainEdMode::OnPropertyChanged(UObject* Object, FPropertyChangedEvent&)
{
	if (Object && Object->IsA<AWSFTerrainActor>())
	{
		OnTerrainActorChanged(CastChecked<AActor>(Object));
		return;
	}
	const auto* Plants = Target ? Target->Vegetation.Library.Get() : nullptr;
	if (Plants && (Object == Plants || Plants->Types.Contains(Object))) { bNeedsRefresh = true; }
	if (Target && (Object == Target || Object == Target->PaletteLibrary || Profiles.Contains(Object)
		|| (Target->PaletteLibrary && Target->PaletteLibrary->Entries.ContainsByPredicate(
			[Object](const FWSFTerrainEntry& Entry)
			{
				return Entry.Style.Get() == Object || (IsValid(Entry.Style) && Entry.Style->NormalMap.Get() == Object);
			}))))
	{
		bNeedsRefresh = true;
	}
}

void UWSFTerrainEdMode::OnMCPFieldEdited(UWSFBattleFieldAsset* Asset)
{
	if (!IsValid(Asset) || Transaction || bSuspended || !GEditor || GEditor->PlayWorld
		|| !GetModeManager() || GetModeManager()->GetActiveScriptableMode(ModeId) != this)
	{
		return;
	}
	auto* Terrain = Asset->GetTypedOuter<AWSFTerrainActor>();
	if (!IsValid(Terrain) || Terrain->GetLevel() != WSFTerrainEditor::CurrentTerrainLevel()
		|| Terrain->FieldAsset != Asset || !Terrain->OwnsField()) { return; }

	// MCP 新建时只聚焦一次。连续笔画和属性通知合并至下一帧，保留镜头与笔刷。
	if (Target != Asset) { FocusAfterRefresh = Asset; }
	bNeedsRefresh = true;
}

void UWSFTerrainEdMode::ModeTick(float DeltaTime)
{
	Super::ModeTick(DeltaTime);
	if (bSuspended || GEditor->PlayWorld) { return; }
	if (bResumeMCP)
	{
		bResumeMCP = false;
		if (GetModeManager()->GetActiveScriptableMode(ModeId) == this) { WSFTerrainEditor::StartTerrainMCP(); }
	}
	auto* Level = WSFTerrainEditor::CurrentTerrainLevel();
	const auto* Terrain = Placement.Get();
	const bool bRebind = bBindingChanged || BoundLevel.IsStale() || BoundLevel.Get() != Level
		|| Placement.IsStale() || (Terrain && (Terrain->GetLevel() != Level
			|| (Terrain->OwnsField() ? Terrain->FieldAsset.Get() : nullptr) != Target))
		|| bLevelLocked != (Level && FLevelUtils::IsLevelLocked(Level))
		|| bTerrainHidden != ((Level && !Level->bIsVisible) || (Terrain && Terrain->IsHiddenEd()));
	if (Transaction)
	{
		if (!bRebind) { return; }
		// 捕获期间关卡切换、锁定或删除地形，先在原目标收笔，绝不把拖动延续到新的关卡。
		GetInteractiveToolsContext()->InputRouter->ForceTerminateSource(this);
		EndStroke();
	}
	if (bRebind || bNeedsRefresh || Preview.IsStale())
	{
		RefreshLevelTerrain();
	}
	if (!IsReady()) { return; }
	if (RenderedSolo != SoloType())
	{
		RefreshVegetation();
		GEditor->RedrawLevelEditingViewports();
	}
	FVector Eye;
	FWSFTerrainView View;
	if (FWSFTerrainView::ReadWorld(GetWorld(), Eye, View))
	{
		Preview->UpdatePreviewView(Target->Field, Profiles, Eye, View);
	}
}

void UWSFTerrainEdMode::SetSurfacePreview(WSFTerrainEditor::ESurfacePreview Value)
{
	if (Transaction || SurfacePreview == Value) { return; }
	const bool bWasLogic = ShowsLogicOnly();
	SurfacePreview = Value;
	// 代价图只需重绘叠加层，不对材质和分块执行全量刷新。
	if (bWasLogic != ShowsLogicOnly()) { bNeedsRefresh = true; }
	InspectLayer = 0;
	ClearBrushNotice();
	GEditor->RedrawLevelEditingViewports();
}

void UWSFTerrainEdMode::SetSurfacePaint(WSFTerrainBrush::ESurfacePaint Value)
{
	if (Transaction || Brush.SurfacePaint == Value) { return; }
	Brush.SurfacePaint = Value;
	bPickSurface = false;
	// 例外操作默认显示真实生效的地表，避免权重铺满后看不见覆盖结果。
	ShowLogicOnly(Value != WSFTerrainBrush::ESurfacePaint::Auto);
}

void UWSFTerrainEdMode::SetPanelTab(WSFTerrainEditor::EPanelTab Tab)
{
	using WSFTerrainEditor::EPanelTab;
	// 一次拖动只能属于一种工具。不能通过键盘切页中断正在捕获的笔画或另开事务。
	if (Transaction || PanelTab == Tab) { return; }
	if (PanelTab == EPanelTab::Sculpt) { LastSculptTool = Brush.Tool; }
	if (PanelTab == EPanelTab::Paint)
	{
		// 离开绘制页时收回特殊写入权限，再次进入应优先提供自动笔刷。
		SetSurfacePaint(WSFTerrainBrush::ESurfacePaint::Auto);
		if (SurfacePreview == WSFTerrainEditor::ESurfacePreview::Cost) { ShowLogicOnly(false); }
	}
	InspectLayer = 0;
	bPickSurface = false;
	ClearBrushNotice();
	PanelTab = Tab;
	if (Tab == EPanelTab::Paint) { Brush.Tool = WSFTerrainBrush::ETool::Paint; }
	else if (Tab == EPanelTab::Vegetation) { Brush.Tool = WSFTerrainBrush::ETool::Vegetation; }
	else { Brush.Tool = LastSculptTool; }
	// 清除旧页的悬停圈。等鼠标再次进入地形再显示，不触发地形网格重建。
	bOverField = false;
	GEditor->RedrawLevelEditingViewports();
}

void UWSFTerrainEdMode::SetLevelTerrain(ULevel* Level, AWSFTerrainActor* Terrain)
{
	auto* Asset = Terrain && Terrain->OwnsField() ? Terrain->FieldAsset.Get() : nullptr;
	if (BoundLevel.Get() == Level && Placement.Get() == Terrain && Target == Asset
		&& !BoundLevel.IsStale() && !Placement.IsStale()) { return; }
	DropPreview();
	BoundLevel = Level;
	CachedLevelDirty.Reset();
	Placement = Terrain;
	Target = Asset;
	bEditable = false;
	bPickSurface = false;
	bSoloVegetation = false;
	RenderedSolo = NAME_None;
	FailedSaves.Reset();
	Dependencies.Reset();
	Profiles.Reset();
	Colors.Reset();
	InspectLayer = 0;
	LockedPlants.Reset();
	LockedSurfaces.Reset();
	SurfacePreview = WSFTerrainEditor::ESurfacePreview::Appearance;
	Brush.SurfacePaint = WSFTerrainBrush::ESurfacePaint::Auto;
	Brush.PaletteIndex = 0;
	Brush.VegetationId = NAME_None;
	Brush.VegetationId = GetVegetationId();
}

AWSFTerrainActor* UWSFTerrainEdMode::GetLevelTerrain() const
{
	auto* Terrain = Placement.Get();
	return Terrain && !bBindingChanged && !bSuspended && GEditor && !GEditor->PlayWorld && BoundLevel.IsValid()
		&& Terrain->GetLevel() == BoundLevel.Get() && BoundLevel.Get() == WSFTerrainEditor::CurrentTerrainLevel()
		&& !Terrain->IsActorBeingDestroyed() ? Terrain : nullptr;
}

bool UWSFTerrainEdMode::CanInitializeTerrain() const
{
	return !bSuspended && GEditor && !GEditor->PlayWorld && !bBindingChanged && !Transaction && Status.IsEmpty()
		&& BoundLevel.IsValid() && BoundLevel->bIsVisible
		&& BoundLevel.Get() == WSFTerrainEditor::CurrentTerrainLevel() && !FLevelUtils::IsLevelLocked(BoundLevel.Get())
		&& (Placement.IsExplicitlyNull() || (GetLevelTerrain() && !Placement->FieldAsset));
}

bool UWSFTerrainEdMode::CanMigrateTerrain() const
{
	const auto* Terrain = GetLevelTerrain();
	return Terrain && !Transaction && IsValid(Terrain->FieldAsset) && !Terrain->OwnsField()
		&& BoundLevel->bIsVisible && !Terrain->IsHiddenEd()
		&& !FLevelUtils::IsLevelLocked(Terrain->GetLevel());
}

UWSFBattleFieldAsset* UWSFTerrainEdMode::GetField() const
{
	const auto* Terrain = GetLevelTerrain();
	return bEditable && Terrain && IsValid(Target) && Terrain->FieldAsset == Target && Terrain->OwnsField()
		&& BoundLevel->bIsVisible && !Terrain->IsHiddenEd()
		&& (!Transaction || !FLevelUtils::IsLevelLocked(Terrain->GetLevel())) ? Target.Get() : nullptr;
}

bool UWSFTerrainEdMode::CanCommitField(const UWSFBattleFieldAsset* Source)
{
	if (!Source || Transaction || Source != GetField()) { return false; }
	FString Error;
	if (WSFTerrainEditor::CanEditLevelTerrain(GetLevelTerrain(), Error)) { return true; }
	bBindingChanged = true;
	return false;
}

bool UWSFTerrainEdMode::IsReady() const
{
	return !bNeedsRefresh && Preview.IsValid() && GetField() && Target->Field.IsValidGrid();
}

void UWSFTerrainEdMode::DropPreview()
{
	bOverField = false;
	if (Preview.IsValid()) { Preview->SetLogicalSurfacePreview(false); }
	if (Placement.IsValid()) { Placement->SetEditorPreviewState(false, false); }
	Preview.Reset();
}

void UWSFTerrainEdMode::RefreshLevelTerrain()
{
	if (Transaction || bSuspended || !GEditor || GEditor->PlayWorld) { return; }
	const auto Focus = FocusAfterRefresh;
	FocusAfterRefresh.Reset();
	bBindingChanged = false;
	bNeedsRefresh = false;
	bOverField = false;
	Status.Reset();
	auto* Level = WSFTerrainEditor::CurrentTerrainLevel();
	auto* Terrain = WSFTerrainEditor::FindLevelTerrain(Level, Status);
	SetLevelTerrain(Level, Terrain);
	bLevelLocked = Level && FLevelUtils::IsLevelLocked(Level);
	bTerrainHidden = (Level && !Level->bIsVisible) || (Terrain && Terrain->IsHiddenEd());
	if (Status.IsEmpty() && bLevelLocked) { Status = TEXT("当前关卡已锁定，解锁后可编辑地形。"); }
	if (Status.IsEmpty() && bTerrainHidden) { Status = TEXT("请先在编辑器中显示当前关卡和地形。"); }
	bEditable = Terrain && IsValid(Target) && Status.IsEmpty() && WSFTerrainEditor::CanEditLevelTerrain(Terrain, Status);
	RefreshDependencies();
	UWorld* World = GetWorld();
	if (!bEditable || !World || World->WorldType != EWorldType::Editor || Terrain->GetWorld() != World
		|| !Target->ValidateField(Status) || !Target->ResolveSurfaces(Profiles, Colors, Status))
	{
		DropPreview();
		return;
	}

	const auto& Field = Target->Field;
	// 动态网格还会增加半格边和自适应细分。先检查容量，避免把误填的超大场地直接提交给渲染线程。
	if (!AWSFDynamicBattleTerrainActor::CanPreviewField(Field))
	{
		Status = TEXT("基础网格已超过 300 万个三角形的预览上限，请使用较小的场地");
		DropPreview();
		return;
	}
	Brush.PaletteIndex = FMath::Clamp(Brush.PaletteIndex, 0, Target->Palette.Num() - 1);
	Brush.Radius = FMath::Clamp(Brush.Radius, Field.CellSize, Field.CellSize * WSFTerrainBrush::MaxRadiusCells);
	// 网格始终由当前关卡 Actor 管理。切图、退出和撤销均不创建独立预览。
	Terrain->SetEditorPreviewState(true, false);
	Preview = Terrain->GetTerrainRenderer();
	if (!Preview.IsValid())
	{
		DropPreview();
		Status = TEXT("当前关卡无法显示地形。");
		return;
	}
	Preview->SetLogicalSurfacePreview(ShowsLogicOnly());
	Preview->SetGroundAppearance(ShowsLogicOnly() ? nullptr : Target->ResolveGroundMaterial(), Colors);
	Preview->SetGroundNormals(ShowsLogicOnly() ? TArray<TObjectPtr<UTexture2D>>{} : Target->ResolveGroundNormals());
	if (ShowsLogicOnly()) { Preview->SetTerrainLayers({}); }
	else { Preview->SetTerrainLayers(Target->Layers); }
	FVector Eye;
	FWSFTerrainView View;
	if (FWSFTerrainView::ReadWorld(World, Eye, View))
	{
		Preview->UpdatePreviewView(Field, Profiles, Eye, View);
	}
	Preview->PreviewField(Field, Profiles);
	RefreshVegetation();
	if (Focus.Get() == Target) { FocusField(); }
	GEditor->RedrawLevelEditingViewports();
}

FName UWSFTerrainEdMode::SoloType() const
{
	return bSoloVegetation && PanelTab == WSFTerrainEditor::EPanelTab::Vegetation ? GetVegetationId() : NAME_None;
}

void UWSFTerrainEdMode::RefreshVegetation(const FIntRect* Dirty)
{
	if (IsValid(Target) && Preview.IsValid())
	{
		const FName Current = SoloType();
		if (Current != RenderedSolo) { Dirty = nullptr; }
		RenderedSolo = Current;
		if (Current.IsNone()) { WSFVegetationView::Refresh(*Preview, *Target, Dirty, false, ShowsLogicOnly()); }
		else { WSFVegetationView::RefreshType(*Preview, *Target, Current, Dirty, ShowsLogicOnly()); }
	}
}

void UWSFTerrainEdMode::FocusField()
{
	auto* Client = GCurrentLevelEditingViewportClient;
	if (IsReady() && Client && Client->GetWorld() == GetWorld())
	{
		if (Client->IsPerspective())
		{
			Client->SetViewRotation(FRotator(-52, -90, 0));
		}
		Client->FocusViewportOnBox(Preview->GetComponentsBoundingBox(true), true);
	}
}

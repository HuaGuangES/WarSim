// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "EditorModeManager.h"
#include "Engine/Selection.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "IContentBrowserSingleton.h"
#include "InputRouter.h"
#include "LevelEditorViewport.h"
#include "Styling/AppStyle.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainService.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationView.h"
#include "Tools/EdModeInteractiveToolsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainEdMode)

/**
 * @file WSFTerrainEdMode.cpp
 * @brief 场地资产管理笔画与撤销。关卡已有实例时就地编辑，否则显示不写入地图的临时预览。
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
		return ScaledImage(TEXT("细节图"), Layers.DetailWidth, Layers.DetailHeight, Before, After, Detail, Error)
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
		if (Detail.X) { *Summary += FString::Printf(TEXT("\n细节图 %d × %d 像素"), Detail.X, Detail.Y); }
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
	RegisterInput();
	// BeginPIE 与 EndPIE 成对。更早的预检查可能被宿主取消，不能在此之前撤掉预览。
	FEditorDelegates::BeginPIE.AddUObject(this, &UWSFTerrainEdMode::BeforePlay);
	FEditorDelegates::EndPIE.AddUObject(this, &UWSFTerrainEdMode::AfterPlay);
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UWSFTerrainEdMode::OnPropertyChanged);
	WSFTerrainEditor::OnMCPFieldEdited().AddUObject(this, &UWSFTerrainEdMode::FollowMCPField);
	GEngine->OnLevelActorAdded().AddUObject(this, &UWSFTerrainEdMode::OnTerrainActorChanged);
	GEngine->OnLevelActorDeleted().AddUObject(this, &UWSFTerrainEdMode::OnTerrainActorChanged);

	// 大纲中明确选择的地形优先于内容浏览器保留的历史选中项。
	if (auto* Terrain = SelectedTerrain())
	{
		SetField(Terrain->FieldAsset);
		FocusField();
		return;
	}
	TArray<FAssetData> Assets;
	FModuleManager::LoadModuleChecked<FContentBrowserModule>("ContentBrowser").Get().GetSelectedAssets(Assets);
	if (Assets.Num() == 1 && Assets[0].IsInstanceOf<UWSFBattleFieldAsset>())
	{
		SetField(Cast<UWSFBattleFieldAsset>(Assets[0].GetAsset()));
		FocusField();
	}
}

void UWSFTerrainEdMode::Exit()
{
	GEngine->OnLevelActorAdded().RemoveAll(this);
	GEngine->OnLevelActorDeleted().RemoveAll(this);
	WSFTerrainEditor::OnMCPFieldEdited().RemoveAll(this);
	if (UEditorInteractiveToolsContext* Context = GetInteractiveToolsContext())
	{
		Context->OnRender.RemoveAll(this);
		if (Context->InputRouter)
		{
			Context->InputRouter->DeregisterSource(this);
		}
	}
	FEditorDelegates::BeginPIE.RemoveAll(this);
	FEditorDelegates::EndPIE.RemoveAll(this);
	FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
	EndStroke();
	DropPreview();
	Behaviors = nullptr;
	Target = nullptr;
	Profiles.Reset();
	Colors.Reset();
	bLockMCPField = false;
	bSoloVegetation = false;
	bPickSurface = false;
	RenderedSolo = NAME_None;
	Dependencies.Reset();
	FailedSaves.Reset();
	PreviousMCPField.Reset();
	MCPNotice.Reset();
	InspectLayer = 0;
	LockedPlants.Reset();
	LockedSurfaces.Reset();
	bSelectionChanged = false;
	bNeedsRefresh = false;
	Status.Reset();
	Super::Exit();
}

void UWSFTerrainEdMode::BeforePlay(bool)
{
	bSuspended = true;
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
	bNeedsRefresh = true;
}

void UWSFTerrainEdMode::PostUndo()
{
	bNeedsRefresh = true;
}

AWSFTerrainActor* UWSFTerrainEdMode::SelectedTerrain() const
{
	USelection* Selection = GEditor ? GEditor->GetSelectedActors() : nullptr;
	auto* Terrain = Selection && Selection->Num() == 1 ? Cast<AWSFTerrainActor>(Selection->GetSelectedObject(0)) : nullptr;
	return IsValid(Terrain) && Terrain->GetWorld() == GetWorld() && !Terrain->HasAnyFlags(RF_Transient) ? Terrain : nullptr;
}

void UWSFTerrainEdMode::ActorSelectionChangeNotify()
{
	// 大纲选择和原生放置可能发生在事务内部，等选择稳定后再接管预览。
	bSelectionChanged = true;
}

void UWSFTerrainEdMode::OnTerrainActorChanged(AActor* Actor)
{
	if (Actor && Actor->IsA<AWSFTerrainActor>() && !Actor->HasAnyFlags(RF_Transient) && Actor->GetWorld() == GetWorld())
	{
		bNeedsRefresh = true;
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
			[Object](const FWSFTerrainEntry& Entry) { return Entry.Style.Get() == Object; }))))
	{
		bNeedsRefresh = true;
	}
}

void UWSFTerrainEdMode::FollowMCPField(UWSFBattleFieldAsset* Asset)
{
	// 队列本身在手工事务期间暂停。这里再保护模式切换和 PIE 边界，不能为跟随而提前收笔。
	if (!IsValid(Asset) || Transaction || bSuspended || !GEditor || GEditor->PlayWorld
		|| !GetModeManager() || GetModeManager()->GetActiveScriptableMode(ModeId) != this)
	{
		return;
	}
	if (Asset != Target)
	{
		if (bLockMCPField && IsValid(Target))
		{
			MCPNotice = FString::Printf(TEXT("MCP 已更新 %s，仍在编辑 %s。"), *Asset->GetName(), *Target->GetName());
			return;
		}
		// 仅在切换场地时重新取景，不保存或重载之前的资产。
		const TWeakObjectPtr<UWSFBattleFieldAsset> Previous = Target.Get();
		SetField(Asset);
		PreviousMCPField = Previous;
		MCPNotice = Previous.IsValid()
			? FString::Printf(TEXT("MCP 切图   %s → %s，请核对图层后落笔。"), *Previous->GetName(), *Asset->GetName())
			: FString::Printf(TEXT("MCP 已打开 %s。"), *Asset->GetName());
		FocusField();
		return;
	}

	// 同图连续命令与属性回调合并到下一帧刷新，保留用户的视角、笔刷和逻辑预览设置。
	bNeedsRefresh = true;
}

void UWSFTerrainEdMode::ReturnFromMCP()
{
	if (CanReturnFromMCP() && !bSuspended && GEditor && !GEditor->PlayWorld)
	{
		SetField(PreviousMCPField.Get());
		bLockMCPField = true;
		FocusField();
	}
}

void UWSFTerrainEdMode::ModeTick(float DeltaTime)
{
	Super::ModeTick(DeltaTime);
	if (bSuspended || GEditor->PlayWorld || Transaction) { return; }
	if (bSelectionChanged)
	{
		bSelectionChanged = false;
		if (auto* Terrain = SelectedTerrain(); Terrain && (Terrain != Placement.Get() || Terrain->FieldAsset != Target))
		{
			SetField(Terrain->FieldAsset);
		}
	}
	// 删除实例或换关卡时，不应留下一个外观相同的独立预览。详情面板改绑时同步当前资产。
	if (Placement.IsStale() || (Placement.IsValid() && Placement->GetWorld() != GetWorld()))
	{
		SetField(nullptr);
	}
	else if (Placement.IsValid() && Placement->FieldAsset != Target)
	{
		SetField(Placement->FieldAsset);
	}
	if (!IsValid(Target))
	{
		if (Preview.IsValid())
		{
			SetField(nullptr);
		}
		return;
	}
	if (bNeedsRefresh || Preview.IsStale() || (Preview.IsValid() && Preview->GetWorld() != GetWorld()))
	{
		Refresh();
	}
	if (IsReady() && RenderedSolo != SoloType())
	{
		RefreshVegetation();
		GEditor->RedrawLevelEditingViewports();
	}
	if (IsReady() && GCurrentLevelEditingViewportClient
		&& GCurrentLevelEditingViewportClient->GetWorld() == GetWorld())
	{
		Preview->UpdatePreviewView(Target->Field, Profiles, GCurrentLevelEditingViewportClient->GetViewLocation());
	}
}

void UWSFTerrainEdMode::SetPanelTab(WSFTerrainEditor::EPanelTab Tab)
{
	using WSFTerrainEditor::EPanelTab;
	// 一次拖动只能属于一种工具。不能通过键盘切页中断正在捕获的笔画或另开事务。
	if (Transaction || PanelTab == Tab) { return; }
	if (PanelTab == EPanelTab::Sculpt) { LastSculptTool = Brush.Tool; }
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

void UWSFTerrainEdMode::SetField(UWSFBattleFieldAsset* Asset)
{
	EndStroke();
	bSelectionChanged = false;
	bPickSurface = false;
	if (Target != Asset)
	{
		bSoloVegetation = false;
		RenderedSolo = NAME_None;
		PreviousMCPField.Reset();
		MCPNotice.Reset();
		FailedSaves.Reset();
		if (!Asset) { bLockMCPField = false; }
		InspectLayer = 0;
		LockedPlants.Reset();
		LockedSurfaces.Reset();
	}
	Target = Asset;
	bLogicOnly = false;
	bNeedsRefresh = false;
	Brush.PaletteIndex = 0;
	Brush.VegetationId = NAME_None;
	Brush.VegetationId = GetVegetationId();
	Refresh();
}

bool UWSFTerrainEdMode::IsReady() const
{
	return IsValid(Target) && Preview.IsValid() && !bSuspended && !bNeedsRefresh
		&& !GEditor->PlayWorld && Target->Field.IsValidGrid();
}

void UWSFTerrainEdMode::DropPreview()
{
	bOverField = false;
	if (Placement.IsValid())
	{
		Placement->SetEditorPreviewState(false, false);
	}
	else if (Placement.IsExplicitlyNull() && Preview.IsValid())
	{
		Preview->Destroy(false, false);
	}
	for (const auto& Other : SuppressedTerrains)
	{
		if (Other.IsValid()) { Other->SetEditorPreviewState(false, false); }
	}
	SuppressedTerrains.Reset();
	Placement.Reset();
	Preview.Reset();
}

void UWSFTerrainEdMode::Refresh()
{
	bNeedsRefresh = false;
	Status.Reset();
	RefreshDependencies();
	bOverField = false;
	UWorld* World = GetWorld();
	if (bSuspended || !World || World->WorldType != EWorldType::Editor || !IsValid(Target)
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
	// 一个世界共用一套战术坐标。优先借用选中实例，其余场地只在编辑期间暂时隐藏。
	AWSFTerrainActor* Match = SelectedTerrain();
	if (Match && Match->FieldAsset != Target) { Match = nullptr; }
	TArray<AWSFTerrainActor*> Instances;
	for (TActorIterator<AWSFTerrainActor> It(World); It; ++It)
	{
		if (It->HasAnyFlags(RF_Transient) || It->IsActorBeingDestroyed()) { continue; }
		Instances.Add(*It);
		if (!Match && It->FieldAsset == Target) { Match = *It; }
	}
	if (Placement.Get() != Match || Placement.IsStale() || (Preview.IsValid() && Preview->GetWorld() != World))
	{
		DropPreview();
	}
	for (auto* Other : Instances)
	{
		if (Other != Match)
		{
			Other->SetEditorPreviewState(false, true);
			SuppressedTerrains.AddUnique(Other);
		}
	}
	if (Match)
	{
		Placement = Match;
		Match->SetEditorPreviewState(true, false);
		Preview = Match->GetTerrainRenderer();
		if (!Preview.IsValid())
		{
			DropPreview();
			Status = TEXT("当前关卡无法显示已放置的地形");
			return;
		}
	}
	else if (!Preview.IsValid())
	{
		FActorSpawnParameters Params;
		Params.OverrideLevel = World->PersistentLevel;
		Params.ObjectFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;
		Params.bTemporaryEditorActor = true;
		Params.bHideFromSceneOutliner = true;
		Params.bCreateActorPackage = false;
		Preview = World->SpawnActor<AWSFDynamicBattleTerrainActor>(Params);
		if (!Preview.IsValid())
		{
			DropPreview();
			Status = TEXT("当前关卡无法创建地形预览");
			return;
		}
		Preview->bIsEditorOnlyActor = true;
	}
	Preview->SetGroundAppearance(bLogicOnly ? nullptr : Target->ResolveGroundMaterial(), Colors);
	if (bLogicOnly) { Preview->SetTerrainLayers({}); }
	else if (!Target->Layers.bChunked && !Target->Layers.HasImages())
	{
		// 空白场地直接建立可局部涂绘的编辑网格。仅对编辑器的显示副本启用分块，
		// 不修改场地的运行时设置，也不提前创建任何权重图或占用撤销空间。
		FWSFTerrainLayers Editable = Target->Layers;
		Editable.bChunked = true;
		Preview->SetTerrainLayers(Editable);
	}
	else { Preview->SetTerrainLayers(Target->Layers); }
	if (GCurrentLevelEditingViewportClient && GCurrentLevelEditingViewportClient->GetWorld() == World)
	{
		Preview->UpdatePreviewView(Field, Profiles, GCurrentLevelEditingViewportClient->GetViewLocation());
	}
	Preview->PreviewField(Field, Profiles);
	RefreshVegetation();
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
		if (Current.IsNone()) { WSFVegetationView::Refresh(*Preview, *Target, Dirty, false, bLogicOnly); }
		else { WSFVegetationView::RefreshType(*Preview, *Target, Current, Dirty, bLogicOnly); }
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

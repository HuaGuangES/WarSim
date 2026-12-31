// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainActor.h"

#include "Battle/WSFBattleScenario.h"
#include "Camera/PlayerCameraManager.h"
#include "Campaign/WSFCampaignScenario.h"
#include "Components/SceneComponent.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainTakeover.h"
#include "Terrain/WSFVegetationView.h"

#if WITH_EDITOR
#include "Misc/TransactionObjectEvent.h"
#endif

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainActor)

namespace WSFTerrainTakeover
{
	/** 仅在关卡加载和战局切换时查询。战术剧本可沿用静态场地，战略遭遇始终生成动态地面。 */
	static bool IsActive(UWorld& World, const AWSFTerrainActor* Candidate)
	{
		for (TActorIterator<AWSFBattleScenario> It(&World); It; ++It)
		{
			if (It->HasDynamicTerrain()) { return true; }
		}
		for (TActorIterator<AWSFCampaignScenario> It(&World); It; ++It)
		{
			if (It->HasDynamicTerrain()) { return true; }
			// 城建预览也占用世界坐标。只有这座城生成的临时地面可以继续显示。
			if (It->GetCitySurface() && It->GetCitySurface() != Candidate) { return true; }
		}
		return false;
	}

	void Refresh(UWorld* World)
	{
		if (!World || World->bIsTearingDown) { return; }
		// 恢复时重新遍历，兼顾战中载入或卸载的子关卡。摆放对象始终保留自己的场地资产。
		for (TActorIterator<AWSFTerrainActor> It(World); It; ++It)
		{
			It->SetBattleActive(IsActive(*World, *It));
		}
	}
}

AWSFTerrainActor::AWSFTerrainActor()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = false;
	PrimaryActorTick.TickGroup = TG_PostUpdateWork;
	SetRootComponent(CreateDefaultSubobject<USceneComponent>(TEXT("TerrainRoot")));
	// 格心、导航和部署点均使用场地内的世界坐标，不能叠加拖放落点或父级变换。
	RootComponent->SetAbsolute(true, true, true);
#if WITH_EDITOR
	SetLockLocation(true);
	SetIsSpatiallyLoaded(false);
#endif
}

void AWSFTerrainActor::AlignToField()
{
	if (RootComponent && !GetActorTransform().Equals(FTransform::Identity))
	{
		SetActorTransform(FTransform::Identity);
	}
}

void AWSFTerrainActor::SetFieldAsset(UWSFBattleFieldAsset* Asset)
{
	FieldAsset = Asset;
	RefreshTerrain();
}

AWSFDynamicBattleTerrainActor* AWSFTerrainActor::GetTerrainRenderer() const
{
	return Renderer.Get();
}

FBox AWSFTerrainActor::GetComponentsBoundingBox(bool bNonColliding, bool bIncludeFromChildActors) const
{
	if (const auto* Ground = Renderer.Get())
	{
		// 静态地面不建拾取碰撞。大纲的聚焦操作也应覆盖整个可见网格。
		return Ground->GetComponentsBoundingBox(true);
	}
	return Super::GetComponentsBoundingBox(bNonColliding, bIncludeFromChildActors);
}

void AWSFTerrainActor::RefreshTerrain()
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || IsActorBeingDestroyed() || IsTemplate()
		|| (World->WorldType != EWorldType::Editor && !World->IsGameWorld())
		|| (World->IsGameWorld() && !HasActorBegunPlay() && !IsActorBeginningPlay())
		|| bBattleActive || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

#if WITH_EDITOR
	bRefreshPending = false;
#endif
	AlignToField();
	FString Error;
	TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
	TArray<FLinearColor> Colors;
	if (!IsValid(FieldAsset) || !FieldAsset->ValidateField(Error)
		|| !AWSFDynamicBattleTerrainActor::CanPreviewField(FieldAsset->Field)
		|| !FieldAsset->ResolveSurfaces(Profiles, Colors, Error))
	{
		ReleaseTerrain();
		return;
	}

	auto* Ground = EnsureRenderer(*World);
	if (!Ground) { return; }
	Ground->SetGroundAppearance(FieldAsset->ResolveGroundMaterial(), Colors);
	Ground->SetTerrainLayers(FieldAsset->Layers);
	Ground->OptionalTerrainPalette = MoveTemp(Profiles);
	if (World->IsGameWorld())
	{
		// 建城、切回关卡和恢复存档都可能在远离世界原点的位置生成地面。
		// 先写入当前镜头，避免首帧按原点建图后立刻重建同一批区块。
		const auto& Settings = FieldAsset->Layers;
		const bool bFollow = Settings.RenderScale > 1 && (Settings.bChunked || Settings.HasImages());
		SetActorTickEnabled(bFollow);
		if (bFollow) { UpdateGameView(*Ground); }
	}
	Ground->PreviewField(FieldAsset->Field, Ground->OptionalTerrainPalette);
	WSFVegetationView::Refresh(*Ground, *FieldAsset);
	Ground->SetActorHiddenInGame(IsHidden());
#if WITH_EDITOR
	if (World->WorldType == EWorldType::Editor)
	{
		Ground->SetIsTemporarilyHiddenInEditor(IsHiddenEd() || bSuppressedByMode);
	}
#endif
}

AWSFDynamicBattleTerrainActor* AWSFTerrainActor::EnsureRenderer(UWorld& World)
{
	if (!Renderer.IsValid())
	{
		// 网格、渲染材质和权重纹理都是派生数据。禁止随关卡保存、复制到 PIE 或进入外部 Actor 包。
		FActorSpawnParameters Params;
		Params.OverrideLevel = GetLevel();
		Params.Owner = this;
		Params.ObjectFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;
#if WITH_EDITOR
		Params.bTemporaryEditorActor = World.WorldType == EWorldType::Editor;
		Params.bHideFromSceneOutliner = true;
		Params.bCreateActorPackage = false;
#endif
		Renderer = World.SpawnActor<AWSFDynamicBattleTerrainActor>(Params);
		if (!Renderer.IsValid()) { return nullptr; }
#if WITH_EDITORONLY_DATA
		Renderer->bIsEditorOnlyActor = World.WorldType == EWorldType::Editor;
#endif
	}
	return Renderer.Get();
}

void AWSFTerrainActor::ReleaseTerrain()
{
	SetActorTickEnabled(false);
	auto* Ground = Renderer.Get();
	Renderer.Reset();
	if (Ground && !Ground->IsActorBeingDestroyed() && Ground->GetWorld() && !Ground->GetWorld()->bIsTearingDown)
	{
		Ground->Destroy(false, false);
	}
}

void AWSFTerrainActor::SetBattleActive(bool bActive)
{
	if (bBattleActive == bActive) { return; }
	bBattleActive = bActive;
	if (bActive) { ReleaseTerrain(); }
	else if (HasActorBegunPlay()) { RefreshTerrain(); }
}

void AWSFTerrainActor::BeginPlay()
{
	Super::BeginPlay();
	// 流式关卡可以在开战后载入。此时不能再生成一层静态网格覆盖战时形变。
	if (WSFTerrainTakeover::IsActive(*GetWorld(), this))
	{
		SetBattleActive(true);
		return;
	}
	bBattleActive = false;
	RefreshTerrain();
}

void AWSFTerrainActor::UpdateGameView(AWSFDynamicBattleTerrainActor& Ground)
{
	auto* World = GetWorld();
	if (!World || World->bIsTearingDown || !IsValid(FieldAsset)) { return; }
	// 主视口使用本帧已更新的相机。没有玩家控制器的宿主也可以由上帧的视图位置驱动。
	const auto* Player = World->GetFirstPlayerController();
	if (Player && Player->PlayerCameraManager)
	{
		Ground.UpdatePreviewView(FieldAsset->Field, Ground.OptionalTerrainPalette,
			Player->PlayerCameraManager->GetCameraLocation());
	}
	else if (!World->ViewLocationsRenderedLastFrame.IsEmpty())
	{
		Ground.UpdatePreviewView(FieldAsset->Field, Ground.OptionalTerrainPalette, World->ViewLocationsRenderedLastFrame[0]);
	}
}

void AWSFTerrainActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (auto* Ground = Renderer.Get()) { UpdateGameView(*Ground); }
}

void AWSFTerrainActor::EndPlay(const EEndPlayReason::Type Reason)
{
	ReleaseTerrain();
	Super::EndPlay(Reason);
}

void AWSFTerrainActor::Destroyed()
{
	ReleaseTerrain();
	Super::Destroyed();
}

#if WITH_EDITOR
void AWSFTerrainActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor || IsRunningCommandlet() || IsTemplate()) { return; }
	// 注册组件可能正处于加载地图或撤销回放中，延至下一次编辑器更新再生成独立渲染对象。
	bRefreshPending = true;
	if (!EditorTick.IsValid())
	{
		FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &AWSFTerrainActor::OnSourceChanged);
		FCoreUObjectDelegates::OnObjectTransacted.AddUObject(this, &AWSFTerrainActor::OnSourceTransacted);
		EditorTick = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateUObject(this, &AWSFTerrainActor::TickEditor));
	}
}

void AWSFTerrainActor::PostUnregisterAllComponents()
{
	if (EditorTick.IsValid())
	{
		FTSTicker::RemoveTicker(EditorTick);
		EditorTick.Reset();
		FCoreUObjectDelegates::OnObjectPropertyChanged.RemoveAll(this);
		FCoreUObjectDelegates::OnObjectTransacted.RemoveAll(this);
		if (!IsGarbageCollecting()) { ReleaseTerrain(); }
	}
	Super::PostUnregisterAllComponents();
}

bool AWSFTerrainActor::TickEditor(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || !HasActorRegisteredAllComponents() || IsActorBeingDestroyed()) { return true; }
	if (bRefreshPending && !bBeingEdited) { RefreshTerrain(); }
	if (auto* Ground = Renderer.Get())
	{
		const bool bHiddenInView = bSuppressedByMode || IsHiddenEd();
		Ground->SetIsTemporarilyHiddenInEditor(bHiddenInView);
		if (!bBeingEdited && !bHiddenInView && IsValid(FieldAsset) && !World->ViewLocationsRenderedLastFrame.IsEmpty())
		{
			Ground->UpdatePreviewView(FieldAsset->Field, Ground->OptionalTerrainPalette, World->ViewLocationsRenderedLastFrame[0]);
		}
	}
	return true;
}

void AWSFTerrainActor::SetEditorPreviewState(bool bEditing, bool bSuppressed)
{
	// 编辑期间的局部更新由笔刷直接写入同一个网格。退出后恢复正常材质与视觉权重。
	if (bBeingEdited && !bEditing) { bRefreshPending = true; }
	bBeingEdited = bEditing;
	bSuppressedByMode = bSuppressed;
	// 模式已校验数据，随后会按视觉或逻辑预览设置绘制。这里仅准备渲染对象。
	if (bEditing && !Renderer.IsValid())
	{
		UWorld* World = GetWorld();
		if (World && World->WorldType == EWorldType::Editor && !World->bIsTearingDown && !IsActorBeingDestroyed())
		{
			EnsureRenderer(*World);
		}
	}
	if (auto* Ground = Renderer.Get())
	{
		Ground->SetIsTemporarilyHiddenInEditor(bSuppressed || IsHiddenEd());
	}
}

bool AWSFTerrainActor::UsesSource(UObject* Object) const
{
	if (!IsValid(FieldAsset) || !Object) { return false; }
	const auto* Library = FieldAsset->PaletteLibrary.Get();
	const auto* Plants = FieldAsset->Vegetation.Library.Get();
	if (Plants && (Object == Plants || Plants->Types.Contains(Object))) { return true; }
	return Object == FieldAsset || Object == Library || FieldAsset->Palette.Contains(Object)
		|| (Library && Library->Entries.ContainsByPredicate([Object](const FWSFTerrainEntry& Entry)
		{
			return Entry.Style.Get() == Object || Entry.Profile.Get() == Object;
		}));
}

void AWSFTerrainActor::OnSourceChanged(UObject* Object, FPropertyChangedEvent&)
{
	if (!bBeingEdited && UsesSource(Object)) { bRefreshPending = true; }
}

void AWSFTerrainActor::OnSourceTransacted(UObject* Object, const FTransactionObjectEvent& Event)
{
	if (!bBeingEdited && Event.GetEventType() == ETransactionObjectEventType::UndoRedo && UsesSource(Object))
	{
		bRefreshPending = true;
	}
}

void AWSFTerrainActor::PostEditChangeProperty(FPropertyChangedEvent& Event)
{
	Super::PostEditChangeProperty(Event);
	bRefreshPending = true;
}

void AWSFTerrainActor::PostEditUndo()
{
	Super::PostEditUndo();
	bRefreshPending = true;
}

void AWSFTerrainActor::PostEditMove(bool bFinished)
{
	AlignToField();
	Super::PostEditMove(bFinished);
}

bool AWSFTerrainActor::EditorCanAttachTo(const AActor*, FText& OutReason) const
{
	OutReason = NSLOCTEXT("WSFTerrain", "WorldSpace", "地形使用战术场地的世界坐标，不能附着到其他对象。");
	return false;
}
#endif

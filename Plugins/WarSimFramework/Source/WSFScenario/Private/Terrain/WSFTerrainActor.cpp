// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainActor.h"

#include "Battle/WSFBattleScenario.h"
#include "Campaign/WSFCampaignScenario.h"
#include "Components/SceneComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFTerrainTakeover.h"
#include "Terrain/WSFTerrainView.h"
#include "Terrain/WSFWaterSurfaceComponent.h"
#include "Terrain/WSFVegetationRenderer.h"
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
		// 恢复时重新遍历，兼顾战中载入或卸载的子关卡。摆放对象始终保留自己的地图数据。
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

AWSFTerrainActor* AWSFTerrainActor::FindInLevel(ULevel* Level, bool& bAmbiguous)
{
	bAmbiguous = false;
	if (!IsValid(Level)) { return nullptr; }
	AWSFTerrainActor* Found = nullptr;
	for (AActor* Actor : Level->Actors)
	{
		auto* Terrain = Cast<AWSFTerrainActor>(Actor);
		if (!IsValid(Terrain) || Terrain->IsActorBeingDestroyed() || Terrain->HasAnyFlags(RF_Transient)
			|| Terrain->GetLevel() != Level)
		{
			continue;
		}
		if (Found)
		{
			bAmbiguous = true;
			return nullptr;
		}
		Found = Terrain;
	}
	return Found;
}

bool AWSFTerrainActor::OwnsField() const
{
	return IsValid(FieldAsset) && FieldAsset->GetOuter() == this;
}

UWSFBattleFieldAsset* AWSFTerrainActor::AdoptFieldTemplate(const UWSFBattleFieldAsset& Source)
{
	if (IsTemplate() || IsActorBeingDestroyed() || !IsValid(&Source) || Source.IsTemplate()) { return nullptr; }

	// 按 Outer 树复制并重映射全部内部联系，包含本地地表配置、植被库和库内类型。
	// 不继承独立资产的 Public / Standalone 或草稿的 Transient，否则会泄露成独立资产或无法随图保存。
	auto Params = InitStaticDuplicateObjectParams(&Source, this,
		MakeUniqueObjectName(this, Source.GetClass(), TEXT("TerrainData")), RF_NoFlags);
	Params.ApplyFlags = RF_Transactional;
	auto* Copy = Cast<UWSFBattleFieldAsset>(StaticDuplicateObjectEx(Params));
	if (!Copy) { return nullptr; }
	Modify();
	FieldAsset = Copy;
#if WITH_EDITOR
	// 拖放、属性通知和模式接管可能发生在同一帧，由编辑器刷新合并多次建网请求。
	if (GetWorld() && GetWorld()->WorldType == EWorldType::Editor)
	{
		bRefreshPending = true;
		return Copy;
	}
#endif
	RefreshTerrain();
	return Copy;
}

void AWSFTerrainActor::SetFieldAsset(UWSFBattleFieldAsset* Asset)
{
	MapWater.Reset();
	ReleaseWaterSurface();
	FieldAsset = Asset;
	RefreshTerrain();
}

UWSFTerrainSurfaceComponent* AWSFTerrainActor::GetTerrainSurfaceComponent() const
{
	return SurfaceComponent.Get();
}

FBox AWSFTerrainActor::GetComponentsBoundingBox(bool bNonColliding, bool bIncludeFromChildActors) const
{
	// 静态地面不建拾取碰撞。大纲聚焦时直接统计本 Actor 持有的分块和植被。
	return Super::GetComponentsBoundingBox(bNonColliding || SurfaceComponent.IsValid(), bIncludeFromChildActors);
}

void AWSFTerrainActor::RefreshTerrain()
{
	UWorld* World = GetWorld();
	if (!World || World->bIsTearingDown || IsActorBeingDestroyed() || IsTemplate()
		|| (World->WorldType != EWorldType::Editor && !World->IsGameWorld())
		|| (World->IsGameWorld() && !HasActorBegunPlay() && !IsActorBeginningPlay())
		|| bBattleActive || bReleasingTerrain || World->GetNetMode() == NM_DedicatedServer)
	{
		return;
	}

#if WITH_EDITOR
	if (bSuppressedByMode) { return; }
	bRefreshPending = false;
#endif
	AlignToField();
	FString Error;
	TArray<TObjectPtr<UWSFTerrainProfile>> Profiles;
	TArray<FLinearColor> Colors;
	if (!IsValid(FieldAsset) || !FieldAsset->ValidateField(Error)
		|| !UWSFTerrainSurfaceComponent::CanPreviewField(FieldAsset->Field)
		|| !FieldAsset->ResolveSurfaces(Profiles, Colors, Error))
	{
		ReleaseTerrain();
		return;
	}

	auto* Ground = EnsureTerrainSurface();
	if (!Ground) { return; }
	Ground->SetGroundAppearance(FieldAsset->ResolveGroundMaterial(), Colors);
	Ground->SetGroundLayerMaterials(FieldAsset->ResolveGroundLayerMaterials());
	Ground->SetTerrainLayers(FieldAsset->Layers);
	Ground->OptionalTerrainPalette = MoveTemp(Profiles);
	if (World->IsGameWorld()) { SetActorTickEnabled(true); }
	// 建城、恢复存档和退出地形编辑模式时都先读取镜头，避免按原点生成首帧后立即重建。
	UpdateGameView(*Ground);
	Ground->PreviewField(FieldAsset->Field, Ground->OptionalTerrainPalette);
	WSFVegetationView::Refresh(*this, *FieldAsset);
	if (World->IsGameWorld() && !HasAnyFlags(RF_Transient)) { StartMapWater(); }
}

UWSFTerrainSurfaceComponent* AWSFTerrainActor::EnsureTerrainSurface()
{
	if (bReleasingTerrain) { return nullptr; }
	if (!SurfaceComponent.IsValid())
	{
		// 临时组件归本 Actor 管理，分块与植被遵循大纲和游戏视图的可见性。
		// 不加入关卡实例组件列表，保存、复制到 PIE 或剪贴板时都不携带派生数据。
		SurfaceComponent = NewObject<UWSFTerrainSurfaceComponent>(this, NAME_None,
			RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
		SurfaceComponent->RegisterComponent();
#if WITH_EDITOR
		TerrainSurface = SurfaceComponent.Get();
		bComponentTreeDirty = true;
#endif
	}
	return SurfaceComponent.Get();
}

void AWSFTerrainActor::ReleaseTerrain()
{
	if (bReleasingTerrain) { return; }
	TGuardValue<bool> Releasing(bReleasingTerrain, true);
	SetActorTickEnabled(false);
	ReleaseWaterSurface();
	// 先使贴地查询失效，再按依赖顺序清除植被实例和地形分块。组件注销期间不能重新建图。
	auto* Ground = SurfaceComponent.Get();
	SurfaceComponent.Reset();
#if WITH_EDITOR
	bComponentTreeDirty |= TerrainSurface != nullptr || VegetationRenderer != nullptr;
	TerrainSurface = nullptr;
	VegetationRenderer = nullptr;
#endif
	if (auto* Plants = FindComponentByClass<UWSFVegetationRenderer>())
	{
		Plants->DestroyComponent();
	}
	if (IsValid(Ground)) { Ground->DestroyComponent(); }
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
	// 美术参考水面保留在编辑器（包括 G 视图），仅在游戏世界隐藏带明确标记的静态替身。
	if (FieldAsset && FieldAsset->WaterCycle.bEnabled && FieldAsset->WaterMaterial)
	{
		for (AActor* Reference : GetLevel()->Actors)
		{
			if (IsValid(Reference) && Reference != this && Reference->ActorHasTag(TEXT("WSF.WaterReference")))
			{
				Reference->SetActorHiddenInGame(true);
			}
		}
	}
	// 流式关卡可以在开战后载入。此时不能再生成一层静态网格覆盖战时形变。
	if (WSFTerrainTakeover::IsActive(*GetWorld(), this))
	{
		SetBattleActive(true);
		return;
	}
	bBattleActive = false;
	RefreshTerrain();
}

void AWSFTerrainActor::UpdateGameView(UWSFTerrainSurfaceComponent& Ground)
{
	FVector Eye;
	FWSFTerrainView View;
	if (IsValid(FieldAsset) && FWSFTerrainView::ReadWorld(GetWorld(), Eye, View))
	{
		Ground.UpdatePreviewView(FieldAsset->Field, Ground.OptionalTerrainPalette, Eye, View);
	}
}

void AWSFTerrainActor::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	TickMapWater(DeltaSeconds);
	if (auto* Ground = SurfaceComponent.Get()) { UpdateGameView(*Ground); }
}

void AWSFTerrainActor::EndPlay(const EEndPlayReason::Type Reason)
{
	ReleaseTerrain();
	MapWater.Reset();
	Super::EndPlay(Reason);
}

void AWSFTerrainActor::Destroyed()
{
	ReleaseTerrain();
	Super::Destroyed();
}

#if WITH_EDITOR
FSimpleMulticastDelegate& AWSFTerrainActor::OnDisplayComponentsChanged()
{
	static FSimpleMulticastDelegate Changed;
	return Changed;
}

void AWSFTerrainActor::ShowVegetationComponent(UWSFVegetationRenderer& Renderer)
{
	if (Renderer.GetOwner() != this) { return; }
	VegetationRenderer = &Renderer;
	bComponentTreeDirty = true;
}

bool AWSFTerrainActor::CanEditChangeComponent(const UActorComponent* Component, const FProperty* InProperty) const
{
	// 根节点使用世界坐标，显示组件从场地派生。用户自行添加的其他组件仍按引擎规则编辑。
	if (Component && (Component == WaterSurface || Component == GetRootComponent() || Component == TerrainSurface || Component == VegetationRenderer))
	{
		return false;
	}
	return Super::CanEditChangeComponent(Component, InProperty);
}

void AWSFTerrainActor::PostRegisterAllComponents()
{
	Super::PostRegisterAllComponents();
	if (!GetWorld() || GetWorld()->WorldType != EWorldType::Editor || IsRunningCommandlet() || IsTemplate()) { return; }
	// 注册组件可能正处于加载地图或撤销回放中，延至下一次编辑器更新再生成地形分块。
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
	if (!bBeingEdited && !bSuppressedByMode)
	{
		if (bRefreshPending) { RefreshTerrain(); }
		if (auto* Ground = SurfaceComponent.Get(); Ground && !IsHiddenEd()) { UpdateGameView(*Ground); }
	}
	// 等待注册、撤销或首笔植被更新结束后再合并刷新。普通笔画与镜头切换不会重建详情面板。
	if (bComponentTreeDirty)
	{
		bComponentTreeDirty = false;
		if (IsSelected()) { OnDisplayComponentsChanged().Broadcast(); }
	}
	return true;
}

void AWSFTerrainActor::SetEditorPreviewState(bool bEditing, bool bSuppressed)
{
	// 编辑期间的局部更新由笔刷直接写入同一个网格。退出后恢复正常材质与视觉权重。
	if ((bBeingEdited && !bEditing) || (bSuppressedByMode && !bSuppressed)) { bRefreshPending = true; }
	bBeingEdited = bEditing;
	bSuppressedByMode = bSuppressed;
	// 编辑模式暂时隐藏其他地面时只撤下派生组件，保留大纲里用户设置的可见性。
	if (bSuppressed)
	{
		ReleaseTerrain();
		return;
	}
	// 模式已校验数据，随后会提交外观、权重与植被。这里只准备供画笔复用的组件。
	if (bEditing && !SurfaceComponent.IsValid())
	{
		UWorld* World = GetWorld();
		if (World && World->WorldType == EWorldType::Editor && !World->bIsTearingDown && !IsActorBeingDestroyed())
		{
			EnsureTerrainSurface();
		}
	}
}

bool AWSFTerrainActor::UsesSource(UObject* Object) const
{
	if (!IsValid(FieldAsset) || !Object) { return false; }
	const auto* Library = FieldAsset->PaletteLibrary.Get();
	const auto* Plants = FieldAsset->Vegetation.Library.Get();
	if (Plants && (Object == Plants || Plants->Types.Contains(Object))) { return true; }
	return Object == FieldAsset || Object == Library || Object == FieldAsset->ResolveGroundMaterial() || FieldAsset->Palette.Contains(Object)
		|| (Library && Library->Entries.ContainsByPredicate([Object](const FWSFTerrainEntry& Entry)
		{
			return Entry.UsesAppearance(Object) || Entry.Profile.Get() == Object;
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

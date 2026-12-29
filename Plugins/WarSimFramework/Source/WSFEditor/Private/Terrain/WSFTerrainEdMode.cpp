// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainEdMode.h"

#include "Battle/WSFScenarioAssets.h"
#include "ContentBrowserModule.h"
#include "Editor.h"
#include "Engine/World.h"
#include "FileHelpers.h"
#include "IContentBrowserSingleton.h"
#include "InputRouter.h"
#include "LevelEditorViewport.h"
#include "Styling/AppStyle.h"
#include "Tags/WSFEnvironmentTags.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Tools/EdModeInteractiveToolsContext.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainEdMode)

/**
 * @file WSFTerrainEdMode.cpp
 * @brief 模式生命周期、资产切换与临时预览。编辑的唯一持久对象是场地资产，
 *        在编辑器世界创建预览时关闭事务记录、外部包和场景大纲入口。
 */

const FEditorModeID UWSFTerrainEdMode::ModeId(TEXT("EM_WSFTerrain"));

UWSFTerrainEdMode::UWSFTerrainEdMode()
{
	Info = FEditorModeInfo(ModeId, NSLOCTEXT("WSFEditor", "TerrainMode", "WSF 地形编辑"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), TEXT("LevelEditor.LandscapeMode")), true, 6500);
}

void WSFTerrainEditor::InitializeFlatField(UWSFBattleFieldAsset& Asset)
{
	if (!Asset.Field.Cells.IsEmpty() || !Asset.Palette.IsEmpty())
	{
		return;
	}
	auto Add = [&](FName Name, const TCHAR* Label, FGameplayTag Tag, const FLinearColor& Color)
	{
		auto* Profile = NewObject<UWSFTerrainProfile>(&Asset, Name, RF_Transactional);
		Profile->DisplayName = FText::FromString(Label);
		Profile->TerrainTag = Tag;
		Asset.Palette.Add(Profile);
		Asset.PaletteColors.Add(Color);
	};
	Add(TEXT("Plain"), TEXT("草地"), WSFTags::Terrain::Plain, FLinearColor(.22f, .38f, .13f));
	Add(TEXT("Forest"), TEXT("林地"), WSFTags::Terrain::Forest, FLinearColor(.038f, .145f, .080f));
	Add(TEXT("HighPlateau"), TEXT("岩地"), WSFTags::Terrain::HighPlateau, FLinearColor(.46f, .35f, .24f));
	Asset.Field.Initialize(64, 32, 100, FVector2f(-3200, -1600));
	Asset.MarkPackageDirty();
}

void UWSFTerrainEdMode::Enter()
{
	Super::Enter();
	bSuspended = GEditor->PlayWorld != nullptr;
	RegisterInput();
	// BeginPIE 与 EndPIE 成对。更早的预检查可能被宿主取消，不能在此之前撤掉预览。
	FEditorDelegates::BeginPIE.AddUObject(this, &UWSFTerrainEdMode::BeforePlay);
	FEditorDelegates::EndPIE.AddUObject(this, &UWSFTerrainEdMode::AfterPlay);
	FCoreUObjectDelegates::OnObjectPropertyChanged.AddUObject(this, &UWSFTerrainEdMode::OnPropertyChanged);

	// 只自动接收内容浏览器中唯一选中的场地，避免误改批量选中的资产。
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

void UWSFTerrainEdMode::OnPropertyChanged(UObject* Object, FPropertyChangedEvent&)
{
	if (Target && (Object == Target || Target->Palette.Contains(Object)))
	{
		bNeedsRefresh = true;
	}
}

void UWSFTerrainEdMode::ModeTick(float DeltaTime)
{
	Super::ModeTick(DeltaTime);
	if (!IsValid(Target))
	{
		if (Preview.IsValid())
		{
			SetField(nullptr);
		}
		return;
	}
	if (!bSuspended && !GEditor->PlayWorld && !Transaction
		&& (bNeedsRefresh || Preview.IsStale() || (Preview.IsValid() && Preview->GetWorld() != GetWorld())))
	{
		Refresh();
	}
}

void UWSFTerrainEdMode::SetField(UWSFBattleFieldAsset* Asset)
{
	EndStroke();
	Target = Asset;
	bNeedsRefresh = false;
	Brush.PaletteIndex = 0;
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
	if (AWSFDynamicBattleTerrainActor* Actor = Preview.Get())
	{
		Actor->Destroy(false, false);
	}
	Preview.Reset();
}

void UWSFTerrainEdMode::Refresh()
{
	bNeedsRefresh = false;
	Status.Reset();
	bOverField = false;
	UWorld* World = GetWorld();
	if (bSuspended || !World || World->WorldType != EWorldType::Editor || !IsValid(Target)
		|| !Target->ValidateField(Status))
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
	if (!Preview.IsValid() || Preview->GetWorld() != World)
	{
		DropPreview();
		FActorSpawnParameters Params;
		Params.OverrideLevel = World->PersistentLevel;
		Params.ObjectFlags = RF_Transient | RF_DuplicateTransient | RF_TextExportTransient;
		Params.bTemporaryEditorActor = true;
		Params.bHideFromSceneOutliner = true;
		Params.bCreateActorPackage = false;
		Preview = World->SpawnActor<AWSFDynamicBattleTerrainActor>(Params);
		if (!Preview.IsValid())
		{
			Status = TEXT("当前关卡无法创建地形预览");
			return;
		}
		Preview->bIsEditorOnlyActor = true;
	}
	Preview->SetGroundAppearance(Target->GroundMaterial, Target->PaletteColors);
	Preview->PreviewField(Field, Target->Palette);
	GEditor->RedrawLevelEditingViewports();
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

void UWSFTerrainEdMode::SaveField()
{
	if (IsReady() && !Transaction)
	{
		Status = UEditorLoadingAndSavingUtils::SavePackages({ Target->GetOutermost() }, true)
			? TEXT("已保存场地") : TEXT("保存未完成，请检查资产写入权限");
	}
}

FText UWSFTerrainEdMode::GetStatus() const
{
	if (bSuspended)
	{
		return FText::FromString(TEXT("运行期间暂停地形编辑"));
	}
	if (!Target)
	{
		return FText::FromString(TEXT("选择已有战术场地，或新建 64 × 32 格平地。"));
	}
	if (!Status.IsEmpty())
	{
		return FText::FromString(Status);
	}
	const auto& Field = Target->Field;
	return FText::FromString(FString::Printf(TEXT("%d × %d 格    ·    %g cm / 格    ·    %s"),
		Field.GridWidth, Field.GridHeight, Field.CellSize, Target->GetOutermost()->IsDirty() ? TEXT("未保存") : TEXT("已保存")));
}

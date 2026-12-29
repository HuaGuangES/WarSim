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

bool WSFTerrainEditor::FFieldSize::Validate(FString& Error) const
{
	Error.Reset();
	if (Width < 1 || Height < 1 || !FMath::IsFinite(CellSize) || CellSize < 1.f)
	{
		Error = TEXT("宽和高至少为 1 格，格长至少为 1 cm。");
		return false;
	}
	if (!AWSFDynamicBattleTerrainActor::CanPreviewGrid(Width, Height))
	{
		Error = TEXT("基础网格超过 300 万个三角形的预览上限，请减少格数。");
		return false;
	}
	if (double(FMath::Max(Width, Height)) * CellSize > WORLD_MAX)
	{
		Error = TEXT("场地跨度超出世界范围，请减小格长或格数。");
		return false;
	}
	return true;
}

bool WSFTerrainEditor::InitializeFlatField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size)
{
	FString Error;
	if (!Asset.Field.Cells.IsEmpty() || !Asset.Palette.IsEmpty() || !Size.Validate(Error))
	{
		return false;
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
	const FVector2f Origin = FVector2f(-.5f * Size.Width, -.5f * Size.Height) * Size.CellSize;
	Asset.Field.Initialize(Size.Width, Size.Height, Size.CellSize, Origin);
	Asset.MarkPackageDirty();
	return true;
}

bool WSFTerrainEditor::ResizeField(UWSFBattleFieldAsset& Asset, const FFieldSize& Size)
{
	auto& Field = Asset.Field;
	FString Error;
	if (!Size.Validate(Error) || !Asset.ValidateField(Error)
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

	const FScopedTransaction Transaction(NSLOCTEXT("WSFEditor", "ResizeField", "调整战术场地尺寸"));
	Asset.SetFlags(RF_Transactional);
	Asset.Modify();
	Field = MoveTemp(Updated);
	Asset.PostEditChange();
	return true;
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
		return FText::FromString(TEXT("选择已有战术场地，或新建平地并指定尺寸。"));
	}
	if (!Status.IsEmpty())
	{
		return FText::FromString(Status);
	}
	const auto& Field = Target->Field;
	return FText::FromString(FString::Printf(TEXT("%d × %d 格    ·    %g cm / 格    ·    %s"),
		Field.GridWidth, Field.GridHeight, Field.CellSize, Target->GetOutermost()->IsDirty() ? TEXT("未保存") : TEXT("已保存")));
}

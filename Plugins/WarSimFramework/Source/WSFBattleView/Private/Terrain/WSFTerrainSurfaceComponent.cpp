// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainSurfaceComponent.h"

#include "BattleField/WSFBattleField25D.h"
#include "UObject/ConstructorHelpers.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFBattleGroundPatch.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFTerrainSurfaceComponent)

/** 地面和战时水网共用引擎顶点色材质。组件持有强引用，静态场景无需隐藏的碰撞材质载体。 */
UWSFTerrainSurfaceComponent::UWSFTerrainSurfaceComponent()
{
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> VertexColor(
		TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
	GroundMaterial = VertexColor.Object;
}

void UWSFTerrainSurfaceComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	// 只撤下地表时宿主继续存在，分块是宿主的兄弟组件，必须主动销毁。
	// 整体销毁由引擎遍历所有组件，避免在遍历过程中再次拆除兄弟组件。
	if (!bDestroyingHierarchy && !HasAnyFlags(RF_BeginDestroyed) && !IsGarbageCollecting()) { ResetChunks(); }
	// 镜头换档或重建分块时仍使用当前快照。只有宿主正式撤下显示组件时才放开地表纹理引用。
	GroundLayerMaterials.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

bool UWSFTerrainSurfaceComponent::MatchesTopology(const FWSFBattleField25D& Field) const
{
	return bHasBuiltTopology && Field.GridWidth == CachedGridWidth && Field.GridHeight == CachedGridHeight
		&& Field.Origin2D == CachedOrigin && Field.CellSize == CachedCellSize;
}

void UWSFTerrainSurfaceComponent::DiscardDryColors()
{
	SoilInbox.Reset();
	DryCellRGB.Reset();
	DryCellValid.Empty();
	DryCellStyles.Empty();
}

void UWSFTerrainSurfaceComponent::SetGroundAppearance(UMaterialInterface* Material, const TArray<FLinearColor>& PaletteColors)
{
	if (!Material)
	{
		Material = GetDefault<UWSFTerrainSurfaceComponent>()->GroundMaterial;
	}
	if (GroundMaterial != Material)
	{
		GroundMaterial = Material;
		bChunkMaterialDirty = true;
		bGroundPaletteDirty = true;
	}
	if (GroundPaletteColors != PaletteColors)
	{
		GroundPaletteColors = PaletteColors;
		bGroundPaletteDirty = true;
	}
	if (bGroundPaletteDirty) { DiscardDryColors(); }
}

bool UWSFTerrainSurfaceComponent::CanPreviewGrid(int32 Width, int32 Height)
{
	return WSFBattleGroundPatch::CanPreviewGrid(Width, Height);
}

bool UWSFTerrainSurfaceComponent::CanPreviewField(const FWSFBattleField25D& Field)
{
	return Field.IsValidGrid() && CanPreviewGrid(Field.GridWidth, Field.GridHeight);
}

void UWSFTerrainSurfaceComponent::PreviewField(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FIntRect* DirtyCells)
{
	const bool bNewGrid = !bGroundPreview || !MatchesTopology(Field);
	// 换图、撤销、地基整平和增量笔刷都能改变格心底色或相邻坡度。镜头与天气更新不走此入口。
	DiscardDryColors();
	if (bNewGrid) { SoilTint.Reset(); SoilRevision.Reset(); ApplySnow(0.0); }
	if (!bGroundPreview)
	{
		bGroundPreview = true;
		WetDetailCells.Reset();
		BattleGround = nullptr;
		bWaterVisible = false;
	}
	if (!CanPreviewField(Field))
	{
		ResetChunks();
		bHasBuiltTopology = false;
		return;
	}
	// 预览没有拾取碰撞。即使没有附加图，也只维护分块状态和共享的地表纹理。
	UpdateChunks(Field, Palette, nullptr, DirtyCells, bNewGrid || bGroundPaletteDirty || !DirtyCells);
	PendingWeightCells = FIntRect(0, 0, 0, 0);
	bGroundPaletteDirty = false;
}

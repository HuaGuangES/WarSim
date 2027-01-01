// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFBattleGroundPatch.h"

/**
 * @file WSFBattleGroundPreview.cpp
 * @brief 场地静态预览。与战局共享地形分块、地貌和宿主材质，不创建仿真、不缓存资产引用。
 */

void AWSFDynamicBattleTerrainActor::SetGroundAppearance(UMaterialInterface* Material, const TArray<FLinearColor>& PaletteColors)
{
	if (!Material)
	{
		Material = GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent()->GetMaterial(0);
	}
	if (GroundMeshComponent->GetMaterial(0) != Material)
	{
		GroundMeshComponent->SetMaterial(0, Material);
		bChunkMaterialDirty = true;
		bGroundPaletteDirty = true;
	}
	if (GroundPaletteColors != PaletteColors)
	{
		GroundPaletteColors = PaletteColors;
		bGroundPaletteDirty = true;
	}
}

bool AWSFDynamicBattleTerrainActor::CanPreviewGrid(int32 Width, int32 Height)
{
	return WSFBattleGroundPatch::CanPreviewGrid(Width, Height);
}

bool AWSFDynamicBattleTerrainActor::CanPreviewField(const FWSFBattleField25D& Field)
{
	return Field.IsValidGrid() && CanPreviewGrid(Field.GridWidth, Field.GridHeight);
}

void AWSFDynamicBattleTerrainActor::PreviewField(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FIntRect* DirtyCells)
{
	const bool bNewGrid = !bGroundPreview || !MatchesTopology(Field);
	if (!bGroundPreview)
	{
		bGroundPreview = true;
		WetDetailCells.Reset();
		bSavedGroundSelectable = GroundMeshComponent->bSelectable;
		bSavedWaterSelectable = WaterMeshComponent->bSelectable;
		GroundMeshComponent->bSelectable = false;
		WaterMeshComponent->bSelectable = false;
	}
	GroundMeshComponent->SetVisibility(false, false);
	GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WaterMeshComponent->SetVisibility(false, false);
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

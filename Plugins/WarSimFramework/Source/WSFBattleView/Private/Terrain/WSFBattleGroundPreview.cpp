// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Components/DynamicMeshComponent.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFWaterSurfaceComponent.h"

void AWSFDynamicBattleTerrainActor::SetGroundAppearance(UMaterialInterface* Material, const TArray<FLinearColor>& PaletteColors)
{
	Surface->SetGroundAppearance(Material, PaletteColors);
	// 保留战时碰撞组件可查询的宿主材质，水网继续使用原来的材质。
	if (GroundMeshComponent->GetMaterial(0) != Surface->GroundMaterial)
	{
		GroundMeshComponent->SetMaterial(0, Surface->GroundMaterial);
	}
}

void AWSFDynamicBattleTerrainActor::PreviewField(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FIntRect* DirtyCells)
{
	// 外部宿主仍可借用战时实例做预览。正式关卡直接使用显示组件，不走战时网格逻辑。
	if (!Surface->bGroundPreview)
	{
		bSavedGroundSelectable = GroundMeshComponent->bSelectable;
		bSavedWaterSelectable = WaterMeshComponent->bSelectable;
		Changes.Reset();
		GroundMeshComponent->bSelectable = false;
		WaterMeshComponent->bSelectable = false;
	}
	GroundMeshComponent->SetVisibility(false, false);
	GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WaterMeshComponent->SetVisibility(false, false);
	WaterSurface->ResetSurface();
	Surface->PreviewField(Field, Palette, DirtyCells);
}

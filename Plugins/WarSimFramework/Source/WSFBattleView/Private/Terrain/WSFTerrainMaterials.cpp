// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Components/DynamicMeshComponent.h"
#include "Engine/Texture2D.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Terrain/WSFTerrainRenderCache.h"
#include "Terrain/WSFTerrainRenderComponent.h"

namespace WSFTerrainChunkGrid
{
	/** 纹理上传跨线程执行。命令只持有该矩形的连续副本，下一次笔刷、撤销或关闭预览都可以立即发生。 */
	struct FWeightUpload
	{
		FUpdateTextureRegion2D Region;
		TArray<FColor> Pixels;
	};

	static void CopyWeights(const TArray<FColor>& Source, TArray<FColor>& Snapshot, int32 Width,
		const FIntRect& Rect, UTexture2D* Texture)
	{
		if (Source.IsEmpty()) { return; }
		const uint32 RowBytes = Rect.Width() * sizeof(FColor);
		TSharedPtr<FWeightUpload, ESPMode::ThreadSafe> Upload;
		if (Texture && Texture->GetResource())
		{
			Upload = MakeShared<FWeightUpload, ESPMode::ThreadSafe>();
			Upload->Region = FUpdateTextureRegion2D(Rect.Min.X, Rect.Min.Y, 0, 0, Rect.Width(), Rect.Height());
			Upload->Pixels.SetNumUninitialized(Rect.Width() * Rect.Height());
		}
		for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
		{
			const int32 First = Y * Width + Rect.Min.X;
			FMemory::Memcpy(&Snapshot[First], &Source[First], RowBytes);
			if (Upload)
			{
				FMemory::Memcpy(&Upload->Pixels[(Y - Rect.Min.Y) * Rect.Width()], &Source[First], RowBytes);
			}
		}
		if (Upload)
		{
			// 即使渲染资源在提交前失效，回调对象销毁时也能释放像素和区域描述。
			Texture->UpdateTextureRegions(0, 1, &Upload->Region, RowBytes, sizeof(FColor),
				reinterpret_cast<uint8*>(Upload->Pixels.GetData()), [Upload](uint8*, const FUpdateTextureRegion2D*) {});
		}
	}
}

void AWSFDynamicBattleTerrainActor::PreviewSurfaceColors(const FIntRect& Cells)
{
	if (PendingWeightCells.IsEmpty()) { PendingWeightCells = Cells; }
	else { PendingWeightCells.Union(Cells); }
}

void AWSFDynamicBattleTerrainActor::PreviewWeights(const FWSFTerrainLayers& InLayers, const FIntRect& DirtyPixels)
{
	const int32 Width = InLayers.MaskWidth;
	const int32 Height = InLayers.MaskHeight;
	FIntRect Rect = DirtyPixels;
	Rect.Clip(FIntRect(0, 0, Width, Height));
	if (Rect.Width() <= 0 || Rect.Height() <= 0) { return; }
	const int64 Count = int64(Width) * Height;
	if ((!InLayers.Weights0.IsEmpty() && InLayers.Weights0.Num() != Count)
		|| (!InLayers.Weights1.IsEmpty() && InLayers.Weights1.Num() != Count)) { return; }
	// 增加首组或第二组权重并不改变已有分块的几何。新组之前隐含全零，只有落笔区变色。
	// 仅接受沿用既有图幅（新建图时与逻辑网格一致）的增量。裁剪、删组和重映射仍走完整快照。
	const bool bFirstMask = TerrainLayers.Weights0.IsEmpty() && TerrainLayers.Weights1.IsEmpty();
	const bool bAdded0 = TerrainLayers.Weights0.IsEmpty() && !InLayers.Weights0.IsEmpty();
	const bool bAdded1 = TerrainLayers.Weights1.IsEmpty() && !InLayers.Weights1.IsEmpty();
	if ((bAdded0 || bAdded1) && bGroundPreview && bHasBuiltTopology
		&& (bFirstMask ? (Width == CachedGridWidth && Height == CachedGridHeight)
			: (Width == TerrainLayers.MaskWidth && Height == TerrainLayers.MaskHeight))
		&& (TerrainLayers.Weights0.IsEmpty() || !InLayers.Weights0.IsEmpty())
		&& (TerrainLayers.Weights1.IsEmpty() || !InLayers.Weights1.IsEmpty())
		&& InLayers.LayerSlots == TerrainLayers.LayerSlots)
	{
		TerrainLayers.MaskWidth = Width;
		TerrainLayers.MaskHeight = Height;
		if (bAdded0) { TerrainLayers.Weights0.SetNumZeroed(int32(Count)); }
		if (bAdded1) { TerrainLayers.Weights1.SetNumZeroed(int32(Count)); }
		bChunkMaterialDirty = true;
	}
	if (!bGroundPreview || !bHasBuiltTopology || Width != TerrainLayers.MaskWidth || Height != TerrainLayers.MaskHeight
		|| InLayers.Weights0.Num() != TerrainLayers.Weights0.Num() || InLayers.Weights1.Num() != TerrainLayers.Weights1.Num()
		|| InLayers.LayerSlots != TerrainLayers.LayerSlots)
	{
		// 图幅或通道布局变化，重新分配对应的纹理资源。
		SetTerrainLayers(InLayers);
		return;
	}

	// 多次提交后才刷新视口时，待重建的旧纹理可能尺寸不同；只更新快照，让新材质从快照初始化。
	WSFTerrainChunkGrid::CopyWeights(InLayers.Weights0, TerrainLayers.Weights0, Width, Rect,
		bChunkMaterialDirty ? nullptr : WeightTextures[0].Get());
	WSFTerrainChunkGrid::CopyWeights(InLayers.Weights1, TerrainLayers.Weights1, Width, Rect,
		bChunkMaterialDirty ? nullptr : WeightTextures[1].Get());

	// 每个像素在相邻像素中心之间都有贡献。低分辨率图上半像素可能跨过多个逻辑格甚至分块。
	const double DX = double(CachedGridWidth) / Width;
	const double DY = double(CachedGridHeight) / Height;
	FIntRect Cells(FMath::FloorToInt((Rect.Min.X - .5) * DX), FMath::FloorToInt((Rect.Min.Y - .5) * DY),
		FMath::CeilToInt((Rect.Max.X + .5) * DX), FMath::CeilToInt((Rect.Max.Y + .5) * DY));
	Cells.Clip(FIntRect(0, 0, CachedGridWidth, CachedGridHeight));
	PreviewSurfaceColors(Cells);
}

void AWSFDynamicBattleTerrainActor::ResetChunks()
{
	for (auto& Chunk : ChunkMeshes)
	{
		if (IsValid(Chunk)) { Chunk->DestroyComponent(); }
	}
	ChunkMeshes.Reset();
	RenderCache.Reset();
	TerrainStats.bGPU = false;
	TerrainStats.Chunks = TerrainStats.Outside = TerrainStats.Deferred = TerrainStats.Predicted = 0;
	ChunkLevels.Reset();
	DisplayTiles.Reset();
	ChangedChunks.Reset();
	ChunkMaterial = nullptr;
	WeightTextures[0].Reset();
	WeightTextures[1].Reset();
	PendingWeightCells = FIntRect(0, 0, 0, 0);
	bChunkMaterialDirty = true;
}

void AWSFDynamicBattleTerrainActor::SetGroundNormals(const TArray<TObjectPtr<UTexture2D>>& Normals)
{
	if (GroundNormals == Normals) { return; }
	GroundNormals = Normals;
	bChunkMaterialDirty = true;
	bGroundPaletteDirty = true;
}

void AWSFDynamicBattleTerrainActor::RefreshChunkMaterial()
{
	if (!bChunkMaterialDirty) { return; }
	bChunkMaterialDirty = false;
	WeightTextures[0].Reset();
	WeightTextures[1].Reset();
	UMaterialInterface* Base = GroundMeshComponent->GetMaterial(0);
	ChunkMaterial = Base;
	if (!Base) { return; }
	UMaterialInstanceDynamic* Dynamic = nullptr;
	auto Bind = [&](FName Parameter, const TArray<FColor>& Pixels, int32 Group)
	{
		UTexture* Existing = nullptr;
		if (!Base->GetTextureParameterValue(Parameter, Existing)) { return; }
		// 按 UE 的 FColor 字节顺序上传线性 BGRA8。空组提供全零样本，避免读到材质默认贴图。
		const FColor Clear(0, 0, 0, 0);
		const bool bEmpty = Pixels.IsEmpty();
		const auto* Bytes = reinterpret_cast<const uint8*>(bEmpty ? &Clear : Pixels.GetData());
		const int64 NumBytes = int64(bEmpty ? 1 : Pixels.Num()) * sizeof(FColor);
		UTexture2D* Texture = UTexture2D::CreateTransient(bEmpty ? 1 : TerrainLayers.MaskWidth,
			bEmpty ? 1 : TerrainLayers.MaskHeight, PF_B8G8R8A8, NAME_None, TConstArrayView64<uint8>(Bytes, NumBytes));
		if (!Texture) { return; }
		Texture->NeverStream = true;
		Texture->SRGB = false;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->Filter = TF_Bilinear;
		Texture->UpdateResource();
		if (!Dynamic)
		{
			Dynamic = UMaterialInstanceDynamic::Create(Base, this);
			ChunkMaterial = Dynamic;
		}
		Dynamic->SetTextureParameterValue(Parameter, Texture);
		WeightTextures[Group] = Texture;
	};
	Bind(TEXT("WSFWeights0"), TerrainLayers.Weights0, 0);
	Bind(TEXT("WSFWeights1"), TerrainLayers.Weights1, 1);
	for (int32 Layer = 0; Layer < FMath::Min(8, GroundNormals.Num()); ++Layer)
	{
		if (!GroundNormals[Layer]) { continue; }
		const FName Parameter(*FString::Printf(TEXT("WSFNormal%d"), Layer));
		UTexture* Existing = nullptr;
		if (!Base->GetTextureParameterValue(Parameter, Existing)) { continue; }
		if (!Dynamic)
		{
			Dynamic = UMaterialInstanceDynamic::Create(Base, this);
			ChunkMaterial = Dynamic;
		}
		Dynamic->SetTextureParameterValue(Parameter, GroundNormals[Layer]);
	}
	// 新通道组使用新的纹理资源。未被此次笔刷触及的分块也必须同步材质，
	// 否则远端仍引用上次的纹理，之后的局部上传不能在该处显现。
	for (const auto& Chunk : ChunkMeshes)
	{
		if (Chunk && Chunk->GetMaterial(0) != ChunkMaterial) { Chunk->SetMaterial(0, ChunkMaterial); }
	}
}

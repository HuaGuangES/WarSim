// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainOverlay.h"

#if !UE_BUILD_SHIPPING
#include "CanvasItem.h"
#include "CanvasTypes.h"
#include "Terrain/WSFTerrainRenderComponent.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "SceneInterface.h"
#include "SceneView.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "UObject/UObjectIterator.h"

namespace WSFTerrainOverlay
{
	static TAutoConsoleVariable<int32> Enable(TEXT("wsf.Terrain.Debug"), 0,
		TEXT("1 显示主视锥候选、分块精度和资源更新统计。0 关闭。"));

	void Draw(UCanvas* Canvas, APlayerController* Player)
	{
		if (!Enable.GetValueOnGameThread() || !Canvas || !Canvas->SceneView || !GEngine) { return; }
		const auto* Family = Canvas->SceneView->Family;
		UWorld* World = Family && Family->Scene ? Family->Scene->GetWorld() : nullptr;
		if (!World || !World->IsGameWorld() || !Canvas->Canvas) { return; }
		float Top = 52.f;
		// 同一进程可能同时打开编辑器和多个 PIE 世界。只统计当前视口已注册的关卡或战时显示组件。
		for (TObjectIterator<UWSFTerrainSurfaceComponent> It; It; ++It)
		{
			if (!It->IsRegistered() || It->GetWorld() != World) { continue; }
			It->DrawTerrainStats(*Canvas->Canvas, *Canvas->SceneView, Top);
		}
	}
}

void UWSFTerrainSurfaceComponent::DrawTerrainStats(FCanvas& Canvas, const FSceneView& View, float& Top) const
{
	if (!WSFTerrainOverlay::Enable.GetValueOnGameThread() || ChunkLevels.IsEmpty() || ChunkLevels.Num() != ChunkMeshes.Num()
		|| !GEngine || !IsRegistered() || !GetOwner() || (GetWorld()->IsGameWorld() && GetOwner()->IsHidden())) { return; }
	const int32 Columns = FMath::DivideAndRoundUp(CachedGridWidth, WSFTerrainChunkGrid::Side);
	const int32 Rows = FMath::DivideAndRoundUp(ChunkLevels.Num(), Columns);
	const float Cell = FMath::Clamp(240.f / FMath::Max(Columns, Rows), 1.f, 20.f);
	const FLinearColor Colors[] = {
		{.05f,.95f,.62f}, {.1f,.65f,1.f}, {.36f,.3f,.9f}, {.85f,.37f,.12f}, {.46f,.44f,.42f}
	};
	int32 Candidates = 0;
	auto Text = [&](const FString& Message)
	{
		FCanvasTextItem Label(FVector2D(24, Top), FText::FromString(Message), GEngine->GetSmallFont(), FLinearColor::White);
		Label.EnableShadow(FLinearColor::Black);
		Canvas.DrawItem(Label);
		Top += 17;
	};
	// 用当前视图包围盒相交作候选统计。遮挡查询和阴影、光追通道在更晚的阶段决定，不能由这张图推导。
	for (int32 I = 0; I < ChunkLevels.Num(); ++I)
	{
		const auto* Mesh = ChunkMeshes[I].Get();
		if (!Mesh) { continue; }
		const bool bVisible = View.ViewFrustum.IntersectBox(Mesh->Bounds.Origin, Mesh->Bounds.BoxExtent);
		Candidates += int32(bVisible);
		FLinearColor Color = Colors[ChunkLevels[I]];
		if (!bVisible) { Color *= .28f; }
		if (DisplayTiles[I].bPredicted) { Color = FLinearColor::Yellow; }
		else if (DisplayTiles[I].bDeferred) { Color = FLinearColor(.7f, .08f, .4f); }
		Color.A = 1;
		FCanvasTileItem Tile(FVector2D(24 + Cell * (I % Columns), Top + Cell * (Rows - 1 - I / Columns)),
			FVector2D(FMath::Max(1.f, Cell - 1.f)), Color);
		Canvas.DrawItem(Tile);
	}
	Top += Rows * Cell + 4;
	const auto& S = TerrainStats;
	Text(FString::Printf(TEXT("%s  视锥 %d/%d  预取 %d  延后 %d"), S.bGPU ? TEXT("GPU VF") : TEXT("无图形资源"),
		Candidates, S.Chunks, S.Predicted, S.Deferred));
	Text(TEXT("L0→4  绿 蓝 紫 橙 灰   暗色为视锥外"));
	Text(FString::Printf(TEXT("拓扑 %llu  其中接缝 %llu  渐变 %llu"), S.TopologyChanges, S.SeamChanges, S.MorphChanges));
	Text(FString::Printf(TEXT("高度 %.1f KiB  属性 %.1f KiB  光追更新 %llu"), S.HeightBytes / 1024., S.AttributeBytes / 1024., S.RayUpdates));
}
#endif

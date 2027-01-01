// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainRenderCache.h"

void FWSFTerrainRenderCache::MarkCell(int32 X, int32 Y)
{
	const FIntPoint Key(X / WSFTerrainChunkGrid::Side, Y / WSFTerrainChunkGrid::Side);
	const FIntRect Cell(X, Y, X + 1, Y + 1);
	if (auto* Existing = HeightRects.Find(Key)) { Existing->Union(Cell); }
	else { HeightRects.Add(Key, Cell); }
}

TArray<FIntRect> FWSFTerrainRenderCache::TakeHeightRects()
{
	TArray<FIntRect> Result;
	if (HeightRects.IsEmpty()) { return Result; }
	// 密集形变（例如连续堤坝）优先合为一次上传；稀疏更新按不相交的分区分别提交。
	int64 Pixels = 0;
	FIntRect Total = HeightRects.CreateConstIterator().Value();
	for (const auto& Pair : HeightRects)
	{
		Total.Union(Pair.Value);
		Pixels += int64(Pair.Value.Width()) * Pair.Value.Height();
	}
	if (int64(Total.Width()) * Total.Height() <= Pixels * 2) { Result.Add(Total); }
	else { HeightRects.GenerateValueArray(Result); }
	HeightRects.Reset();
	return Result;
}

FWSFTerrainBlend FWSFTerrainRenderCache::BlendFor(FIntPoint Size, int32 I,
	const TArray<uint8>& Levels, const TArray<float>& Alphas)
{
	auto Edge = [&](int32 J)
	{
		if (Levels[I] == Levels[J]) { return FMath::Min(Alphas[I], Alphas[J]); }
		return Levels[I] < Levels[J] ? Alphas[I] : Alphas[J];
	};
	const float A = Alphas[I];
	return {A, FVector4f(I % Size.X ? Edge(I - 1) : A, (I + 1) % Size.X ? Edge(I + 1) : A,
		I >= Size.X ? Edge(I - Size.X) : A, I + Size.X < Levels.Num() ? Edge(I + Size.X) : A)};
}

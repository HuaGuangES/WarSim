// Copyright WarSim Team. All Rights Reserved.

#pragma once

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/MeshComponent.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "Terrain/WSFTerrainRenderCache.h"

/**
 * 只读测试探针。分块持有的是共享索引区间和绘制参数，这里按指定编号解码一个顶点，
 * 不建第二份地面。验证贴地时从提交的索引直接取三角形，与运行时按格定位的路径独立。
 * 碰撞和水面仍直接检查各自的组件数据。
 */
struct FWSFTerrainProbe
{
	const AWSFDynamicBattleTerrainActor* Terrain;
	const FWSFBattleField25D* Field;
	UMeshComponent* Component;
	int32 Index;

	bool operator==(const FWSFTerrainProbe&) const = default;

	struct FVertex
	{
		FVector3d Position;
		FVector3f Normal;
		FVector4f Color;
		FVector2f UV;
		bool operator==(const FVertex&) const = default;
	};

	const FWSFTerrainRenderCache::FTile& Tile() const { return Terrain->GetTerrainSurfaceComponent()->RenderCache->Tiles[Index]; }
	const FWSFTerrainGrid& Grid() const { return *Tile().Grid; }
	int32 TriangleCount() const { return Terrain->GetDisplayChunkCounts(Index).Y; }

	/** 逐顶点、逐索引对照两次提交。增量和全量预览可以来自不同的 Actor 和缓冲。 */
	bool SameSurface(const FWSFTerrainProbe& Other) const
	{
		if (Terrain->GetDisplayChunk(Index) != Component || Other.Terrain->GetDisplayChunk(Other.Index) != Other.Component
			|| !Component->IsVisible() || !Other.Component->IsVisible()
			|| Terrain->GetDisplayChunkCounts(Index) != Other.Terrain->GetDisplayChunkCounts(Other.Index)
			|| Grid().Level != Other.Grid().Level || Grid().Mask != Other.Grid().Mask) { return false; }
		TArray<uint16> Ids, OtherIds, Indices, OtherIndices;
		Grid().Compact(Ids, Indices);
		Other.Grid().Compact(OtherIds, OtherIndices);
		if (Ids != OtherIds || Indices != OtherIndices) { return false; }
		for (uint16 Id : Ids)
		{
			if (Read(Id) != Other.Read(Id)) { return false; }
		}
		return true;
	}

	FVertex Read(uint16 Id) const
	{
		using namespace WSFTerrainChunkGrid;
		const FIntPoint Start = Bounds(*Field, Count(*Field), Index).Min;
		const FIntPoint Cells(Field->GridWidth, Field->GridHeight);
		const auto Point = FWSFTerrainRenderCache::Decode(Grid(), Start, Cells, Id);
		const FVector2f XY = Point.XY;
		const float Alpha = Tile().Blend.At(Point);
		FVertex Result;
		float Height;
		Terrain->InspectDisplayPoint(*Field, XY, Height, Result.Color, Result.Normal);
		const FVector2f A = Point.MinXY, B = Point.MaxXY;
		if (Alpha > 0.f && ((XY.X != A.X && XY.X != B.X) || (XY.Y != A.Y && XY.Y != B.Y)))
		{
			// 父面使用物理坐标重心。法线先按相同三角形插值，与当前法线混合后再归一化。
			const auto Pair = FWSFTerrainRenderCache::SamplePair(Point, [&](float X, float Y)
			{
				if (XY == FVector2f(X, Y)) { return Height; }
				float Z;
				FVector4f Color;
				FVector3f Normal;
				Terrain->InspectDisplayPoint(*Field, {X, Y}, Z, Color, Normal);
				return Z;
			});
			Height = FMath::Lerp(Pair.X, Pair.Y, Alpha);
			auto NormalAt = [&](FVector2f P)
			{
				float Z;
				FVector4f Color;
				FVector3f Normal;
				Terrain->InspectDisplayPoint(*Field, P, Z, Color, Normal);
				return Normal;
			};
			const float U = (XY.X - A.X) / (B.X - A.X);
			const float V = (XY.Y - A.Y) / (B.Y - A.Y);
			const FVector2f C = U > V ? FVector2f(B.X, A.Y) : FVector2f(A.X, B.Y);
			const FVector3f Parent = NormalAt(A) * (1.f - FMath::Max(U, V)) + NormalAt(B) * FMath::Min(U, V)
				+ NormalAt(C) * FMath::Abs(U - V);
			Result.Normal = FMath::Lerp(Result.Normal, Parent, Alpha).GetSafeNormal();
		}
		Result.Position = FVector3d(Field->Origin2D.X + double(XY.X) * Field->CellSize,
			Field->Origin2D.Y + double(XY.Y) * Field->CellSize, Height);
		Result.UV = FVector2f(XY.X / Cells.X, XY.Y / Cells.Y);
		return Result;
	}

	FVertex Regular(int32 X, int32 Y) const
	{
		const auto& G = Grid();
		return Read(uint16(FMath::Min(X << G.Level, G.Size.X * 2)
			+ FMath::Min(Y << G.Level, G.Size.Y * 2) * G.MasterStride));
	}

	FVertex Last() const
	{
		const auto& G = Grid();
		return Read(uint16(2 * (G.Size.X + G.Size.Y * G.MasterStride)));
	}

	FVector3d TriangleCenter(int32 Face) const
	{
		const auto& G = Grid();
		const uint16* Tri = G.Family->Indices.GetData() + G.FirstIndex + 3 * Face;
		return (Read(Tri[0]).Position + Read(Tri[1]).Position + Read(Tri[2]).Position) / 3.;
	}
};

namespace WSFTerrainChunkTests
{
	inline TArray<FWSFTerrainProbe> Display(const AWSFDynamicBattleTerrainActor& Terrain, const FWSFBattleField25D& Field)
	{
		TArray<FWSFTerrainProbe> Result;
		for (int32 I = 0; I < Terrain.GetDisplayLODLevels().Num(); ++I)
		{
			if (auto* Part = Terrain.GetDisplayChunk(I); Part && Part->IsVisible())
			{
				Result.Add(FWSFTerrainProbe{&Terrain, &Field, Part, I});
			}
		}
		return Result;
	}
}

#endif

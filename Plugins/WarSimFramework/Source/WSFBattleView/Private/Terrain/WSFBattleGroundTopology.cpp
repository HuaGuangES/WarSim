// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Terrain/WSFBattleGroundPatch.h"

/**
 * @file WSFBattleGroundTopology.cpp
 * @brief 在顶点分配前核算全图拓扑。预览、战斗、局部形变共用同一套限额，不改变逻辑格或视觉分块。
 */

bool AWSFDynamicBattleTerrainActor::MatchesTopology(const FWSFBattleField25D& Field) const
{
	return bHasBuiltTopology && Field.GridWidth == CachedGridWidth && Field.GridHeight == CachedGridHeight
		&& Field.Origin2D == CachedOrigin && Field.CellSize == CachedCellSize;
}

bool AWSFDynamicBattleTerrainActor::UpdatePatchLevels(const FWSFBattleField25D& Field, const FIntRect* DirtyCells)
{
	const int32 Width = Field.GridWidth - 1;
	const int32 Height = Field.GridHeight - 1;
	bool bChanged = PatchLevels.Num() != Width * Height;
	PatchLevels.SetNumZeroed(Width * Height, EAllowShrinking::No);
	// 完整刷新时从头计数。预览拖动期间只增减脏区内的面片，避免逐笔扫描全图。
	const bool bRecount = !DirtyCells || bChanged || !MatchesTopology(Field) || PatchLevelCounts.IsEmpty();
	if (bRecount)
	{
		PatchLevelCounts.Init(0, WSFBattleGroundPatch::MaxLevel + 1);
	}
	FIntRect Patches(0, 0, Width, Height);
	if (!bRecount && !bChanged && DirtyCells)
	{
		// 每个改动格都是至多四个面片的角点。左下角可能比改动范围早一列或一行。
		Patches.Clip(FIntRect(DirtyCells->Min - FIntPoint(1, 1), DirtyCells->Max));
	}
	for (int32 Y = Patches.Min.Y; Y < Patches.Max.Y; ++Y)
	{
		for (int32 X = Patches.Min.X; X < Patches.Max.X; ++X)
		{
			uint8& Level = PatchLevels[Y * Width + X];
			const uint8 NewLevel = WSFBattleGroundPatch::ChooseLevel(Field, X, Y);
			if (!bRecount)
			{
				--PatchLevelCounts[Level];
			}
			++PatchLevelCounts[NewLevel];
			// 高于上限的请求仍保留真实档位，局部地形变平后可以恢复精度。
			bChanged |= FMath::Min(Level, PatchLevelLimit) != FMath::Min(NewLevel, PatchLevelLimit);
			Level = NewLevel;
		}
	}
	const uint8 Limit = WSFBattleGroundPatch::ChooseMeshLimit(Field.GridWidth, Field.GridHeight, PatchLevelCounts);
	bChanged |= Limit != PatchLevelLimit;
	PatchLevelLimit = Limit;
	return bChanged;
}

void AWSFDynamicBattleTerrainActor::RebuildMeshTopology(const FWSFBattleField25D& Field)
{
	// 新场地可能只改变原点或尾块宽度，区块总数恰好相等时也需要重置原顶点位置。
	if (UsesChunks() && (CachedGridWidth != Field.GridWidth || CachedGridHeight != Field.GridHeight
		|| CachedOrigin != Field.Origin2D || CachedCellSize != Field.CellSize))
	{
		ResetChunks();
	}
	CachedGridWidth = Field.GridWidth;
	CachedGridHeight = Field.GridHeight;

	CachedOrigin = Field.Origin2D;
	CachedCellSize = Field.CellSize;

	PatchVertices.Reset();
	BuildGridTopology(Field, false);
	bHasBuiltTopology = true;
}

/** 地面记录格内细分点供形变和着色插值。水面使用同一套编号，延迟到首次出现水或冰才分配。 */
void AWSFDynamicBattleTerrainActor::BuildGridTopology(const FWSFBattleField25D& Field, bool bWater)
{
	using namespace UE::Geometry;
	FDynamicMesh3& EditMesh = *(bWater ? WaterMeshComponent : GroundMeshComponent)->GetMesh();
	// 高度样本位于格心。两侧各补一排边界顶点，覆盖首尾半格并沿用最近格心的高度。
	const int32 NumVertsX = CachedGridWidth + 2;
	const int32 NumVertsY = CachedGridHeight + 2;
	const int32 TotalVertices = NumVertsX * NumVertsY;

	EditMesh.Clear();
	EditMesh.EnableAttributes();
	EditMesh.Attributes()->EnablePrimaryColors();

	FDynamicMeshNormalOverlay* NormalOverlay = EditMesh.Attributes()->PrimaryNormals();
	FDynamicMeshUVOverlay* UVOverlay = EditMesh.Attributes()->PrimaryUV();
	FDynamicMeshColorOverlay* ColorOverlay = EditMesh.Attributes()->PrimaryColors();

	auto AddVertex = [&](const FVector3d& Position, const FVector2f& UV)
	{
		const int32 Id = EditMesh.AppendVertex(Position);
		if (NormalOverlay)
		{
			NormalOverlay->AppendElement(FVector3f(0.0f, 0.0f, 1.0f));
		}
		if (UVOverlay)
		{
			UVOverlay->AppendElement(UV);
		}
		if (ColorOverlay)
		{
			ColorOverlay->AppendElement(FVector4f(0.2f, 0.3f, 0.15f, 1.0f));
		}
		return Id;
	};

	auto AddTriangle = [&](int32 A, int32 B, int32 C)
	{
		const int32 Id = EditMesh.AppendTriangle(A, B, C);
		check(Id >= 0);
		const FIndex3i Indices(A, B, C);
		if (NormalOverlay)
		{
			NormalOverlay->SetTriangle(Id, Indices);
		}
		if (UVOverlay)
		{
			UVOverlay->SetTriangle(Id, Indices);
		}
		if (ColorOverlay)
		{
			ColorOverlay->SetTriangle(Id, Indices);
		}
	};

	for (int32 Vy = 0; Vy < NumVertsY; ++Vy)
	{
		const float GridY = FMath::Clamp(Vy - 0.5f, 0.0f, static_cast<float>(CachedGridHeight));
		const float WorldY = Field.Origin2D.Y + GridY * Field.CellSize;
		const float VCoord = GridY / CachedGridHeight;

		for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
		{
			const float GridX = FMath::Clamp(Vx - 0.5f, 0.0f, static_cast<float>(CachedGridWidth));
			const float WorldX = Field.Origin2D.X + GridX * Field.CellSize;
			const float UCoord = GridX / CachedGridWidth;

			AddVertex(FVector3d(WorldX, WorldY, 0.0), FVector2f(UCoord, VCoord));
		}
	}

	check(EditMesh.VertexCount() == TotalVertices);
	TArray<int32> VertexIds;
	for (int32 Cy = 0; Cy < NumVertsY - 1; ++Cy)
	{
		for (int32 Cx = 0; Cx < NumVertsX - 1; ++Cx)
		{
			const int32 V00 = Cy * NumVertsX + Cx;
			const int32 V01 = V00 + 1;
			const int32 V10 = (Cy + 1) * NumVertsX + Cx;
			const int32 V11 = V10 + 1;

			// 外围半格只沿单轴变化，不需要细分。平缓区域保留原来的两个三角形。
			const bool bInterior = Cx > 0 && Cx < CachedGridWidth && Cy > 0 && Cy < CachedGridHeight;
			const uint8 Level = bInterior
				? FMath::Min(PatchLevels[(Cy - 1) * (CachedGridWidth - 1) + Cx - 1], PatchLevelLimit) : 0;
			if (Level == 0)
			{
				AddTriangle(V00, V11, V01);
				AddTriangle(V00, V10, V11);
				continue;
			}

			const auto& Pattern = WSFBattleGroundPatch::GetPattern(Level);
			VertexIds.Reset(Pattern.Points.Num());
			VertexIds.Append({ V00, V01, V10, V11 });
			for (int32 Index = 4; Index < Pattern.Points.Num(); ++Index)
			{
				const FVector2f UV = Pattern.Points[Index];
				const float GridX = Cx - 0.5f + UV.X;
				const float GridY = Cy - 0.5f + UV.Y;
				const FVector3d Position(Field.Origin2D.X + GridX * Field.CellSize,
					Field.Origin2D.Y + GridY * Field.CellSize, 0.0);
				VertexIds.Add(AddVertex(Position, FVector2f(GridX / CachedGridWidth, GridY / CachedGridHeight)));
				if (!bWater)
				{
					PatchVertices.Add({ V00, UV });
				}
			}
			for (const FIntVector& Tri : Pattern.Triangles)
			{
				AddTriangle(VertexIds[Tri.X], VertexIds[Tri.Y], VertexIds[Tri.Z]);
			}
		}
	}
}

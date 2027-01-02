// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFBattleTerrainChanges.h"
#include "Terrain/WSFBattleWaterMeshComponent.h"
#include "Terrain/WSFTerrainChunkGrid.h"

/**
 * @file WSFBattleGroundTopology.cpp
 * @brief 在顶点分配前核算全图拓扑。战斗拾取和水面共用限额，不改变逻辑格或视觉分块。
 */

bool AWSFDynamicBattleTerrainActor::UpdatePatchLevels(const FWSFBattleField25D& Field)
{
	const int32 Width = Field.GridWidth - 1;
	const int32 Height = Field.GridHeight - 1;
	const bool bInitial = !Surface->bHasBuiltTopology || PatchLevels.Num() != Width * Height;
	bool bChanged = bInitial;
	if (bInitial)
	{
		PatchLevels.Init(0, Width * Height);
		PatchLevelCounts.Init(0, WSFBattleGroundPatch::MaxLevel + 1);
		PatchLevelCounts[0] = Width * Height;
	}
	// 以左下格归属面片。变化集已扩到相邻块，共边的四角都能参与重算。
	constexpr int32 Side = WSFTerrainChunkGrid::Side;
	for (int32 Y = 0; Y < Height; ++Y)
	{
		for (int32 X = 0; X < Width; ++X)
		{
			if (!bInitial && !Changes->Blocks[(Y / Side) * Changes->Size.X + X / Side].bPatchLevels)
			{
				X = (X / Side + 1) * Side - 1;
				continue;
			}
			uint8& Level = PatchLevels[Y * Width + X];
			const uint8 NewLevel = WSFBattleGroundPatch::ChooseLevel(Field, X, Y);
			if (Level == NewLevel) { continue; }
			--PatchLevelCounts[Level];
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

/** 地面记录格内细分点供形变插值。水面使用同一套编号，延迟到首次出现水或冰才分配。 */
void AWSFDynamicBattleTerrainActor::BuildGridTopology(const FWSFBattleField25D& Field, bool bWater)
{
	using namespace UE::Geometry;
	FDynamicMesh3& EditMesh = *(bWater ? WaterMeshComponent : GroundMeshComponent)->GetMesh();
	// 高度样本位于格心。两侧各补一排边界顶点，覆盖首尾半格并沿用最近格心的高度。
	const int32 NumVertsX = Field.GridWidth + 2;
	const int32 NumVertsY = Field.GridHeight + 2;
	const int32 TotalVertices = NumVertsX * NumVertsY;

	EditMesh.Clear();
	TUniquePtr<FMeshRenderDecomposition> Groups;
	if (bWater)
	{
		Groups = MakeUnique<FMeshRenderDecomposition>();
		Groups->Initialize(Changes->Blocks.Num());
	}
	else { PatchVertices.Reset(); }
	// 只有可见的水面需要法线、UV 和颜色。拾取碰撞保留位置与三角形即可。
	FDynamicMeshNormalOverlay* NormalOverlay = nullptr;
	FDynamicMeshUVOverlay* UVOverlay = nullptr;
	FDynamicMeshColorOverlay* ColorOverlay = nullptr;
	if (bWater)
	{
		EditMesh.EnableAttributes();
		EditMesh.Attributes()->EnablePrimaryColors();
		NormalOverlay = EditMesh.Attributes()->PrimaryNormals();
		UVOverlay = EditMesh.Attributes()->PrimaryUV();
		ColorOverlay = EditMesh.Attributes()->PrimaryColors();
	}
	else { EditMesh.DiscardAttributes(); }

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

	FMeshRenderDecomposition::FGroup* Group = nullptr;
	auto AddTriangle = [&](int32 A, int32 B, int32 C)
	{
		const int32 Id = EditMesh.AppendTriangle(A, B, C);
		check(Id >= 0);
		if (Group) { Group->Triangles.Add(Id); }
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
		const float GridY = FMath::Clamp(Vy - 0.5f, 0.0f, static_cast<float>(Field.GridHeight));
		const float WorldY = Field.Origin2D.Y + GridY * Field.CellSize;
		const float VCoord = GridY / Field.GridHeight;

		for (int32 Vx = 0; Vx < NumVertsX; ++Vx)
		{
			const float GridX = FMath::Clamp(Vx - 0.5f, 0.0f, static_cast<float>(Field.GridWidth));
			const float WorldX = Field.Origin2D.X + GridX * Field.CellSize;
			const float UCoord = GridX / Field.GridWidth;

			AddVertex(FVector3d(WorldX, WorldY, 0.0), FVector2f(UCoord, VCoord));
		}
	}

	check(EditMesh.VertexCount() == TotalVertices);
	TArray<int32> VertexIds;
	for (int32 Cy = 0; Cy < NumVertsY - 1; ++Cy)
	{
		for (int32 Cx = 0; Cx < NumVertsX - 1; ++Cx)
		{
			// 以四边形左下角所属区间分组。右、上边界半格并入尾块，保持原有冰面三角编号。
			if (bWater && Cx % WSFTerrainChunkGrid::Side == 0)
			{
				const int32 Row = FMath::Min(Cy / WSFTerrainChunkGrid::Side, Changes->Size.Y - 1);
				const int32 Col = FMath::Min(Cx / WSFTerrainChunkGrid::Side, Changes->Size.X - 1);
				const int32 Block = Row * Changes->Size.X + Col;
				Group = &Groups->GetGroup(Block);
				if (Group->Triangles.IsEmpty())
				{
					Changes->Blocks[Block].WaterTriangle = EditMesh.TriangleCount();
				}
			}
			const int32 V00 = Cy * NumVertsX + Cx;
			const int32 V01 = V00 + 1;
			const int32 V10 = (Cy + 1) * NumVertsX + Cx;
			const int32 V11 = V10 + 1;

			// 外围半格只沿单轴变化，不需要细分。平缓区域保留原来的两个三角形。
			const bool bInterior = Cx > 0 && Cx < Field.GridWidth && Cy > 0 && Cy < Field.GridHeight;
			const uint8 Level = bInterior
				? FMath::Min(PatchLevels[(Cy - 1) * (Field.GridWidth - 1) + Cx - 1], PatchLevelLimit) : 0;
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
				VertexIds.Add(AddVertex(Position, FVector2f(GridX / Field.GridWidth, GridY / Field.GridHeight)));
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
	if (bWater)
	{
		Groups->BuildAssociations(&EditMesh);
		CastChecked<UWSFBattleWaterMeshComponent>(WaterMeshComponent.Get())->SetWaterGroups(MoveTemp(Groups));
	}
}

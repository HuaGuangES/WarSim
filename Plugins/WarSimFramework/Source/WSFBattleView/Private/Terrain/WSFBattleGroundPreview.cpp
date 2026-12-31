// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Algo/BinarySearch.h"
#include "BattleField/WSFBattleField25D.h"
#include "Components/DynamicMeshComponent.h"
#include "Components/MeshRenderDecomposition.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Materials/MaterialInterface.h"
#include "Terrain/WSFBattleGroundPatch.h"
#include "Terrain/WSFTerrainProfile.h"

/**
 * @file WSFBattleGroundPreview.cpp
 * @brief 场地静态预览。与战局共享地面拓扑、地貌和宿主材质，不创建仿真、不缓存资产引用。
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
		// 分块记录持有组件材质的非拥有指针。必须在同一次调用中换掉旧记录。
		if (bHasPreviewBuffers)
		{
			RefreshGroundBuffers();
		}
	}
	if (GroundPaletteColors != PaletteColors)
	{
		GroundPaletteColors = PaletteColors;
		bGroundPaletteDirty = true;
	}
}

void AWSFDynamicBattleTerrainActor::RefreshGroundBuffers()
{
	if (!bGroundPreview && !bHasPreviewBuffers)
	{
		GroundMeshComponent->NotifyMeshUpdated();
		return;
	}

	// 预览拓扑按行追加三角形。把连续三角形打成独立渲染缓冲，局部修改只上传接触到的块。
	// 组件一旦采用外部分块便要求每次拓扑改变时重建映射，转回战局时合为单块。
	const auto* Mesh = GroundMeshComponent->GetMesh();
	const int32 TrianglesPerGroup = bGroundPreview ? 4096 : Mesh->TriangleCount();
	auto Groups = MakeUnique<FMeshRenderDecomposition>();
	Groups->Initialize(FMath::DivideAndRoundUp(Mesh->TriangleCount(), TrianglesPerGroup));
	for (int32 Index = 0; Index < Groups->Num(); ++Index)
	{
		auto& Group = Groups->GetGroup(Index);
		Group.Material = GroundMeshComponent->GetMaterial(0);
		const int32 First = Index * TrianglesPerGroup;
		const int32 Last = FMath::Min(First + TrianglesPerGroup, Mesh->TriangleCount());
		Group.Triangles.Reserve(Last - First);
		for (int32 Id = First; Id < Last; ++Id)
		{
			Group.Triangles.Add(Id);
		}
	}
	Groups->BuildAssociations(Mesh);
	GroundMeshComponent->SetExternalDecomposition(MoveTemp(Groups));
	bHasPreviewBuffers = true;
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
		bSavedGroundSelectable = GroundMeshComponent->bSelectable;
		bSavedWaterSelectable = WaterMeshComponent->bSelectable;
		GroundMeshComponent->bSelectable = false;
		WaterMeshComponent->bSelectable = false;
	}
	GroundMeshComponent->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	WaterMeshComponent->SetVisibility(false, false);
	if (!CanPreviewField(Field))
	{
		ResetChunks();
		bHasBuiltTopology = false;
		GroundMeshComponent->SetVisibility(false, false);
		return;
	}
	GroundMeshComponent->SetVisibility(!UsesChunks(), false);
	if (UsesChunks())
	{
		// 分块预览没有拾取碰撞，无需再生成全图地面或水面。
		UpdateChunks(Field, Palette, nullptr, DirtyCells, bNewGrid || bGroundPaletteDirty || !DirtyCells);
		PendingWeightCells = FIntRect(0, 0, 0, 0);
		CachedGridWidth = Field.GridWidth;
		CachedGridHeight = Field.GridHeight;
		CachedOrigin = Field.Origin2D;
		CachedCellSize = Field.CellSize;
		bHasBuiltTopology = true;
		bGroundPaletteDirty = false;
		return;
	}

	const FIntRect Bounds(0, 0, Field.GridWidth, Field.GridHeight);
	FIntRect Cells = Bounds;
	if (!bNewGrid && !bGroundPaletteDirty && DirtyCells)
	{
		Cells.Clip(*DirtyCells);
		if (Cells.Width() <= 0 || Cells.Height() <= 0)
		{
			return;
		}
	}

	// 新场地即使尺寸不同也可能碰巧拥有相同数量的面片，先计算所有档位再决定是否重建。
	const bool bLevelsChanged = UpdatePatchLevels(Field, &Cells);
	const bool bRebuild = bNewGrid || bLevelsChanged;
	if (bRebuild)
	{
		RebuildMeshTopology(Field);
		Cells = Bounds;
	}
	else
	{
		// 相邻格的坡度底色、共享三角形的顶点法线也可能改变。外扩一圈后再收集相连细分点。
		Cells.InflateRect(1);
		Cells.Clip(Bounds);
	}

	const bool bFull = Cells == Bounds;
	TArray<int32> Vertices;
	const bool bMoved = UpdatePreviewVertices(Field, Palette, Cells, bFull ? nullptr : &Vertices);
	bGroundPaletteDirty = false;
	auto& Mesh = *GroundMeshComponent->GetMesh();
	using UE::Geometry::FMeshNormals;
	if (bFull)
	{
		if (bRebuild || bMoved)
		{
			FMeshNormals::QuickRecomputeOverlayNormals(Mesh);
		}
		if (bRebuild)
		{
			RefreshGroundBuffers();
		}
		else if (bMoved)
		{
			GroundMeshComponent->FastNotifyPositionsUpdated(true, true, false);
		}
		else
		{
			GroundMeshComponent->FastNotifyColorsUpdated();
		}
		return;
	}

	EMeshRenderAttributeFlags Changes = EMeshRenderAttributeFlags::VertexColors;
	if (bMoved)
	{
		// 拓扑构建时每个顶点只有一个同号法线元素，邻接面共用，局部重算法线不会产生硬缝。
		FMeshNormals::RecomputeOverlayElementNormals(Mesh, Vertices);
		Changes |= EMeshRenderAttributeFlags::Positions | EMeshRenderAttributeFlags::VertexNormals;
	}
	GroundMeshComponent->FastNotifyVerticesUpdated(Vertices, Changes);
}

bool AWSFDynamicBattleTerrainActor::UpdatePreviewVertices(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FIntRect& Cells, TArray<int32>* OutVertices)
{
	EGroundStyle Styles[256] = {};
	for (int32 Index = 0; Index < FMath::Min(Palette.Num(), 256); ++Index)
	{
		Styles[Index] = ResolveGroundStyle(Palette[Index]);
	}

	auto& Mesh = *GroundMeshComponent->GetMesh();
	auto* Colors = Mesh.Attributes()->PrimaryColors();
	const bool bPreviewLight = GroundMeshComponent->GetMaterial(0)
		== GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent()->GetMaterial(0);
	bool bMoved = false;
	auto Write = [&](int32 Id, double Z, FVector4f Color)
	{
		FVector3d Position = Mesh.GetVertex(Id);
		if (Position.Z != Z)
		{
			Position.Z = Z;
			Mesh.SetVertex(Id, Position);
			bMoved = true;
		}
		Colors->SetElement(Id, Color);
		if (OutVertices)
		{
			OutVertices->Add(Id);
		}
	};

	// 第一排和最后一排顶点位于场地外框，复制最近格心的高程和颜色。
	const int32 Stride = Field.GridWidth + 2;
	const int32 FirstX = Cells.Min.X == 0 ? 0 : Cells.Min.X + 1;
	const int32 FirstY = Cells.Min.Y == 0 ? 0 : Cells.Min.Y + 1;
	const int32 EndX = Cells.Max.X == Field.GridWidth ? Stride : Cells.Max.X + 1;
	const int32 EndY = Cells.Max.Y == Field.GridHeight ? Field.GridHeight + 2 : Cells.Max.Y + 1;
	for (int32 Y = FirstY; Y < EndY; ++Y)
	{
		const int32 Cy = FMath::Clamp(Y - 1, 0, Field.GridHeight - 1);
		for (int32 X = FirstX; X < EndX; ++X)
		{
			const int32 Cx = FMath::Clamp(X - 1, 0, Field.GridWidth - 1);
			const auto& Cell = Field.GetCell(Cx, Cy);
			auto Color = ComputeGroundBaseColor(Field, Styles[Cell.TerrainPaletteIndex], Cx, Cy, false);
			if (bPreviewLight)
			{
				// 空关卡没有场景光。仅对默认预览材质模拟左上方的斜光，平地保留原色。
				// 自定义材质自行决定如何使用顶点色，预览不会向场景添加灯光。
				const FVector2f Slope = Field.SampleSlopeGradient(Field.CellToWorldCenter(Cx, Cy));
				const float Light = (1.f + .85f * Slope.X + .55f * Slope.Y) / FMath::Sqrt(1.f + Slope.SizeSquared());
				Color *= FMath::Clamp(Light, .36f, 1.45f);
			}
			Write(Y * Stride + X, Cell.BaseHeight, FVector4f(Color.R, Color.G, Color.B, 1.f));
		}
	}

	// 各面片的细分点按左下角编号有序。逐行二分定位，局部更新无需扫描全图的细分点。
	const int32 BaseCount = Stride * (Field.GridHeight + 2);
	const int32 LastPatchRow = FMath::Min(Cells.Max.Y, Field.GridHeight - 1);
	for (int32 Y = FMath::Max(1, Cells.Min.Y); Y <= LastPatchRow && !PatchVertices.IsEmpty(); ++Y)
	{
		const int32 FirstCorner = Y * Stride + FMath::Max(1, Cells.Min.X);
		const int32 LastCorner = Y * Stride + Cells.Max.X;
		int32 Index = Algo::LowerBoundBy(PatchVertices, FirstCorner, &FPatchVertex::Corner);
		for (; Index < PatchVertices.Num() && PatchVertices[Index].Corner <= LastCorner; ++Index)
		{
			const FPatchVertex& Point = PatchVertices[Index];
			const FVector3d Position = Mesh.GetVertex(BaseCount + Index);
			const float Z = Field.SampleGroundHeight(FVector2f(Position.X, Position.Y));
			const int32 A = Point.Corner;
			const int32 C = A + Stride;
			const FVector4f Color = FMath::BiLerp(Colors->GetElement(A), Colors->GetElement(A + 1),
				Colors->GetElement(C), Colors->GetElement(C + 1), Point.UV.X, Point.UV.Y);
			Write(BaseCount + Index, Z, Color);
		}
	}
	return bMoved;
}

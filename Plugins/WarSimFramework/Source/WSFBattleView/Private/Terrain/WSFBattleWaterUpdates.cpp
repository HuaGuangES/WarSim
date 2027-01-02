// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Algo/BinarySearch.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "DynamicMesh/MeshNormals.h"
#include "Terrain/WSFBattleTerrainChanges.h"
#include "Terrain/WSFTerrainChunkGrid.h"

void AWSFDynamicBattleTerrainActor::UpdateMeshPatches(
	const FWSFBattleField25D& Field, bool bRebuildGround, bool bRebuildWater)
{
	using namespace UE::Geometry;
	const int32 Stride = Field.GridWidth + 2;
	const int32 Count = Stride * (Field.GridHeight + 2);
	auto& Ground = *GroundMeshComponent->GetMesh();
	auto& Water = *WaterMeshComponent->GetMesh();
	auto* Colors = Water.VertexCount() ? Water.Attributes()->PrimaryColors() : nullptr;
	TBitArray<> Normals;
	TBitArray<> Groups(false, Changes->Blocks.Num());
	const FIntRect Grid(0, 0, Stride, Field.GridHeight + 2);

	// 四角的障碍抬升、水深和干坡下沉量均相对地床插值。变形时先按原世界坐标重新采样高程。
	auto Update = [&](int32 Index, bool bGround, bool bWater, bool bTint)
	{
#if WITH_DEV_AUTOMATION_TESTS
		++SyncedPatchVertices;
#endif
		const FPatchVertex& Point = PatchVertices[Index];
		const int32 Id = Count + Index;
		const int32 A = Point.Corner;
		const int32 B = A + 1, C = A + Stride, D = C + 1;
		const float U = Point.UV.X, V = Point.UV.Y;
		if (bGround || bWater)
		{
			const int32 X = A % Stride - 1, Y = A / Stride - 1;
			FVector3d Position = Ground.GetVertex(Id);
			const double BaseZ = Field.SampleGroundHeight(FVector2f(Position.X, Position.Y));
			auto Move = [&](FDynamicMesh3& Mesh)
			{
				Position.Z = BaseZ + FMath::BiLerp(
					Mesh.GetVertex(A).Z - Field.GetCell(X, Y).BaseHeight,
					Mesh.GetVertex(B).Z - Field.GetCell(X + 1, Y).BaseHeight,
					Mesh.GetVertex(C).Z - Field.GetCell(X, Y + 1).BaseHeight,
					Mesh.GetVertex(D).Z - Field.GetCell(X + 1, Y + 1).BaseHeight, U, V);
				Mesh.SetVertex(Id, Position);
			};
			if (bGround) { Move(Ground); }
			if (bWater)
			{
				Move(Water);
				if (!bRebuildWater) { Normals[Id] = true; }
			}
		}
		if (bTint)
		{
			Colors->SetElement(Id, FMath::BiLerp(Colors->GetElement(A), Colors->GetElement(B),
				Colors->GetElement(C), Colors->GetElement(D), U, V));
		}
	};

	// 细分点按左下角格号升序追加。每行二分到受影响的首个面片，包含变化顶点左边和下面的面片。
	auto UpdateRange = [&](FIntRect Area, bool bGround, bool bWater, bool bTint)
	{
		if (PatchVertices.IsEmpty() || Area.IsEmpty()) { return; }
		Area.Min -= FIntPoint(1, 1);
		Area.Clip(FIntRect(1, 1, Field.GridWidth, Field.GridHeight));
		for (int32 Y = Area.Min.Y; Y < Area.Max.Y; ++Y)
		{
			const int32 End = Y * Stride + Area.Max.X;
			int32 I = Algo::LowerBoundBy(PatchVertices, Y * Stride + Area.Min.X, &FPatchVertex::Corner);
			for (; I < PatchVertices.Num() && PatchVertices[I].Corner < End; ++I)
			{
				Update(I, bGround, bWater, bTint);
			}
		}
	};
	if (bRebuildGround || bRebuildWater)
	{
		for (int32 I = 0; I < PatchVertices.Num(); ++I) { Update(I, bRebuildGround, bRebuildWater, bRebuildWater); }
	}
	if (bRebuildWater)
	{
		// 首次进水可与局部形变同帧发生，水网新建不会重建原有的地床细分点。
		if (!bRebuildGround)
		{
			for (const auto& Block : Changes->Blocks) { UpdateRange(Block.GroundMoves, true, false, false); }
		}
		FMeshNormals::QuickRecomputeOverlayNormals(Water);
		WaterMeshComponent->NotifyMeshUpdated();
#if WITH_DEV_AUTOMATION_TESTS
		SubmittedWaterGroups += Changes->Blocks.Num();
#endif
		return;
	}

	// 每个共边顶点可能被多个缓冲引用。位置改变还会影响一圈近邻的法线，提交范围包含那些近邻的所有三角形。
	auto MarkGroups = [&](FIntRect Vertices)
	{
		constexpr int32 Side = WSFTerrainChunkGrid::Side;
		const FIntPoint First = (Vertices.Min - FIntPoint(1, 1)) / Side;
		const FIntPoint Last = (Vertices.Max - FIntPoint(1, 1)) / Side;
		for (int32 Y = FMath::Max(0, First.Y); Y <= Last.Y && Y < Changes->Size.Y; ++Y)
		{
			for (int32 X = FMath::Max(0, First.X); X <= Last.X && X < Changes->Size.X; ++X)
			{
				Groups[Y * Changes->Size.X + X] = true;
			}
		}
	};
	for (const auto& Block : Changes->Blocks)
	{
		UpdateRange(Block.GroundMoves, true, false, false);
		if (!Block.WaterMoves.IsEmpty())
		{
			// 水面每个顶点与法线叠层一一对应。仅在实际移动时记录受影响的格心和细分点。
			if (Normals.IsEmpty()) { Normals.Init(false, Water.VertexCount()); }
			UpdateRange(Block.WaterMoves, false, true, false);
			FIntRect Ring = Block.WaterMoves;
			Ring.InflateRect(1);
			Ring.Clip(Grid);
			for (int32 Y = Ring.Min.Y; Y < Ring.Max.Y; ++Y)
			{
				Normals.SetRange(Y * Stride + Ring.Min.X, Ring.Width(), true);
			}
			MarkGroups(Ring);
		}
		if (!Block.WaterTints.IsEmpty())
		{
			UpdateRange(Block.WaterTints, false, false, true);
			MarkGroups(Block.WaterTints);
		}
	}

	// UE 用三角形编号反查整个缓冲组，每组传一枚代表三角即可。无渲染代理时由组件按原路径刷新。
	TArray<int32> Triangles;
	for (TConstSetBitIterator<> It(Groups); It; ++It)
	{
		Triangles.Add(Changes->Blocks[It.GetIndex()].WaterTriangle);
	}
	if (Triangles.IsEmpty()) { return; }
	EMeshRenderAttributeFlags Flags = EMeshRenderAttributeFlags::VertexColors;
	if (!Normals.IsEmpty())
	{
		// 大范围漫灌时，一次按三角形累加比对每个顶点重复访问相邻三角形更合适。
		const int32 DirtyCount = Normals.CountSetBits();
		if (DirtyCount > Normals.Num() / 2) { FMeshNormals::QuickRecomputeOverlayNormals(Water); }
		else
		{
			TArray<int32> Elements;
			Elements.Reserve(DirtyCount);
			for (TConstSetBitIterator<> It(Normals); It; ++It) { Elements.Add(It.GetIndex()); }
			FMeshNormals::RecomputeOverlayElementNormals(Water, Elements);
		}
		Flags |= EMeshRenderAttributeFlags::Positions | EMeshRenderAttributeFlags::VertexNormals;
	}
	if (Triangles.Num() == Groups.Num()) { WaterMeshComponent->FastNotifyVertexAttributesUpdated(Flags); }
	else { WaterMeshComponent->FastNotifyTriangleVerticesUpdated(Triangles, Flags); }
#if WITH_DEV_AUTOMATION_TESTS
	SubmittedWaterGroups += Triangles.Num();
#endif
}

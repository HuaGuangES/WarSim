// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFTerrainRenderComponent.h"

#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainSceneProxy.h"

uint64 UWSFTerrainRenderComponent::PublishTerrain(FWSFTerrainRenderPacket&& Packet)
{
	check(IsInGameThread() && Packet.Grid);
	uint64 Bytes = 0;
	if (Packet.RayGrid)
	{
		// 光追位置、压缩切线、UV 和顶点色。尺寸固定时 UV 复用。
		const bool bNew = !Snapshot || !Snapshot->RayGrid || Snapshot->RayGrid->Size != Packet.RayGrid->Size;
		Bytes = uint64(Packet.RayGrid->Positions.Num()) * (bNew ? 32 : 24);
	}
	else if (Snapshot)
	{
		Packet.RayGrid = Snapshot->RayGrid;
		if (!Packet.RayColors) { Packet.RayColors = Snapshot->RayColors; }
		else { Bytes = uint64(Packet.RayColors->Num()) * sizeof(FColor); }
	}
	// 采用真实首尾半格，Z 使用保守格心范围。换档或相邻边变化不影响包围盒。
	if (!Snapshot || Snapshot->HeightRange != Packet.HeightRange || Snapshot->Origin != Packet.Origin
		|| Snapshot->CellSize != Packet.CellSize || Snapshot->Start != Packet.Start
		|| Snapshot->Grid->Size != Packet.Grid->Size || Snapshot->Cells != Packet.Cells)
	{
		auto At = [&](FIntPoint P, float Z)
		{
			return FVector(Packet.Origin.X + double(WSFTerrainChunkGrid::GridCoord(P.X, Packet.Cells.X)) * Packet.CellSize,
				Packet.Origin.Y + double(WSFTerrainChunkGrid::GridCoord(P.Y, Packet.Cells.Y)) * Packet.CellSize, Z);
		};
		LocalBounds = FBoxSphereBounds(FBox(At(Packet.Start, Packet.HeightRange.X),
			At(Packet.Start + Packet.Grid->Size, Packet.HeightRange.Y)));
		UpdateBounds();
		if (IsRenderStateCreated()) { MarkRenderTransformDirty(); }
	}
	Snapshot = MakeShared<FWSFTerrainRenderPacket, ESPMode::ThreadSafe>(MoveTemp(Packet));
	if (IsRenderStateCreated()) { MarkRenderDynamicDataDirty(); }
	return Bytes;
}

FBoxSphereBounds UWSFTerrainRenderComponent::CalcBounds(const FTransform& LocalToWorld) const
{
	return LocalBounds.TransformBy(LocalToWorld);
}

FPrimitiveSceneProxy* UWSFTerrainRenderComponent::CreateSceneProxy()
{
	return Snapshot && Snapshot->Height ? WSFTerrainRendering::Create(*this, Snapshot) : nullptr;
}

void UWSFTerrainRenderComponent::SendRenderDynamicData_Concurrent()
{
	Super::SendRenderDynamicData_Concurrent();
	if (SceneProxy && Snapshot) { WSFTerrainRendering::Submit(SceneProxy, Snapshot); }
}

void UWSFTerrainRenderComponent::OnComponentDestroyed(bool bDestroyingHierarchy)
{
	Snapshot.Reset();
	Super::OnComponentDestroyed(bDestroyingHierarchy);
}

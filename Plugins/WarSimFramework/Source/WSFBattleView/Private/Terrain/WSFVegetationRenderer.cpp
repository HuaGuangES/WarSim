// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationRenderer.h"

#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFDynamicBattleTerrainActor.h"
#include "UObject/ConstructorHelpers.h"
#include "WSFBattleWorldSubsystem.h"
#include "WSFEnvironmentTypes.h"

#include UE_INLINE_GENERATED_CPP_BY_NAME(WSFVegetationRenderer)

UWSFVegetationRenderer::UWSFVegetationRenderer()
{
	PrimaryComponentTick.bCanEverTick = true;
	PrimaryComponentTick.bStartWithTickEnabled = false;
	PrimaryComponentTick.TickGroup = TG_PostUpdateWork;
	PrimaryComponentTick.TickInterval = .2f;
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Color(
		TEXT("/Engine/EngineDebugMaterials/VertexColorMaterial.VertexColorMaterial"));
	PreviewMaterial = Color.Object;
}

void UWSFVegetationRenderer::BeginUpdate(bool bFull, bool bBattle)
{
	++UpdateIndex;
	bFullUpdate = bFull;
	bNeedsSync = bBattle;
	ShoreTiles.Reset();
	SetComponentTickEnabled(bBattle);
}

void UWSFVegetationRenderer::Submit(FWSFPlantBatch&& Batch)
{
	const TPair<FName, FIntPoint> Key(Batch.TypeId, Batch.Tile);
	if (Batch.Transforms.IsEmpty())
	{
		// 局部更新时擦掉最后一株，必须同时撤下原有批次。
		if (auto* Existing = Blocks.Find(Key))
		{
			if (Existing->Mesh.IsValid()) { Existing->Mesh->DestroyComponent(); }
			Blocks.Remove(Key);
		}
		return;
	}

	auto* Shape = IsValid(Batch.Mesh) ? Batch.Mesh : Builtin(Batch.Shape);
	if (!Shape) { return; }
	auto& Block = Blocks.FindOrAdd(Key);
	Block.LastSubmitted = UpdateIndex;
	Block.Shape = Batch.Shape;
	Block.Anchors = MoveTemp(Batch.Anchors);
	auto* Mesh = Block.Mesh.Get();
	if (!Mesh)
	{
		auto* Owner = GetOwner();
		Mesh = NewObject<UInstancedStaticMeshComponent>(Owner, NAME_None,
			RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
		Mesh->SetupAttachment(Owner->GetRootComponent());
		Mesh->SetMobility(EComponentMobility::Movable);
		Mesh->SetCanEverAffectNavigation(false);
		Mesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Mesh->SetGenerateOverlapEvents(false);
		Mesh->bSelectable = false;
		Block.Mesh = Mesh;
	}

	// 同格内移动或同密度贴地不重新分配实例缓冲。数量变化只会重建当前小块。
	Mesh->SetCastShadow(Batch.Shape != EWSFPlantShape::Grass);
	if (Mesh->GetStaticMesh() != Shape) { Mesh->SetStaticMesh(Shape); }
	const int32 End = FMath::RoundToInt(Batch.CullDistanceCm);
	if (Mesh->InstanceEndCullDistance != End) { Mesh->SetCullDistances(End - End / 5, End); }
	if (Mesh->GetMaterial(0) != (Batch.Material ? Batch.Material : Shape->GetMaterial(0)))
	{
		Mesh->SetMaterial(0, Batch.Material);
	}
	if (Mesh->GetInstanceCount() == Batch.Transforms.Num())
	{
		Mesh->BatchUpdateInstancesTransforms(0, Batch.Transforms, false, true, true);
	}
	else
	{
		Mesh->ClearInstances();
		Mesh->AddInstances(Batch.Transforms, false, false, false);
	}
	if (!Mesh->IsRegistered()) { Mesh->RegisterComponent(); }
}

int32 UWSFVegetationRenderer::CountTreesOutside(const FIntRect& Tiles) const
{
	int32 Count = 0;
	for (const auto& Pair : Blocks)
	{
		if (Pair.Value.Shape != EWSFPlantShape::Tree || Tiles.Contains(Pair.Key.Value)) { continue; }
		if (auto* Mesh = Pair.Value.Mesh.Get()) { Count += Mesh->GetInstanceCount(); }
	}
	return Count;
}

int32 UWSFVegetationRenderer::FinishUpdate(bool bClippedTrees)
{
	bTreeLimitExceeded = bClippedTrees;
	InstanceCount = 0;
	for (auto It = Blocks.CreateIterator(); It; ++It)
	{
		auto& Block = It.Value();
		auto* Mesh = Block.Mesh.Get();
		if (!Mesh || (bFullUpdate && Block.LastSubmitted != UpdateIndex))
		{
			if (Mesh) { Mesh->DestroyComponent(); }
			It.RemoveCurrent();
			continue;
		}
		InstanceCount += Mesh->GetInstanceCount();
	}
	if (!InstanceCount) { SetComponentTickEnabled(false); }
	return InstanceCount;
}

void UWSFVegetationRenderer::MarkShoreCell(int32 X, int32 Y)
{
	if (bNeedsSync || Blocks.IsEmpty()) { return; }
	// 根部在格心之间双线性插值，外扩一格同时覆盖相邻分块。跨多次水面刷新时合并去重。
	for (int32 Row = FMath::Max(0, Y - 1) / TileSize; Row <= (Y + 1) / TileSize; ++Row)
	{
		for (int32 Col = FMath::Max(0, X - 1) / TileSize; Col <= (X + 1) / TileSize; ++Col)
		{
			ShoreTiles.Add(FIntPoint(Col, Row));
		}
	}
}

void UWSFVegetationRenderer::AlignDisplayGround(const FWSFBattleField25D& Field, TConstArrayView<FIntRect> Regions)
{
	if (Blocks.IsEmpty() || Regions.IsEmpty() || !Field.IsValidGrid()) { return; }
	const auto* Ground = Cast<AWSFDynamicBattleTerrainActor>(GetOwner());
	if (!Ground || !Ground->GetDisplayGroundRevision()) { return; }

	// 显示网格多一个格心区间。首尾半格先保留，再外扩一格覆盖接缝两侧可能受影响的株位。
	// 每块只合并落在本块的脏区，相距很远的两次换档不会顺带扫描中间的树林。
	const FIntRect Intervals(0, 0, Field.GridWidth + 1, Field.GridHeight + 1);
	const FIntRect Bounds(0, 0, Field.GridWidth, Field.GridHeight);
	TMap<FIntPoint, FIntRect, TInlineSetAllocator<16>> Affected;
	for (FIntRect Cells : Regions)
	{
		Cells.Clip(Intervals);
		if (Cells.Min.X >= Cells.Max.X || Cells.Min.Y >= Cells.Max.Y) { continue; }
		Cells.InflateRect(1);
		Cells.Clip(Bounds);
		const FIntPoint First = Cells.Min / TileSize;
		const FIntPoint Last = (Cells.Max - FIntPoint(1, 1)) / TileSize;
		for (int32 Y = First.Y; Y <= Last.Y; ++Y)
		{
			for (int32 X = First.X; X <= Last.X; ++X)
			{
				const FIntPoint Tile(X, Y);
				if (auto* Previous = Affected.Find(Tile)) { Previous->Union(Cells); }
				else { Affected.Add(Tile, Cells); }
			}
		}
	}
	if (Affected.IsEmpty()) { return; }
	for (const auto& Pair : Blocks)
	{
		const auto* Cells = Affected.Find(Pair.Key.Value);
		if (!Cells) { continue; }
		auto* Mesh = Pair.Value.Mesh.Get();
		if (!Mesh) { continue; }
		const FIntPoint Origin = Pair.Key.Value * TileSize;
		FIntRect Tile(Origin, Origin + FIntPoint(TileSize, TileSize));
		Tile.Clip(Bounds);
		const bool bPartial = !Cells->Contains(Tile);
		const auto& Anchors = Pair.Value.Anchors;
		bool bChanged = false;
		for (int32 Index = 0; Index < Mesh->GetInstanceCount(); ++Index)
		{
			// 战局有原始株位，可在读取实例变换前排除；预览只保存变换，需要由坐标反查格子。
			if (bPartial && Anchors.IsValidIndex(Index) && !Cells->Contains(Anchors[Index].Cell)) { continue; }
			FTransform Instance;
			if (!Mesh->GetInstanceTransform(Index, Instance)) { continue; }
			auto P = Instance.GetLocation();
			const FVector2f XY(P.X, P.Y);
			if (bPartial && !Anchors.IsValidIndex(Index) && !Cells->Contains(Field.WorldToCell(XY))) { continue; }
			const float Height = Ground->SampleDisplayGround(Field, XY);
			if (FMath::Abs(P.Z - Height) < .01) { continue; }
			P.Z = Height;
			Instance.SetLocation(P);
			// 只改变 Z，保留实例标识、障碍句柄、已烧毁或隐藏状态和缩放。
			Mesh->UpdateInstanceTransform(Index, Instance, false, false, true);
			bChanged = true;
		}
		if (bChanged) { Mesh->MarkRenderStateDirty(); }
	}
}

void UWSFVegetationRenderer::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTick)
{
	Super::TickComponent(DeltaTime, TickType, ThisTick);
	auto* World = GetWorld();
	const auto* Battle = World ? World->GetSubsystem<UWSFBattleWorldSubsystem>() : nullptr;
	if (!Battle || !Battle->IsBattleActive()) { return; }

	const auto& Sim = Battle->GetSimulation();
	const auto& Field = Sim.GetBattleField();
	const auto& Obstacles = Sim.GetObstacleField();
	const auto CoverRevision = Sim.GetEnvironmentSimulator().GetGroundCoverRevision();
	const auto* Ground = Cast<AWSFDynamicBattleTerrainActor>(GetOwner());
	// 已有显示网格时，形变、换档和干湿切换都由提交网格时的回调精确贴地。
	// 独立植被调用方可能只提供了逻辑场地，保留原先的高度刷新逻辑。
	const bool bStandalone = !Ground || !Ground->GetDisplayGroundRevision();
	const bool bHeight = bStandalone && (bNeedsSync || LastTerrainRevision != Sim.GetGroundHeightRevision());
	const bool bSolid = bNeedsSync || LastGeometryRevision != Obstacles.GetGeometryRevision();
	const bool bCover = bNeedsSync || LastCoverRevision != CoverRevision;
	if (!bHeight && !bSolid && !bCover && ShoreTiles.IsEmpty()) { return; }
	bNeedsSync = false;
	LastTerrainRevision = Sim.GetGroundHeightRevision();
	LastGeometryRevision = Obstacles.GetGeometryRevision();
	LastCoverRevision = CoverRevision;

	// 战时形变只移动根部，不能重新随机布点。实例次序与障碍句柄保持一一对应，
	// 树干消失或区域烧尽时隐藏该实例，逻辑障碍的存亡由仿真负责。
	for (auto& Pair : Blocks)
	{
		const auto& Block = Pair.Value;
		const bool bShore = bStandalone && ShoreTiles.Contains(Pair.Key.Value);
		if (!bHeight && !bSolid && !bCover && !bShore) { continue; }
		auto* Mesh = Block.Mesh.Get();
		if (!Mesh || Mesh->GetInstanceCount() != Block.Anchors.Num()) { continue; }
		bool bChanged = false;
		for (int32 Index = 0; Index < Block.Anchors.Num(); ++Index)
		{
			const auto& Anchor = Block.Anchors[Index];
			const bool bHasObstacle = Anchor.Obstacle.IsValid();
			const bool bAlign = bHeight || (bShore && Anchor.DetailCm > 0.f);
			if (!bAlign && !(bHasObstacle ? bSolid : bCover)) { continue; }
			FTransform Transform;
			if (!Mesh->GetInstanceTransform(Index, Transform)) { continue; }
			auto P = Transform.GetLocation();
			double Z = P.Z;
			if (bAlign)
			{
				// 始终保留未限幅的原始偏移，退水后才能恢复到与地面相同的高度。
				const FVector2f XY(P.X, P.Y);
				const FVector2f Grid = (XY - Field.Origin2D) / Field.CellSize;
				const float Detail = Ground ? Ground->LimitWetDetail(Field, Grid.X, Grid.Y, Anchor.DetailCm) : Anchor.DetailCm;
				Z = Field.SampleGroundHeight(XY) + Detail;
			}
			const auto* Shape = bHasObstacle ? Obstacles.FindObstacle(Anchor.Obstacle) : nullptr;
			const bool bHidden = bHasObstacle ? (!Shape || !Shape->bEnabled) : bool(Sim.GetCellElement(Anchor.Cell).bScorchedInert);
			const double Scale = bHidden ? 0.0 : Anchor.Scale;
			if (FMath::Abs(Z - P.Z) < .01 && FMath::Abs(Scale - Transform.GetScale3D().X) < .0001) { continue; }
			P.Z = Z;
			Transform.SetLocation(P);
			if (!bHidden && Transform.GetScale3D().X < .0001)
			{
				Transform.SetRotation(FRotator(0, Anchor.YawDegrees, 0).Quaternion());
			}
			Transform.SetScale3D(FVector(Scale));
			Mesh->UpdateInstanceTransform(Index, Transform, false, false, true);
			bChanged = true;
		}
		if (bChanged) { Mesh->MarkRenderStateDirty(); }
	}
	ShoreTiles.Reset();
}

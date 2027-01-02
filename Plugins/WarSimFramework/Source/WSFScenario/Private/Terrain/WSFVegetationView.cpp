// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFVegetationView.h"

#include "Battle/WSFScenarioAssets.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialInterface.h"
#if WITH_EDITOR
#include "Terrain/WSFTerrainActor.h"
#endif
#include "Terrain/WSFTerrainSurfaceComponent.h"
#include "Terrain/WSFVegetation.h"
#include "Terrain/WSFVegetationBattle.h"
#include "Terrain/WSFVegetationRenderer.h"

namespace WSFVegetationView
{
	// 仅控制显示。更换画质后下一次完整建图生效，不反向改写密度或障碍。
	static TAutoConsoleVariable<float> DensityScale(TEXT("wsf.Vegetation.DensityScale"), 1.f,
		TEXT("纯表现与区域植被的显示比例 0~1。实体植被不参与画质抽稀。"), ECVF_Scalability);
	static constexpr int32 Edge = UWSFVegetationRenderer::TileSize;

	static EWSFPlantShape PickShape(EWSFVegetationKind Kind)
	{
		switch (Kind)
		{
		case EWSFVegetationKind::Solid: return EWSFPlantShape::Tree;
		case EWSFVegetationKind::Area: return EWSFPlantShape::Bush;
		default: return EWSFPlantShape::Grass;
		}
	}

	static int32 Render(AActor& Ground, const FWSFBattleField25D& Field, const FWSFTerrainLayers& Detail,
		const FWSFVegetationData& Data, const FIntRect* Dirty,
		bool bBattle, const TMap<uint64, FWSFObstacleId>* Handles,
		const FWSFVegetationBake* Bake = nullptr, FName OnlyType = NAME_None)
	{
		auto* World = Ground.GetWorld();
		if (!World || World->bIsTearingDown || Ground.IsActorBeingDestroyed() || !Ground.GetRootComponent()
			|| World->GetNetMode() == NM_DedicatedServer) { return 0; }

		auto* Renderer = Ground.FindComponentByClass<UWSFVegetationRenderer>();
		if (Data.Layers.IsEmpty() || !IsValid(Data.Library) || !Field.IsValidGrid())
		{
			if (Renderer)
			{
				Renderer->BeginUpdate(true, false);
				Renderer->FinishUpdate();
			}
			return 0;
		}
		if (!Renderer)
		{
			Renderer = NewObject<UWSFVegetationRenderer>(&Ground, NAME_None,
				RF_Transient | RF_DuplicateTransient | RF_TextExportTransient);
			Renderer->RegisterComponent();
#if WITH_EDITOR
			if (auto* Placement = Cast<AWSFTerrainActor>(&Ground)) { Placement->ShowVegetationComponent(*Renderer); }
#endif
			Dirty = nullptr;
		}

		FIntRect Bounds(0, 0, Field.GridWidth, Field.GridHeight);
		// 实体按整场上限核算。集中种在一角的树林也要全部可见，不能让画质选项隐藏阻挡。
		// 只在上次确实有截断时全量更新，以便擦除后能重新纳入远端树木。
		int32 SolidsLeft = FWSFVegetationBake::MaxSolids;
		bool bClippedTrees = false;
		if (Dirty && Renderer->HasClippedTrees()) { Dirty = nullptr; }
		if (Dirty)
		{
			// 地形坡度取相邻格，根部高度用双线性采样。即使触点只在边界一侧也要更新邻块。
			if (Dirty->IsEmpty()) { return Renderer->GetInstanceCount(); }
			Bounds.Clip(FIntRect(Dirty->Min - FIntPoint(1, 1), Dirty->Max + FIntPoint(1, 1)));
			if (Bounds.IsEmpty()) { return Renderer->GetInstanceCount(); }
			const FIntRect Tiles(Bounds.Min / Edge, FIntPoint(FMath::DivideAndRoundUp(Bounds.Max.X, Edge),
				FMath::DivideAndRoundUp(Bounds.Max.Y, Edge)));
			SolidsLeft -= Renderer->CountTreesOutside(Tiles);
		}
		const bool bDetail = !Detail.DetailCm.IsEmpty();
		// 关卡、城建和战局的宿主类型不同，实际贴地面均由同宿主下的地表组件提供。
		const auto* Terrain = Ground.FindComponentByClass<UWSFTerrainSurfaceComponent>();
		const bool bDisplay = Terrain && Terrain->GetDisplayGroundRevision();
		const int32 Tiles = FMath::DivideAndRoundUp(Field.GridWidth, Edge) * FMath::DivideAndRoundUp(Field.GridHeight, Edge);
		// 避免大图满密度或极多类型一次生成数百万个变换。按库而非已绘层数分配预算，
		// 首次喷刷其他类型时已显示的地块无需重算。已通过战局实体预算检查的树全部保留。
		const int32 TileBudget = FMath::Max(1, 524288 / FMath::Max(1, Tiles * Data.Library->Types.Num()));
		const float Quality = FMath::Clamp(DensityScale.GetValueOnGameThread(), 0.f, 1.f);
		TArray<FWSFVegetationInstance> Instances;
		Renderer->BeginUpdate(!Dirty, bBattle);
		for (const auto& Layer : Data.Layers)
		{
			// 独显只过滤提交的实例批次。抽稀预算和随机种子照旧，切回全图后选中层不会改变。
			if (!OnlyType.IsNone() && Layer.TypeId != OnlyType) { continue; }
			const auto* Type = Data.Library->Find(Layer.TypeId);
			if (!Type) { continue; }
			const bool bSolid = Type->Kind == EWSFVegetationKind::Solid;
			for (int32 Y = Bounds.Min.Y / Edge; Y * Edge < Bounds.Max.Y; ++Y)
			{
				for (int32 X = Bounds.Min.X / Edge; X * Edge < Bounds.Max.X; ++X)
				{
					// 一旦确定有过量树干，后续实体块不再生成和排序，但仍须清空旧实例。
					if (bSolid && bClippedTrees)
					{
						FWSFPlantBatch Empty;
						Empty.TypeId = Type->Id;
						Empty.Tile = FIntPoint(X, Y);
						Renderer->Submit(MoveTemp(Empty));
						continue;
					}
					const FIntRect Tile(X * Edge, Y * Edge, (X + 1) * Edge, (Y + 1) * Edge);
					const bool bGenerated = Bake ? Bake->GenerateVisuals(Field, *Type, Tile, Instances)
						: WSFVegetation::Generate(Field, Data, *Type, Tile, Instances, &Detail);
					if (!bGenerated) { continue; }
					FWSFPlantBatch Batch;
					Batch.TypeId = Type->Id;
					Batch.Tile = FIntPoint(X, Y);
					Batch.Shape = PickShape(Type->Kind);
					Batch.Mesh = Type->Mesh.Get();
					Batch.Material = Type->Material.Get();
					Batch.CullDistanceCm = Type->CullDistanceCm;
					const int32 Limit = FMath::Min(Instances.Num(), bSolid ? SolidsLeft : TileBudget);
					if (bSolid)
					{
						SolidsLeft -= Limit;
						bClippedTrees = Limit < Instances.Num();
					}
					Batch.Transforms.Reserve(Limit);
					if (bBattle) { Batch.Anchors.Reserve(Limit); }
					// 视觉抽稀以稳定标识选取子集，超预算时优先保留散列较小的实例，避免沿行截断。
					if (Limit > 0 && Instances.Num() > Limit)
					{
						Instances.Sort([](const auto& A, const auto& B) { return A.StableId < B.StableId; });
					}
					for (int32 I = 0; I < Limit; ++I)
					{
						const auto& Item = Instances[I];
						if (!bSolid && Quality < 1.f && double(uint32(Item.StableId)) >= double(Quality) * 4294967296.0) { continue; }
						auto Point = Item.Location;
						float Offset = 0.f;
						if (bDisplay)
						{
							// 只替换根部高度。选址、密度、遮蔽与战局障碍仍完全取决于逻辑场地。
							Point.Z = Terrain->SampleDisplayGround(Field, FVector2f(Point.X, Point.Y));
						}
						else if (bDetail)
						{
							const float U = float((Point.X - Field.Origin2D.X) / (Field.GridWidth * Field.CellSize));
							const float V = float((Point.Y - Field.Origin2D.Y) / (Field.GridHeight * Field.CellSize));
							const float Max = FMath::Max(0.f, Detail.DetailLimitCm);
							Offset = FMath::Clamp(Detail.SampleDetail(U, V), -Max, Max);
							Point.Z += bBattle && Terrain ? Terrain->LimitWetDetail(Field, U * Field.GridWidth, V * Field.GridHeight, Offset) : Offset;
						}
						Batch.Transforms.Emplace(FRotator(0, Item.YawDegrees, 0), Point, FVector(Item.Scale));
						if (bBattle)
						{
							auto& Anchor = Batch.Anchors.AddDefaulted_GetRef();
							Anchor.Cell = Item.Cell;
							Anchor.DetailCm = Offset;
							Anchor.Scale = Item.Scale;
							Anchor.YawDegrees = Item.YawDegrees;
							if (bSolid && Handles) { Anchor.Obstacle = Handles->FindRef(Item.StableId); }
						}
					}
					Renderer->Submit(MoveTemp(Batch));
				}
			}
		}
		return Renderer->FinishUpdate(bClippedTrees);
	}

	int32 Refresh(AActor& Ground, const UWSFBattleFieldAsset& Asset, const FIntRect* Dirty,
		bool bBattle, const TMap<uint64, FWSFObstacleId>* Handles)
	{
		return Render(Ground, Asset.Field, Asset.Layers, Asset.Vegetation, Dirty, bBattle, Handles);
	}

	int32 RefreshType(AActor& Ground, const UWSFBattleFieldAsset& Asset, FName OnlyType, const FIntRect* Dirty)
	{
		return Render(Ground, Asset.Field, Asset.Layers, Asset.Vegetation, Dirty, false, nullptr, nullptr, OnlyType);
	}

	int32 RefreshBattle(AActor& Ground, const FWSFBattleField25D& Field, const FWSFTerrainLayers& Detail,
		const FWSFVegetationBake& Bake, const TMap<uint64, FWSFObstacleId>& Handles)
	{
		return Render(Ground, Field, Detail, Bake.GetVisualData(), nullptr, true, &Handles, &Bake);
	}
}

// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Async/ParallelFor.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "Engine/World.h"
#include "RenderUtils.h"
#include "RHITypes.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainGPU.h"
#include "Terrain/WSFTerrainRenderCache.h"
#include "Terrain/WSFTerrainRenderComponent.h"
#include "RHI.h"
#include "Terrain/WSFTerrainProfile.h"
#include "Terrain/WSFVegetationRenderer.h"

/**
 * @file WSFTerrainChunks.cpp
 * @brief 编辑器与战斗共用的分块地面。每个组件有独立包围盒，共享规则顶点和多档索引，
 *        战局地面原组件只保留与视角无关的拾取碰撞及格心环境采样。
 */
void AWSFDynamicBattleTerrainActor::SetTerrainLayers(const FWSFTerrainLayers& InLayers)
{
	PendingWeightCells = FIntRect(0, 0, 0, 0);
	DryWaterSize = FIntPoint::ZeroValue;
	DryWaterOffsets.Reset();
	WetDetailCells.Reset();
	TerrainLayers = InLayers;
	bGroundPaletteDirty = true;
	bChunkMaterialDirty = true;
}

void AWSFDynamicBattleTerrainActor::PrepareDryWaterOffsets(const FWSFBattleField25D& Field)
{
	const FIntPoint Grid(Field.GridWidth, Field.GridHeight);
	if (Grid == DryWaterSize) { return; }
	DryWaterSize = Grid;
	DryWaterOffsets.Reset();
	const auto& Detail = TerrainLayers;
	if (Detail.DetailLimitCm <= -DryOffsetCm - SurfaceGapCm || Detail.DetailWidth <= 0 || Detail.DetailHeight <= 0
		|| int64(Detail.DetailWidth) * Detail.DetailHeight != Detail.DetailCm.Num()) { return; }

	// 水网在格心间插值，一个顶点影响周围至多四个四边形。覆盖这些区域的所有残差像素
	// 取局部最小值，包含双线性采样所需的两侧像素。浮点上限再大也不会拉低无关的岸线。
	auto Range = [](int32 Cell, int32 Cells, int32 Pixels)
	{
		const double Ratio = double(Pixels) / Cells;
		return FIntPoint(FMath::Max(0, FMath::FloorToInt((Cell - .5) * Ratio - .5)),
			FMath::Min(Pixels - 1, FMath::CeilToInt((Cell + 1.5) * Ratio - .5)));
	};
	DryWaterOffsets.SetNumUninitialized(Field.GetNumCells());
	for (int32 Y = 0; Y < Grid.Y; ++Y)
	{
		const auto Rows = Range(Y, Grid.Y, Detail.DetailHeight);
		for (int32 X = 0; X < Grid.X; ++X)
		{
			const auto Columns = Range(X, Grid.X, Detail.DetailWidth);
			float Lowest = DryOffsetCm + SurfaceGapCm;
			for (int32 Row = Rows.X; Row <= Rows.Y; ++Row)
			{
				for (int32 Col = Columns.X; Col <= Columns.Y; ++Col)
				{
					Lowest = FMath::Min(Lowest, Detail.DetailCm[Row * Detail.DetailWidth + Col]);
				}
			}
			DryWaterOffsets[Field.GetCellIndex(X, Y)] = FMath::Max(Lowest, -Detail.DetailLimitCm) - SurfaceGapCm;
		}
	}
}

void AWSFDynamicBattleTerrainActor::UpdatePreviewView(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FVector& Camera, const FWSFTerrainView& View)
{
	if (!ChunkView.Update(ChunkCamera, Camera, View)) { return; }
	if (bGroundPreview && MatchesTopology(Field) && !bGroundPaletteDirty)
	{
		UpdateChunks(Field, Palette, nullptr, nullptr, false);
	}
}

bool AWSFDynamicBattleTerrainActor::UpdateBattleViewPosition()
{
	FVector Eye;
	FWSFTerrainView View;
	return FWSFTerrainView::ReadWorld(GetWorld(), Eye, View) && ChunkView.Update(ChunkCamera, Eye, View);
}

void AWSFDynamicBattleTerrainActor::MarkChunkCells(int32 X, int32 Y, bool bGeometry, bool bShore)
{
	using namespace WSFTerrainChunkGrid;
	if (!RenderCache || RenderCache->Tiles.IsEmpty()) { return; }
	if (bGeometry) { RenderCache->MarkCell(X, Y); }
	const FIntPoint Key(X / Side, Y / Side);
	const FIntRect Cell(X, Y, X + 1, Y + 1);
	if (auto* Existing = RenderCache->ColorRects.Find(Key)) { Existing->Union(Cell); }
	else { RenderCache->ColorRects.Add(Key, Cell); }
	const int32 Columns = FMath::DivideAndRoundUp(CachedGridWidth, Side);
	const int32 Rows = FMath::DivideAndRoundUp(CachedGridHeight, Side);
	// 附近两格同时覆盖双线性插值、法线差分和首尾半格，跨块时标记边缘另一侧。
	for (int32 CY = FMath::Max(0, Y - 2) / Side; CY <= FMath::Min(Rows - 1, (Y + 2) / Side); ++CY)
	{
		for (int32 CX = FMath::Max(0, X - 2) / Side; CX <= FMath::Min(Columns - 1, (X + 2) / Side); ++CX)
		{
			const int32 Index = CY * Columns + CX;
			ChangedChunks[Index] = true;
			DisplayTiles[Index].bMeasure |= bGeometry || bShore;
			DisplayTiles[Index].bHeightDirty |= bGeometry;
		}
	}
}

namespace WSFTerrainChunkGrid
{
	/** 统一使用逻辑格单位进行插值。地图首尾半格钳制到最近的格心。 */
	template<typename TRead>
	static auto BlendCells(const FWSFBattleField25D& Field, float X, float Y, TRead Read)
	{
		X = FMath::Clamp(X - .5f, 0.f, float(Field.GridWidth - 1));
		Y = FMath::Clamp(Y - .5f, 0.f, float(Field.GridHeight - 1));
		const int32 X0 = int32(X);
		const int32 Y0 = int32(Y);
		const int32 X1 = FMath::Min(X0 + 1, Field.GridWidth - 1);
		const int32 Y1 = FMath::Min(Y0 + 1, Field.GridHeight - 1);
		// 跨格档位几乎都落在格心。直接返回同一点，避免重复查询坡度、着色和水文。
		if (X == X0 && Y == Y0) { return Read(X0, Y0); }
		if (X == X0) { return FMath::Lerp(Read(X0, Y0), Read(X0, Y1), Y - Y0); }
		if (Y == Y0) { return FMath::Lerp(Read(X0, Y0), Read(X1, Y0), X - X0); }
		return FMath::BiLerp(Read(X0, Y0), Read(X1, Y0), Read(X0, Y1), Read(X1, Y1), X - X0, Y - Y0);
	}
}

float AWSFDynamicBattleTerrainActor::LimitWetDetail(const FWSFBattleField25D& Field,
	float GridX, float GridY, float OffsetCm) const
{
	// 水面保留水文高程，湿格压低正残差。用格心间的湿润比例柔化岸线，退水后恢复原值。
	if (OffsetCm <= WetLiftCm - SurfaceGapCm || WetDetailCells.IsEmpty()
		|| WetDetailCells.Num() != Field.GetNumCells()) { return OffsetCm; }
	return WSFTerrainChunkGrid::BlendCells(Field, GridX, GridY, [&](int32 Column, int32 Row)
	{
		return WetDetailCells[Field.GetCellIndex(Column, Row)] ? WetLiftCm - SurfaceGapCm : OffsetCm;
	});
}

/** 只在本次提交内访问场地和仿真。预览与战斗都把静态格心数据烘入纹理，不随镜头重算。 */
struct AWSFDynamicBattleTerrainActor::FSurfaceSource
{
	const AWSFDynamicBattleTerrainActor& Owner;
	const FWSFBattleField25D& Field;
	const FWSFBattleSimulation* Simulation;
	const UE::Geometry::FDynamicMesh3* Base;
	const int32 Stride;
	const bool bWeights;
	EGroundStyle Styles[256] = {};

	FSurfaceSource(const AWSFDynamicBattleTerrainActor& InOwner, const FWSFBattleField25D& InField,
		const FWSFBattleSimulation* Sim, const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette)
		: Owner(InOwner), Field(InField), Simulation(Sim)
		, Base(InOwner.bGroundPreview ? nullptr : InOwner.GroundMeshComponent->GetMesh())
		, Stride(Field.GridWidth + 2)
		, bWeights(!Owner.TerrainLayers.Weights0.IsEmpty() || !Owner.TerrainLayers.Weights1.IsEmpty())
	{
		for (int32 I = 0; I < FMath::Min(256, Palette.Num()); ++I) { Styles[I] = ResolveGroundStyle(Palette[I]); }
	}

	float BaseZ(int32 X, int32 Y) const
	{
		return Base ? float(Base->GetVertex((Y + 1) * Stride + X + 1).Z) : Field.GetCell(X, Y).BaseHeight;
	}

	/** 光追和检查工具读取与顶点工厂一致的表面。可行走高度单独从地床取样，排除墙体。 */
	static float ApplyDetail(const AWSFDynamicBattleTerrainActor& Actor, const FWSFBattleField25D& Map,
		float X, float Y, float Z)
	{
		const auto& Images = Actor.TerrainLayers;
		if (Images.DetailCm.IsEmpty()) { return Z; }
		const float Limit = FMath::Max(0.f, Images.DetailLimitCm);
		const float Detail = Images.SampleDetail(X / Map.GridWidth, Y / Map.GridHeight);
		return Z + Actor.LimitWetDetail(Map, X, Y, FMath::Clamp(Detail, -Limit, Limit));
	}

	float Height(float X, float Y) const
	{
		const float Z = WSFTerrainChunkGrid::BlendCells(Field, X, Y, [&](int32 Col, int32 Row) { return BaseZ(Col, Row); });
		return ApplyDetail(Owner, Field, X, Y, Z);
	}

	FVector4f Shade(float GX, float GY, FVector2f UV) const
	{
		float Channels[8] = {};
		float Weight = 0.f;
		if (bWeights)
		{
			Owner.TerrainLayers.SampleWeights(UV.X, UV.Y, Channels);
			for (float Value : Channels) { Weight += Value; }
		}
		auto Color = [&](int32 X, int32 Y)
		{
			const auto& Cell = Field.GetCell(X, Y);
			if (Base && Weight == 0.f)
			{
				return Owner.BattleCellColors[Field.GetCellIndex(X, Y)];
			}
			const bool bWater = Simulation && Simulation->GetEnvironmentSimulator().HasWater(Field.GetCellIndex(X, Y));
			// 权重未铺满时由原地表补足。总量超过一时按比例归一化，八个通道共用一次归一化。
			FLinearColor Surface = FLinearColor::Transparent;
			if (Weight < 1.f)
			{
				const int32 BaseSlot = Owner.bLogicalSurfacePreview ? Cell.TerrainPaletteIndex : Cell.VisualBase();
				Surface = Owner.ComputeGroundBaseColor(Field, Styles[BaseSlot], X, Y, bWater, BaseSlot) * (1.f - Weight);
			}
			if (Weight > 0.f)
			{
				for (int32 Layer = 0; Layer < 8; ++Layer)
				{
					if (Channels[Layer] == 0.f) { continue; }
					const uint8 Slot = Owner.TerrainLayers.Slot(Layer);
					Surface += Owner.ComputeGroundBaseColor(Field, Styles[Slot], X, Y, bWater, Slot)
						* (Channels[Layer] / FMath::Max(1.f, Weight));
				}
			}
			if (Simulation)
			{
				// 用同一套环境混色叠加火、烟和昼夜，避免权重图盖住战时反馈。
				Surface = Owner.ComputeCellGroundColor(*Simulation, Field, Simulation->GetEnvironment(),
					Styles[Cell.TerrainPaletteIndex], BaseZ(X, Y) > Cell.BaseHeight, X, Y, Owner.VisualPulseTimeSeconds, &Surface);
			}
			return FVector4f(Surface.R, Surface.G, Surface.B, 1.f);
		};
		return WSFTerrainChunkGrid::BlendCells(Field, GX, GY, Color);
	}
};

float AWSFDynamicBattleTerrainActor::SampleDisplayGround(const FWSFBattleField25D& Field, FVector2f XY) const
{
	using namespace WSFTerrainChunkGrid;
	if (XY.ContainsNaN()) { return 0.f; }
	if (!RenderCache || ChunkLevels.IsEmpty() || !MatchesTopology(Field)) { return Field.SampleGroundHeight(XY); }
	const FVector2f G = (XY - Field.Origin2D) / Field.CellSize;
	const FVector2f P(FMath::Clamp(G.X, 0.f, float(Field.GridWidth)), FMath::Clamp(G.Y, 0.f, float(Field.GridHeight)));
	const auto Size = Count(Field);
	const int32 X = FMath::Min(int32(Interval(P.X, Field.GridWidth)) / Side, Size.X - 1);
	const int32 Y = FMath::Min(int32(Interval(P.Y, Field.GridHeight)) / Side, Size.Y - 1);
	const auto& Tile = RenderCache->Tiles[Y * Size.X + X];
	return FWSFTerrainRenderCache::Sample(Tile, FIntPoint(X * Side, Y * Side), FIntPoint(Field.GridWidth, Field.GridHeight), P,
		[&](float GX, float GY)
		{
			// 每个落脚点只读命中三角面及其父面覆盖的格心，不构造整张调色表或访问碰撞网格。
			const float Z = BlendCells(Field, GX, GY, [&](int32 C, int32 R) { return Field.GetCell(C, R).BaseHeight; });
			return FSurfaceSource::ApplyDetail(*this, Field, GX, GY, Z);
		});
}

#if WITH_DEV_AUTOMATION_TESTS
UMeshComponent* AWSFDynamicBattleTerrainActor::GetDisplayChunk(int32 Index) const
{
	return ChunkMeshes.IsValidIndex(Index) ? ChunkMeshes[Index].Get() : nullptr;
}

FIntPoint AWSFDynamicBattleTerrainActor::GetDisplayChunkCounts(int32 Index) const
{
	if (!RenderCache || !RenderCache->Tiles.IsValidIndex(Index)) { return FIntPoint::ZeroValue; }
	const auto& Grid = *RenderCache->Tiles[Index].Grid;
	return FIntPoint(Grid.VertexCount, Grid.NumIndices / 3);
}

void AWSFDynamicBattleTerrainActor::InspectDisplayPoint(const FWSFBattleField25D& Field, FVector2f XY,
	float& Height, FVector4f& Color, FVector3f& Normal) const
{
	const FSurfaceSource Source(*this, Field, nullptr, OptionalTerrainPalette);
	Height = Source.Height(XY.X, XY.Y);
	Color = Source.Shade(XY.X, XY.Y, XY / FVector2f(Field.GridWidth, Field.GridHeight));
	Normal = FVector3f(Source.Height(XY.X - 1, XY.Y) - Source.Height(XY.X + 1, XY.Y),
		Source.Height(XY.X, XY.Y - 1) - Source.Height(XY.X, XY.Y + 1), 2 * Field.CellSize).GetSafeNormal();
}
#endif

#if RHI_RAYTRACING
namespace WSFTerrainChunkGrid
{
	/** 只刷新光追命中点的顶点色，纯涂绘和环境色变化不触碰光追加速结构。 */
	template<typename TShade>
	static TSharedPtr<TArray<FColor>, ESPMode::ThreadSafe> MakeRayColors(
		const FWSFBattleField25D& Field, FIntRect Tile, TShade Shade)
	{
		constexpr int32 Step = 4;
		auto Colors = MakeShared<TArray<FColor>, ESPMode::ThreadSafe>();
		const int32 W = Segments(Tile.Width(), Step) + 1;
		const int32 H = Segments(Tile.Height(), Step) + 1;
		Colors->Reserve(W * H);
		for (int32 R = 0; R < H; ++R)
		{
			const float Y = Axis(Tile.Min.Y, Tile.Height(), R * Step, Field.GridHeight);
			for (int32 C = 0; C < W; ++C)
			{
				const float X = Axis(Tile.Min.X, Tile.Width(), C * Step, Field.GridWidth);
				Colors->Add(FLinearColor(Shade(X, Y, FVector2f(X / Field.GridWidth, Y / Field.GridHeight))).ToFColor(false));
			}
		}
		return Colors;
	}

	/** 光追几何固定使用两格间距，不随主视图的换档和过渡改变。所有块使用同一精度，末段保留原端点。 */
	template<typename THeight, typename TShade>
	static TSharedPtr<FWSFTerrainRayGrid, ESPMode::ThreadSafe> MakeRayGrid(
		const FWSFBattleField25D& Field, FIntRect Tile, THeight Height, TShade Shade)
	{
		constexpr int32 Step = 4;
		auto Ray = MakeShared<FWSFTerrainRayGrid, ESPMode::ThreadSafe>();
		Ray->Size = {Segments(Tile.Width(), Step) + 1, Segments(Tile.Height(), Step) + 1};
		const int32 Count = Ray->Size.X * Ray->Size.Y;
		Ray->Positions.Reserve(Count);
		Ray->Colors.Reserve(Count);
		Ray->Normals.Reserve(Count);
		Ray->UVs.Reserve(Count);
		for (int32 R = 0; R < Ray->Size.Y; ++R)
		{
			const float Y = Axis(Tile.Min.Y, Tile.Height(), R * Step, Field.GridHeight);
			for (int32 C = 0; C < Ray->Size.X; ++C)
			{
				const float X = Axis(Tile.Min.X, Tile.Width(), C * Step, Field.GridWidth);
				const FVector2f UV(X / Field.GridWidth, Y / Field.GridHeight);
				Ray->Positions.Emplace(Field.Origin2D.X + X * Field.CellSize, Field.Origin2D.Y + Y * Field.CellSize, Height(X, Y));
				Ray->Colors.Add(FLinearColor(Shade(X, Y, UV)).ToFColor(false));
				Ray->UVs.Add(UV);
				Ray->Normals.Add(FVector3f(Height(X - 1, Y) - Height(X + 1, Y), Height(X, Y - 1) - Height(X, Y + 1),
					2 * Field.CellSize).GetSafeNormal());
			}
		}
		return Ray;
	}
}
#endif

void AWSFDynamicBattleTerrainActor::UpdateChunks(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FWSFBattleSimulation* Simulation,
	const FIntRect* DirtyCells, bool bAll)
{
	using namespace WSFTerrainChunkGrid;
	const FIntPoint Size = Count(Field);
#if WITH_DEV_AUTOMATION_TESTS
	const double StartBuild = FPlatformTime::Seconds();
#endif
	// 所有设备共用同一份拓扑与贴地实现。无渲染设备时只省去纹理和代理。
	const FIntPoint Cells(Field.GridWidth, Field.GridHeight);
	if (!RenderCache || ChunkMeshes.Num() != Size.X * Size.Y || !MatchesTopology(Field))
	{
		ResetChunks();
		ChunkMeshes.SetNum(Size.X * Size.Y);
		DisplayTiles.SetNum(ChunkMeshes.Num());
		ChangedChunks.Init(false, ChunkMeshes.Num());
		RenderCache = MakeShared<FWSFTerrainRenderCache>();
		RenderCache->Tiles.SetNum(ChunkMeshes.Num());
		bAll = true;
	}
	RefreshChunkMaterial();
	const FSurfaceSource Source(*this, Field, Simulation, Palette);
	const bool bLight = !Simulation && ChunkMaterial
		== GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent()->GetMaterial(0);
	const FIntPoint Detail = TerrainLayers.DetailCm.IsEmpty() ? FIntPoint::ZeroValue
		: FIntPoint(TerrainLayers.DetailWidth, TerrainLayers.DetailHeight);
	const float Limit = Detail == FIntPoint::ZeroValue ? 0.f : FMath::Max(0.f, TerrainLayers.DetailLimitCm);
	// 等分辨率的权重在格心着色，空图开始涂绘时继续用同一张纹理。非对齐的图保留半格采样。
	const bool bFineColors = Source.bWeights && (TerrainLayers.MaskWidth != Cells.X || TerrainLayers.MaskHeight != Cells.Y);
	auto& Resource = RenderCache->Height;
	if (!Resource || Resource->DetailSize != Detail || Resource->DetailLimit != Limit
		|| RenderCache->bFineColors != bFineColors)
	{
		Resource = WSFTerrainGPU::Create(Cells, bFineColors, Detail, Limit);
		bAll |= Resource.IsValid();
	}
	RenderCache->bFineColors = bFineColors;
	TerrainStats.bGPU = Resource.IsValid();
	TerrainStats.Chunks = ChunkMeshes.Num();
	FIntRect Dirty = DirtyCells ? *DirtyCells : FIntRect(0, 0, 0, 0);
	const bool bPaint = !Simulation && !bAll && DirtyCells && !PendingWeightCells.IsEmpty();
	if (bPaint) { Dirty.Union(PendingWeightCells); }
	// 高度、地表色和旧图湿度用各自的区域，变焦时不传纹理。差分法线在顶点工厂求值。
	const FIntRect Map(FIntPoint::ZeroValue, Cells);
	auto Uploads = RenderCache->TakeHeightRects();
	if (Resource)
	{
		if (bAll)
		{
			Uploads.Reset();
			Uploads.Add(Map);
			if (Limit > 0.f)
			{
				WSFTerrainGPU::UploadDetail(Resource, TerrainLayers.DetailCm);
				TerrainStats.AttributeBytes += uint64(TerrainLayers.DetailCm.Num()) * sizeof(float);
			}
		}
		else if (DirtyCells && !bPaint) { Uploads.Add(*DirtyCells); }
		for (FIntRect Rect : Uploads)
		{
			Rect.Clip(Map);
			if (Rect.IsEmpty()) { continue; }
			TArray<float> Data;
			TArray<uint8> Wet;
			Data.Reserve(Rect.Width() * Rect.Height());
			if (Limit > 0.f) { Wet.Reserve(Rect.Width() * Rect.Height()); }
			for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
			{
				for (int32 X = Rect.Min.X; X < Rect.Max.X; ++X)
				{
					Data.Add(Source.BaseZ(X, Y));
					if (Limit > 0.f)
					{
						const int32 J = Field.GetCellIndex(X, Y);
						Wet.Add(WetDetailCells.IsValidIndex(J) && WetDetailCells[J] ? 255 : 0);
					}
				}
			}
			TerrainStats.HeightBytes += uint64(Data.Num()) * sizeof(float);
			TerrainStats.AttributeBytes += uint64(Wet.Num());
			WSFTerrainGPU::Upload(Resource, Rect, MoveTemp(Data), MoveTemp(Wet));
		}
		auto UploadColors = [&](FIntRect Rect)
		{
			// 地表底色依赖相邻格的坡度，半格权重图多保留一个插值邻域。
			Rect.InflateRect(1);
			Rect.Clip(Map);
			if (Rect.IsEmpty()) { return; }
			const bool bFine = Resource->ColorScale == 2;
			if (bFine) { Rect = FIntRect(Rect.Min * 2, Rect.Max * 2 + FIntPoint(1, 1)); }
			TArray<FColor> Colors;
			Colors.SetNumUninitialized(Rect.Width() * Rect.Height());
			ParallelFor(Rect.Height(), [&](int32 Row)
			{
				const float Y = bFine ? .5f * (Row + Rect.Min.Y) : Row + Rect.Min.Y + .5f;
				for (int32 Col = 0; Col < Rect.Width(); ++Col)
				{
					const float X = bFine ? .5f * (Col + Rect.Min.X) : Col + Rect.Min.X + .5f;
					const FVector4f Tint = Source.Shade(X, Y, FVector2f(X / Cells.X, Y / Cells.Y));
					Colors[Row * Rect.Width() + Col] = FLinearColor(Tint).ToFColor(false);
				}
			}, Simulation || Colors.Num() < 8192 ? EParallelForFlags::ForceSingleThread : EParallelForFlags::Unbalanced);
			TerrainStats.AttributeBytes += uint64(Colors.Num()) * sizeof(FColor);
			WSFTerrainGPU::UploadColors(Resource, Rect, MoveTemp(Colors));
		};
		if (bAll) { UploadColors(Map); }
		else if (DirtyCells) { UploadColors(Dirty); }
		else
		{
			for (const auto& It : RenderCache->ColorRects) { UploadColors(It.Value); }
		}
	}
	RenderCache->ColorRects.Reset();
	if (DirtyCells) { Dirty.InflateRect(2); }
	TArray<FIntRect, TInlineAllocator<16>> Moved;
	struct FPublication
	{
		int32 Index;
		bool bHeight;
		bool bTint;
	};
	TArray<FPublication, TInlineAllocator<16>> Pending;
	TArray<uint8> Levels = SelectChunkLevels(Field, Simulation, DirtyCells ? &Dirty : nullptr, bAll);
	if (!ensure(Levels.Num() == ChunkMeshes.Num())) { return; }
	TArray<float> Alphas;
	{
		Alphas.SetNumZeroed(Levels.Num());
		for (int32 I = 0; I < Levels.Num(); ++I)
		{
			const auto& Info = DisplayTiles[I];
			const int32 L = Levels[I];
			// 离屏且档位不变时保留原形变，避免相机掠过引发无意义的光栅和植被更新。共边仍取双方系数。
			if (L >= Info.AllowedLevel) { continue; }
			if (Info.bOutside && !Info.bPredicted && !bAll && !ChangedChunks[I] && !DirtyCells
				&& ChunkLevels.IsValidIndex(I) && ChunkLevels[I] == L)
			{
				Alphas[I] = RenderCache->Tiles[I].Blend.Alpha;
				continue;
			}
			if (Info.PixelsPerCm <= 0.f) { continue; }
			// 在升档阈值前完成父级收拢，迟滞区内两套网格保持相近轮廓。
			// 接近强保护档位时不继续抽稀。平面没有位移，也无需逐帧提交零位移变形。
			const float Ratio = Info.PixelsPerCm * Info.MergeScale[L + 1];
			if (Info.High > Info.Low && Info.ErrorCm[L + 1] > 0.f)
			{
				// 上一档刚降档时，当前档的过渡必须仍为零。保留迟滞两端之间的安全间隔。
				const float Start = L == 0 ? 1.7f : FMath::Min(1.7f, .84f * Info.MergeScale[L + 1] / Info.MergeScale[L]);
				Alphas[I] = 1.f - FMath::SmoothStep(1.15f, Start, Ratio);
				// 仅镜头移动时累计小于 1/32 像素的变化，直接与上次发布值比较，避免逐帧累积漂移。
				// 真实形变和端点立即发布。这里同时保留所有共边所用的系数，不能分块各自跳过更新。
				if (!bAll && !DirtyCells && !ChangedChunks[I] && ChunkLevels.IsValidIndex(I) && ChunkLevels[I] == L
					&& Alphas[I] > 0.f && Alphas[I] < 1.f)
				{
					const float Previous = RenderCache->Tiles[I].Blend.Alpha;
					const float Difference = FMath::Abs(Previous - Alphas[I]);
					if (Difference < .125f && Difference * Info.PixelsPerCm * Info.ErrorCm[L + 1] < .03125f)
					{
						Alphas[I] = Previous;
					}
				}
			}
		}
	}
	for (int32 I = 0; I < Levels.Num(); ++I)
	{
		const FIntRect Tile = WSFTerrainChunkGrid::Bounds(Field, Size, I);
		const FEdges Edges(Levels, Size, I);
		const bool bRebuild = !ChunkMeshes[I] || ChunkLevels[I] != Levels[I]
			|| !(Edges == FEdges(ChunkLevels, Size, I));
		const bool bData = bAll || ChangedChunks[I] || (DirtyCells && Tile.Intersect(Dirty));
		const bool bHeight = bAll || DisplayTiles[I].bHeightDirty || (DirtyCells && !bPaint && Tile.Intersect(Dirty));
		auto& Target = RenderCache->Tiles[I];
		const auto Blend = FWSFTerrainRenderCache::BlendFor(Size, I, Levels, Alphas);
		const bool bMorph = !(Target.Blend == Blend);
		if (!bRebuild && !bData && !bMorph) { continue; }
		auto& Info = DisplayTiles[I];
		Info.bMeasure = false;
		Info.bHeightDirty = false;
		ChangedChunks[I] = false;
		Target.Blend = Blend;
		if (bRebuild)
		{
			// 共边开合和整块换档只更新索引范围。规则点、补点、扇心都使用同一份刻度流。
			TerrainStats.SeamChanges += ChunkMeshes[I] && ChunkLevels[I] == Levels[I];
			++TerrainStats.TopologyChanges;
			Target.Grid = RenderCache->FindGrid(Field, Tile, Levels[I], Edges);
		}
		else { TerrainStats.MorphChanges += bMorph; }
		if (bRebuild || bHeight || bMorph)
		{
			FIntRect Region = Tile;
			if (DirtyCells && !bAll && !bRebuild && !bMorph)
			{
				Region = Dirty;
				Region.InflateRect(1 << Levels[I]);
				Region.Clip(Tile);
			}
			Moved.Add(Region);
		}
		if (!ChunkMeshes[I])
		{
			auto* Component = NewObject<UWSFTerrainRenderComponent>(this, NAME_None, RF_Transient);
			Component->SetupAttachment(SceneRoot);
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Component->SetCanEverAffectNavigation(false);
			Component->bSelectable = false;
			ChunkMeshes[I] = Component;
		}
		auto* Component = ChunkMeshes[I].Get();
		if (Component->GetMaterial(0) != ChunkMaterial) { Component->SetMaterial(0, ChunkMaterial); }
		Pending.Add({ I, bHeight, bData && !bHeight });
	}

#if WITH_DEV_AUTOMATION_TESTS
	const double StartSubmit = FPlatformTime::Seconds();
	DisplayBuildMs += (StartSubmit - StartBuild) * 1000.;
#endif
	if (!Pending.IsEmpty())
	{
		TArray<FWSFTerrainRenderPacket, TInlineAllocator<16>> Packets;
		Packets.SetNum(Pending.Num());
#if RHI_RAYTRACING
		// 可动态切换光追的设备也保留快照。创建大图时并行准备只读数据，UObject 操作只在游戏线程执行。
		const bool bPrepareRay = Resource && IsRayTracingAllowed();
		int32 RayJobs = 0;
		if (bPrepareRay)
		{
			for (const auto& Item : Pending) { RayJobs += Item.bHeight || Item.bTint; }
		}
#endif
		auto Prepare = [&](int32 Job)
		{
			const auto& Item = Pending[Job];
			const int32 I = Item.Index;
			const auto& Data = RenderCache->Tiles[I];
			const FIntRect Tile = WSFTerrainChunkGrid::Bounds(Field, Size, I);
			auto& Packet = Packets[Job];
			Packet.Grid = Data.Grid;
			Packet.Height = Resource;
			Packet.Origin = Field.Origin2D;
			Packet.HeightRange = {DisplayTiles[I].Low, DisplayTiles[I].High};
			Packet.CellSize = Field.CellSize;
			Packet.Start = Tile.Min;
			Packet.Cells = Cells;
			Packet.Morph = Data.Blend.Alpha;
			Packet.EdgeMorph = Data.Blend.Edge;
			Packet.bPreviewLight = bLight;
#if RHI_RAYTRACING
			if (bPrepareRay && (Item.bHeight || Item.bTint))
			{
				auto Shade = [&](float X, float Y, FVector2f UV) { return Source.Shade(X, Y, UV); };
				if (Item.bHeight)
				{
					Packet.RayGrid = MakeRayGrid(Field, Tile, [&](float X, float Y) { return Source.Height(X, Y); }, Shade);
				}
				else { Packet.RayColors = MakeRayColors(Field, Tile, Shade); }
			}
#endif
		};
#if RHI_RAYTRACING
		if (!Simulation && RayJobs >= 8) { ParallelFor(Pending.Num(), Prepare, EParallelForFlags::Unbalanced); }
		else
#endif
		{
			for (int32 Job = 0; Job < Pending.Num(); ++Job) { Prepare(Job); }
		}
		for (int32 Job = 0; Job < Pending.Num(); ++Job)
		{
			auto* Component = ChunkMeshes[Pending[Job].Index].Get();
			auto& Packet = Packets[Job];
			TerrainStats.RayUpdates += Packet.RayGrid.IsValid();
			TerrainStats.ProxyRebuilds += !Component->IsRegistered();
			TerrainStats.AttributeBytes += Component->PublishTerrain(MoveTemp(Packet));
			if (!Component->IsRegistered()) { Component->RegisterComponent(); }
		}
	}
#if WITH_DEV_AUTOMATION_TESTS
	DisplaySubmitMs += (FPlatformTime::Seconds() - StartSubmit) * 1000.;
#endif
	ChunkLevels = MoveTemp(Levels);
	if (!Simulation)
	{
		// 先发布网格与对应坐标，再通知植被，避免首次建图或调整尺寸时回退到旧地面。
		CachedGridWidth = Field.GridWidth;
		CachedGridHeight = Field.GridHeight;
		CachedOrigin = Field.Origin2D;
		CachedCellSize = Field.CellSize;
		bHasBuiltTopology = true;
	}
	if (!Moved.IsEmpty())
	{
		if (++DisplayGroundRevision == 0) { ++DisplayGroundRevision; }
		if (auto* Vegetation = FindComponentByClass<UWSFVegetationRenderer>())
		{
			Vegetation->AlignDisplayGround(Field, Moved);
		}
	}
}

#if WITH_DEV_AUTOMATION_TESTS
int32 AWSFDynamicBattleTerrainActor::GetDisplayTriangleBudget() const
{
	return int32(WSFBattleGroundPatch::MeshTriangleBudget);
}
#endif

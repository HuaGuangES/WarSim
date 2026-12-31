// Copyright WarSim Team. All Rights Reserved.

#include "Terrain/WSFDynamicBattleTerrainActor.h"

#include "Camera/PlayerCameraManager.h"
#include "Components/DynamicMeshComponent.h"
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/DynamicMeshAttributeSet.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "RHITypes.h"
#include "Simulation/WSFBattleSimulation.h"
#include "Terrain/WSFTerrainChunkGrid.h"
#include "Terrain/WSFTerrainProfile.h"

/**
 * @file WSFTerrainChunks.cpp
 * @brief 编辑器与战斗共用的分块地面。每个组件有独立包围盒和渲染缓冲，
 *        战局地面原组件只保留与视角无关的拾取碰撞及格心环境采样。
 */
namespace WSFTerrainChunkGrid
{
	using namespace UE::Geometry;

	/** 整块更换精度时重建索引。三角形顶点和各属性覆盖使用同一套局部连续编号。 */
	static void BuildMesh(FDynamicMesh3& Mesh, const FWSFBattleField25D& Field, FIntRect Tile, int32 Scale, FEdges Edges)
	{
		Mesh.Clear();
		Mesh.EnableAttributes();
		Mesh.Attributes()->EnablePrimaryColors();
		auto* Colors = Mesh.Attributes()->PrimaryColors();
		auto* UVs = Mesh.Attributes()->PrimaryUV();
		auto* Normals = Mesh.Attributes()->PrimaryNormals();
		auto Vertex = [&](float X, float Y)
		{
			const float GX = GridCoord(Tile.Min.X + X / Scale, Field.GridWidth);
			const float GY = GridCoord(Tile.Min.Y + Y / Scale, Field.GridHeight);
			const int32 Id = Mesh.AppendVertex(FVector3d(Field.Origin2D.X + double(GX) * Field.CellSize,
				Field.Origin2D.Y + double(GY) * Field.CellSize, 0));
			UVs->AppendElement(FVector2f(GX / Field.GridWidth, GY / Field.GridHeight));
			Normals->AppendElement(FVector3f(0, 0, 1));
			Colors->AppendElement(FVector4f(0, 0, 0, 1));
			return Id;
		};
		auto Triangle = [&](int32 A, int32 B, int32 C)
		{
			const int32 Id = Mesh.AppendTriangle(A, B, C);
			check(Id >= 0);
			const FIndex3i Tri(A, B, C);
			Colors->SetTriangle(Id, Tri);
			UVs->SetTriangle(Id, Tri);
			Normals->SetTriangle(Id, Tri);
		};

		const int32 W = Tile.Width() * Scale;
		const int32 H = Tile.Height() * Scale;
		for (int32 Y = 0; Y <= H; ++Y)
		{
			for (int32 X = 0; X <= W; ++X) { Vertex(X, Y); }
		}
		for (int32 Y = 0; Y < H; ++Y)
		{
			for (int32 X = 0; X < W; ++X)
			{
				const int32 A = (W + 1) * Y + X;
				const int32 B = A + W + 1;
				const int32 West = X == 0 ? Edges.West : 1;
				const int32 North = Y + 1 == H ? Edges.North : 1;
				const int32 East = X + 1 == W ? Edges.East : 1;
				const int32 South = Y == 0 ? Edges.South : 1;
				if (West + North + East + South == 4)
				{
					Triangle(A, B, B + 1);
					Triangle(A, B + 1, A + 1);
					continue;
				}
				// 在低精度侧的边缘小格内生成扇面，角落同时连接两条细边时也没有 T 形接缝。
				const int32 Center = Vertex(X + .5f, Y + .5f);
				auto Fan = [&](int32 First, int32 Last, int32 CountOnEdge, int32 X0, int32 Y0, int32 DX, int32 DY)
				{
					for (int32 I = 1; I < CountOnEdge; ++I)
					{
						const float T = float(I) / CountOnEdge;
						const int32 Mid = Vertex(X0 + T * DX, Y0 + T * DY);
						Triangle(First, Mid, Center);
						First = Mid;
					}
					Triangle(First, Last, Center);
				};
				Fan(A, B, West, X, Y, 0, 1);
				Fan(B, B + 1, North, X, Y + 1, 1, 0);
				Fan(B + 1, A + 1, East, X + 1, Y + 1, 0, -1);
				Fan(A + 1, A, South, X + 1, Y, -1, 0);
			}
		}
	}
}

bool AWSFDynamicBattleTerrainActor::UsesChunks() const
{
	return TerrainLayers.bChunked || TerrainLayers.HasImages();
}

void AWSFDynamicBattleTerrainActor::SetTerrainLayers(const FWSFTerrainLayers& InLayers)
{
	PendingWeightCells = FIntRect(0, 0, 0, 0);
	const bool bPrevious = UsesChunks();
	DryWaterSize = FIntPoint::ZeroValue;
	DryWaterOffsets.Reset();
	WetDetailCells.Reset();
	TerrainLayers = InLayers;
	if (!UsesChunks() && !bPrevious) { return; }
	bGroundPaletteDirty = true;
	bChunkMaterialDirty = true;
	if (bPrevious != UsesChunks())
	{
		bHasBuiltTopology = false;
		if (bPrevious) { ResetChunks(); }
	}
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

namespace WSFTerrainChunkGrid
{
	/** 纹理上传跨线程执行。命令只持有该矩形的连续副本，下一次笔刷、撤销或关闭预览都可以立即发生。 */
	struct FWeightUpload
	{
		FUpdateTextureRegion2D Region;
		TArray<FColor> Pixels;
	};

	static void CopyWeights(const TArray<FColor>& Source, TArray<FColor>& Snapshot, int32 Width,
		const FIntRect& Rect, UTexture2D* Texture)
	{
		if (Source.IsEmpty()) { return; }
		const uint32 RowBytes = Rect.Width() * sizeof(FColor);
		TSharedPtr<FWeightUpload, ESPMode::ThreadSafe> Upload;
		if (Texture && Texture->GetResource())
		{
			Upload = MakeShared<FWeightUpload, ESPMode::ThreadSafe>();
			Upload->Region = FUpdateTextureRegion2D(Rect.Min.X, Rect.Min.Y, 0, 0, Rect.Width(), Rect.Height());
			Upload->Pixels.SetNumUninitialized(Rect.Width() * Rect.Height());
		}
		for (int32 Y = Rect.Min.Y; Y < Rect.Max.Y; ++Y)
		{
			const int32 First = Y * Width + Rect.Min.X;
			FMemory::Memcpy(&Snapshot[First], &Source[First], RowBytes);
			if (Upload)
			{
				FMemory::Memcpy(&Upload->Pixels[(Y - Rect.Min.Y) * Rect.Width()], &Source[First], RowBytes);
			}
		}
		if (Upload)
		{
			// 即使渲染资源在提交前失效，回调对象销毁时也能释放像素和区域描述。
			Texture->UpdateTextureRegions(0, 1, &Upload->Region, RowBytes, sizeof(FColor),
				reinterpret_cast<uint8*>(Upload->Pixels.GetData()), [Upload](uint8*, const FUpdateTextureRegion2D*) {});
		}
	}
}

void AWSFDynamicBattleTerrainActor::PreviewWeights(const FWSFTerrainLayers& InLayers, const FIntRect& DirtyPixels)
{
	const int32 Width = InLayers.MaskWidth;
	const int32 Height = InLayers.MaskHeight;
	FIntRect Rect = DirtyPixels;
	Rect.Clip(FIntRect(0, 0, Width, Height));
	if (Rect.Width() <= 0 || Rect.Height() <= 0) { return; }
	const int64 Count = int64(Width) * Height;
	if ((!InLayers.Weights0.IsEmpty() && InLayers.Weights0.Num() != Count)
		|| (!InLayers.Weights1.IsEmpty() && InLayers.Weights1.Num() != Count)) { return; }
	// 增加首组或第二组权重并不改变已有分块的几何。新组之前隐含全零，只有落笔区变色。
	// 仅接受沿用既有图幅（新建图时与逻辑网格一致）的增量。裁剪、删组和重映射仍走完整快照。
	const bool bFirstMask = TerrainLayers.Weights0.IsEmpty() && TerrainLayers.Weights1.IsEmpty();
	const bool bAdded0 = TerrainLayers.Weights0.IsEmpty() && !InLayers.Weights0.IsEmpty();
	const bool bAdded1 = TerrainLayers.Weights1.IsEmpty() && !InLayers.Weights1.IsEmpty();
	if ((bAdded0 || bAdded1) && bGroundPreview && bHasBuiltTopology && UsesChunks()
		&& (bFirstMask ? (Width == CachedGridWidth && Height == CachedGridHeight)
			: (Width == TerrainLayers.MaskWidth && Height == TerrainLayers.MaskHeight))
		&& (TerrainLayers.Weights0.IsEmpty() || !InLayers.Weights0.IsEmpty())
		&& (TerrainLayers.Weights1.IsEmpty() || !InLayers.Weights1.IsEmpty())
		&& InLayers.LayerSlots == TerrainLayers.LayerSlots)
	{
		TerrainLayers.MaskWidth = Width;
		TerrainLayers.MaskHeight = Height;
		if (bAdded0) { TerrainLayers.Weights0.SetNumZeroed(int32(Count)); }
		if (bAdded1) { TerrainLayers.Weights1.SetNumZeroed(int32(Count)); }
		bChunkMaterialDirty = true;
	}
	if (!bGroundPreview || !bHasBuiltTopology || Width != TerrainLayers.MaskWidth || Height != TerrainLayers.MaskHeight
		|| InLayers.Weights0.Num() != TerrainLayers.Weights0.Num() || InLayers.Weights1.Num() != TerrainLayers.Weights1.Num()
		|| InLayers.LayerSlots != TerrainLayers.LayerSlots)
	{
		// 从普通地面切到分块，或从 1×1 空纹理切到有内容的通道组，需要重新分配对应资源。
		SetTerrainLayers(InLayers);
		return;
	}

	// 多次提交后才刷新视口时，待重建的旧纹理可能尺寸不同；只更新快照，让新材质从快照初始化。
	WSFTerrainChunkGrid::CopyWeights(InLayers.Weights0, TerrainLayers.Weights0, Width, Rect,
		bChunkMaterialDirty ? nullptr : WeightTextures[0].Get());
	WSFTerrainChunkGrid::CopyWeights(InLayers.Weights1, TerrainLayers.Weights1, Width, Rect,
		bChunkMaterialDirty ? nullptr : WeightTextures[1].Get());

	// 每个像素在相邻像素中心之间都有贡献。低分辨率图上半像素可能跨过多个逻辑格甚至分块。
	const double DX = double(CachedGridWidth) / Width;
	const double DY = double(CachedGridHeight) / Height;
	FIntRect Cells(FMath::FloorToInt((Rect.Min.X - .5) * DX), FMath::FloorToInt((Rect.Min.Y - .5) * DY),
		FMath::CeilToInt((Rect.Max.X + .5) * DX), FMath::CeilToInt((Rect.Max.Y + .5) * DY));
	Cells.Clip(FIntRect(0, 0, CachedGridWidth, CachedGridHeight));
	if (PendingWeightCells.IsEmpty()) { PendingWeightCells = Cells; }
	else { PendingWeightCells.Union(Cells); }
}

void AWSFDynamicBattleTerrainActor::ResetChunks()
{
	for (auto& Chunk : ChunkMeshes)
	{
		if (IsValid(Chunk)) { Chunk->DestroyComponent(); }
	}
	ChunkMeshes.Reset();
	ChunkScales.Reset();
	ChangedChunks.Reset();
	ChunkMaterial = nullptr;
	WeightTextures[0].Reset();
	WeightTextures[1].Reset();
	PendingWeightCells = FIntRect(0, 0, 0, 0);
	bChunkMaterialDirty = true;
}

void AWSFDynamicBattleTerrainActor::RefreshChunkMaterial()
{
	if (!bChunkMaterialDirty) { return; }
	bChunkMaterialDirty = false;
	WeightTextures[0].Reset();
	WeightTextures[1].Reset();
	UMaterialInterface* Base = GroundMeshComponent->GetMaterial(0);
	ChunkMaterial = Base;
	if (!Base) { return; }
	UMaterialInstanceDynamic* Dynamic = nullptr;
	auto Bind = [&](FName Parameter, const TArray<FColor>& Pixels, int32 Group)
	{
		UTexture* Existing = nullptr;
		if (!Base->GetTextureParameterValue(Parameter, Existing)) { return; }
		// 按 UE 的 FColor 字节顺序上传线性 BGRA8。空组提供全零样本，避免读到材质默认贴图。
		const FColor Clear(0, 0, 0, 0);
		const bool bEmpty = Pixels.IsEmpty();
		const auto* Bytes = reinterpret_cast<const uint8*>(bEmpty ? &Clear : Pixels.GetData());
		const int64 NumBytes = int64(bEmpty ? 1 : Pixels.Num()) * sizeof(FColor);
		UTexture2D* Texture = UTexture2D::CreateTransient(bEmpty ? 1 : TerrainLayers.MaskWidth,
			bEmpty ? 1 : TerrainLayers.MaskHeight, PF_B8G8R8A8, NAME_None, TConstArrayView64<uint8>(Bytes, NumBytes));
		if (!Texture) { return; }
		Texture->NeverStream = true;
		Texture->SRGB = false;
		Texture->AddressX = TA_Clamp;
		Texture->AddressY = TA_Clamp;
		Texture->Filter = TF_Bilinear;
		Texture->UpdateResource();
		if (!Dynamic)
		{
			Dynamic = UMaterialInstanceDynamic::Create(Base, this);
			ChunkMaterial = Dynamic;
		}
		Dynamic->SetTextureParameterValue(Parameter, Texture);
		WeightTextures[Group] = Texture;
	};
	Bind(TEXT("WSFWeights0"), TerrainLayers.Weights0, 0);
	Bind(TEXT("WSFWeights1"), TerrainLayers.Weights1, 1);
	// 新通道组使用新的纹理资源。未被此次笔刷触及的分块也必须同步材质，
	// 否则远端仍引用上次的纹理，之后的局部上传不能在该处显现。
	for (const auto& Chunk : ChunkMeshes)
	{
		if (Chunk && Chunk->GetMaterial(0) != ChunkMaterial) { Chunk->SetMaterial(0, ChunkMaterial); }
	}
}

void AWSFDynamicBattleTerrainActor::UpdatePreviewView(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FVector& Camera)
{
	if (Camera.ContainsNaN() || Camera.Equals(ChunkCamera, 1.0)) { return; }
	ChunkCamera = Camera;
	if (bGroundPreview && UsesChunks() && MatchesTopology(Field) && !bGroundPaletteDirty)
	{
		UpdateChunks(Field, Palette, nullptr, nullptr, false);
	}
}

void AWSFDynamicBattleTerrainActor::UpdateBattleViewPosition()
{
	if (const auto* PC = GetWorld()->GetFirstPlayerController(); PC && PC->PlayerCameraManager)
	{
		const FVector Eye = PC->PlayerCameraManager->GetCameraLocation();
		if (!Eye.ContainsNaN() && !Eye.Equals(ChunkCamera, 1.0)) { ChunkCamera = Eye; }
	}
}

void AWSFDynamicBattleTerrainActor::MarkChunkCells(int32 X, int32 Y)
{
	using namespace WSFTerrainChunkGrid;
	const int32 Columns = FMath::DivideAndRoundUp(CachedGridWidth, Side);
	const int32 Rows = FMath::DivideAndRoundUp(CachedGridHeight, Side);
	// 附近两格同时覆盖双线性插值、法线差分和首尾半格，跨块时标记边缘另一侧。
	for (int32 CY = FMath::Max(0, Y - 2) / Side; CY <= FMath::Min(Rows - 1, (Y + 2) / Side); ++CY)
	{
		for (int32 CX = FMath::Max(0, X - 2) / Side; CX <= FMath::Min(Columns - 1, (X + 2) / Side); ++CX)
		{
			ChangedChunks[CY * Columns + CX] = true;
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

void AWSFDynamicBattleTerrainActor::UpdateChunks(const FWSFBattleField25D& Field,
	const TArray<TObjectPtr<UWSFTerrainProfile>>& Palette, const FWSFBattleSimulation* Simulation,
	const FIntRect* DirtyCells, bool bAll)
{
	using namespace WSFTerrainChunkGrid;
	const FIntPoint Size = Count(Field);
	const bool bResize = Size.X * Size.Y != ChunkMeshes.Num()
		|| CachedGridWidth != Field.GridWidth || CachedGridHeight != Field.GridHeight
		|| CachedOrigin != Field.Origin2D || CachedCellSize != Field.CellSize;
	if (bResize)
	{
		ResetChunks();
		ChunkMeshes.SetNum(Size.X * Size.Y);
		ChangedChunks.Init(false, ChunkMeshes.Num());
		bAll = true;
	}
	RefreshChunkMaterial();
	TArray<uint8> Scales = ChooseScales(Field, Size, TerrainLayers, ChunkCamera);
	const bool bWeights = !TerrainLayers.Weights0.IsEmpty() || !TerrainLayers.Weights1.IsEmpty();
	const bool bLight = !Simulation && ChunkMaterial
		== GetDefault<AWSFDynamicBattleTerrainActor>()->GetGroundMeshComponent()->GetMaterial(0);
	const auto* Base = Simulation ? GroundMeshComponent->GetMesh() : nullptr;
	const int32 Stride = Field.GridWidth + 2;
	EGroundStyle Styles[256] = {};
	for (int32 I = 0; I < FMath::Min(256, Palette.Num()); ++I) { Styles[I] = ResolveGroundStyle(Palette[I]); }

	// 战局格心取已更新的实体抬升，预览直接读取高度场。残差永远不回写基础高程或拾取碰撞。
	auto BaseZ = [&](int32 X, int32 Y)
	{
		return Base ? float(Base->GetVertex((Y + 1) * Stride + X + 1).Z) : Field.GetCell(X, Y).BaseHeight;
	};
	auto Height = [&](float X, float Y)
	{
		const float Z = BlendCells(Field, X, Y, BaseZ);
		if (TerrainLayers.DetailCm.IsEmpty()) { return Z; }
		const float Limit = FMath::Max(0.f, TerrainLayers.DetailLimitCm);
		const float Detail = TerrainLayers.SampleDetail(X / Field.GridWidth, Y / Field.GridHeight);
		const float Offset = FMath::Clamp(Detail, -Limit, Limit);
		return Z + (Simulation ? LimitWetDetail(Field, X, Y, Offset) : Offset);
	};
	auto Shade = [&](float GX, float GY, FVector2f UV)
	{
		float Channels[8] = {};
		float Weight = 0.f;
		if (bWeights)
		{
			TerrainLayers.SampleWeights(UV.X, UV.Y, Channels);
			for (float Value : Channels) { Weight += Value; }
		}
		auto Color = [&](int32 X, int32 Y)
		{
			const auto& Cell = Field.GetCell(X, Y);
			if (Base && Weight == 0.f)
			{
				return Base->Attributes()->PrimaryColors()->GetElement((Y + 1) * Stride + X + 1);
			}
			const bool bWater = Simulation && Simulation->GetEnvironmentSimulator().HasWater(Field.GetCellIndex(X, Y));
			// 权重未铺满时由原地表补足。总量超过一时按比例归一化，八个通道共用一次归一化。
			FLinearColor Surface = FLinearColor::Transparent;
			if (Weight < 1.f)
			{
				Surface = ComputeGroundBaseColor(Field, Styles[Cell.TerrainPaletteIndex], X, Y, bWater) * (1.f - Weight);
			}
			if (Weight > 0.f)
			{
				for (int32 Layer = 0; Layer < 8; ++Layer)
				{
					if (Channels[Layer] == 0.f) { continue; }
					const uint8 Slot = TerrainLayers.Slot(Layer);
					Surface += ComputeGroundBaseColor(Field, Styles[Slot], X, Y, bWater, Slot)
						* (Channels[Layer] / FMath::Max(1.f, Weight));
				}
			}
			if (Simulation)
			{
				// 用同一套环境混色叠加火、烟和昼夜，避免权重图盖住战时反馈。
				Surface = ComputeCellGroundColor(*Simulation, Field, Simulation->GetEnvironment(),
					Styles[Cell.TerrainPaletteIndex], BaseZ(X, Y) > Cell.BaseHeight, X, Y, VisualPulseTimeSeconds, &Surface);
			}
			return FVector4f(Surface.R, Surface.G, Surface.B, 1.f);
		};
		return BlendCells(Field, GX, GY, Color);
	};

	FIntRect Dirty = DirtyCells ? *DirtyCells : FIntRect(0, 0, 0, 0);
	const bool bPaint = !Simulation && !bAll && DirtyCells && !PendingWeightCells.IsEmpty();
	if (bPaint) { Dirty.Union(PendingWeightCells); }
	if (DirtyCells) { Dirty.InflateRect(2); }
	// 规则分块只与细分后的行列数有关。在本次更新内借用第一个已建块的拓扑，
	// 避免百万格场地为相同网格反复增补边、三角形和三套属性索引。
	// 只留弱借用到循环结束。复制后的属性和顶点由各块独立持有，不跨块共享写入。
	TMap<FIntPoint, const FDynamicMesh3*> Rectangles;
	for (int32 I = 0; I < Scales.Num(); ++I)
	{
		const FIntRect Tile = WSFTerrainChunkGrid::Bounds(Field, Size, I);
		const FEdges Edges(Scales, Size, I);
		const bool bRebuild = !ChunkMeshes[I] || ChunkScales[I] != Scales[I]
			|| !(Edges == FEdges(ChunkScales, Size, I));
		if (!bRebuild && !bAll && !ChangedChunks[I] && (!DirtyCells || !Tile.Intersect(Dirty))) { continue; }
		ChangedChunks[I] = false;
		if (!ChunkMeshes[I])
		{
			auto* Component = NewObject<UDynamicMeshComponent>(this, NAME_None, RF_Transient);
			Component->SetupAttachment(SceneRoot);
			Component->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Component->SetCanEverAffectNavigation(false);
			Component->SetVertexColorSpaceTransformMode(EDynamicMeshVertexColorTransformMode::NoTransform);
			Component->SetTangentsType(EDynamicMeshComponentTangentsMode::AutoCalculated);
			Component->bSelectable = false;
			ChunkMeshes[I] = Component;
		}
		UDynamicMeshComponent* Component = ChunkMeshes[I];
		if (Component->GetMaterial(0) != ChunkMaterial) { Component->SetMaterial(0, ChunkMaterial); }
		auto& Mesh = *Component->GetMesh();
		int32 CopiedStride = 0;
		if (bRebuild)
		{
			const FIntPoint Shape = Tile.Size() * Scales[I];
			const bool bPlain = Edges.West + Edges.East + Edges.South + Edges.North == 4;
			const auto* Template = bPlain ? Rectangles.FindRef(Shape) : nullptr;
			if (Template)
			{
				Mesh.Copy(*Template);
				CopiedStride = Shape.X + 1;
			}
			else
			{
				BuildMesh(Mesh, Field, Tile, Scales[I], Edges);
				if (bPlain) { Rectangles.Add(Shape, &Mesh); }
			}
		}

		auto* Colors = Mesh.Attributes()->PrimaryColors();
		auto* UVs = Mesh.Attributes()->PrimaryUV();
		auto* Normals = Mesh.Attributes()->PrimaryNormals();
		// 单纯涂绘复用上次的顶点和法线。因视距或接缝重建的块仍须写入完整几何。
		const bool bColorsOnly = bPaint && !bRebuild;
		for (int32 Id = 0; Id < Mesh.VertexCount(); ++Id)
		{
			FVector3d P = Mesh.GetVertex(Id);
			if (CopiedStride)
			{
				// 首尾半格不能靠整体平移复现。使用建网时相同的区间坐标，重新定位并写全图 UV。
				const float GX = GridCoord(Tile.Min.X + float(Id % CopiedStride) / Scales[I], Field.GridWidth);
				const float GY = GridCoord(Tile.Min.Y + float(Id / CopiedStride) / Scales[I], Field.GridHeight);
				P.X = Field.Origin2D.X + double(GX) * Field.CellSize;
				P.Y = Field.Origin2D.Y + double(GY) * Field.CellSize;
				UVs->SetElement(Id, FVector2f(GX / Field.GridWidth, GY / Field.GridHeight));
			}
			const float X = float((P.X - Field.Origin2D.X) / Field.CellSize);
			const float Y = float((P.Y - Field.Origin2D.Y) / Field.CellSize);
			if (!bRebuild && !bAll && DirtyCells && (X < Dirty.Min.X || Y < Dirty.Min.Y || X > Dirty.Max.X || Y > Dirty.Max.Y))
			{
				continue;
			}
			if (!bColorsOnly)
			{
				P.Z = Height(X, Y);
				Mesh.SetVertex(Id, P);
				// 使用与细分档位无关的固定采样跨度。共享边界的几何、法线和颜色均按同一组坐标计算。
				const float DX = (Height(X + .25f, Y) - Height(X - .25f, Y)) / (.5f * Field.CellSize);
				const float DY = (Height(X, Y + .25f) - Height(X, Y - .25f)) / (.5f * Field.CellSize);
				Normals->SetElement(Id, FVector3f(-DX, -DY, 1.f).GetSafeNormal());
			}
			FVector4f Color = Shade(X, Y, UVs->GetElement(Id));
			if (bLight)
			{
				const FVector3f Normal = Normals->GetElement(Id);
				Color *= FMath::Clamp(Normal.Z - .85f * Normal.X - .55f * Normal.Y, .36f, 1.45f);
				Color.W = 1.f;
			}
			Colors->SetElement(Id, Color);
		}
		if (bRebuild) { Component->NotifyMeshUpdated(); }
		else if (bColorsOnly) { Component->FastNotifyColorsUpdated(); }
		else { Component->FastNotifyPositionsUpdated(true, true, false); }
		if (!Component->IsRegistered()) { Component->RegisterComponent(); }
	}
	ChunkScales = MoveTemp(Scales);
}
